//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_MYSQL_TEST_COMMON_INCLUDE_TEST_COMMON_EXPECT_HPP
#define BOOST_MYSQL_TEST_COMMON_INCLUDE_TEST_COMMON_EXPECT_HPP

#include <boost/mysql/diagnostics.hpp>
#include <boost/mysql/error_code.hpp>

#include <boost/assert/source_location.hpp>
#include <boost/capy/io_result.hpp>
#include <boost/capy/io_task.hpp>
#include <boost/capy/task.hpp>
#include <boost/core/lightweight_test.hpp>

#include <iostream>

namespace boost::mysql::test {

inline void validate_err_impl(
    error_code expected_ec,
    const diagnostics& expected_diag,
    error_code ec,
    const diagnostics& diag,
    source_location loc = BOOST_CURRENT_LOCATION
)
{
    if (!BOOST_TEST_EQ(ec, expected_ec) || !BOOST_TEST_EQ(diag, expected_diag))
        std::cerr << "  Called from " << loc << std::endl;
}

template <class... T>
inline void validate_err(
    const capy::io_result<diagnostics, T...>& r,
    error_code expected_ec,
    const diagnostics& expected_diag = {},
    source_location loc = BOOST_CURRENT_LOCATION
)
{
    validate_err_impl(expected_ec, expected_diag, r.ec, r.template get<1>(), loc);
}

inline void validate_ok_impl(
    error_code ec,
    const diagnostics& diag,
    source_location loc = BOOST_CURRENT_LOCATION
)
{
    if (!BOOST_TEST_NOT(ec) || !BOOST_TEST_EQ(diag, diagnostics()))
        std::cerr << "  Called from " << loc << std::endl;
}

inline void validate_ok(const capy::io_result<diagnostics>& r, source_location loc = BOOST_CURRENT_LOCATION)
{
    validate_ok_impl(r.ec, r.get<1>(), loc);
}

template <class T>
inline T validate_ok(capy::io_result<diagnostics, T>&& r, source_location loc = BOOST_CURRENT_LOCATION)
{
    validate_ok_impl(r.ec, r.template get<1>(), loc);
    return std::move(r.template get<2>());
}

// TODO: move
#define BOOST_MYSQL_RANGE_EQ(r1, r2) \
    BOOST_TEST_ALL_EQ(std::begin(r1), std::end(r1), std::begin(r2), std::end(r2))

}  // namespace boost::mysql::test

#endif
