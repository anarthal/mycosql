//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/client_errc.hpp>
#include <boost/mysql/common_server_errc.hpp>
#include <boost/mysql/execution_state.hpp>
#include <boost/mysql/results.hpp>

#include <boost/capy/task.hpp>
#include <boost/core/lightweight_test.hpp>

#include "test_common/assert_range_equals.hpp"
#include "test_common/create_diagnostics.hpp"
#include "test_common/printing.hpp"
#include "test_common/run_coro.hpp"
#include "test_common/validate_io_result.hpp"
#include "test_integration/any_connection_fixture.hpp"
#include "test_integration/connect_params_builder.hpp"

using namespace boost::mysql::test;
using namespace boost::mysql;
namespace capy = boost::capy;

// Most of the multi-function API is covered in other sections
// (e.g. multi-function with the static interface is covered in static_interface.cpp).
// This file contains the tests than are specific to multi-function and don't belong to any other section.

namespace {

// If we start a multi-function operation and we try to run any other operation, the latter fails without
// undefined behavior
capy::task<> test_status_checks()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    // Start the operation
    execution_state st;
    validate_ok(co_await conn.start_execution("SELECT * FROM empty_table", st));
    BOOST_TEST(st.should_read_rows());

    // If we try to start any other operation here, an error is issued
    results r;
    validate_err(co_await conn.execute("SELECT 1", r), client_errc::engaged_in_multi_function);
    validate_err(co_await conn.prepare_statement("SELECT 1"), client_errc::engaged_in_multi_function);
    validate_err(co_await conn.ping(), client_errc::engaged_in_multi_function);

    // The error is non-fatal: once we finish with the multi-function operation,
    // we can keep using the connection
    auto rv = validate_ok(co_await conn.read_some_rows(st));
    BOOST_MYSQL_TEST_RANGE_EQ(rv, rows_view());
    validate_ok(co_await conn.execute("SELECT 1", r));
}

// We don't mess up with status in case of errors
capy::task<> test_status_checks_errors()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    // Start the operation, which finishes with an error
    execution_state st;
    validate_err(
        co_await conn.start_execution("SELECT * FROM bad_table", st),
        common_server_errc::er_no_such_table,
        create_server_diag("Table 'boost_mysql_integtests.bad_table' doesn't exist")
    );

    // We can keep using the connection
    results r;
    validate_ok(co_await conn.execute("SELECT 1", r));
}

// connect works to reconnect the connection,
// even if we're in the middle of a multi-function operation
capy::task<> test_connect_during_multi_function()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    // Start the operation, which finishes with an error
    execution_state st;
    validate_ok(co_await conn.start_execution("SELECT * FROM empty_table", st));
    BOOST_TEST(st.should_read_rows());

    // We can keep use connect here, and we get a usable connection
    validate_ok(co_await conn.connect(connect_params_builder().disable_ssl().build()));
    validate_ok(co_await conn.ping());
}

// close can be called even if we're in the middle of a multi-function operation
capy::task<> test_close_during_multi_function()
{
    // Connect with TLS enabled
    any_connection conn{co_await capy::this_coro::executor};
    validate_ok(co_await conn.connect(connect_params_builder().build()));

    // Start the operation, which finishes with an error
    execution_state st;
    validate_ok(co_await conn.start_execution("SELECT * FROM empty_table", st));
    BOOST_TEST(st.should_read_rows());

    // We can use close here without errors
    validate_ok(co_await conn.close());
}

}  // namespace

int main()
{
    run_coro(test_status_checks());
    run_coro(test_status_checks_errors());
    run_coro(test_connect_during_multi_function());
    run_coro(test_close_during_multi_function());

    return boost::report_errors();
}
