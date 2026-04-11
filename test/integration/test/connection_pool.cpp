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
#include <boost/capy/ex/async_event.hpp>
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
#include <iostream>
#include <stdexcept>
#include <utility>

#include "test_common/assert_range_equals.hpp"
#include "test_common/ci_server.hpp"
#include "test_common/create_basic.hpp"
#include "test_common/printing.hpp"
#include "test_common/run_coro.hpp"
#include "test_common/validate_io_result.hpp"

using namespace boost::mysql;
using namespace boost::mysql::test;
using namespace std::chrono_literals;
namespace capy = boost::capy;

namespace {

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
    bool called1 = false, called2 = false;
    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        // Get a connection and alter session state
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called1 = true;
                results r;
                validate_ok(co_await conn.execute("SET @myvar = 'abc'", r));
                co_return {};
            })
        );

        // Get the same connection again.
        // The same connection is returned, but session state has been cleared
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called2 = true;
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
    BOOST_TEST(called1);
    BOOST_TEST(called2);
}

// The connection gets returned without being reset
capy::task<> test_return_without_reset()
{
    // Create a pool with max_size 1, so the same connection gets always returned
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params(1));

    // Run the pool and the test
    bool called1 = false, called2 = false;
    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        // Get a connection and alter session state, returning without reset
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called1 = true;
                results r;
                validate_ok(co_await conn.execute("SET @myvar = 'abc'", r));
                co_return dont_reset;
            })
        );

        // Get the same connection again.
        // No reset has been issued, so session state is preserved
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called2 = true;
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
    BOOST_TEST(called1);
    BOOST_TEST(called2);
}

// The user function returns an error, which should be propagated
capy::task<> test_user_function_error()
{
    // Create a pool with max_size 1, so the same connection gets always returned
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params(1));

    // Run the pool and the test
    bool called1 = false, called2 = false;
    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        // The user function returns an error, which gets propagated by with_connection
        validate_err(
            co_await pool.with_connection([&](any_connection&) -> capy::task<with_connection_result> {
                called1 = true;
                co_return with_connection_result(client_errc::wrong_num_params);
            }),
            client_errc::wrong_num_params
        );

        // The connection has been returned to the pool and is usable
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called2 = true;
                validate_ok(co_await conn.ping());
                co_return {};
            })
        );

        co_return {};
    }());

    // The main task finished first, and there were no fatal errors
    BOOST_TEST_EQ(res.index(), 2);
    BOOST_TEST(called1);
    BOOST_TEST(called2);
}

// The user function returns an error with dont_reset
capy::task<> test_user_function_error_dont_reset()
{
    // Create a pool with max_size 1, so the same connection gets always returned
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params(1));

    // Run the pool and the test
    bool called1 = false, called2 = false;
    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        // Alter session state and return with an error and dont_reset
        validate_err(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called1 = true;
                results r;
                validate_ok(co_await conn.execute("SET @myvar = 'abc'", r));
                co_return with_connection_result(client_errc::wrong_num_params, false);
            }),
            client_errc::wrong_num_params
        );

        // The connection was returned without reset, so session state is preserved
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called2 = true;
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
    BOOST_TEST(called1);
    BOOST_TEST(called2);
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
    bool called1 = false, called2 = false, called3 = false;
    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        // Get a connection and check its charset
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called1 = true;
                co_await validate_charset(conn);
                co_return {};
            })
        );

        // The connection will have been reset at this point. Retrieve it again and check
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called2 = true;
                co_await validate_charset(conn);
                co_return dont_reset;
            })
        );

        // Returning without reset doesn't change the character set
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called3 = true;
                co_await validate_charset(conn);
                co_return {};
            })
        );

        co_return {};
    }());

    // The main task finished first, and there were no fatal errors
    BOOST_TEST_EQ(res.index(), 2);
    BOOST_TEST(called1);
    BOOST_TEST(called2);
    BOOST_TEST(called3);
}

// When all connections are in use, new ones are created
capy::task<> test_connections_created_if_required()
{
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params());

    bool called1 = false, called2 = false;
    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        // Hold two connections simultaneously using when_all.
        // Since the first one is in use, the pool must create a second one.
        // They are different connections, and maintain their separate connection state
        auto [ec, diag1, diag2] = co_await capy::when_all(
            pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called1 = true;
                results r;
                validate_ok(co_await conn.execute("SET @myvar = '1'", r));
                validate_ok(co_await conn.execute("SELECT @myvar", r));
                BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(1, "1"));
                co_return {};
            }),
            pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called2 = true;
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
    BOOST_TEST(called1);
    BOOST_TEST(called2);
}

// Regression check: https://github.com/boostorg/mysql/issues/395
// If there are more outstanding connection requests than pending connections,
// connections are created
capy::task<> test_connections_created_if_requests_gt_pending()
{
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params());
    std::uint64_t id1 = 0, id2 = 0, id3 = 0;

    bool called1 = false, called2 = false, called3 = false;
    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        // Request 3 connections in parallel
        auto [ec, diag1, diag2, diag3] = co_await capy::when_all(
            pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called1 = true;
                results r;
                validate_ok(co_await conn.execute("SELECT CONNECTION_ID()", r));
                id1 = r.rows().at(0).at(0).as_uint64();
                co_return {};
            }),
            pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called2 = true;
                results r;
                validate_ok(co_await conn.execute("SELECT CONNECTION_ID()", r));
                id2 = r.rows().at(0).at(0).as_uint64();
                co_return {};
            }),
            pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called3 = true;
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
    BOOST_TEST(called1);
    BOOST_TEST(called2);
    BOOST_TEST(called3);
}

// The pool respects max_size: getting a connection when all are in use times out
capy::task<> test_connection_upper_limit()
{
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params(1));

    bool outer_called = false;
    bool inner_called = false;
    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        validate_ok(co_await pool.with_connection([&](any_connection&) -> capy::task<with_connection_result> {
            outer_called = true;
            // We're holding the only connection. Trying to get another should time out.
            validate_err(
                co_await capy::timeout(
                    pool.with_connection([&](any_connection&) -> capy::task<with_connection_result> {
                        inner_called = true;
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
    BOOST_TEST(outer_called);
    BOOST_TEST_NOT(inner_called);
}

// If a connection is requested before the pool is fully running, it waits and succeeds
capy::task<> test_with_connection_before_run()
{
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params());

    bool called = false;
    auto res = co_await capy::when_any(
        // Run the pool after a small delay, so the connection requests arrive first
        [&] -> capy::io_task<> {
            validate_ok(co_await capy::delay(1ms));
            validate_err(co_await pool.run(), capy::error::canceled);
            co_return {};
        }(),

        // Immediately request for a connections
        [&] -> capy::io_task<> {
            validate_ok(
                co_await pool.with_connection(
                    [&](any_connection& conn) -> capy::task<with_connection_result> {
                        called = true;
                        validate_ok(co_await conn.ping());
                        co_return {};
                    }
                )
            );
            co_return {};
        }()
    );

    BOOST_TEST_EQ(res.index(), 2);
    BOOST_TEST(called);
}

// After run() finishes, with_connection fails immediately
capy::task<> test_with_connection_after_cancel()
{
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params());

    // Run and cancel the pool immediately
    auto res = co_await capy::when_any(pool.run(), capy::ready());
    BOOST_TEST_EQ(res.index(), 2);

    // Calling with_connection after run has finished fails
    bool called = false;
    validate_err(
        co_await pool.with_connection([&](any_connection&) -> capy::task<with_connection_result> {
            called = true;
            co_return {};
        }),
        client_errc::pool_cancelled
    );
    BOOST_TEST_NOT(called);
}

// Cancelling with_connection returns the appropriate error
capy::task<> test_cancel_with_connection_result()
{
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params(1));

    bool called = false;
    auto res_outer = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        auto res = co_await capy::when_any(
            [&] -> capy::io_task<> {
                validate_err(
                    co_await pool.with_connection([&](any_connection&) -> capy::task<with_connection_result> {
                        called = true;
                        co_return {};
                    }),
                    capy::error::canceled
                );
                co_return {};
            }(),
            capy::ready()
        );

        // ready() finished first, cancelling with_connection()
        BOOST_TEST_EQ(res.index(), 2);

        co_return {};
    }());

    BOOST_TEST_EQ(res_outer.index(), 2);
    BOOST_TEST_NOT(called);
}

// Cancelling with_connection while the user function is running propagates cancellation to it
capy::task<> test_cancel_with_connection_during_user_function()
{
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params(1));
    capy::async_event connection_taken;

    bool called = false;
    auto res_outer = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        // Wait until we get the connection, then trigger a cancellation
        auto res = co_await capy::when_any(
            pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called = true;

                // Notify the event, so we can get cancelled
                connection_taken.set();

                // This long-running operation should get cancelled
                results r;
                auto [ec, diag] = co_await conn.execute("DO SLEEP(60)", r);
                BOOST_TEST(
                    ec
                );  // TODO: this might be std operation_aborted or capy cancelled. Check with error condition
                co_return {};
            }),
            connection_taken.wait()
        );

        // wait() finished first, cancelling with_connection and the user function
        BOOST_TEST_EQ(res.index(), 2);

        co_return {};
    }());

    BOOST_TEST_EQ(res_outer.index(), 2);
    BOOST_TEST(called);
}

// Cancelling run() returns the appropriate error
capy::task<> test_cancel_run_result()
{
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params());

    // Causes immediate cancellation of pool.run(), but doesn't swallow its return value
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
            bool called = false;
            validate_err(
                co_await pool.with_connection([&](any_connection&) -> capy::task<with_connection_result> {
                    called = true;
                    co_return {};
                }),
                client_errc::pool_cancelled
            );
            BOOST_TEST_NOT(called);
            co_return {};
        }()
    );

    BOOST_TEST_NOT(res.ec);
}

// Cancelling run() while a connection is in use does not cancel the user function
capy::task<> test_cancel_run_connection_in_use()
{
    connection_pool pool(co_await capy::this_coro::executor, create_pool_params(1));
    capy::async_event connection_taken;
    bool called = false;

    auto res = co_await capy::when_all(
        // Run the pool, and cancel it once a connection has been taken from the pool
        [&] -> capy::io_task<> {
            auto run_res = co_await capy::when_any(pool.run(), connection_taken.wait());
            BOOST_TEST_EQ(run_res.index(), 2);
            co_return {};
        }(),

        // Get a connection, notify the other task, and then use the connection.
        // We should be able to use the connection normally, even with run being cancelled.
        [&] -> capy::io_task<> {
            validate_ok(
                co_await pool.with_connection(
                    [&](any_connection& conn) -> capy::task<with_connection_result> {
                        called = true;
                        connection_taken.set();
                        validate_ok(co_await conn.ping());
                        co_return {};
                    }
                )
            );
            co_return {};
        }()
    );

    BOOST_TEST_NOT(res.ec);
    BOOST_TEST(called);
}

// TODO: recover when we have UNIX sockets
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

// Spotcheck: pool works with TLS
capy::task<> test_tls()
{
    auto params = create_pool_params();
    params.ssl = ssl_mode::require;
    connection_pool pool(co_await capy::this_coro::executor, std::move(params));

    bool called = false;
    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called = true;
                validate_ok(co_await conn.ping());
                BOOST_TEST(conn.uses_ssl());
                co_return {};
            })
        );
        co_return {};
    }());

    BOOST_TEST_EQ(res.index(), 2);
    BOOST_TEST(called);
}

// Spotcheck: the pool can work with zero timeouts
capy::task<> test_zero_timeouts()
{
    auto params = create_pool_params();
    params.max_size = 1u;  // so we force a reset
    params.connect_timeout = std::chrono::seconds(0);
    params.ping_timeout = std::chrono::seconds(0);
    params.ping_interval = std::chrono::seconds(0);
    connection_pool pool(co_await capy::this_coro::executor, std::move(params));

    bool called1 = false, called2 = false;
    auto res = co_await capy::when_any(pool.run(), [&] -> capy::io_task<> {
        // Get a connection and check that it works
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called1 = true;
                validate_ok(co_await conn.ping());
                co_return {};
            })
        );

        // Check that the reset worked
        validate_ok(
            co_await pool.with_connection([&](any_connection& conn) -> capy::task<with_connection_result> {
                called2 = true;
                validate_ok(co_await conn.ping());
                co_return {};
            })
        );
        co_return {};
    }());

    BOOST_TEST_EQ(res.index(), 2);
    BOOST_TEST(called1);
    BOOST_TEST(called2);
}

// Constructing a connection_pool with invalid params throws
capy::task<> test_invalid_params()
{
    pool_params params;
    params.connect_timeout = -1s;

    try
    {
        connection_pool pool(co_await capy::this_coro::executor, std::move(params));
        BOOST_TEST(false);
    }
    catch (const std::invalid_argument& exc)
    {
        BOOST_TEST_CSTR_EQ(exc.what(), "pool_params::connect_timeout must not be negative");
    }
}

}  // namespace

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
    run_coro(test_with_connection_after_cancel());
    run_coro(test_with_connection_before_run());
    run_coro(test_tls());
    run_coro(test_zero_timeouts());
    run_coro(test_cancel_with_connection_during_user_function());
    run_coro(test_cancel_with_connection_result());
    run_coro(test_cancel_run_connection_in_use());
    run_coro(test_invalid_params());

    return boost::report_errors();
}