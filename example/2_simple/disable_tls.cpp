//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

//[example_disable_tls

/**
 * This example demonstrates how to disable TLS when connecting to MySQL.
 *
 * This example uses the 'boost_mysql_examples' database, which you
 * can get by running db_setup.sql.
 */

#include <boost/mysql/any_address.hpp>
#include <boost/mysql/any_connection.hpp>
#include <boost/mysql/connect_params.hpp>
#include <boost/mysql/diagnostics.hpp>
#include <boost/mysql/results.hpp>
#include <boost/mysql/ssl_mode.hpp>

#include <boost/capy/ex/run_async.hpp>
#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/task.hpp>
#include <boost/corosio/io_context.hpp>

#include <exception>
#include <iostream>
#include <string>

namespace mysql = boost::mysql;
namespace corosio = boost::corosio;
namespace capy = boost::capy;

// The main coroutine
capy::task<> main_impl(std::string server_hostname, std::string username, std::string password)
{
    // Create a connection.
    // Will use the same executor as the coroutine.
    mysql::any_connection conn(co_await capy::this_coro::executor);

    //[section_connection_establishment_disable_tls
    // The server host, username, password and database to use.
    // Passing ssl_mode::disable will disable the use of TLS.
    mysql::connect_params params{
        .server_address = mysql::host_and_port(std::move(server_hostname)),
        .username = std::move(username),
        .password = std::move(password),
        .database = "boost_mysql_examples",
        .ssl = mysql::ssl_mode::disable,
    };
    //]

    // Connect to the server
    if (auto [ec, diag] = co_await conn.connect(params); ec)
    {
        std::cerr << "Error connecting: " << ec << ": " << diag.server_message() << std::endl;
        exit(1);
    }

    // The connection can now be used normally
    mysql::results result;
    if (auto [ec, diag] = co_await conn.execute("SELECT 'Hello world!'", result); ec)
    {
        std::cerr << "Error executing query: " << ec << ": " << diag.server_message() << std::endl;
        exit(1);
    }
    std::cout << result.rows().at(0).at(0) << std::endl;

    // Close the connection
    if (auto [ec, diag] = co_await conn.close(); ec)
    {
        std::cerr << "Error closing connection: " << ec << ": " << diag.server_message() << std::endl;
        exit(1);
    }
}

int main(int argc, char** argv)
{
    if (argc != 4)
    {
        std::cerr << "Usage: " << argv[0] << " <username> <password> <server-hostname>\n";
        exit(1);
    }

    // The I/O context, required to run I/O operations.
    corosio::io_context ctx;

    // Launch the coroutine. If main_impl throws an exception,
    // the error handler logs it and exits.
    capy::run_async(
        ctx.get_executor(),
        []() {},
        [](std::exception_ptr exc) {
            try
            {
                std::rethrow_exception(exc);
            }
            catch (const std::exception& e)
            {
                std::cerr << "Error: " << e.what() << std::endl;
            }
            exit(1);
        }
    )(main_impl(argv[3], argv[1], argv[2]));

    // Run until the coroutine completes
    ctx.run();

    std::cout << "Done\n";
}

//]
