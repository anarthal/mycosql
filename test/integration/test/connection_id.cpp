//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/diagnostics.hpp>
#include <boost/mysql/error_code.hpp>
#include <boost/mysql/execution_state.hpp>
#include <boost/mysql/results.hpp>

#include <boost/assert/source_location.hpp>
#include <boost/capy/ex/immediate.hpp>
#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/io_result.hpp>
#include <boost/capy/task.hpp>
#include <boost/capy/when_all.hpp>
#include <boost/capy/when_any.hpp>
#include <boost/core/lightweight_test.hpp>
#include <boost/optional/optional.hpp>
#include <boost/optional/optional_io.hpp>

#include <cstdint>

#include "test_common/printing.hpp"
#include "test_common/run_coro.hpp"
#include "test_common/validate_io_result.hpp"
#include "test_integration/any_connection_fixture.hpp"

using namespace boost::mysql;
using namespace boost::mysql::test;
namespace capy = boost::capy;

namespace {

capy::task<std::uint32_t> call_connection_id(
    any_connection& conn,
    boost::source_location loc = BOOST_CURRENT_LOCATION
)
{
    results r;
    validate_ok(co_await conn.execute("SELECT CONNECTION_ID()", r), loc);
    co_return static_cast<std::uint32_t>(r.rows().at(0).at(0).as_uint64());
}

capy::task<void> test_success()
{
    any_connection conn{co_await capy::this_coro::executor};

    // Before connection, connection_id returns an empty optional
    BOOST_TEST_EQ(conn.connection_id(), boost::optional<std::uint32_t>());

    // Connect
    co_await checked_connect(conn);

    // The returned id matches CONNECTION_ID()
    auto expected_id = co_await call_connection_id(conn);
    BOOST_TEST_EQ(conn.connection_id(), boost::optional<std::uint32_t>(expected_id));

    // Calling reset connection doesn't change the ID
    validate_ok(co_await conn.reset_connection());
    expected_id = co_await call_connection_id(conn);
    BOOST_TEST_EQ(conn.connection_id(), boost::optional<std::uint32_t>(expected_id));

    // Close the connection
    validate_ok(co_await conn.close());

    // After session termination, connection_id returns an empty optional
    BOOST_TEST_EQ(conn.connection_id(), boost::optional<std::uint32_t>());

    // If we re-establish the session, we get another connection id
    co_await checked_connect(conn);
    auto expected_id_2 = co_await call_connection_id(conn);
    BOOST_TEST(expected_id_2 != expected_id);
    BOOST_TEST_EQ(conn.connection_id(), boost::optional<std::uint32_t>(expected_id_2));
}

// After a fatal error (where we didn't call async_close), re-establishing the session
// updates the connection id
capy::task<void> test_after_error()
{
    any_connection conn{co_await capy::this_coro::executor};

    // Connect
    co_await checked_connect(conn);
    auto id1 = co_await call_connection_id(conn);

    // Force a fatal error
    results r;
    auto res = co_await capy::when_any(conn.execute("DO SLEEP(60)", r), capy::ready());
    BOOST_TEST_EQ(res.index(), 2u);  // ready() finished first and cancelled the other task

    // The id can be obtained even after the fatal error
    BOOST_TEST_EQ(conn.connection_id(), boost::optional<std::uint32_t>(id1));

    // Reconnect
    co_await checked_connect(conn);
    auto id2 = co_await call_connection_id(conn);

    // The new id can be obtained
    BOOST_TEST_EQ(conn.connection_id(), boost::optional<std::uint32_t>(id2));
}

// It's safe to obtain the connection id while an operation is in progress
capy::task<void> test_op_in_progress()
{
    any_connection conn{co_await capy::this_coro::executor};

    // Setup
    co_await checked_connect(conn);
    const auto expected_id = co_await call_connection_id(conn);

    results r;
    auto [ec, diag, actual_id] = co_await capy::when_all(
        // Issue a query
        conn.execute("SELECT * FROM three_rows_table", r),

        // While in progress, obtain the connection id. We would usually do this to
        // open a new connection and run a KILL statement. We don't do it here because
        // it's unreliable as a test due to race conditions between sessions in the server.
        [&] -> capy::io_task<boost::optional<std::uint32_t>> {
            co_return {std::error_code(), conn.connection_id()};
        }()
    );
    BOOST_TEST_NOT(ec);
    BOOST_TEST_EQ(diag, diagnostics());
    BOOST_TEST_EQ(actual_id, boost::optional<std::uint32_t>(expected_id));
}

// It's safe to obtain the connection id while a multi-function operation is in progress
capy::task<void> test_multi_function()
{
    any_connection conn{co_await capy::this_coro::executor};
    co_await checked_connect(conn);
    const auto expected_id = co_await call_connection_id(conn);

    // Start a multi-function operation
    execution_state st;
    validate_ok(co_await conn.start_execution("SELECT * FROM three_rows_table", st));

    // Obtain the connection id
    BOOST_TEST_EQ(conn.connection_id(), boost::optional<std::uint32_t>(expected_id));
}

}  // namespace

int main()
{
    run_coro(test_success());
    run_coro(test_after_error());
    run_coro(test_op_in_progress());
    run_coro(test_multi_function());

    return boost::report_errors();
}
