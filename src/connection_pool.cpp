//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/any_connection.hpp>
#include <boost/mysql/connection_pool.hpp>
#include <boost/mysql/diagnostics.hpp>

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

capy::io_task<diagnostics> connection_pool::with_connection(
    compat::function_ref<capy::io_task<with_connection_result>(any_connection&)> fn
)
{
    return impl_->with_connection(fn);
}
