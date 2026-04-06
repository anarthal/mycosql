//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_MYSQL_TEST_COMMON_INCLUDE_TEST_COMMON_ASSERT_RANGE_EQUALS_HPP
#define BOOST_MYSQL_TEST_COMMON_INCLUDE_TEST_COMMON_ASSERT_RANGE_EQUALS_HPP

#include <boost/core/lightweight_test.hpp>

#include <iterator>

#define BOOST_MYSQL_TEST_RANGE_EQ(r1, r2) \
    BOOST_TEST_ALL_EQ(std::begin(r1), std::end(r1), std::begin(r2), std::end(r2))

#endif
