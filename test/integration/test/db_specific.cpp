//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/error_categories.hpp>
#include <boost/mysql/error_code.hpp>
#include <boost/mysql/mariadb_server_errc.hpp>
#include <boost/mysql/mysql_server_errc.hpp>
#include <boost/mysql/results.hpp>

#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/task.hpp>
#include <boost/core/lightweight_test.hpp>

#include <iostream>

#include "test_common/create_diagnostics.hpp"
#include "test_common/printing.hpp"
#include "test_common/run_coro.hpp"
#include "test_common/validate_io_result.hpp"
#include "test_integration/any_connection_fixture.hpp"
#include "test_integration/server_features.hpp"

using namespace boost::mysql::test;
using namespace boost::mysql;
namespace capy = boost::capy;

namespace {

capy::task<void> test_mysql_specific_error_code()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);
    results result;

    // This is reported as a common, less descriptive error in MySQL5 and MariaDB
    error_code expected_ec(mysql_server_errc::er_regexp_mismatched_paren, get_mysql_server_category());
    validate_err(
        co_await conn.execute("select * from one_row_table where field_varchar regexp '(('", result),
        expected_ec,
        create_server_diag("Mismatched parenthesis in regular expression.")
    );
}

capy::task<void> test_mariadb_specific_error_code()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);
    results result;

    // This is reported as a common error in MySQL5 and MySQL8
    error_code expected_ec(mariadb_server_errc::er_dup_query_name, get_mariadb_server_category());
    validate_err(
        co_await conn.execute("WITH abc AS (SELECT 1), abc as (SELECT 2) SELECT * FROM abc", result),
        expected_ec,
        create_server_diag("Duplicate query name `abc` in WITH clause")
    );
}

}  // namespace

int main()
{
    const auto features = get_server_features();

    if (features.regex_error_codes)
        run_coro(test_mysql_specific_error_code());
    else
        std::cerr << "Skipping test_mysql_specific_error_code (regex_error_codes not supported)" << std::endl;

    if (features.dup_query_error_codes)
        run_coro(test_mariadb_specific_error_code());
    else
        std::cerr << "Skipping test_mariadb_specific_error_code (dup_query_error_codes not supported)"
                  << std::endl;

    return boost::report_errors();
}
