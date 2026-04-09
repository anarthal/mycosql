//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/common_server_errc.hpp>
#include <boost/mysql/connect_params.hpp>
#include <boost/mysql/results.hpp>
#include <boost/mysql/ssl_mode.hpp>

#include <boost/capy/error.hpp>
#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/task.hpp>
#include <boost/capy/timeout.hpp>
#include <boost/core/lightweight_test.hpp>

#include <chrono>
#include <iostream>

#include "test_common/assert_range_equals.hpp"
#include "test_common/create_basic.hpp"
#include "test_common/create_diagnostics.hpp"
#include "test_common/printing.hpp"
#include "test_common/run_coro.hpp"
#include "test_common/validate_io_result.hpp"
#include "test_integration/any_connection_fixture.hpp"
#include "test_integration/connect_params_builder.hpp"

using namespace boost::mysql::test;
using namespace boost::mysql;
using namespace std::chrono_literals;
namespace capy = boost::capy;

namespace {

// any_connection can reconnect after close, even if the stream uses ssl
capy::task<void> test_reconnect_after_close(ssl_mode mode)
{
    std::cerr << "Running test case test_reconnect_after_close: " << mode << std::endl;
    any_connection conn{co_await capy::this_coro::executor};

    // Connect and use the connection
    results r;
    validate_ok(co_await conn.connect(connect_params_builder().ssl(mode).build()));
    validate_ok(co_await conn.execute("SELECT * FROM empty_table", r));

    // Close
    validate_ok(co_await conn.close());

    // Reopen and use the connection normally
    validate_ok(co_await conn.connect(connect_params_builder().ssl(mode).build()));
    validate_ok(co_await conn.execute("SELECT * FROM empty_table", r));
}

// any_connection can reconnect after a handshake failure, even if SSL is used
capy::task<void> test_reconnect_after_handshake_error(ssl_mode mode)
{
    std::cerr << "Running test case test_reconnect_after_handshake_error: " << mode << std::endl;
    any_connection conn{co_await capy::this_coro::executor};

    // Error during server handshake
    validate_err(
        co_await conn.connect(connect_params_builder().ssl(mode).database("bad_db").build()),
        common_server_errc::er_dbaccess_denied_error,
        create_server_diag("Access denied for user 'integ_user'@'%' to database 'bad_db'")
    );

    // Reopen with correct parameters and use the connection normally
    results r;
    validate_ok(co_await conn.connect(connect_params_builder().ssl(mode).build()));
    validate_ok(co_await conn.execute("SELECT * FROM empty_table", r));
}

// any_connection can reconnect while it's connected
capy::task<void> test_reconnect_while_connected(ssl_mode mode)
{
    std::cerr << "Running test case test_reconnect_while_connected: " << mode << std::endl;
    any_connection conn{co_await capy::this_coro::executor};

    // Connect and use the connection
    results r;
    validate_ok(co_await conn.connect(connect_params_builder().ssl(mode).build()));
    validate_ok(co_await conn.execute("SELECT * FROM empty_table", r));

    // We can safely connect again
    validate_ok(co_await conn.connect(connect_params_builder().ssl(mode).credentials("root", "").build()));

    // We've logged in as root. May be root@% or root@localhost
    validate_ok(co_await conn.execute("SELECT SUBSTRING_INDEX(CURRENT_USER(), '@', 1)", r));
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(1, "root"));

    // Close succeeds
    validate_ok(co_await conn.close());
}

// any_connection can reconnect after a cancellation
capy::task<void> test_reconnect_after_cancel()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    // Kick an operation that ends up cancelled via timeout
    results r;
    validate_err(co_await capy::timeout(conn.execute("DO SLEEP(2)", r), 1ms), capy::error::timeout);

    // We can connect again and use the connection
    co_await checked_connect(conn);
    validate_ok(co_await conn.execute("SELECT 42", r));
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(1, 42));
}

// any_connection can change the stream type used by successive connect calls
capy::task<void> test_change_stream_type()
{
    any_connection conn{co_await capy::this_coro::executor};

    // TCP -> TCP+SSL
    validate_ok(co_await conn.connect(connect_params_builder().ssl(ssl_mode::disable).build()));
    validate_ok(co_await conn.ping());
    validate_ok(co_await conn.connect(connect_params_builder().ssl(ssl_mode::require).build()));
    validate_ok(co_await conn.ping());

    // TCP+SSL -> TCP
    validate_ok(co_await conn.connect(connect_params_builder().ssl(ssl_mode::require).build()));
    validate_ok(co_await conn.ping());
    validate_ok(co_await conn.connect(connect_params_builder().ssl(ssl_mode::disable).build()));
    validate_ok(co_await conn.ping());
}

// TODO: recover UNIX socket stream type change tests once UNIX sockets are implemented
// Test cases to recover:
//   - TCP -> UNIX
//   - UNIX -> TCP+SSL
//   - TCP+SSL -> UNIX

}  // namespace

int main()
{
    run_coro(test_reconnect_after_close(ssl_mode::disable));
    run_coro(test_reconnect_after_close(ssl_mode::require));
    run_coro(test_reconnect_after_handshake_error(ssl_mode::disable));
    run_coro(test_reconnect_after_handshake_error(ssl_mode::require));
    run_coro(test_reconnect_while_connected(ssl_mode::disable));
    run_coro(test_reconnect_while_connected(ssl_mode::require));
    run_coro(test_reconnect_after_cancel());
    run_coro(test_change_stream_type());

    return boost::report_errors();
}
