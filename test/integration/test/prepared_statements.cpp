//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/client_errc.hpp>
#include <boost/mysql/execution_state.hpp>
#include <boost/mysql/results.hpp>
#include <boost/mysql/row.hpp>
#include <boost/mysql/row_view.hpp>

#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/task.hpp>
#include <boost/core/lightweight_test.hpp>

#include <vector>

#include "test_common/assert_range_equals.hpp"
#include "test_common/create_basic.hpp"
#include "test_common/printing.hpp"
#include "test_common/run_coro.hpp"
#include "test_common/validate_io_result.hpp"
#include "test_integration/any_connection_fixture.hpp"
#include "test_integration/metadata_validator.hpp"

using namespace boost::mysql::test;
using namespace boost::mysql;
namespace capy = boost::capy;

namespace {

capy::task<void> test_multiple_executions()
{
    any_connection conn{co_await capy::this_coro::executor};
    conn.set_meta_mode(metadata_mode::full);
    co_await checked_connect(conn);
    results result;

    // Prepare a statement
    constexpr const char* sql = "SELECT * FROM two_rows_table WHERE id = ? OR field_varchar = ?";
    auto stmt = validate_ok(co_await conn.prepare_statement(sql));

    // Execute it. Only one row will be returned (because of the id)
    validate_ok(co_await conn.execute(stmt.bind(1, "non_existent"), result));
    validate_2fields_meta(result.meta(), "two_rows_table");
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), makerows(2, 1, "f0"));

    // Execute it again, but with different values. This time, two rows are returned
    validate_ok(co_await conn.execute(stmt.bind(1, "f1"), result));
    validate_2fields_meta(result.meta(), "two_rows_table");
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), makerows(2, 1, "f0", 2, "f1"));

    // Close it
    validate_ok(co_await conn.close_statement(stmt));
}

capy::task<void> test_multiple_statements()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);
    co_await checked_start_transaction(conn);
    results result;

    // Prepare an update and a select
    constexpr const char* update_sql = "UPDATE updates_table SET field_int = ? WHERE field_varchar = ?";
    constexpr const char* select_sql = "SELECT field_int FROM updates_table WHERE field_varchar = ?";
    auto stmt_update = validate_ok(co_await conn.prepare_statement(update_sql));
    auto stmt_select = validate_ok(co_await conn.prepare_statement(select_sql));
    BOOST_TEST_EQ(stmt_update.num_params(), 2u);
    BOOST_TEST_EQ(stmt_select.num_params(), 1u);
    BOOST_TEST(stmt_update.id() != stmt_select.id());

    // Execute update
    validate_ok(co_await conn.execute(stmt_update.bind(210, "f0"), result));
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), rows());
    BOOST_TEST_EQ(result.meta().size(), 0u);
    BOOST_TEST_EQ(result.affected_rows(), 1u);

    // Execute select
    validate_ok(co_await conn.execute(stmt_select.bind("f0"), result));
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), makerows(1, 210));

    // Execute update again
    validate_ok(co_await conn.execute(stmt_update.bind(220, "f0"), result));
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), rows());
    BOOST_TEST_EQ(result.meta().size(), 0u);
    BOOST_TEST_EQ(result.affected_rows(), 1u);

    // Update no longer needed, close it
    validate_ok(co_await conn.close_statement(stmt_update));

    // Execute select again
    validate_ok(co_await conn.execute(stmt_select.bind("f0"), result));
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), makerows(1, 220));

    // Close select
    validate_ok(co_await conn.close_statement(stmt_select));
}

capy::task<void> test_statement_without_params()
{
    any_connection conn{co_await capy::this_coro::executor};
    conn.set_meta_mode(metadata_mode::full);
    co_await checked_connect(conn);

    // Prepare the statement
    auto stmt = validate_ok(co_await conn.prepare_statement("SELECT * FROM empty_table"));
    BOOST_TEST(stmt.valid());
    BOOST_TEST_EQ(stmt.num_params(), 0u);

    // Execute doesn't error
    results result;
    validate_ok(co_await conn.execute(stmt.bind(), result));
    validate_2fields_meta(result.meta(), "empty_table");
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), rows());
}

capy::task<void> test_wrong_num_params()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    // Prepare the statement
    auto stmt = validate_ok(co_await conn.prepare_statement("SELECT * FROM empty_table"));
    BOOST_TEST(stmt.valid());
    BOOST_TEST_EQ(stmt.num_params(), 0u);

    // Execute fails appropriately
    results result;
    validate_err(co_await conn.execute(stmt.bind(42), result), client_errc::wrong_num_params);
}

capy::task<void> test_multi_function()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    // Prepare the statement
    auto stmt = validate_ok(co_await conn.prepare_statement("SELECT * FROM three_rows_table"));

    // Execute it
    execution_state st;
    validate_ok(co_await conn.start_execution(stmt.bind(), st));
    BOOST_TEST(st.should_read_rows());

    // We don't know how many rows there will be in each batch,
    // but they will come in order
    std::size_t call_count = 0;
    std::vector<row> all_rows;
    while (st.should_read_rows() && call_count <= 4)
    {
        ++call_count;
        for (row_view rv : validate_ok(co_await conn.read_some_rows(st)))
            all_rows.emplace_back(rv);
    }

    // Verify rows
    BOOST_MYSQL_TEST_RANGE_EQ(all_rows, makerows(2, 1, "f0", 2, "f1", 3, "f2"));

    // Verify eof
    BOOST_TEST(st.complete());
    BOOST_TEST_EQ(st.affected_rows(), 0u);
    BOOST_TEST_EQ(st.warning_count(), 0u);
    BOOST_TEST_EQ(st.last_insert_id(), 0u);
    BOOST_TEST_EQ(st.info(), "");

    // Reading again does nothing
    auto rws = validate_ok(co_await conn.read_some_rows(st));
    BOOST_MYSQL_TEST_RANGE_EQ(rws, rows());
    BOOST_TEST(st.complete());
    BOOST_TEST_EQ(st.affected_rows(), 0u);
    BOOST_TEST_EQ(st.warning_count(), 0u);
    BOOST_TEST_EQ(st.last_insert_id(), 0u);
    BOOST_TEST_EQ(st.info(), "");
}

}  // namespace

int main()
{
    run_coro(test_multiple_executions());
    run_coro(test_multiple_statements());
    run_coro(test_statement_without_params());
    run_coro(test_wrong_num_params());
    run_coro(test_multi_function());

    return boost::report_errors();
}
