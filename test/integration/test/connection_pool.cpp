//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/any_connection.hpp>
#include <boost/mysql/client_errc.hpp>
#include <boost/mysql/connection_pool.hpp>
#include <boost/mysql/diagnostics.hpp>
#include <boost/mysql/error_code.hpp>
#include <boost/mysql/pool_params.hpp>
#include <boost/mysql/results.hpp>
#include <boost/mysql/ssl_mode.hpp>

#include <boost/assert/source_location.hpp>
#include <boost/capy/delay.hpp>
#include <boost/capy/error.hpp>
#include <boost/capy/ex/immediate.hpp>
#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/io_task.hpp>
#include <boost/capy/task.hpp>
#include <boost/capy/timeout.hpp>
#include <boost/capy/when_all.hpp>
#include <boost/capy/when_any.hpp>
#include <boost/core/lightweight_test.hpp>
#include <boost/test/detail/global_typedef.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <utility>

#include "test_common/assert_range_equals.hpp"
#include "test_common/ci_server.hpp"
#include "test_common/create_basic.hpp"
#include "test_common/printing.hpp"
#include "test_common/run_coro.hpp"
#include "test_common/validate_io_result.hpp"
#include "test_integration/server_features.hpp"

using namespace boost::mysql;
using namespace boost::mysql::test;
using namespace std::chrono_literals;
namespace capy = boost::capy;

pool_params create_pool_params(std::size_t max_size = 151)
{
    pool_params res;
    res.server_address.emplace_host_and_port(get_hostname());
    res.username = integ_user;
    res.password = integ_passwd;
    res.database = integ_db;
    res.ssl = ssl_mode::disable;
    res.max_size = max_size;
    return res;
}

// static void check_run(error_code ec)
// {
//     // Should complete successfully
//     BOOST_TEST(ec == error_code());

//     // Should never complete immediately
//     BOOST_TEST(!is_initiation_function());
// }

// // The pool and individual connections use the correct executors
// BOOST_FIXTURE_TEST_CASE(connection_executor, fixture)
// {
//     // Create two different executors
//     asio::any_io_executor pool_ex = asio::make_strand(ctx);
//     asio::any_io_executor conn_ex = ctx.get_executor();
//     BOOST_TEST((pool_ex != conn_ex));

//     // Create and run the pool
//     auto params = create_pool_params();
//     params.connection_executor = conn_ex;
//     connection_pool pool(pool_ex, std::move(params));
//     auto run_result = pool.async_run(as_netresult);

//     // Get a connection
//     auto conn = pool.async_get_connection(diag, as_netresult).get();

//     // Check executors
//     BOOST_TEST((pool.get_executor() == pool_ex));
//     BOOST_TEST((conn->get_executor() == conn_ex));

//     // Cleanup the pool
//     pool.cancel();
//     std::move(run_result).validate_no_error_nodiag();
// }

// BOOST_FIXTURE_TEST_CASE(pool_executors_thread_safe, fixture)
// {
//     // Create and run the pool
//     auto params = create_pool_params();
//     params.thread_safe = true;
//     connection_pool pool(ctx, create_pool_params());
//     auto run_result = pool.async_run(as_netresult);

//     // Get a connection
//     auto conn = pool.async_get_connection(diag, as_netresult).get();

//     // Check executors. The internal strand is never exposed,
//     // and doesn't get propagated to connections
//     BOOST_TEST((pool.get_executor() == ctx.get_executor()));
//     BOOST_TEST((conn->get_executor() == ctx.get_executor()));

//     // Cleanup the pool
//     pool.cancel();
//     std::move(run_result).validate_no_error_nodiag();
// }

// Usual case
capy::task<> test_with_connection()
{
    // Create a pool with max_size 1, so the same connection gets always returned
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params(1));

    // Run the pool and the test
    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        // Get a connection and alter session state
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                results r;
                validate_ok(co_await conn.execute("SET @myvar = 'abc'", r));
                co_return {};
            })
        );

        // Get the same connection again.
        // The same connection is returned, but session state has been cleared
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                results r;
                validate_ok(co_await conn.execute("SELECT @myvar", r));
                BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(1, nullptr));
                co_return {};
            })
        );

        co_return {};
    }());

    // The main task finished first, and there were no fatal errors
    BOOST_TEST_EQ(res.index(), 2);
}

// The connection gets returned without being reset
capy::task<> test_return_without_reset()
{
    // Create a pool with max_size 1, so the same connection gets always returned
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params(1));

    // Run the pool and the test
    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        // Get a connection and alter session state, returning without reset
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                results r;
                validate_ok(co_await conn.execute("SET @myvar = 'abc'", r));
                co_return dont_reset;
            })
        );

        // Get the same connection again.
        // No reset has been issued, so session state is preserved
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                results r;
                validate_ok(co_await conn.execute("SELECT @myvar", r));
                BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(1, "abc"));
                co_return {};
            })
        );

        co_return {};
    }());

    // The main task finished first, and there were no fatal errors
    BOOST_TEST_EQ(res.index(), 2);
}

// The user function returns an error, which should be propagated
capy::task<> test_user_function_error()
{
    // Create a pool with max_size 1, so the same connection gets always returned
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params(1));

    // Run the pool and the test
    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        // The user function returns an error, which gets propagated by with_connection
        validate_err(
            co_await pool.with_connection([&](any_connection&) -> capy::task<with_connection_result> {
                co_return with_connection_result(client_errc::wrong_num_params);
            }),
            client_errc::wrong_num_params
        );

        // The connection has been returned to the pool and is usable
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                validate_ok(co_await conn.ping());
                co_return {};
            })
        );

        co_return {};
    }());

    // The main task finished first, and there were no fatal errors
    BOOST_TEST_EQ(res.index(), 2);
}

// The user function returns an error with dont_reset
capy::task<> test_user_function_error_dont_reset()
{
    // Create a pool with max_size 1, so the same connection gets always returned
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params(1));

    // Run the pool and the test
    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        // Alter session state and return with an error and dont_reset
        validate_err(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                results r;
                validate_ok(co_await conn.execute("SET @myvar = 'abc'", r));
                co_return with_connection_result(client_errc::wrong_num_params, false);
            }),
            client_errc::wrong_num_params
        );

        // The connection was returned without reset, so session state is preserved
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                results r;
                validate_ok(co_await conn.execute("SELECT @myvar", r));
                BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(1, "abc"));
                co_return {};
            })
        );

        co_return {};
    }());

    // The main task finished first, and there were no fatal errors
    BOOST_TEST_EQ(res.index(), 2);
}

// Pooled connections use utf8mb4
capy::task<> validate_charset(any_connection& conn, boost::source_location loc = BOOST_CURRENT_LOCATION)
{
    // The connection knows it's using utf8mb4
    bool ok = BOOST_TEST_CSTR_EQ(conn.current_character_set()->name, "utf8mb4");
    ok &= BOOST_TEST_CSTR_EQ(conn.format_opts()->charset.name, "utf8mb4");

    // The connection is actually using utf8mb4
    results r;
    validate_ok(
        co_await conn
            .execute("SELECT @@character_set_client, @@character_set_connection, @@character_set_results", r)
    );
    ok &= BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(3, "utf8mb4", "utf8mb4", "utf8mb4"));

    if (!ok)
        std::cerr << "  Called from " << loc << std::endl;
}

capy::task<> test_charset()
{
    // Create a pool with max_size 1, so the same connection gets always returned
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params(1));

    // Run the pool and the test
    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        // Get a connection and check its charset
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                co_await validate_charset(conn);
                co_return {};
            })
        );

        // The connection will have been reset at this point. Retrieve it again and check
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                co_await validate_charset(conn);
                co_return dont_reset;
            })
        );

        // Returning without reset doesn't change the character set
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                co_await validate_charset(conn);
                co_return {};
            })
        );

        co_return {};
    }());

    // The main task finished first, and there were no fatal errors
    BOOST_TEST_EQ(res.index(), 2);
}

// When all connections are in use, new ones are created
capy::task<> test_connections_created_if_required()
{
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params());

    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        // Hold two connections simultaneously using when_all.
        // Since the first one is in use, the pool must create a second one.
        // They are different connections, and maintain their separate connection state
        auto [ec, diag1, diag2] = co_await capy::when_all(
            pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                results r;
                validate_ok(co_await conn.execute("SET @myvar = '1'", r));
                validate_ok(co_await conn.execute("SELECT @myvar", r));
                BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(1, "1"));
                co_return {};
            }),
            pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                results r;
                validate_ok(co_await conn.execute("SET @myvar = '2'", r));
                validate_ok(co_await conn.execute("SELECT @myvar", r));
                BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(1, "2"));
                co_return {};
            })
        );
        BOOST_TEST_NOT(ec);

        co_return {};
    }());

    BOOST_TEST_EQ(res.index(), 2);
}

// Regression check: https://github.com/boostorg/mysql/issues/395
// If there are more outstanding connection requests than pending connections,
// connections are created
capy::task<> test_connections_created_if_requests_gt_pending()
{
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params());
    std::uint64_t id1 = 0, id2 = 0, id3 = 0;

    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        // Request 3 connections in parallel
        auto [ec, diag1, diag2, diag3] = co_await capy::when_all(
            pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                results r;
                validate_ok(co_await conn.execute("SELECT CONNECTION_ID()", r));
                id1 = r.rows().at(0).at(0).as_uint64();
                co_return {};
            }),
            pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                results r;
                validate_ok(co_await conn.execute("SELECT CONNECTION_ID()", r));
                id2 = r.rows().at(0).at(0).as_uint64();
                co_return {};
            }),
            pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                results r;
                validate_ok(co_await conn.execute("SELECT CONNECTION_ID()", r));
                id3 = r.rows().at(0).at(0).as_uint64();
                co_return {};
            })
        );
        BOOST_TEST_NOT(ec);

        // They should be different connections
        BOOST_TEST_NE(id1, id2);
        BOOST_TEST_NE(id1, id3);

        co_return {};
    }());

    BOOST_TEST_EQ(res.index(), 2);
}

// The pool respects max_size: getting a connection when all are in use times out
capy::task<> test_connection_upper_limit()
{
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params(1));

    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        validate_ok(co_await pool.with_connection([&](any_connection&) -> capy::task<with_connection_result> {
            // We're holding the only connection. Trying to get another should time out.
            validate_err(
                co_await capy::timeout(
                    pool.with_connection([&](any_connection&) -> capy::task<with_connection_result> {
                        co_return {};
                    }),
                    1ms
                ),
                capy::error::timeout
            );
            co_return {};
        }));
        co_return {};
    }());

    BOOST_TEST_EQ(res.index(), 2);
}

// If a connection is requested before the pool is fully running, it waits and succeeds
capy::task<> test_with_connection_before_run()
{
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params());
    std::uint64_t id1 = 0, id2 = 0;

    auto res = co_await capy::when_any(
        // Run the pool after a small delay, so the connection requests arrive first
        [&] -> capy::io_task<> {
            validate_ok(co_await capy::delay(1ms));
            validate_ok(co_await pool.run());
            co_return {};
        }(),

        // Immediately request for connections
        [&] -> capy::io_task<> {
            auto [ec, diag1, diag2] = co_await capy::when_all(
                pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                    results r;
                    validate_ok(co_await conn.execute("SELECT CONNECTION_ID()", r));
                    id1 = r.rows().at(0).at(0).as_uint64();
                    co_return {};
                }),
                pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                    results r;
                    validate_ok(co_await conn.execute("SELECT CONNECTION_ID()", r));
                    id2 = r.rows().at(0).at(0).as_uint64();
                    co_return {};
                })
            );
            BOOST_TEST_NOT(ec);

            // They're different connections
            BOOST_TEST_NE(id1, id2);

            co_return {};
        }()
    );

    BOOST_TEST_EQ(res.index(), 2);
}

// Cancelling run() returns the appropriate error
capy::task<> test_cancel_run_result()
{
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params());

    // Wrap pool.run() to capture its return value after cancellation
    auto res = co_await capy::when_any(
        [&] -> capy::io_task<> {
            validate_err(co_await pool.run(), capy::error::canceled);
            co_return {};
        }(),
        capy::ready()
    );

    // ready() finished first, cancelling run()
    BOOST_TEST_EQ(res.index(), 2);
}

// Cancelling run cancels pending connection requests
capy::task<> test_cancel_run_pending_request()
{
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params());

    auto res = co_await capy::when_all(
        // Run the pool but cancel it immediately, way before the connections are ready
        [&] -> capy::io_task<> {
            auto res = co_await capy::when_any(pool.run(), capy::ready());
            BOOST_TEST_EQ(res.index(), 2);  // 'ready' finished first
            co_return {};
        }(),

        // Request a connection. Will get cancelled because the pool is no longer running
        [&] -> capy::io_task<> {
            validate_err(
                co_await pool.with_connection([&](any_connection&) -> capy::task<with_connection_result> {
                    co_return {};
                }),
                client_errc::pool_cancelled
            );
            co_return {};
        }()
    );

    BOOST_TEST_NOT(res.ec);
}

// BOOST_DATA_TEST_CASE_F(fixture, cancel_get_connection, data::make({false, true}))
// {
//     // Construct a pool and run it
//     auto params = create_pool_params(1);
//     params.thread_safe = sample;
//     connection_pool pool(ctx, std::move(params));
//     auto run_result = pool.async_run(as_netresult);

//     // Get a connection
//     auto conn = pool.async_get_connection(diag, as_netresult).get();

//     // Try to get a new one. This will not complete, since there is no room for more connections
//     diagnostics diag2;
//     auto getconn_result = pool.async_get_connection(diag2, as_netresult);

//     // Cancel. This will make run and get_connection return
//     pool.cancel();
//     std::move(run_result).validate_no_error_nodiag();
//     std::move(getconn_result).validate_error(client_errc::pool_cancelled);

//     // Calling get_connection after cancel will error
//     pool.async_get_connection(diag, as_netresult).validate_error(client_errc::pool_cancelled);
// }

// // Connection pool's destructor cancels the pool
// BOOST_FIXTURE_TEST_CASE(destructor_cancel, fixture)
// {
//     // Construct a pool and run it
//     std::unique_ptr<connection_pool> pool{new connection_pool(ctx, create_pool_params(1))};
//     auto run_result = pool->async_run(as_netresult);

//     // Try to get 2 connections. The 2nd one blocks
//     auto conn = pool->async_get_connection(diag, as_netresult).get();
//     auto getconn_result = pool->async_get_connection(diag, as_netresult);

//     // Destroy the pool
//     pool.reset();

//     // Run returns and the connection request is cancelled
//     std::move(run_result).validate_no_error_nodiag();
//     std::move(getconn_result).validate_error(client_errc::pool_cancelled);
// }

// // Having a valid pooled_connection alive extends the pool's lifetime
// BOOST_DATA_TEST_CASE_F(fixture, pooled_connection_extends_pool_lifetime, data::make({false, true}))
// {
//     auto params = create_pool_params();
//     params.thread_safe = sample;
//     std::unique_ptr<connection_pool> pool(new connection_pool(ctx, std::move(params)));

//     // Run the pool
//     auto run_result = pool->async_run(as_netresult);

//     // Get a connection
//     auto conn = pool->async_get_connection(diag, as_netresult).get();

//     // Cancel and destroy
//     pool->cancel();
//     pool.reset();

//     // Wait for run to exit, since run extends lifetime, too
//     std::move(run_result).validate_no_error_nodiag();

//     // The connection we got can still be used and returned
//     // In thread-safe mode, strand dispatching doesn't cause lifetime problems
//     conn->async_ping(as_netresult).validate_no_error();
//     conn.return_without_reset();
// }

// // Having a packaged async_get_connection op extends lifetime
// BOOST_FIXTURE_TEST_CASE(async_get_connection_initiation_extends_pool_lifetime, fixture)
// {
//     std::unique_ptr<connection_pool> pool(new connection_pool(ctx, create_pool_params()));

//     // Create a packaged op
//     auto op = pool->async_get_connection(diag, boost::asio::deferred);

//     // Destroy the pool
//     pool.reset();

//     // We can run the operation without crashing, since it extends lifetime
//     std::move(op)(asio::cancel_after(std::chrono::nanoseconds(1), as_netresult))
//         .validate_error(client_errc::pool_not_running);
// }

// // In thread-safe mode, cancel() is dispatched to the strand, and doesn't cause lifetime issues
// BOOST_FIXTURE_TEST_CASE(cancel_extends_pool_lifetime, fixture)
// {
//     auto params = create_pool_params();
//     params.thread_safe = true;
//     std::unique_ptr<connection_pool> pool(new connection_pool(ctx, std::move(params)));

//     // Cancel
//     pool->cancel();

//     // Destroy the pool
//     pool.reset();

//     // Dispatch any pending handler. We didn't crash
//     ctx.poll();
// }

// // Spotcheck: the overload without diagnostics work
// BOOST_FIXTURE_TEST_CASE(get_connection_no_diag, fixture)
// {
//     connection_pool pool(ctx, create_pool_params());
//     auto run_result = pool.async_run(as_netresult);

//     auto conn = pool.async_get_connection(as_netresult).get_nodiag();
//     conn->async_ping(as_netresult).validate_no_error();

//     // Cleanup the pool
//     pool.cancel();
//     std::move(run_result).validate_no_error_nodiag();
// }

// #ifdef BOOST_ASIO_HAS_LOCAL_SOCKETS
// // Spotcheck: pool works with unix sockets, too
// BOOST_TEST_DECORATOR(*run_if(&server_features::unix_sockets))
// BOOST_FIXTURE_TEST_CASE(unix_sockets, fixture)
// {
//     // Create and run the pool
//     auto params = create_pool_params();
//     params.server_address.emplace_unix_path(default_unix_path);
//     connection_pool pool(ctx, std::move(params));
//     auto run_result = pool.async_run(as_netresult);

//     // Get a connection
//     auto conn = pool.async_get_connection(diag, as_netresult).get();

//     // Verify that works
//     BOOST_TEST_REQUIRE(conn.valid());
//     conn->async_ping(as_netresult).validate_no_error();

//     // Cleanup the pool
//     pool.cancel();
//     std::move(run_result).validate_no_error_nodiag();
// }
// #endif

// // Spotcheck: pool works with TLS
// BOOST_FIXTURE_TEST_CASE(ssl, fixture)
// {
//     // Create and run the pool
//     auto params = create_pool_params();
//     params.ssl = ssl_mode::require;
//     connection_pool pool(ctx, std::move(params));
//     auto run_result = pool.async_run(as_netresult);

//     // Get a connection
//     auto conn = pool.async_get_connection(diag, as_netresult).get();

//     // Verify that works
//     BOOST_TEST_REQUIRE(conn.valid());
//     conn->async_ping(as_netresult).validate_no_error();

//     // Cleanup the pool
//     pool.cancel();
//     std::move(run_result).validate_no_error_nodiag();
// }

// // Spotcheck: custom ctor params (SSL context and buffer size) can be passed to the connection pool
// BOOST_FIXTURE_TEST_CASE(custom_ctor_params, fixture)
// {
//     // Create and run the pool
//     auto params = create_pool_params();
//     params.ssl = ssl_mode::require;
//     params.ssl_ctx.emplace(asio::ssl::context::sslv23_client);
//     params.initial_buffer_size = 16u;
//     connection_pool pool(ctx, std::move(params));
//     auto run_result = pool.async_run(as_netresult);

//     // Get a connection
//     auto conn = pool.async_get_connection(diag, as_netresult).get();

//     // Verify that works
//     BOOST_TEST_REQUIRE(conn.valid());
//     conn->async_ping(as_netresult).validate_no_error();

//     // Cleanup the pool
//     pool.cancel();
//     std::move(run_result).validate_no_error_nodiag();
// }

// // Spotcheck: the pool can work with zero timeouts
// BOOST_FIXTURE_TEST_CASE(zero_timeuts, fixture)
// {
//     // Create and run the pool
//     auto params = create_pool_params();
//     params.max_size = 1u;  // so we force a reset
//     params.connect_timeout = std::chrono::seconds(0);
//     params.ping_timeout = std::chrono::seconds(0);
//     params.ping_interval = std::chrono::seconds(0);
//     connection_pool pool(ctx, std::move(params));
//     auto run_result = pool.async_run(as_netresult);

//     // Get a connection
//     auto conn = pool.async_get_connection(diag, as_netresult).get();
//     conn->async_ping(as_netresult).validate_no_error();

//     // Cleanup the pool
//     pool.cancel();
//     std::move(run_result).validate_no_error_nodiag();
// }

// // Spotcheck: we can use completion tokens that require
// // initiations to have a bound executor, like cancel_after
// // This also tests that running ops with a connected cancel slot
// // without triggering cancellation doesn't crash
// BOOST_FIXTURE_TEST_CASE(cancel_after, fixture)
// {
//     constexpr std::chrono::seconds timeout(10);

//     connection_pool pool(ctx, create_pool_params());
//     pool.async_run(asio::cancel_after(timeout, check_run));

//     // Get a connection
//     auto conn = pool.async_get_connection(diag, asio::cancel_after(timeout, asio::deferred))(as_netresult)
//                     .get();
//     conn->async_ping(as_netresult).validate_no_error();

//     // Cleanup the pool
//     pool.cancel();
// }

// // Spotcheck: per-operation cancellation works with async_run
// BOOST_FIXTURE_TEST_CASE(async_run_per_operation_cancellation, fixture)
// {
//     connection_pool pool(ctx, create_pool_params());
//     pool.async_run(asio::cancel_after(std::chrono::microseconds(1), asio::deferred))(as_netresult)
//         .validate_no_error_nodiag();
//     pool.async_get_connection(diag, as_netresult).validate_error(client_errc::pool_cancelled);
// }

// // Spotcheck: per-operation cancellation works with async_get_connection
// BOOST_FIXTURE_TEST_CASE(async_get_connection_per_operation_cancellation, fixture)
// {
//     // Create and run the pool
//     connection_pool pool(ctx, create_pool_params(1));
//     auto run_result = pool.async_run(as_netresult);

//     // Get the only connection the pool has
//     auto conn = pool.async_get_connection(diag, as_netresult).get();

//     // Getting another connection times out
//     pool.async_get_connection(diag, asio::cancel_after(std::chrono::microseconds(1), asio::deferred))(
//             as_netresult
//     )
//         .validate_error(client_errc::no_connection_available);

//     // Cleanup the pool
//     pool.cancel();
//     std::move(run_result).validate_no_error_nodiag();
// }

// #ifdef BOOST_ASIO_HAS_CO_AWAIT

// // Spotcheck: we can co_await async functions in any_connection,
// // and this throws the right exception type
// BOOST_FIXTURE_TEST_CASE(default_token, fixture)
// {
//     run_coro(ctx, [&]() -> asio::awaitable<void> {
//         connection_pool pool(ctx, create_pool_params());

//         // Run can be used without a token. Defaults to with_diagnostics(deferred)
//         auto run_op = pool.async_run();

//         // Error case (pool not running)
//         BOOST_CHECK_EXCEPTION(
//             co_await pool.async_get_connection(asio::cancel_after(std::chrono::nanoseconds(1))),
//             error_with_diagnostics,
//             [](const error_with_diagnostics& err) {
//                 BOOST_TEST(err.code() == client_errc::pool_not_running);
//                 BOOST_TEST(err.get_diagnostics() == diagnostics());
//                 return true;
//             }
//         );

//         // Run the pool
//         std::move(run_op)([](std::exception_ptr exc) {
//             if (exc)
//                 std::rethrow_exception(exc);
//         });

//         // Success case
//         auto conn = co_await pool.async_get_connection();
//         co_await conn->async_ping();

//         // Finish
//         pool.cancel();
//     });
// }

// // cancel_after can be used as a partial token with async_run and async_get_connection.
// BOOST_FIXTURE_TEST_CASE(cancel_after_partial_token, fixture)
// {
//     run_coro(ctx, [&]() -> asio::awaitable<void> {
//         connection_pool pool(ctx, create_pool_params(1));

//         // Run can be used with cancel_after
//         asio::co_spawn(
//             ctx,
//             [&]() -> asio::awaitable<void> {
//                 co_await pool.async_run(asio::cancel_after(std::chrono::seconds(1)));
//             },
//             [](std::exception_ptr exc) {
//                 if (exc)
//                     std::rethrow_exception(exc);
//             }
//         );

//         // Success case
//         auto conn = co_await pool.async_get_connection(asio::cancel_after(std::chrono::seconds(1)));
//         co_await conn->async_ping();

//         // Error case (operation cancelled)
//         BOOST_CHECK_EXCEPTION(
//             co_await pool.async_get_connection(asio::cancel_after(std::chrono::nanoseconds(1))),
//             error_with_diagnostics,
//             [](const error_with_diagnostics& err) {
//                 BOOST_TEST(err.code() == client_errc::no_connection_available);
//                 BOOST_TEST(err.get_diagnostics() == diagnostics());
//                 return true;
//             }
//         );

//         // Finish
//         pool.cancel();
//     });
// }

// #endif

// // Spotcheck: constructing a connection_pool with invalid params throws
// BOOST_AUTO_TEST_CASE(invalid_params)
// {
//     asio::io_context ctx;
//     pool_params params;
//     params.connect_timeout = std::chrono::seconds(-1);

//     BOOST_CHECK_EXCEPTION(
//         connection_pool(ctx, std::move(params)),
//         std::invalid_argument,
//         [](const std::invalid_argument& exc) {
//             return exc.what() == string_view("pool_params::connect_timeout must not be negative");
//         }
//     );
// }

int main()
{
    run_coro(test_with_connection());
    run_coro(test_return_without_reset());
    run_coro(test_user_function_error());
    run_coro(test_user_function_error_dont_reset());
    run_coro(test_charset());
    run_coro(test_connections_created_if_required());
    run_coro(test_connections_created_if_requests_gt_pending());
    run_coro(test_connection_upper_limit());
    run_coro(test_cancel_run_result());
    run_coro(test_cancel_run_pending_request());

    return boost::report_errors();
}