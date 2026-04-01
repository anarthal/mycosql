//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/any_connection.hpp>

#include <boost/mysql/impl/internal/variant_stream.hpp>

using namespace boost::mysql;

std::unique_ptr<detail::mysql_stream> any_connection::create_variant_stream(capy::execution_context& ctx)
{
    return std::unique_ptr<detail::mysql_stream>{new detail::variant_stream(ctx)};
}