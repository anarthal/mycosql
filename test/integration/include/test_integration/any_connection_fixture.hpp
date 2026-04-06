//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#ifndef BOOST_MYSQL_TEST_INTEGRATION_INCLUDE_TEST_INTEGRATION_ANY_CONNECTION_FIXTURE_HPP
#define BOOST_MYSQL_TEST_INTEGRATION_INCLUDE_TEST_INTEGRATION_ANY_CONNECTION_FIXTURE_HPP

#include <boost/mysql/any_connection.hpp>

#include <boost/assert/source_location.hpp>
#include <boost/capy/task.hpp>

namespace boost::mysql::test {

capy::task<void> checked_connect(any_connection& conn, source_location loc = BOOST_CURRENT_LOCATION);
capy::task<void> checked_start_transaction(any_connection& conn, source_location loc = BOOST_CURRENT_LOCATION);

}  // namespace boost::mysql::test

#endif
