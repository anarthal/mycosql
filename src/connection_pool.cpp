//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/any_connection.hpp>
#include <boost/mysql/connection_pool.hpp>

#include <boost/asio/any_io_executor.hpp>
#include <boost/capy/ex/execution_context.hpp>

#include <memory>

#include "mycosql_internal/connection_pool/connection_pool_impl.hpp"

using namespace boost::mysql;
namespace capy = boost::capy;

connection_pool::connection_pool(capy::execution_context& ctx, pool_params&& params, int)
    : impl_(new detail::basic_pool_impl(ctx, std::move(params)))
{
}

connection_pool::~connection_pool() = default;

capy::io_task<> connection_pool::run() { return impl_->run(); }

capy::io_task<pooled_connection> connection_pool::get_connection() { return impl_->get_connection(); }

void detail::return_connection(basic_pool_impl& pool, connection_node& node, bool should_reset)
{
    node.mark_as_collectable(should_reset);
    node.notify_collectable();
}

any_connection& detail::get_connection(connection_node& node) noexcept { return node.connection(); }
