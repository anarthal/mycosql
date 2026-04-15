//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_MYSQL_CONNECTION_POOL_HPP
#define BOOST_MYSQL_CONNECTION_POOL_HPP

#include <boost/mysql/any_connection.hpp>
#include <boost/mysql/error_code.hpp>
#include <boost/mysql/pool_params.hpp>

#include <boost/mysql/detail/access.hpp>
#include <boost/mysql/detail/config.hpp>

#include <boost/capy/ex/execution_context.hpp>
#include <boost/capy/io_task.hpp>
#include <boost/compat/function_ref.hpp>

#include <memory>
#include <utility>

namespace boost {
namespace mysql {

namespace detail {
class basic_pool_impl;
class connection_node;
void return_connection(basic_pool_impl& pool, connection_node& node, bool should_reset);
any_connection& get_connection(connection_node& node) noexcept;
}  // namespace detail

/**
 * \brief A proxy to a connection owned by a pool that returns it to the pool when destroyed.
 * \details
 * A `pooled_connection` behaves like to a `std::unique_ptr`: it has exclusive ownership of an
 * \ref any_connection created by the pool. When destroyed, it returns the connection to the pool.
 * A `pooled_connection` may own nothing. We say such a connection is invalid (`this->valid() == false`).
 *
 * This class is movable but not copyable.
 *
 * \par Object lifetimes
 * While `*this` is alive, the \ref connection_pool internal data will be kept alive
 * automatically. It's safe to destroy the `connection_pool` object before `*this`.
 *
 * \par Thread safety
 * This object and the \ref any_connection object it may point to are **not thread safe**,
 * even if the connection pool used to obtain them was constructed with
 * \ref pool_params::thread_safe set to true.
 *
 * Functions that return the underlying connection to the pool
 * cause a mutation on the pool state object. Calling such functions
 * on objects obtained from the same pool
 * is thread-safe only if the pool was constructed with \ref pool_params::thread_safe set to true.
 *
 * In other words, individual connections can't be shared between threads. Pools can
 * be shared only if they're constructed with \ref pool_params::thread_safe set to true.
 *
 * - Distinct objects: safe if the \ref connection_pool that was used to obtain the objects
 *   was created with \ref pool_params::thread_safe set to true. Otherwise, unsafe.
 * - Shared objects: always unsafe.
 */
class pooled_connection
{
#ifndef BOOST_MYSQL_DOXYGEN
    friend struct detail::access;
    friend class detail::basic_pool_impl;
#endif

    struct impl_t
    {
        detail::connection_node* node;
        detail::basic_pool_impl* pool;
    } impl_{};

    pooled_connection(detail::connection_node& node, detail::basic_pool_impl& pool_impl) noexcept
        : impl_{&node, &pool_impl}
    {
        BOOST_ASSERT(impl_.pool);
    }

public:
    /**
     * \brief Constructs an invalid pooled connection.
     * \details
     * The resulting object is invalid (`this->valid() == false`).
     *
     * \par Exception safety
     * No-throw guarantee.
     */
    pooled_connection() noexcept = default;

    /**
     * \brief Move constructor.
     * \details
     * Transfers connection ownership from `other` to `*this`.
     *
     * After this function returns, if `other.valid() == true`, `this->valid() == true`.
     * In any case, `other` will become invalid (`other.valid() == false`).
     *
     * \par Exception safety
     * No-throw guarantee.
     */
    pooled_connection(pooled_connection&& other) noexcept : impl_(other.impl_) { other.impl_ = {}; }

    /**
     * \brief Move assignment.
     * \details
     * If `this->valid()`, returns the connection owned by `*this` to the pool and marks
     * it as pending reset (as if the destructor was called).
     * It then transfers connection ownership from `other` to `*this`.
     *
     * After this function returns, if `other.valid() == true`, `this->valid() == true`.
     * In any case, `other` will become invalid (`other.valid() == false`).
     *
     * \par Thread-safety
     * May cause a mutation on the connection pool that `this` points to.
     * Thread-safe for a shared pool only if it was constructed with
     * \ref pool_params::thread_safe set to true.
     *
     * \par Exception safety
     * No-throw guarantee.
     */
    inline pooled_connection& operator=(pooled_connection&& other) noexcept
    {
        if (valid())
        {
            detail::return_connection(*impl_.pool, *impl_.node, true);
        }
        impl_ = other.impl_;
        other.impl_ = {};
        return *this;
    }

#ifndef BOOST_MYSQL_DOXYGEN
    pooled_connection(const pooled_connection&) = delete;
    pooled_connection& operator=(const pooled_connection&) = delete;
#endif

    /**
     * \brief Destructor.
     * \details
     * If `this->valid() == true`, returns the owned connection to the pool
     * and marks it as pending reset. If your connection doesn't need to be reset
     * (e.g. because you didn't mutate session state), use \ref return_without_reset.
     *
     * \par Thread-safety
     * May cause a mutation on the connection pool that `this` points to.
     * Thread-safe for a shared pool only if it was constructed with
     * \ref pool_params::thread_safe set to true.
     */
    ~pooled_connection()
    {
        if (valid())
            detail::return_connection(*impl_.pool, *impl_.node, true);
    }

    /**
     * \brief Returns whether the object owns a connection or not.
     * \par Exception safety
     * No-throw guarantee.
     */
    bool valid() const noexcept { return impl_.pool != nullptr; }

    /**
     * \brief Retrieves the connection owned by this object.
     * \par Preconditions
     * The object should own a connection (`this->valid() == true`).
     *
     * \par Object lifetimes
     * The returned reference is valid as long as `*this` or an object
     * move-constructed or move-assigned from `*this` is alive.
     *
     * \par Exception safety
     * No-throw guarantee.
     */
    any_connection& get() noexcept { return detail::get_connection(*impl_.node); }

    /// \copydoc get
    const any_connection& get() const noexcept { return detail::get_connection(*impl_.node); }

    /// \copydoc get
    any_connection* operator->() noexcept { return &get(); }

    /// \copydoc get
    const any_connection* operator->() const noexcept { return &get(); }

    /**
     * \brief Returns the owned connection to the pool and marks it as not requiring reset.
     * \details
     * Returns a connection to the pool and marks it as idle. This will
     * skip the \ref any_connection::async_reset_connection call to wipe session state.
     * \n
     * This can provide a performance gain, but must be used with care. Failing to wipe
     * session state can lead to resource leaks (prepared statements not being released),
     * incorrect results and vulnerabilities (different logical operations interacting due
     * to leftover state).
     * \n
     * Please read the documentation on \ref any_connection::async_reset_connection before
     * calling this function. If in doubt, don't use it, and leave the destructor return
     * the connection to the pool for you.
     * \n
     * When this function returns, `*this` will own nothing (`this->valid() == false`).
     *
     * \par Preconditions
     * `this->valid() == true`
     *
     * \par Exception safety
     * No-throw guarantee.
     *
     * \par Thread-safety
     * Causes a mutation on the connection pool that `this` points to.
     * Thread-safe for a shared pool only if it was constructed with
     * \ref pool_params::thread_safe set to true.
     */
    void return_without_reset() noexcept
    {
        BOOST_ASSERT(valid());
        detail::return_connection(*impl_.pool, *impl_.node, false);
        impl_ = impl_t{};
    }
};

/**
 * \brief A pool of connections of variable size.
 * \details
 * A connection pool creates and manages \ref any_connection objects.
 * Using a pool allows to reuse sessions, avoiding part of the overhead associated
 * to session establishment. It also features built-in error handling and reconnection.
 * See the discussion and examples for more details on when to use this class.
 *
 * Connections are retrieved by \ref async_get_connection, which yields a
 * \ref pooled_connection object. They are returned to the pool when the
 * `pooled_connection` is destroyed, or by calling \ref pooled_connection::return_without_reset.
 *
 * A pool needs to be run before it can return any connection. Use \ref async_run for this.
 * Pools can only be run once.
 *
 * Connections are created, connected and managed internally by the pool, following
 * a well-defined state model. Please refer to the discussion for details.
 *
 * Due to oddities in Boost.Asio's universal async model, this class only
 * exposes async functions. You can use `asio::use_future` to transform them
 * into sync functions (please read the discussion for details).
 *
 * This is a move-only type.
 *
 * \par Default completion tokens
 * The default completion token for all async operations in this class is
 * `with_diagnostics(asio::deferred)`, which allows you to use `co_await`
 * and have the expected exceptions thrown on error.
 *
 * \par Thread-safety
 * Pools are composed of an internal state object, plus a handle to such state.
 * Each component has different thread-safety rules.
 *
 * Regarding **internal state**, connection pools are **not thread-safe by default**,
 * but can be made safe by constructing them with
 * \ref pool_params::thread_safe set to `true`.
 * Internal state is also mutated by some functions outside `connection_pool`, like
 * returning connections.
 *
 * The following actions imply a pool state mutation, and are protected by a strand
 * when thread-safety is enabled:
 *
 * - Calling \ref connection_pool::async_run.
 * - Calling \ref connection_pool::async_get_connection.
 * - Cancelling \ref async_get_connection by emitting a cancellation signal.
 * - Returning a connection by destroying a \ref pooled_connection or
 *   calling \ref pooled_connection::return_without_reset.
 * - Cancelling the pool by calling \ref connection_pool::cancel,
 *   emitting a cancellation signal for \ref async_run, or destroying the
 *   `connection_pool` object.
 *
 * The **handle to the pool state** is **never thread-safe**, even for
 * pools with thread-safety enabled. Functions like assignments
 * modify the handle, and cause race conditions if called
 * concurrently with other functions. Other objects,
 * like \ref pooled_connection, have their own state handle,
 * and thus interact only with the pool state.
 *
 * If configured to be thread-safe, the protection applies only to the pool's state.
 * In particular, be careful when using `asio::cancel_after` and similar tokens.
 * Please read
 * <a href="../connection_pool.html#mysql.connection_pool.thread_safe">this page</a> for more info.
 *
 * In summary:
 *
 * - Distinct objects: safe. \n
 * - Shared objects: unsafe. Setting \ref pool_params::thread_safe
 *   to `true` makes some functions safe.
 *
 * \par Object lifetimes
 * Connection pool objects create an internal state object that is referenced
 * by other objects and operations (like \ref pooled_connection). This object
 * will be kept alive using shared ownership semantics even after the `connection_pool`
 * object is destroyed. This results in intuitive lifetime rules.
 */
class connection_pool
{
    std::unique_ptr<detail::basic_pool_impl> impl_;

#ifndef BOOST_MYSQL_DOXYGEN
    friend struct detail::access;
    friend class pooled_connection;
#endif

    BOOST_MYSQL_DECL
    connection_pool(capy::execution_context& ctx, pool_params&& params, int);

public:
    /**
     * \brief Constructs a connection pool.
     * \details
     *
     * The pool is created in a "not-running" state. Call \ref async_run to transition to the
     * "running" state.
     *
     * The constructed pool is always valid (`this->valid() == true`).
     *
     * \par Executor
     * The passed executor becomes the pool executor, available through \ref get_executor.
     * `ex` is used as follows:
     *
     *   - If `params.thread_safe == true`, `ex` is used to build a strand. The strand is used
     *     to build internal I/O objects, like timers.
     *   - If `params.thread_safe == false`, `ex` is used directly to build internal I/O objects.
     *   - If `params.connection_executor` is empty, `ex` is used to build individual connections,
     *     regardless of the chosen thread-safety mode. Otherwise, `params.connection_executor`
     *     is used.
     *
     * \par Exception safety
     * Strong guarantee. Exceptions may be thrown by memory allocations.
     * \throws std::invalid_argument If `params` contains values that violate the rules described in \ref
     *         pool_params.
     */
    connection_pool(capy::execution_context& ctx, pool_params params)
        : connection_pool(ctx, std::move(params), 0)
    {
    }

    /**
     * \brief Constructs a connection pool.
     * \details
     * Equivalent to `connection_pool(ctx.get_executor(), params)`.
     *
     * This function participates in overload resolution only if `ExecutionContext`
     * satisfies the `ExecutionContext` requirements imposed by Boost.Asio.
     *
     * \par Exception safety
     * Strong guarantee. Exceptions may be thrown by memory allocations.
     * \throws std::invalid_argument If `params` contains values that violate the rules described in \ref
     *         pool_params.
     */
    template <capy::Executor Ex>
    connection_pool(const Ex& ex, pool_params params) : connection_pool(ex.context(), std::move(params), 0)
    {
    }

#ifndef BOOST_MYSQL_DOXYGEN
    connection_pool(const connection_pool&) = delete;
    connection_pool& operator=(const connection_pool&) = delete;
#endif

    /**
     * \brief Move-constructor.
     * \details
     * Constructs a connection pool by taking ownership of `other`.
     *
     * After this function returns, if `other.valid() == true`, `this->valid() == true`.
     * In any case, `other` will become invalid (`other.valid() == false`).
     *
     * Moving a connection pool with outstanding async operations
     * is safe.
     *
     * \par Exception safety
     * No-throw guarantee.
     *
     * \par Thread-safety
     * Mutates `other`'s internal state handle. Does not access the pool state.
     * This function **can never be called concurrently with other functions
     * that read the internal state handle**, even for pools created
     * with \ref pool_params::thread_safe set to true.
     *
     * The internal pool state is not accessed, so this function can be called
     * concurrently with functions that only access the pool's internal state,
     * like returning connections.
     */
    connection_pool(connection_pool&& other) = default;

    /**
     * \brief Move assignment.
     * \details
     * Assigns `other` to `*this`, transferring ownership.
     *
     * After this function returns, if `other.valid() == true`, `this->valid() == true`.
     * In any case, `other` will become invalid (`other.valid() == false`).
     *
     * Moving a connection pool with outstanding async operations
     * is safe.
     *
     * \par Exception safety
     * No-throw guarantee.
     *
     * \par Thread-safety
     * Mutates `*this` and `other`'s internal state handle. Does not access the pool state.
     * This function **can never be called concurrently with other functions
     * that read the internal state handle**, even for pools created
     * with \ref pool_params::thread_safe set to true.
     *
     * The internal pool state is not accessed, so this function can be called
     * concurrently with functions that only access the pool's internal state,
     * like returning connections.
     */
    connection_pool& operator=(connection_pool&& other) noexcept;

    ~connection_pool();

    /**
     * \brief Returns whether the object is in a moved-from state.
     * \details
     * This function returns always `true` except for pools that have been
     * moved-from. Moved-from objects don't represent valid pools. They can only
     * be assigned to or destroyed.
     *
     * \par Exception safety
     * No-throw guarantee.
     *
     * \par Thread-safety
     * Reads the internal state handle. Does not access the pool state.
     * Can be called concurrently with any other function that reads the state handle,
     * like \ref async_run or \ref async_get_connection.
     * It can't be called concurrently with functions modifying the handle, like assignments,
     * even if \ref pool_params::thread_safe is set to true.
     */
    bool valid() const noexcept { return impl_.get() != nullptr; }

    /**
     * \brief Runs the pool task in charge of managing connections.
     * \details
     * This function creates and connects new connections, and resets and pings
     * already created ones. You need to call this function for \ref async_get_connection
     * to succeed.
     *
     * The async operation will run indefinitely, until the pool is cancelled
     * (by calling \ref cancel or using per-operation cancellation on the `async_run` operation).
     * The operation completes once all internal connection operations
     * (including connects, pings and resets) complete.
     *
     * It is safe to call this function after calling \ref cancel.
     *
     * \par Preconditions
     * This function can be called at most once for a single pool.
     * Formally, `async_run` hasn't been called before on `*this` or any object
     * used to move-construct or move-assign `*this`.
     *
     * Additionally, `this->valid() == true`.
     *
     * \par Object lifetimes
     * While the operation is outstanding, the pool's internal data will be kept alive.
     * It is safe to destroy `*this` while the operation is outstanding.
     *
     * \par Handler signature
     * The handler signature for this operation is `void(boost::mysql::error_code)`
     *
     * \par Executor
     *
     * The final handler is executed using `token`'s associated executor,
     * or `this->get_executor()` if the token doesn't have an associated
     * executor. The final handler is called as if it was submitted using `asio::post`,
     * and is never be called inline from within this function.
     *
     * If the pool was constructed with thread-safety enabled, intermediate
     * completion handlers are executed using an internal strand that wraps `this->get_executor()`.
     * Otherwise, intermediate handlers are executed using `this->get_executor()`.
     * In any case, the token's associated executor is only used for the final handler.
     *
     * \par Per-operation cancellation
     * This operation supports per-operation cancellation. Cancelling `async_run`
     * is equivalent to calling \ref connection_pool::cancel.
     * The following `asio::cancellation_type_t` values are supported:
     *
     *   - `asio::cancellation_type_t::terminal`
     *   - `asio::cancellation_type_t::partial`
     *
     * Note that `asio::cancellation_type_t::total` is not supported because invoking
     * `async_run` always has observable side effects.
     *
     * \par Errors
     * This function always complete successfully. The handler signature ensures
     * maximum compatibility with Boost.Asio infrastructure.
     *
     * \par Thread-safety
     * Reads the internal state handle. Mutates the pool state.
     * If the pool was built with thread-safety enabled, it can be called
     * concurrently with other functions that don't modify the state handle.
     */
    capy::io_task<> run();

    capy::io_task<pooled_connection> get_connection();
};

}  // namespace mysql
}  // namespace boost

#endif
