//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

//[example_multi_function

/**
 * This example demonstrates how to run multi-function operations
 * to dump an entire table to stdout, reading rows in batches.
 */

#include <boost/mysql/any_address.hpp>
#include <boost/mysql/any_connection.hpp>
#include <boost/mysql/connect_params.hpp>
#include <boost/mysql/diagnostics.hpp>
#include <boost/mysql/execution_state.hpp>
#include <boost/mysql/row_view.hpp>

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

void print_employee(mysql::row_view employee)
{
    std::cout << "Employee '" << employee.at(0) << " "   // first_name (string)
              << employee.at(1) << "' earns "            // last_name  (string)
              << employee.at(2) << " dollars yearly\n";  // salary     (double)
}

// The main coroutine
capy::task<> main_impl(std::string server_hostname, std::string username, std::string password)
{
    // Create a connection. It will use the same executor as our coroutine
    mysql::any_connection conn(co_await capy::this_coro::executor);

    // The hostname, username, password and database to use
    mysql::connect_params params{
        .server_address = mysql::host_and_port(std::move(server_hostname)),
        .username = std::move(username),
        .password = std::move(password),
        .database = "boost_mysql_examples",
    };

    // Connect to the server
    if (auto [ec, diag] = co_await conn.connect(params); ec)
    {
        std::cerr << "Error connecting: " << ec << ": " << diag.server_message() << std::endl;
        exit(1);
    }

    // Start our query as a multi-function operation.
    // This will send the query for execution but won't read the rows.
    // An execution_state keep tracks of the operation.
    mysql::execution_state st;
    if (auto [ec, diag] = co_await conn
                              .start_execution("SELECT first_name, last_name, salary FROM employee", st);
        ec)
    {
        std::cerr << "Error starting execution: " << ec << ": " << diag.server_message() << std::endl;
        exit(1);
    }

    // st.should_read_rows() returns true while there are more rows to read.
    // Use read_some_rows to read a batch of rows.
    // This function tries to minimize copies. employees is a rows_view,
    // an object pointing into the connection's internal buffers.
    // It is valid until you start the next async operation.
    while (st.should_read_rows())
    {
        auto [ec, diag, employees] = co_await conn.read_some_rows(st);
        if (ec)
        {
            std::cerr << "Error reading rows: " << ec << ": " << diag.server_message() << std::endl;
            exit(1);
        }
        for (auto employee : employees)
            print_employee(employee);
    }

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
