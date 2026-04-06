//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_MYSQL_IMPL_INTERNAL_CONNECTION_POOL_CONNECTION_NODE_HPP
#define BOOST_MYSQL_IMPL_INTERNAL_CONNECTION_POOL_CONNECTION_NODE_HPP

#include <boost/mysql/any_connection.hpp>
#include <boost/mysql/character_set.hpp>
#include <boost/mysql/client_errc.hpp>
#include <boost/mysql/diagnostics.hpp>
#include <boost/mysql/error_code.hpp>
#include <boost/mysql/pipeline.hpp>

#include <boost/mysql/detail/access.hpp>

#include <boost/capy/delay.hpp>
#include <boost/capy/ex/async_event.hpp>
#include <boost/capy/ex/execution_context.hpp>
#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/io_task.hpp>
#include <boost/capy/task.hpp>
#include <boost/capy/timeout.hpp>
#include <boost/corosio/timer.hpp>
#include <boost/intrusive/list.hpp>
#include <boost/intrusive/list_hook.hpp>

#include <chrono>
#include <utility>
#include <vector>

#include "mycosql_internal/connection_pool/internal_pool_params.hpp"
#include "mycosql_internal/connection_pool/sansio_connection_node.hpp"

namespace boost {
namespace mysql {
namespace detail {

struct connection_node;

// State shared between connection tasks
template <class Node>
struct conn_shared_state
{
    // The list of connections that are currently idle. Non-owning.
    intrusive::list<Node> idle_list;

    // Condition variable to wait for idle connections
    corosio::timer idle_connections_cv;  // TODO: this is not the best primitive

    // The number of pending connections (currently getting ready).
    // Required to compute how many connections we should create at any given point in time.
    std::size_t num_pending_connections{0};

    // The number of async_get_connection ops that are waiting for a connection to become available.
    // Required to compute how many connections we should create at any given point in time.
    std::size_t num_pending_requests{0};

    // Info about the last connection attempt. Already processed, suitable to be used
    // as the result of an async_get_connection op
    diagnostics last_connect_diag;

    // The number of running connections, to track when they exit
    std::size_t num_running_connections{0};

    // Condition variable to wait for all connections to exit
    capy::async_event conns_finished_cv;

    void on_connection_start() { ++num_running_connections; }

    void on_connection_finish()
    {
        if (--num_running_connections == 0u)
            conns_finished_cv.set();
    }
    explicit conn_shared_state(capy::execution_context& ctx)
        : idle_connections_cv(ctx, (std::chrono::steady_clock::time_point::max)())
    {
    }
};

// The templated type is never exposed to the user. We template
// so tests can inject mocks.
class connection_node : public intrusive::list_base_hook<>, public sansio_connection_node<connection_node>
{
    // Not thread-safe
    const internal_pool_params* params_;
    conn_shared_state<connection_node>* shared_st_;
    any_connection conn_;
    capy::async_event collection_ev_;  // Notifications about collections
    const pipeline_request* reset_pipeline_req_;
    std::vector<stage_response> reset_pipeline_res_;

    // Thread-safe
    std::atomic<collection_state> collection_state_{collection_state::none};

    // Hooks for sansio_connection_node
    friend class sansio_connection_node<connection_node>;
    void entering_idle()
    {
        shared_st_->idle_list.push_back(*this);
        shared_st_->idle_connections_cv.cancel_one();
    }
    void exiting_idle() { shared_st_->idle_list.erase(shared_st_->idle_list.iterator_to(*this)); }
    void entering_pending() { ++shared_st_->num_pending_connections; }
    void exiting_pending() { --shared_st_->num_pending_connections; }

    capy::io_task<diagnostics> run_with_timeout(
        capy::io_task<diagnostics> task,
        std::chrono::steady_clock::duration dur
    )
    {
        if (dur.count() > 0)
        {
            co_return co_await capy::timeout(std::move(task), dur);
        }
        else
        {
            co_return co_await std::move(task);
        }
    }

public:
    connection_node(
        capy::execution_context& ctx,
        internal_pool_params& params,
        conn_shared_state<connection_node>& shared_st,
        const pipeline_request* reset_pipeline_req
    )
        : params_(&params), shared_st_(&shared_st), conn_(ctx), reset_pipeline_req_(reset_pipeline_req)
    {
    }

    // Not thread-safe
    capy::io_task<> run()
    {
        // We've just started
        shared_st_->on_connection_start();

        // Invoke the sans-io algorithm
        auto last_act_ = resume(error_code(), collection_state::none);

        while (true)
        {
            // Check for cancellations. TODO: this is error-prone
            if ((co_await capy::this_coro::stop_token).stop_requested())
            {
                shared_st_->on_connection_finish();
                co_return {};
            }

            // Apply the next action
            switch (last_act_)
            {
            case next_connection_action::connect:
            {
                auto [ec, diag] = co_await run_with_timeout(
                    conn_.connect(params_->connect_config),
                    params_->connect_timeout
                );
                shared_st_->last_connect_diag = create_connect_diagnostics(ec, diag);
                last_act_ = resume(ec, collection_state::none);
                break;
            }
            case next_connection_action::sleep_connect_failed:
            {
                auto [ec] = co_await capy::delay(params_->retry_interval);
                last_act_ = resume(ec, collection_state::none);
                break;
            }
            case next_connection_action::ping:
            {
                auto [ec, diag] = co_await run_with_timeout(conn_.ping(), params_->ping_timeout);
                last_act_ = resume(ec, collection_state::none);
                break;
            }
            case next_connection_action::reset:
            {
                auto [ec, diag] = co_await run_with_timeout(
                    conn_.run_pipeline(*reset_pipeline_req_, reset_pipeline_res_),
                    params_->ping_timeout
                );
                last_act_ = resume(ec, collection_state::none);
                break;
            }
            case next_connection_action::idle_wait:
            {
                auto [ec] = params_->ping_interval.count() > 0
                                ? co_await capy::timeout(collection_ev_.wait(), params_->ping_interval)
                                : co_await collection_ev_.wait();
                collection_ev_.clear();
                last_act_ = resume(ec, collection_state_.exchange(collection_state::none));
                break;
            }
            case next_connection_action::none:
            {
                shared_st_->on_connection_finish();
                co_return {};
            }
            default: BOOST_ASSERT(false);  // LCOV_EXCL_LINE
            }
        }
    }

    // Not thread-safe
    void notify_collectable() { collection_ev_.set(); }

    // Thread-safe
    void mark_as_collectable(bool should_reset) noexcept
    {
        collection_state_.store(
            should_reset ? collection_state::needs_collect_with_reset : collection_state::needs_collect
        );
    }

    // Getter, used by pooled_connection
    any_connection& connection() noexcept { return conn_; }

    // Exposed for testing
    collection_state get_collection_state() const noexcept { return collection_state_; }
};

}  // namespace detail
}  // namespace mysql
}  // namespace boost

#endif
