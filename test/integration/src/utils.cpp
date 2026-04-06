//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/results.hpp>

#include <boost/assert/source_location.hpp>

#include "test_common/validate_io_result.hpp"
#include "test_integration/any_connection_fixture.hpp"
#include "test_integration/connect_params_builder.hpp"

using namespace boost::mysql;
using namespace boost::mysql::test;
namespace capy = boost::capy;

//
// any_connection_fixture.hpp
//
capy::task<void> boost::mysql::test::checked_connect(any_connection& conn, source_location loc)
{
    validate_ok(co_await conn.connect(connect_params_builder().ssl(ssl_mode::disable).build()), loc);
}

capy::task<void> boost::mysql::test::checked_start_transaction(any_connection& conn, source_location loc)
{
    results r;
    validate_ok(co_await conn.execute("START TRANSACTION", r), loc);
}

//
// connect_params_builder.hpp
//
connect_params connect_params_builder::build()
{
    connect_params res;
    res.server_address = std::move(addr_);
    res.username = res_.username();
    res.password = res_.password();
    res.database = res_.database();
    res.multi_queries = res_.multi_queries();
    res.ssl = res_.ssl();
    res.connection_collation = res_.connection_collation();
    return res;
}
