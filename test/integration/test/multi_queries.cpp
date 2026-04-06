//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/common_server_errc.hpp>
#include <boost/mysql/error_code.hpp>
#include <boost/mysql/results.hpp>

#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/task.hpp>
#include <boost/core/lightweight_test.hpp>

#include "test_common/assert_range_equals.hpp"
#include "test_common/create_basic.hpp"
#include "test_common/printing.hpp"
#include "test_common/run_coro.hpp"
#include "test_common/validate_io_result.hpp"
#include "test_common/validate_string_contains.hpp"
#include "test_integration/any_connection_fixture.hpp"
#include "test_integration/connect_params_builder.hpp"
#include "test_integration/metadata_validator.hpp"

using namespace boost::mysql::test;
using namespace boost::mysql;
namespace capy = boost::capy;

namespace {

capy::task<void> test_empty_results()
{
    // Setup
    constexpr const char* query =
        "INSERT INTO inserts_table (field_varchar) VALUES ('abc');"
        "INSERT INTO inserts_table (field_varchar) VALUES ('def');"
        "DELETE FROM updates_table";
    any_connection conn{co_await capy::this_coro::executor};
    validate_ok(co_await conn.connect(connect_params_builder().disable_ssl().multi_queries(true).build()));
    co_await checked_start_transaction(conn);

    // Run the query
    results result;
    validate_ok(co_await conn.execute(query, result));

    // Validate results
    BOOST_TEST_EQ(result.size(), 3u);

    BOOST_TEST_EQ(result[0].meta().size(), 0u);
    BOOST_MYSQL_TEST_RANGE_EQ(result[0].rows(), rows());
    BOOST_TEST_EQ(result[0].affected_rows(), 1u);
    BOOST_TEST_EQ(result[0].warning_count(), 0u);
    BOOST_TEST(result[0].last_insert_id() > 0u);
    BOOST_TEST_EQ(result[0].info(), "");
    BOOST_TEST(!result[0].is_out_params());

    BOOST_TEST_EQ(result[1].meta().size(), 0u);
    BOOST_MYSQL_TEST_RANGE_EQ(result[1].rows(), rows());
    BOOST_TEST_EQ(result[1].affected_rows(), 1u);
    BOOST_TEST_EQ(result[1].warning_count(), 0u);
    BOOST_TEST(result[1].last_insert_id() > 0u);
    BOOST_TEST_EQ(result[1].info(), "");
    BOOST_TEST(!result[1].is_out_params());

    BOOST_TEST_EQ(result[2].meta().size(), 0u);
    BOOST_MYSQL_TEST_RANGE_EQ(result[2].rows(), rows());
    BOOST_TEST_EQ(result[2].affected_rows(), 3u);
    BOOST_TEST_EQ(result[2].warning_count(), 0u);
    BOOST_TEST_EQ(result[2].last_insert_id(), 0u);
    BOOST_TEST_EQ(result[2].info(), "");
    BOOST_TEST(!result[2].is_out_params());
}

capy::task<void> test_data_results()
{
    // Setup
    any_connection conn{co_await capy::this_coro::executor};
    conn.set_meta_mode(metadata_mode::full);
    validate_ok(co_await conn.connect(connect_params_builder().disable_ssl().multi_queries(true).build()));
    co_await checked_start_transaction(conn);
    constexpr const char* query =
        "SELECT * FROM one_row_table;"
        "SELECT * FROM empty_table;"
        "DELETE FROM updates_table";

    // Execute
    results result;
    validate_ok(co_await conn.execute(query, result));

    // Validate results
    BOOST_TEST_EQ(result.size(), 3u);

    validate_2fields_meta(result[0].meta(), "one_row_table");
    BOOST_MYSQL_TEST_RANGE_EQ(result[0].rows(), makerows(2, 1, "f0"));
    BOOST_TEST_EQ(result[0].affected_rows(), 0u);
    BOOST_TEST_EQ(result[0].warning_count(), 0u);
    BOOST_TEST_EQ(result[0].last_insert_id(), 0u);
    BOOST_TEST_EQ(result[0].info(), "");
    BOOST_TEST(!result[0].is_out_params());

    validate_2fields_meta(result[1].meta(), "empty_table");
    BOOST_MYSQL_TEST_RANGE_EQ(result[1].rows(), makerows(2));
    BOOST_TEST_EQ(result[1].affected_rows(), 0u);
    BOOST_TEST_EQ(result[1].warning_count(), 0u);
    BOOST_TEST_EQ(result[1].last_insert_id(), 0u);
    BOOST_TEST_EQ(result[1].info(), "");
    BOOST_TEST(!result[1].is_out_params());

    BOOST_TEST_EQ(result[2].meta().size(), 0u);
    BOOST_MYSQL_TEST_RANGE_EQ(result[2].rows(), rows());
    BOOST_TEST_EQ(result[2].affected_rows(), 3u);
    BOOST_TEST_EQ(result[2].warning_count(), 0u);
    BOOST_TEST_EQ(result[2].last_insert_id(), 0u);
    BOOST_TEST_EQ(result[2].info(), "");
    BOOST_TEST(!result[2].is_out_params());
}

capy::task<void> test_error_not_enabled()
{
    // Setup
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);

    // Execute fails
    results result;
    auto [ec, diag] = co_await conn.execute("SELECT 1; SELECT 2", result);
    BOOST_TEST_EQ(ec, error_code(common_server_errc::er_parse_error));
    validate_string_contains(std::string(diag.server_message()), {"you have an error in your sql syntax"});
}

}  // namespace

int main()
{
    run_coro(test_empty_results());
    run_coro(test_data_results());
    run_coro(test_error_not_enabled());

    return boost::report_errors();
}
