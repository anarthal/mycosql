//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/any_connection.hpp>
#include <boost/mysql/client_errc.hpp>
#include <boost/mysql/diagnostics.hpp>
#include <boost/mysql/execution_state.hpp>
#include <boost/mysql/field.hpp>
#include <boost/mysql/field_view.hpp>
#include <boost/mysql/format_sql.hpp>
#include <boost/mysql/results.hpp>
#include <boost/mysql/sequence.hpp>
#include <boost/mysql/with_params.hpp>

#include <boost/asio/deferred.hpp>
#include <boost/assert/source_location.hpp>
#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/io_result.hpp>
#include <boost/capy/io_task.hpp>
#include <boost/capy/task.hpp>
#include <boost/core/lightweight_test.hpp>
#include <boost/optional/optional.hpp>

#include <forward_list>
#include <functional>
#include <ranges>
#include <string>
#include <vector>

#include "test_common/assert_range_equals.hpp"
#include "test_common/create_basic.hpp"
#include "test_common/printing.hpp"
#include "test_common/run_coro.hpp"
#include "test_common/validate_io_result.hpp"
#include "test_integration/connect_params_builder.hpp"

using namespace boost::mysql;
using namespace boost::mysql::test;
namespace capy = boost::capy;

// Cover all possible execution requests for execute() and async_execute()

namespace {

inline capy::task<void> checked_connect(
    any_connection& conn,
    boost::source_location loc = BOOST_CURRENT_LOCATION
)
{
    validate_ok(co_await conn.connect(connect_params_builder().ssl(ssl_mode::disable).build()), loc);
}

capy::task<void> test_query()
{
    // Setup
    any_connection conn{co_await capy::this_coro::executor};

    co_await checked_connect(conn);
    results r;
    execution_state st;

    // execute
    validate_ok(co_await conn.execute("SELECT 1", r));
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(1, 1));

    // types convertible to string_view work
    validate_ok(co_await conn.execute(std::string("SELECT 1"), r));
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(1, 1));

    // spotcheck: start execution with a text query works
    validate_ok(co_await conn.start_execution("SELECT 1", st));
    auto rws = validate_ok(co_await conn.read_some_rows(st));
    BOOST_MYSQL_TEST_RANGE_EQ(rws, makerows(1, 1));
}

capy::task<void> test_stmt_tuple()
{
    // Also verifies that tuples correctly apply the writable field transformation
    // Setup
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);
    results r;
    execution_state st;
    auto stmt = validate_ok(co_await conn.prepare_statement("SELECT ?, ?"));
    BOOST_TEST_EQ(stmt.num_params(), 2u);

    // execute
    validate_ok(co_await conn.execute(stmt.bind("42", boost::optional<int>(13)), r));
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(2, "42", 13));

    // references work
    std::string s = "opqrs";
    validate_ok(co_await conn.execute(stmt.bind(std::ref(s), 21), r));
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(2, "opqrs", 21));

    // spotcheck: start execution with tuples works
    validate_ok(co_await conn.start_execution(stmt.bind("abc", boost::optional<int>()), st));
    auto rws = validate_ok(co_await conn.read_some_rows(st));
    BOOST_MYSQL_TEST_RANGE_EQ(rws, makerows(2, "abc", nullptr));

    // spotcheck: errors correctly detected
    validate_err(co_await conn.execute(stmt.bind("42"), r), client_errc::wrong_num_params);

    // spotcheck: lvalues work
    const auto bound_stmt = stmt.bind("42", boost::optional<int>());
    validate_ok(co_await conn.execute(bound_stmt, r));
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(2, "42", nullptr));
}

capy::task<void> test_stmt_range()
{
    // Setup
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);
    results r;
    execution_state st;
    std::forward_list<field_view> params{field_view(42), field_view("abc")};
    auto stmt = validate_ok(co_await conn.prepare_statement("SELECT ?, ?"));
    BOOST_TEST_EQ(stmt.num_params(), 2u);

    // execute
    validate_ok(co_await conn.execute(stmt.bind(params.begin(), params.end()), r));
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(2, 42, "abc"));

    // spotcheck: statement with ranges work with start execution
    validate_ok(co_await conn.start_execution(stmt.bind(params.begin(), params.end()), st));
    auto rws = validate_ok(co_await conn.read_some_rows(st));
    BOOST_MYSQL_TEST_RANGE_EQ(rws, makerows(2, 42, "abc"));

    // Regression check: executing with a type convertible (but not equal) to field_view works
    const std::vector<field> owning_params{field_view(50), field_view("luv")};
    validate_ok(co_await conn.execute(stmt.bind(owning_params.begin(), owning_params.end()), r));
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(2, 50, "luv"));

    // Spotcheck: errors detected
    auto too_few_params = make_fv_arr(1);
    validate_err(
        co_await conn.execute(stmt.bind(too_few_params.begin(), too_few_params.end()), r),
        client_errc::wrong_num_params
    );

    // Spotchecks: lvalues work
    auto bound_stmt = stmt.bind(params.begin(), params.end());
    validate_ok(co_await conn.execute(bound_stmt, r));
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(2, 42, "abc"));
}

capy::task<void> test_with_params()
{
    // Setup
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);
    results r;
    execution_state st;

    // execute
    validate_ok(co_await conn.execute(with_params("SELECT {}, {}", 42, "abc"), r));
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(2, 42, "abc"));

    // spotcheck: can be used with start_execution
    validate_ok(co_await conn.start_execution(with_params("SELECT {}, {}", 42, "abc"), st));
    auto rws = validate_ok(co_await conn.read_some_rows(st));
    BOOST_MYSQL_TEST_RANGE_EQ(rws, makerows(2, 42, "abc"));

    // references work
    std::string s = "abcdef";
    auto op = conn.execute(with_params("SELECT {}, {}", 42, std::ref(s)), r);
    s = "opqrs";
    validate_ok(co_await std::move(op));
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(2, 42, "opqrs"));

    // Queries without parameters work
    validate_ok(co_await conn.execute(with_params("SELECT '{{}}'"), r));
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(1, "{}"));

    // lvalues work
    const auto req = with_params("SELECT {}, {}", "42", std::optional<int>(100));
    validate_ok(co_await conn.execute(req, r));
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(2, "42", 100));

    // Regression check: mutable ranges work
    std::vector<int> nums{2, 5, 10, 20};
    auto is_even = [](int i) { return i % 2 == 0; };
    validate_ok(
        co_await conn.execute(with_params("SELECT {}", std::ranges::views::filter(nums, is_even)), r)
    );
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(3, 2, 10, 20));

    // Error: unformattable values
    validate_err(
        co_await conn.execute(with_params("SELECT {}", "bad\xffutf8"), r),
        client_errc::invalid_encoding
    );

    // Error: unknown charset
    validate_ok(co_await conn.reset_connection());
    validate_err(co_await conn.execute(with_params("SELECT {}", 42), r), client_errc::unknown_character_set);
}

}  // namespace

int main()
{
    run_coro(test_query());
    run_coro(test_stmt_tuple());
    run_coro(test_stmt_range());
    run_coro(test_with_params());

    return boost::report_errors();
}
