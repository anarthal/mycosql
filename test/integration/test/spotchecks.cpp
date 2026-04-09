//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/any_connection.hpp>
#include <boost/mysql/character_set.hpp>
#include <boost/mysql/client_errc.hpp>
#include <boost/mysql/column_type.hpp>
#include <boost/mysql/common_server_errc.hpp>
#include <boost/mysql/error_code.hpp>
#include <boost/mysql/execution_state.hpp>
#include <boost/mysql/pipeline.hpp>
#include <boost/mysql/results.hpp>
#include <boost/mysql/static_execution_state.hpp>
#include <boost/mysql/static_results.hpp>

#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/task.hpp>
#include <boost/core/lightweight_test.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <vector>

#include "test_common/assert_range_equals.hpp"
#include "test_common/create_basic.hpp"
#include "test_common/create_diagnostics.hpp"
#include "test_common/printing.hpp"
#include "test_common/run_coro.hpp"
#include "test_common/validate_io_result.hpp"
#include "test_common/validate_string_contains.hpp"
#include "test_integration/any_connection_fixture.hpp"
#include "test_integration/connect_params_builder.hpp"
#include "test_integration/metadata_validator.hpp"
#include "test_integration/static_rows.hpp"

using namespace boost::mysql;
using namespace boost::mysql::test;
namespace capy = boost::capy;

namespace {

// prepare_statement error
capy::task<void> test_prepare_statement_error()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    validate_err(
        co_await conn.prepare_statement("SELECT * FROM bad_table WHERE id IN (?, ?)"),
        common_server_errc::er_no_such_table,
        create_server_diag("Table 'boost_mysql_integtests.bad_table' doesn't exist")
    );
}

// execute error
capy::task<void> test_execute_error()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    results result;
    auto [ec, diag] = co_await conn.execute("SELECT field_varchar, field_bad FROM one_row_table", result);
    BOOST_TEST_EQ(ec, error_code(common_server_errc::er_bad_field_error));
    validate_string_contains(diag.server_message(), {"unknown column", "field_bad"});
}

// start_execution
capy::task<void> test_start_execution_success()
{
    any_connection conn{co_await capy::this_coro::executor};
    conn.set_meta_mode(metadata_mode::full);
    co_await checked_connect(conn);

    execution_state st;
    validate_ok(co_await conn.start_execution("SELECT * FROM empty_table", st));

    BOOST_TEST(st.should_read_rows());
    validate_2fields_meta(st.meta(), "empty_table");
}

capy::task<void> test_start_execution_error()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    execution_state st;
    auto [ec, diag] = co_await conn.start_execution("SELECT field_varchar, field_bad FROM one_row_table", st);
    BOOST_TEST_EQ(ec, error_code(common_server_errc::er_bad_field_error));
    validate_string_contains(diag.server_message(), {"unknown column", "field_bad"});
}

// close_statement
capy::task<void> test_close_statement_success()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    // Prepare a statement
    auto stmt = validate_ok(co_await conn.prepare_statement("SELECT * FROM empty_table WHERE id IN (?, ?)"));

    // Close the statement
    validate_ok(co_await conn.close_statement(stmt));

    // The statement is no longer valid
    results result;
    BOOST_TEST((co_await conn.execute(stmt.bind(1, 2), result)).ec);
}

capy::task<void> test_close_statement_error()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    // Prepare a statement
    auto stmt = validate_ok(co_await conn.prepare_statement("SELECT * FROM empty_table WHERE id IN (?, ?)"));

    // Close the connection
    validate_ok(co_await conn.close());

    // Close the statement fails, as it requires communication with the server
    validate_err(co_await conn.close_statement(stmt), client_errc::not_connected);
}

// read_resultset_head
capy::task<void> test_read_resultset_head_success()
{
    any_connection conn{co_await capy::this_coro::executor};
    conn.set_meta_mode(metadata_mode::full);
    validate_ok(co_await conn.connect(connect_params_builder().multi_queries(true).build()));

    // Generate an execution state with two resultsets
    execution_state st;
    validate_ok(co_await conn.start_execution("SELECT 4.2e0; SELECT * FROM empty_table", st));
    BOOST_TEST(st.should_read_rows());

    // Read the 1st resultset
    auto rws = validate_ok(co_await conn.read_some_rows(st));
    BOOST_TEST(st.should_read_head());
    BOOST_TEST_EQ(st.meta()[0].type(), column_type::double_);
    BOOST_MYSQL_TEST_RANGE_EQ(rws, makerows(1, 4.2));

    // Read head
    validate_ok(co_await conn.read_resultset_head(st));
    BOOST_TEST(st.should_read_rows());
    validate_2fields_meta(st.meta(), "empty_table");

    // Reading head again does nothing
    validate_ok(co_await conn.read_resultset_head(st));
    BOOST_TEST(st.should_read_rows());
    validate_2fields_meta(st.meta(), "empty_table");

    // We can read rows now
    rws = validate_ok(co_await conn.read_some_rows(st));
    BOOST_MYSQL_TEST_RANGE_EQ(rws, rows());
}

capy::task<void> test_read_resultset_head_error()
{
    any_connection conn{co_await capy::this_coro::executor};
    validate_ok(co_await conn.connect(connect_params_builder().multi_queries(true).build()));

    // Generate an execution state
    execution_state st;
    validate_ok(
        co_await conn.start_execution("SELECT * FROM empty_table; SELECT bad_field FROM one_row_table", st)
    );
    BOOST_TEST(st.should_read_rows());

    // Read the OK packet to finish 1st resultset
    validate_ok(co_await conn.read_some_rows(st));
    BOOST_TEST(st.should_read_head());

    // Read head for the 2nd resultset. This one contains an error, which is detected when reading head.
    validate_err(
        co_await conn.read_resultset_head(st),
        common_server_errc::er_bad_field_error,
        create_server_diag("Unknown column 'bad_field' in 'field list'")
    );
}

// read_some_rows
capy::task<void> test_read_some_rows_success()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    // Generate an execution state
    execution_state st;
    validate_ok(co_await conn.start_execution("SELECT * FROM one_row_table", st));
    BOOST_TEST(st.should_read_rows());

    // Read once. st may or may not be complete, depending
    // on how the buffer reallocated memory
    auto rws = validate_ok(co_await conn.read_some_rows(st));
    BOOST_MYSQL_TEST_RANGE_EQ(rws, makerows(2, 1, "f0"));

    // Reading again should complete st
    rws = validate_ok(co_await conn.read_some_rows(st));
    BOOST_MYSQL_TEST_RANGE_EQ(rws, rows());
    BOOST_TEST(st.complete());
    BOOST_TEST_EQ(st.affected_rows(), 0u);
    BOOST_TEST_EQ(st.warning_count(), 0u);
    BOOST_TEST_EQ(st.last_insert_id(), 0u);
    BOOST_TEST_EQ(st.info(), "");

    // Reading again does nothing
    rws = validate_ok(co_await conn.read_some_rows(st));
    BOOST_MYSQL_TEST_RANGE_EQ(rws, rows());
    BOOST_TEST(st.complete());
    BOOST_TEST_EQ(st.affected_rows(), 0u);
    BOOST_TEST_EQ(st.warning_count(), 0u);
    BOOST_TEST_EQ(st.last_insert_id(), 0u);
    BOOST_TEST_EQ(st.info(), "");
}

capy::task<void> test_read_some_rows_error()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    // Generate an execution state
    execution_state st;
    validate_ok(co_await conn.start_execution("SELECT * FROM one_row_table", st));
    BOOST_TEST(st.should_read_rows());

    // Close the connection
    validate_ok(co_await conn.close());

    // Trying to read rows errors
    validate_err(co_await conn.read_some_rows(st), client_errc::not_connected);
}

// ping
capy::task<void> test_ping_success()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    validate_ok(co_await conn.ping());
}

capy::task<void> test_ping_error()
{
    any_connection conn{co_await capy::this_coro::executor};

    // Pinging an unconnected connection fails
    validate_err(co_await conn.ping(), client_errc::not_connected);
}

// reset_connection
capy::task<void> test_reset_connection_success()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    // Set some variable
    results result;
    validate_ok(co_await conn.execute("SET @myvar = 42", result));

    // Reset connection
    validate_ok(co_await conn.reset_connection());

    // The variable has been reset
    validate_ok(co_await conn.execute("SELECT @myvar", result));
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), makerows(1, nullptr));
}

capy::task<void> test_reset_connection_error()
{
    any_connection conn{co_await capy::this_coro::executor};

    // Resetting an unconnected connection fails
    validate_err(co_await conn.reset_connection(), client_errc::not_connected);
}

// close connection
capy::task<void> test_close_success()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    // Close
    validate_ok(co_await conn.close());

    // We are no longer able to query
    results result;
    validate_err(co_await conn.execute("SELECT 1", result), client_errc::not_connected);
}

// read_some_rows (static version)
capy::task<void> test_read_some_rows_static_success()
{
    any_connection conn{co_await capy::this_coro::executor};
    conn.set_meta_mode(metadata_mode::full);
    co_await checked_connect(conn);

    static_execution_state<row_multifield> st;

    // Start
    validate_ok(co_await conn.start_execution("SELECT * FROM multifield_table WHERE id = 1", st));
    BOOST_TEST(st.should_read_rows());

    // Read rows
    std::array<row_multifield, 2> storage;
    auto num_rows = validate_ok(co_await conn.read_some_rows(st, std::span<row_multifield>(storage)));
    row_multifield expected_multifield{boost::optional<float>(1.1f), 11, std::string("aaa")};
    BOOST_TEST_EQ(num_rows, 1u);
    BOOST_TEST(storage[0] == expected_multifield);

    // Finish
    num_rows = validate_ok(co_await conn.read_some_rows(st, std::span<row_multifield>(storage)));
    BOOST_TEST_EQ(num_rows, 0u);
    BOOST_TEST(st.complete());
}

capy::task<void> test_read_some_rows_static_error()
{
    any_connection conn{co_await capy::this_coro::executor};
    validate_ok(co_await conn.connect(connect_params_builder().multi_queries(true).build()));

    static_execution_state<row_multifield> st;

    // Start
    validate_ok(co_await conn.start_execution("SELECT * FROM multifield_table WHERE id = 42; SELECT 1", st));
    BOOST_TEST(st.should_read_rows());

    // No rows matched, so reading rows reads the OK packet. This will report the num resultsets mismatch
    std::array<row_multifield, 2> storage;
    validate_err(
        co_await conn.read_some_rows(st, std::span<row_multifield>(storage)),
        client_errc::num_resultsets_mismatch
    );
}

// set_character_set
capy::task<void> test_set_character_set_success()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    validate_ok(co_await conn.set_character_set(ascii_charset));

    BOOST_TEST_CSTR_EQ(conn.current_character_set()->name, "ascii");
}

capy::task<void> test_set_character_set_error()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    validate_err(
        co_await conn.set_character_set(character_set{"bad_charset", nullptr}),
        common_server_errc::er_unknown_character_set,
        create_server_diag("Unknown character set: 'bad_charset'")
    );

    // The charset was not changed
    BOOST_TEST_CSTR_EQ(conn.current_character_set()->name, "utf8mb4");
}

}  // namespace

int main()
{
    run_coro(test_prepare_statement_error());
    run_coro(test_execute_error());
    run_coro(test_start_execution_success());
    run_coro(test_start_execution_error());
    run_coro(test_close_statement_success());
    run_coro(test_close_statement_error());
    run_coro(test_read_resultset_head_success());
    run_coro(test_read_resultset_head_error());
    run_coro(test_read_some_rows_success());
    run_coro(test_read_some_rows_error());
    run_coro(test_ping_success());
    run_coro(test_ping_error());
    run_coro(test_reset_connection_success());
    run_coro(test_reset_connection_error());
    run_coro(test_close_success());
    run_coro(test_read_some_rows_static_success());
    run_coro(test_read_some_rows_static_error());
    run_coro(test_set_character_set_success());
    run_coro(test_set_character_set_error());

    return boost::report_errors();
}
