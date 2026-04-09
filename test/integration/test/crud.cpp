//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/results.hpp>

#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/task.hpp>
#include <boost/core/lightweight_test.hpp>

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

// Other SELECT statements are already covered
capy::task<void> test_query_empty_select()
{
    any_connection conn{co_await capy::this_coro::executor};
    conn.set_meta_mode(metadata_mode::full);
    co_await checked_connect(conn);

    // Issue query
    results result;
    validate_ok(co_await conn.execute("SELECT * FROM empty_table", result));

    // Verify results
    BOOST_TEST_EQ(result.size(), 1u);
    validate_2fields_meta(result.meta(), "empty_table");
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), rows());
    BOOST_TEST_EQ(result.affected_rows(), 0u);
    BOOST_TEST_EQ(result.warning_count(), 0u);
    BOOST_TEST_EQ(result.last_insert_id(), 0u);
    BOOST_TEST_EQ(result.info(), "");
}

capy::task<void> test_query_insert()
{
    any_connection conn{co_await capy::this_coro::executor};
    conn.set_meta_mode(metadata_mode::full);
    co_await checked_connect(conn);
    co_await checked_start_transaction(conn);

    // Issue query
    constexpr const char*
        query = "INSERT INTO inserts_table (field_varchar, field_date) VALUES ('v0', '2010-10-11')";
    results result;
    validate_ok(co_await conn.execute(query, result));

    // Verify results
    BOOST_TEST_EQ(result.size(), 1u);
    BOOST_TEST(result.meta().empty());
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), rows());
    BOOST_TEST_EQ(result.affected_rows(), 1u);
    BOOST_TEST_EQ(result.warning_count(), 0u);
    BOOST_TEST(result.last_insert_id() > 0u);
    BOOST_TEST_EQ(result.info(), "");

    // Verify insertion took place
    validate_ok(co_await conn.execute("SELECT COUNT(*) FROM inserts_table", result));
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), makerows(1, 1));
}

capy::task<void> test_query_update()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);
    co_await checked_start_transaction(conn);

    // Issue the query
    results result;
    validate_ok(co_await conn.execute("UPDATE updates_table SET field_int = field_int+10", result));

    // Validate results
    BOOST_TEST_EQ(result.size(), 1u);
    BOOST_TEST(result.meta().empty());
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), rows());
    BOOST_TEST_EQ(result.affected_rows(), 2u);  // there are 3 rows, but 1 has field_int = NULL
    BOOST_TEST_EQ(result.warning_count(), 0u);
    BOOST_TEST_EQ(result.last_insert_id(), 0u);
    BOOST_TEST_EQ(result.info(), "Rows matched: 3  Changed: 2  Warnings: 0");

    // Validate it took effect
    validate_ok(
        co_await conn.execute("SELECT field_int FROM updates_table WHERE field_varchar = 'f0'", result)
    );
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), makerows(1, 52));  // initial value was 42
}

capy::task<void> test_query_delete()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);
    co_await checked_start_transaction(conn);

    // Issue the query
    results result;
    validate_ok(co_await conn.execute("DELETE FROM updates_table", result));

    // Validate results
    BOOST_TEST_EQ(result.size(), 1u);
    BOOST_TEST(result.meta().empty());
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), rows());
    BOOST_TEST_EQ(result.affected_rows(), 3u);
    BOOST_TEST_EQ(result.warning_count(), 0u);
    BOOST_TEST_EQ(result.last_insert_id(), 0u);
    BOOST_TEST_EQ(result.info(), "");

    // Validate it took effect
    validate_ok(co_await conn.execute("SELECT COUNT(*) FROM updates_table", result));
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), makerows(1, 0));
}

capy::task<void> test_statement_update()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);
    co_await checked_start_transaction(conn);

    // Prepare the statement
    constexpr const char* sql = "UPDATE updates_table SET field_int = ? WHERE field_varchar = ?";
    auto stmt = validate_ok(co_await conn.prepare_statement(sql));
    BOOST_TEST_EQ(stmt.num_params(), 2u);

    // Execute it
    results result;
    validate_ok(co_await conn.execute(stmt.bind(200, "f0"), result));
    BOOST_TEST_EQ(result.size(), 1u);
    BOOST_TEST(result.meta().empty());
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), rows());
    BOOST_TEST_EQ(result.affected_rows(), 1u);
    BOOST_TEST_EQ(result.warning_count(), 0u);
    BOOST_TEST_EQ(result.last_insert_id(), 0u);
    BOOST_TEST_EQ(result.info(), "Rows matched: 1  Changed: 1  Warnings: 0");

    // Verify that it took effect
    validate_ok(
        co_await conn.execute("SELECT field_int FROM updates_table WHERE field_varchar = 'f0'", result)
    );
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), makerows(1, 200));

    // Close the statement
    validate_ok(co_await conn.close_statement(stmt));
}

capy::task<void> test_statement_delete()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);
    co_await checked_start_transaction(conn);

    // Prepare the statement
    constexpr const char* sql = "DELETE FROM updates_table WHERE field_varchar = ?";
    auto stmt = validate_ok(co_await conn.prepare_statement(sql));
    BOOST_TEST_EQ(stmt.num_params(), 1u);

    // Execute it
    results result;
    validate_ok(co_await conn.execute(stmt.bind("f0"), result));
    BOOST_TEST_EQ(result.size(), 1u);
    BOOST_TEST(result.meta().empty());
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), rows());
    BOOST_TEST_EQ(result.affected_rows(), 1u);
    BOOST_TEST_EQ(result.warning_count(), 0u);
    BOOST_TEST_EQ(result.last_insert_id(), 0u);
    BOOST_TEST_EQ(result.info(), "");

    // Validate it took effect
    validate_ok(co_await conn.execute("SELECT COUNT(*) FROM updates_table", result));
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), makerows(1, 2));
}

}  // namespace

int main()
{
    run_coro(test_query_empty_select());
    run_coro(test_query_insert());
    run_coro(test_query_update());
    run_coro(test_query_delete());
    run_coro(test_statement_update());
    run_coro(test_statement_delete());

    return boost::report_errors();
}
