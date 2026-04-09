//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/any_connection.hpp>
#include <boost/mysql/client_errc.hpp>
#include <boost/mysql/connect_params.hpp>
#include <boost/mysql/execution_state.hpp>
#include <boost/mysql/format_sql.hpp>
#include <boost/mysql/results.hpp>
#include <boost/mysql/ssl_mode.hpp>
#include <boost/mysql/with_params.hpp>

#include <boost/capy/error.hpp>
#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/task.hpp>
#include <boost/capy/timeout.hpp>
#include <boost/capy/when_all.hpp>
#include <boost/core/lightweight_test.hpp>

#include <chrono>
#include <string>

#include "test_common/assert_range_equals.hpp"
#include "test_common/create_basic.hpp"
#include "test_common/printing.hpp"
#include "test_common/run_coro.hpp"
#include "test_common/validate_io_result.hpp"
#include "test_integration/any_connection_fixture.hpp"
#include "test_integration/connect_params_builder.hpp"

// Additional spotchecks for any_connection

using namespace boost::mysql;
using namespace boost::mysql::test;
using namespace std::chrono_literals;
namespace capy = boost::capy;

namespace {

// TODO: recover this
// // any_connection can be used with UNIX sockets
// #ifdef BOOST_ASIO_HAS_LOCAL_SOCKETS
// BOOST_TEST_DECORATOR(*run_if(&server_features::unix_sockets))
// BOOST_DATA_TEST_CASE(unix_sockets, network_functions_any::sync_and_async())
// {
//     // Setup
//     netfn_fixture_any fix(sample);

//     // Connect
//     fix.connect(connect_params_builder().set_unix());
//     BOOST_TEST(!fix.conn.uses_ssl());

//     // We can prepare statements
//     auto stmt = fix.net.prepare_statement(fix.conn, "SELECT ?, ?").get();
//     BOOST_TEST(stmt.num_params() == 2u);

//     // We can execute queries
//     results r;
//     fix.net.execute_query(fix.conn, "SELECT 'abc'", r).validate_no_error();
//     BOOST_TEST(r.rows() == makerows(1, "abc"), per_element());

//     // We can execute statements
//     fix.net.execute_statement(fix.conn, stmt.bind(42, 100), r).validate_no_error();
//     BOOST_TEST(r.rows() == makerows(2, 42, 100), per_element());

//     // We can get errors
//     fix.net.execute_query(fix.conn, "SELECT * FROM bad_table", r)
//         .validate_error(
//             common_server_errc::er_no_such_table,
//             "Table 'boost_mysql_integtests.bad_table' doesn't exist"
//         );

//     // We can terminate the connection
//     fix.net.close(fix.conn).validate_no_error();
// }
// #else
// BOOST_DATA_TEST_CASE(unix_sockets_not_supported, network_functions_any::sync_and_async())
// {
//     // Setup
//     netfn_fixture_any fix(sample);

//     // Attempting to connect yields an error
//     fix.net.connect(fix.conn, connect_params_builder().set_unix().build())
//         .validate_error(asio::error::operation_not_supported);
// }
// #endif

// Backslash escapes
capy::task<void> test_backslash_escapes()
{
    any_connection conn{co_await capy::this_coro::executor};

    // Backslash escapes enabled by default
    BOOST_TEST(conn.backslash_escapes());

    // Connect doesn't change the value
    validate_ok(co_await conn.connect(connect_params_builder().disable_ssl().build()));
    BOOST_TEST(conn.backslash_escapes());
    BOOST_TEST(conn.format_opts()->backslash_escapes);

    // Setting the SQL mode to NO_BACKSLASH_ESCAPES updates the value
    results r;
    validate_ok(co_await conn.execute("SET sql_mode = 'NO_BACKSLASH_ESCAPES'", r));
    BOOST_TEST(!conn.backslash_escapes());
    BOOST_TEST(!conn.format_opts()->backslash_escapes);

    // Executing a different statement doesn't change the value
    validate_ok(co_await conn.execute("SELECT 1", r));
    BOOST_TEST(!conn.backslash_escapes());
    BOOST_TEST(!conn.format_opts()->backslash_escapes);

    // Clearing the SQL mode updates the value
    validate_ok(co_await conn.execute("SET sql_mode = ''", r));
    BOOST_TEST(conn.backslash_escapes());
    BOOST_TEST(conn.format_opts()->backslash_escapes);

    // Reconnecting clears the value
    validate_ok(co_await conn.execute("SET sql_mode = 'NO_BACKSLASH_ESCAPES'", r));
    BOOST_TEST(!conn.backslash_escapes());
    BOOST_TEST(!conn.format_opts()->backslash_escapes);
    validate_ok(co_await conn.connect(connect_params_builder().disable_ssl().build()));
    BOOST_TEST(conn.backslash_escapes());
    BOOST_TEST(conn.format_opts()->backslash_escapes);
}

// Max buffer sizes
capy::task<void> test_max_buffer_size_success()
{
    // Create the connection with a small buffer
    any_connection_params params;
    params.initial_buffer_size = 512u;
    params.max_buffer_size = 512u;
    any_connection conn{co_await capy::this_coro::executor, params};

    // Connect
    validate_ok(co_await conn.connect(connect_params_builder().disable_ssl().build()));

    // Reading and writing almost 512 bytes works
    results r;
    auto q = format_sql(conn.format_opts().value(), "SELECT {}", std::string(450, 'a'));
    validate_ok(co_await conn.execute(q, r));
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(1, std::string(450, 'a')));
}

capy::task<void> test_max_buffer_size_write_error()
{
    // Create the connection with a small buffer
    any_connection_params params;
    params.initial_buffer_size = 512u;
    params.max_buffer_size = 512u;
    any_connection conn{co_await capy::this_coro::executor, params};

    // Connect
    validate_ok(co_await conn.connect(connect_params_builder().disable_ssl().build()));

    // Trying to write more than 512 bytes fails
    results r;
    auto q = format_sql(conn.format_opts().value(), "SELECT LENGTH({})", std::string(512, 'a'));
    validate_err(co_await conn.execute(q, r), client_errc::max_buffer_size_exceeded);
}

capy::task<void> test_max_buffer_size_read_error()
{
    // Create the connection with a small buffer
    any_connection_params params;
    params.initial_buffer_size = 512u;
    params.max_buffer_size = 512u;
    any_connection conn{co_await capy::this_coro::executor, params};

    // Connect
    validate_ok(co_await conn.connect(connect_params_builder().disable_ssl().build()));

    // Trying to read more than 512 bytes fails
    results r;
    validate_err(co_await conn.execute("SELECT REPEAT('a', 512)", r), client_errc::max_buffer_size_exceeded);
}

capy::task<void> test_default_max_buffer_size_success()
{
    any_connection conn{co_await capy::this_coro::executor};

    // Connect
    validate_ok(co_await conn.connect(connect_params_builder().disable_ssl().build()));

    // Reading almost max_buffer_size works
    execution_state st;
    validate_ok(co_await conn.start_execution("SELECT 1, REPEAT('a', 0x3f00000)", st));
    auto rws = validate_ok(co_await conn.read_some_rows(st));
    BOOST_TEST_EQ(rws.at(0).at(1).as_string().size(), 0x3f00000u);
}

capy::task<void> test_default_max_buffer_size_error()
{
    any_connection conn{co_await capy::this_coro::executor};

    // Connect
    validate_ok(co_await conn.connect(connect_params_builder().disable_ssl().build()));

    // Trying to read more than max_buffer_size bytes fails
    results r;
    validate_err(
        co_await conn.execute("SELECT 1, REPEAT('a', 0x4000000)", r),
        client_errc::max_buffer_size_exceeded
    );
}

// TODO: perform this validation somewhere else (e.g. variant_stream tests)
// BOOST_DATA_TEST_CASE(naggle_disabled, network_functions_any::sync_and_async())
// {
//     // Setup
//     netfn_fixture_any fix(sample);

//     // Connect
//     fix.net.connect(fix.conn, connect_params_builder().disable_ssl().build()).validate_no_error();

//     // Naggle's algorithm was disabled
//     asio::ip::tcp::no_delay opt;
//     static_cast<detail::engine_impl<detail::variant_stream>&>(detail::access::get_impl(fix.conn).get_engine())
//         .stream()
//         .socket()
//         .get_option(opt);
//     BOOST_TEST(opt.value() == true);
// }

// Regression test: using a non-connected connection doesn't crash
capy::task<void> test_using_non_connected_connection()
{
    any_connection conn{co_await capy::this_coro::executor};
    validate_err(co_await conn.ping(), client_errc::not_connected);
}

// Spotcheck: cancellations (e.g. via timeout) work properly
capy::task<void> test_cancellations()
{
    // Setup
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    // Launch a long-running query with a very short timeout
    results r;
    validate_err(co_await capy::timeout(conn.execute("DO SLEEP(60)", r), 1ms), capy::error::timeout);
}

// Spotcheck: attempting to run an async op in an engaged connection fails without UB
capy::task<void> test_op_in_progress_execute()
{
    any_connection c1{co_await capy::this_coro::executor};
    any_connection c2{co_await capy::this_coro::executor};
    results rlock;
    validate_ok(co_await c1.connect(connect_params_builder().disable_ssl().build()));
    validate_ok(co_await c2.connect(connect_params_builder().disable_ssl().build()));

    // Get a unique lock name. We can use the connection id for this
    const auto lock_name = std::to_string(c1.connection_id().value());

    // Issue a long-running query by trying to acquire an acquired lock with a long timeout
    validate_ok(co_await c1.execute(with_params("CALL get_lock_checked({}, 60)", lock_name), rlock));

    results rlock2;
    auto [ec, diag1, diag2] = co_await capy::when_all(
        c2.execute(with_params("CALL get_lock_checked({}, 60)", lock_name), rlock2),
        [&]() -> capy::io_task<diagnostics> {
            // Other operations fail because the connection is engaged
            results r1;
            validate_err(co_await c2.execute("SELECT 1", r1), client_errc::operation_in_progress);
            validate_err(co_await c2.prepare_statement("SELECT 1"), client_errc::operation_in_progress);
            validate_err(co_await c2.reset_connection(), client_errc::operation_in_progress);
            validate_err(co_await c2.connect(connect_params{}), client_errc::operation_in_progress);
            validate_err(co_await c2.close(), client_errc::operation_in_progress);

            // Release the lock, so the query finishes
            results r2;
            co_return co_await c1.execute("DO RELEASE_ALL_LOCKS()", r2);
        }()
    );

    // The error is non-fatal: we can issue more queries
    results r1;
    validate_ok(co_await c2.execute("SELECT 1", r1));
}

capy::task<void> test_op_in_progress_connect()
{
    // Setup
    any_connection conn{co_await capy::this_coro::executor};

    auto res = co_await capy::when_all(
        // Launch a task that connects the connection
        [&] -> capy::io_task<> {
            validate_ok(co_await conn.connect(connect_params_builder().disable_ssl().build()));
            co_return {};
        }(),

        // While in progress, launch another one that attempts another connection attempt.
        // This should fail because of the in-progress connect
        [&] -> capy::io_task<> {
            const auto params = connect_params_builder()
                                    .set_tcp("bad", 1000)
                                    .credentials("bad_username", "bad_password")
                                    .build();
            validate_err(co_await conn.connect(params), client_errc::operation_in_progress);
            co_return {};
        }()
    );
    BOOST_TEST_NOT(res.ec);

    // The connection is usable
    validate_ok(co_await conn.ping());
}

// Double close is safe
capy::task<void> test_double_close()
{
    any_connection conn{co_await capy::this_coro::executor};

    // Setup
    co_await checked_connect(conn);

    // Close the connection
    validate_ok(co_await conn.close());

    // Closing again is OK
    validate_ok(co_await conn.close());
}

}  // namespace

int main()
{
    run_coro(test_backslash_escapes());
    run_coro(test_max_buffer_size_success());
    run_coro(test_max_buffer_size_write_error());
    run_coro(test_max_buffer_size_read_error());
    run_coro(test_default_max_buffer_size_success());
    run_coro(test_default_max_buffer_size_error());
    run_coro(test_using_non_connected_connection());
    run_coro(test_cancellations());
    run_coro(test_op_in_progress_execute());
    run_coro(test_op_in_progress_connect());
    run_coro(test_double_close());

    return boost::report_errors();
}
