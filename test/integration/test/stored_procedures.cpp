//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/column_type.hpp>
#include <boost/mysql/common_server_errc.hpp>
#include <boost/mysql/execution_state.hpp>
#include <boost/mysql/results.hpp>

#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/task.hpp>
#include <boost/core/lightweight_test.hpp>

#include "test_common/assert_range_equals.hpp"
#include "test_common/check_meta.hpp"
#include "test_common/create_basic.hpp"
#include "test_common/create_diagnostics.hpp"
#include "test_common/printing.hpp"
#include "test_common/run_coro.hpp"
#include "test_common/validate_io_result.hpp"
#include "test_integration/any_connection_fixture.hpp"
#include "test_integration/metadata_validator.hpp"

using namespace boost::mysql;
using namespace boost::mysql::test;
namespace capy = boost::capy;

namespace {

capy::task<void> test_without_selects()
{
    any_connection conn{co_await capy::this_coro::executor};
    conn.set_meta_mode(metadata_mode::full);
    co_await checked_connect(conn);
    co_await checked_start_transaction(conn);

    // Statement
    auto stmt = validate_ok(co_await conn.prepare_statement("CALL sp_insert(?)"));

    // Call the procedure
    results result;
    validate_ok(co_await conn.execute(stmt.bind("abc"), result));

    // Verify results
    BOOST_TEST_EQ(result.size(), 1u);
    BOOST_TEST_EQ(result.meta().size(), 0u);
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), rows());
    BOOST_TEST_EQ(result.affected_rows(), 1u);
    BOOST_TEST_EQ(result.warning_count(), 0u);
    BOOST_TEST_EQ(result.last_insert_id(), 0u);  // this refers to the CALL, not to the INSERT
    BOOST_TEST_EQ(result.info(), "");
    BOOST_TEST(result.out_params() == row_view());

    // Verify it took place
    validate_ok(co_await conn.execute("SELECT field_varchar FROM inserts_table", result));
    BOOST_MYSQL_TEST_RANGE_EQ(result.rows(), makerows(1, "abc"));
}

capy::task<void> test_with_one_select()
{
    any_connection conn{co_await capy::this_coro::executor};
    conn.set_meta_mode(metadata_mode::full);
    co_await checked_connect(conn);

    // Statement
    auto stmt = validate_ok(co_await conn.prepare_statement("CALL sp_select_1(?)"));

    // Call the procedure
    results result;
    validate_ok(co_await conn.execute(stmt.bind("abc"), result));

    // Verify results
    BOOST_TEST_EQ(result.size(), 2u);
    validate_2fields_meta(result[0].meta(), "one_row_table");
    BOOST_MYSQL_TEST_RANGE_EQ(result[0].rows(), makerows(2, 1, "f0"));
    BOOST_TEST_EQ(result[0].affected_rows(), 0u);
    BOOST_TEST_EQ(result[0].warning_count(), 0u);
    BOOST_TEST_EQ(result[0].last_insert_id(), 0u);
    BOOST_TEST_EQ(result[0].info(), "");
    BOOST_TEST_EQ(result[1].meta().size(), 0u);
    BOOST_MYSQL_TEST_RANGE_EQ(result[1].rows(), rows());
    BOOST_TEST_EQ(result[1].affected_rows(), 0u);
    BOOST_TEST_EQ(result[1].warning_count(), 0u);
    BOOST_TEST_EQ(result[1].last_insert_id(), 0u);
    BOOST_TEST_EQ(result[1].info(), "");
    BOOST_TEST(result.out_params() == row_view());
}

capy::task<void> test_with_two_selects()
{
    any_connection conn{co_await capy::this_coro::executor};
    conn.set_meta_mode(metadata_mode::full);
    co_await checked_connect(conn);

    // Statement
    auto stmt = validate_ok(co_await conn.prepare_statement("CALL sp_select_2(?, ?)"));

    // Call the procedure
    results result;
    validate_ok(co_await conn.execute(stmt.bind("abc", 42), result));

    // Verify results
    BOOST_TEST_EQ(result.size(), 3u);
    validate_2fields_meta(result[0].meta(), "one_row_table");
    BOOST_MYSQL_TEST_RANGE_EQ(result[0].rows(), makerows(2, 1, "f0"));
    BOOST_TEST_EQ(result[0].affected_rows(), 0u);
    BOOST_TEST_EQ(result[0].warning_count(), 0u);
    BOOST_TEST_EQ(result[0].last_insert_id(), 0u);
    BOOST_TEST_EQ(result[0].info(), "");
    check_meta(result[1].meta(), {column_type::varchar, column_type::int_});
    BOOST_MYSQL_TEST_RANGE_EQ(result[1].rows(), makerows(2, "abc", 42));
    BOOST_TEST_EQ(result[1].affected_rows(), 0u);
    BOOST_TEST_EQ(result[1].warning_count(), 0u);
    BOOST_TEST_EQ(result[1].last_insert_id(), 0u);
    BOOST_TEST_EQ(result[1].info(), "");
    BOOST_TEST_EQ(result[2].meta().size(), 0u);
    BOOST_MYSQL_TEST_RANGE_EQ(result[2].rows(), rows());
    BOOST_TEST_EQ(result[2].affected_rows(), 0u);
    BOOST_TEST_EQ(result[2].warning_count(), 0u);
    BOOST_TEST_EQ(result[2].last_insert_id(), 0u);
    BOOST_TEST_EQ(result[2].info(), "");
    BOOST_TEST(result.out_params() == row_view());
}

capy::task<void> test_with_two_selects_multifn()
{
    any_connection conn{co_await capy::this_coro::executor};
    conn.set_meta_mode(metadata_mode::full);
    co_await checked_connect(conn);

    // Statement
    auto stmt = validate_ok(co_await conn.prepare_statement("CALL sp_select_2(?, ?)"));

    // Call the procedure
    execution_state st;
    validate_ok(co_await conn.start_execution(stmt.bind("abc", 42), st));
    BOOST_TEST(st.should_read_rows());
    validate_2fields_meta(st.meta(), "one_row_table");

    // Read rows for the 1st select
    auto rv = validate_ok(co_await conn.read_some_rows(st));
    BOOST_TEST(st.should_read_head());
    BOOST_MYSQL_TEST_RANGE_EQ(rv, makerows(2, 1, "f0"));
    BOOST_TEST_EQ(st.affected_rows(), 0u);
    BOOST_TEST_EQ(st.warning_count(), 0u);
    BOOST_TEST_EQ(st.last_insert_id(), 0u);
    BOOST_TEST_EQ(st.info(), "");
    BOOST_TEST(!st.is_out_params());

    // Read 2nd resultset's head
    validate_ok(co_await conn.read_resultset_head(st));
    BOOST_TEST(st.should_read_rows());
    check_meta(st.meta(), {column_type::varchar, column_type::int_});

    // Read 2nd resultset's rows
    rv = validate_ok(co_await conn.read_some_rows(st));
    BOOST_TEST(st.should_read_head());
    BOOST_MYSQL_TEST_RANGE_EQ(rv, makerows(2, "abc", 42));
    BOOST_TEST_EQ(st.affected_rows(), 0u);
    BOOST_TEST_EQ(st.warning_count(), 0u);
    BOOST_TEST_EQ(st.last_insert_id(), 0u);
    BOOST_TEST_EQ(st.info(), "");
    BOOST_TEST(!st.is_out_params());

    // Read final resultset
    validate_ok(co_await conn.read_resultset_head(st));
    BOOST_TEST(st.complete());
    BOOST_TEST_EQ(st.meta().size(), 0u);
    BOOST_TEST_EQ(st.affected_rows(), 0u);
    BOOST_TEST_EQ(st.warning_count(), 0u);
    BOOST_TEST_EQ(st.last_insert_id(), 0u);
    BOOST_TEST_EQ(st.info(), "");
    BOOST_TEST(!st.is_out_params());
}

capy::task<void> test_output_params_not_bound()
{
    any_connection conn{co_await capy::this_coro::executor};
    conn.set_meta_mode(metadata_mode::full);
    co_await checked_connect(conn);

    // Statement
    auto stmt = validate_ok(co_await conn.prepare_statement("CALL sp_outparams(?, @var1, @var2)"));

    // Call the procedure
    results result;
    validate_ok(co_await conn.execute(stmt.bind(10), result));

    // Verify results
    BOOST_TEST_EQ(result.size(), 2u);
    validate_2fields_meta(result[0].meta(), "one_row_table");
    BOOST_MYSQL_TEST_RANGE_EQ(result[0].rows(), makerows(2, 1, "f0"));
    BOOST_TEST_EQ(result[1].meta().size(), 0u);
    BOOST_MYSQL_TEST_RANGE_EQ(result[1].rows(), rows());
    BOOST_TEST_EQ(result[1].affected_rows(), 0u);
    BOOST_TEST_EQ(result[1].warning_count(), 0u);
    BOOST_TEST_EQ(result[1].last_insert_id(), 0u);
    BOOST_TEST_EQ(result[1].info(), "");
    BOOST_TEST(result.out_params() == row_view());
}

capy::task<void> test_output_params_bound()
{
    any_connection conn{co_await capy::this_coro::executor};
    conn.set_meta_mode(metadata_mode::full);
    co_await checked_connect(conn);

    // Statement
    auto stmt = validate_ok(co_await conn.prepare_statement("CALL sp_outparams(?, ?, ?)"));

    // Call the procedure
    results result;
    validate_ok(co_await conn.execute(stmt.bind(10, nullptr, 30), result));

    // Verify results
    BOOST_TEST_EQ(result.size(), 3u);
    validate_2fields_meta(result[0].meta(), "one_row_table");
    BOOST_MYSQL_TEST_RANGE_EQ(result[0].rows(), makerows(2, 1, "f0"));
    BOOST_TEST(!result[0].is_out_params());
    check_meta(result[1].meta(), {column_type::int_, column_type::int_});
    BOOST_MYSQL_TEST_RANGE_EQ(result[1].rows(), makerows(2, 10, 31));
    BOOST_TEST_EQ(result[1].affected_rows(), 0u);
    BOOST_TEST_EQ(result[1].warning_count(), 0u);
    BOOST_TEST_EQ(result[1].last_insert_id(), 0u);
    BOOST_TEST_EQ(result[1].info(), "");
    BOOST_TEST(result[1].is_out_params());
    BOOST_TEST_EQ(result[2].meta().size(), 0u);
    BOOST_MYSQL_TEST_RANGE_EQ(result[2].rows(), rows());
    BOOST_TEST_EQ(result[2].affected_rows(), 0u);
    BOOST_TEST_EQ(result[2].warning_count(), 0u);
    BOOST_TEST_EQ(result[2].last_insert_id(), 0u);
    BOOST_TEST_EQ(result[2].info(), "");
    BOOST_TEST(!result[2].is_out_params());
    BOOST_TEST(result.out_params() == makerow(10, 31));
}

capy::task<void> test_output_params_bound_multifn()
{
    any_connection conn{co_await capy::this_coro::executor};
    conn.set_meta_mode(metadata_mode::full);
    co_await checked_connect(conn);

    // Statement
    auto stmt = validate_ok(co_await conn.prepare_statement("CALL sp_outparams(?, ?, ?)"));

    // Call the procedure
    execution_state st;
    validate_ok(co_await conn.start_execution(stmt.bind(10, nullptr, 30), st));
    BOOST_TEST(st.should_read_rows());
    validate_2fields_meta(st.meta(), "one_row_table");

    // 1st resultset, rows
    auto rv = validate_ok(co_await conn.read_some_rows(st));
    BOOST_MYSQL_TEST_RANGE_EQ(rv, makerows(2, 1, "f0"));
    BOOST_TEST(st.should_read_head());
    BOOST_TEST(!st.is_out_params());

    // out params, head
    validate_ok(co_await conn.read_resultset_head(st));
    BOOST_TEST(st.should_read_rows());
    check_meta(st.meta(), {column_type::int_, column_type::int_});

    // out params, rows and eof
    rv = validate_ok(co_await conn.read_some_rows(st));
    BOOST_TEST(st.should_read_head());
    BOOST_MYSQL_TEST_RANGE_EQ(rv, makerows(2, 10, 31));
    BOOST_TEST_EQ(st.affected_rows(), 0u);
    BOOST_TEST_EQ(st.warning_count(), 0u);
    BOOST_TEST_EQ(st.last_insert_id(), 0u);
    BOOST_TEST_EQ(st.info(), "");
    BOOST_TEST(st.is_out_params());

    // final eof
    validate_ok(co_await conn.read_resultset_head(st));
    BOOST_TEST(st.complete());
    BOOST_TEST_EQ(st.meta().size(), 0u);
    BOOST_TEST_EQ(st.affected_rows(), 0u);
    BOOST_TEST_EQ(st.warning_count(), 0u);
    BOOST_TEST_EQ(st.last_insert_id(), 0u);
    BOOST_TEST_EQ(st.info(), "");
    BOOST_TEST(!st.is_out_params());
}

capy::task<void> test_with_signal()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    // Statement
    auto stmt = validate_ok(co_await conn.prepare_statement("CALL sp_signal()"));

    // Call the procedure. It should fail, since we're invoking SIGNAL
    results result;
    validate_err(co_await conn.execute(stmt.bind(), result), common_server_errc::er_no, create_server_diag("An error occurred"));
}

capy::task<void> test_with_query()
{
    any_connection conn{co_await capy::this_coro::executor};
    conn.set_meta_mode(metadata_mode::full);
    co_await checked_connect(conn);

    // Call the procedure
    results result;
    validate_ok(co_await conn.execute("CALL sp_outparams(42, @var1, @var2)", result));

    // Verify results
    BOOST_TEST_EQ(result.size(), 2u);
    validate_2fields_meta(result[0].meta(), "one_row_table");
    BOOST_MYSQL_TEST_RANGE_EQ(result[0].rows(), makerows(2, 1, "f0"));
    BOOST_TEST_EQ(result[1].meta().size(), 0u);
    BOOST_MYSQL_TEST_RANGE_EQ(result[1].rows(), rows());
    BOOST_TEST_EQ(result[1].affected_rows(), 0u);
    BOOST_TEST_EQ(result[1].warning_count(), 0u);
    BOOST_TEST_EQ(result[1].last_insert_id(), 0u);
    BOOST_TEST_EQ(result[1].info(), "");
    BOOST_TEST(result.out_params() == row_view());
}

}  // namespace

int main()
{
    run_coro(test_without_selects());
    run_coro(test_with_one_select());
    run_coro(test_with_two_selects());
    run_coro(test_with_two_selects_multifn());
    run_coro(test_output_params_not_bound());
    run_coro(test_output_params_bound());
    run_coro(test_output_params_bound_multifn());
    run_coro(test_with_signal());
    run_coro(test_with_query());

    return boost::report_errors();
}
