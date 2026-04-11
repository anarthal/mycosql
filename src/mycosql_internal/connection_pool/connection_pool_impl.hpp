//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_MYSQL_IMPL_INTERNAL_CONNECTION_POOL_CONNECTION_POOL_IMPL_HPP
#define BOOST_MYSQL_IMPL_INTERNAL_CONNECTION_POOL_CONNECTION_POOL_IMPL_HPP

#include <boost/mysql/any_connection.hpp>
#include <boost/mysql/character_set.hpp>
#include <boost/mysql/client_errc.hpp>
#include <boost/mysql/connection_pool.hpp>
#include <boost/mysql/diagnostics.hpp>
#include <boost/mysql/error_code.hpp>
#include <boost/mysql/pool_params.hpp>

#include <boost/mysql/detail/config.hpp>

#include <boost/capy/error.hpp>
#include <boost/capy/ex/async_event.hpp>
#include <boost/capy/ex/execution_context.hpp>
#include <boost/capy/ex/executor_ref.hpp>
#include <boost/capy/ex/io_env.hpp>
#include <boost/capy/ex/run.hpp>
#include <boost/capy/ex/run_async.hpp>
#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/io_task.hpp>
#include <boost/capy/task.hpp>
#include <boost/capy/when_any.hpp>
#include <boost/compat/function_ref.hpp>

#include <chrono>
#include <cstddef>
#include <list>
#include <stop_token>
#include <utility>

#include "mycosql_internal/connection_pool/connection_node.hpp"
#include "mycosql_internal/connection_pool/internal_pool_params.hpp"
#include "mycosql_internal/connection_pool/sansio_connection_node.hpp"

namespace boost {
namespace mysql {
namespace detail {

inline pipeline_request make_reset_pipeline()
{
    pipeline_request req;
    req.add_reset_connection().add_set_character_set(utf8mb4_charset);
    return req;
}

// Templating on ConnectionWrapper is useful for mocking in tests.
// Production code always uses ConnectionWrapper = pooled_connection.
class basic_pool_impl
{
    enum class state_t
    {
        initial,
        running,
        cancelled,
    };

    internal_pool_params params_;
    state_t state_{state_t::initial};
    std::list<connection_node> all_conns_;
    conn_shared_state<connection_node> shared_st_;
    capy::async_event cancel_ev_;
    capy::async_event forever_ev_;
    const pipeline_request reset_pipeline_req_{make_reset_pipeline()};
    const capy::io_env* run_env_{};

    // Create and run one connection
    // This should be safe as long as we ensure that the parent task (pool run)
    // doesn't finish until all connection tasks terminate.
    // We don't propagate the stop_token because ordering of cleanup callbacks is important
    void create_connection(const capy::io_env* env)
    {
        all_conns_.emplace_back(env->executor.context(), params_, shared_st_, &reset_pipeline_req_);
        capy::run_async(env->executor, env->frame_allocator)(
            capy::when_any(all_conns_.back().run(), cancel_ev_.wait())
        );
    }

    // Create and run connections as required by the current config and state
    void create_connections(const capy::io_env* env)
    {
        // Calculate how many we should create
        std::size_t n = num_connections_to_create(
            params_.initial_size,
            params_.max_size,
            all_conns_.size(),
            shared_st_.num_pending_connections,
            shared_st_.num_pending_requests
        );

        // Create them
        BOOST_ASSERT((all_conns_.size() + n) <= params_.max_size);
        for (std::size_t i = 0; i < n; ++i)
            create_connection(env);
    }

    // An async_get_connection request is about to wait for an available connection
    void enter_request_pending()
    {
        // Record that we're pending
        ++shared_st_.num_pending_requests;

        // Create new connections, if required.
        // Don't create any connections if we're not yet running,
        // since this would leave connections running after run exits
        if (state_ == state_t::running)
        {
            BOOST_ASSERT(run_env_);
            create_connections(run_env_);
        }
    }

    // An async_get_connection request finished waiting
    void exit_request_pending()
    {
        // Record that we're no longer pending
        BOOST_ASSERT(shared_st_.num_pending_requests > 0u);
        --shared_st_.num_pending_requests;
    }

    connection_node* try_get_connection()
    {
        if (!shared_st_.idle_list.empty())
        {
            auto& res = shared_st_.idle_list.front();
            res.mark_as_in_use();
            return &res;
        }
        else
        {
            return nullptr;
        }
    }

public:
    basic_pool_impl(capy::execution_context& ctx, pool_params&& params)
        : params_(make_internal_pool_params(std::move(params))), shared_st_(ctx)
    {
    }

    capy::io_task<> run()
    {
        // Check that we're not running and set the state adequately
        BOOST_ASSERT(state_ == state_t::initial);
        state_ = state_t::running;

        run_env_ = co_await capy::this_coro::environment;

        // Create the initial connections
        create_connections(co_await capy::this_coro::environment);

        // Wait forever, until we're cancelled
        auto [ec] = co_await forever_ev_.wait();
        static_cast<void>(ec);

        // Set the state. This must happen before cancellation because it inhibits the creation
        // of any further connections.
        state_ = state_t::cancelled;

        // Deliver the cancel notification to the child tasks
        cancel_ev_.set();

        // Prevent any further waits in with_connection, since no more connection will be available
        shared_st_.idle_connections_cv.expires_at((std::chrono::steady_clock::time_point::min)());

        // Wait for all connection tasks to exit. We need to replace the stop token so this has any effect
        co_await capy::run(std::stop_token())([this] -> capy::task<> {
            auto [ec2] = co_await shared_st_.conns_finished_cv.wait();
            BOOST_ASSERT(!ec2);
            static_cast<void>(ec2);
        }());

        // Done
        run_env_ = nullptr;
        co_return {capy::error::canceled};
    }

    capy::io_task<> with_connection_success(
        connection_node& node,
        compat::function_ref<capy::task<with_connection_result>(any_connection&)> fn
    )
    {
        // Run the user function
        auto res = co_await fn(node.connection());

        // Notify the connection task.
        // TODO: I *think* we could save some notifications here
        node.mark_as_collectable(res.should_reset());
        node.notify_collectable();

        // Done
        co_return {res.error()};
    }

    capy::io_task<diagnostics> with_connection(
        compat::function_ref<capy::task<with_connection_result>(any_connection&)> fn
    )
    {
        // This loop guards us against possible race conditions
        // between waiting on the pending request timer and getting the
        // connection
        while (true)
        {
            if (state_ == state_t::cancelled)
            {
                // The pool was cancelled
                co_return {error_code(client_errc::pool_cancelled), {}};
            }
            else if ((co_await capy::this_coro::stop_token).stop_requested())
            {
                // TODO: this doesn't seem to work well with Capy's timeout().
                // Is this really useful anymore? maybe go down the debug logging path (like in Redis?)
                // The operation was cancelled. Try to provide diagnostics
                if (state_ == state_t::initial)
                {
                    // The operation failed because the pool is not running
                    co_return {error_code(client_errc::pool_not_running), {}};
                }
                else
                {
                    co_return {
                        error_code(client_errc::no_connection_available),
                        shared_st_.last_connect_diag
                    };
                }
            }

            // Try to get a connection
            auto* node = try_get_connection();
            if (node != nullptr)
            {
                // We have a connection
                auto [ec] = co_await with_connection_success(*node, fn);
                co_return {ec, {}};
            }

            // No luck. Record that we're waiting for a connection.
            enter_request_pending();

            // Wait to be notified, or until a cancellation happens
            auto [ec] = co_await shared_st_.idle_connections_cv.wait();
            static_cast<void>(ec);  // will always be a cancellation

            // Record that we're no longer pending
            exit_request_pending();
        }
    }

    // std::list<node_type>& nodes() noexcept { return all_conns_; }
    // shared_state_type& shared_state() noexcept { return shared_st_; }
    // internal_pool_params& params() noexcept { return params_; }
    // asio::any_io_executor connection_ex() noexcept { return conn_ex_; }
    // const pipeline_request& reset_pipeline_request() const { return reset_pipeline_req_; }
};

}  // namespace detail
}  // namespace mysql
}  // namespace boost

#endif
