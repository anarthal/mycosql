//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

//[example_prepared_statements

/**
 * This example demonstrates how to prepare, execute
 * and deallocate prepared statements. This program retrieves
 * all employees in a company, given its ID.
 */

#include <boost/mysql/any_address.hpp>
#include <boost/mysql/any_connection.hpp>
#include <boost/mysql/connect_params.hpp>
#include <boost/mysql/diagnostics.hpp>
#include <boost/mysql/results.hpp>
#include <boost/mysql/row_view.hpp>
#include <boost/mysql/statement.hpp>

#include <boost/capy/ex/run_async.hpp>
#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/task.hpp>
#include <boost/corosio/io_context.hpp>

#include <exception>
#include <iostream>
#include <string>
#include <string_view>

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
capy::task<> main_impl(
    std::string server_hostname,
    std::string username,
    std::string password,
    std::string_view company_id
)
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

    // Prepared statements can be used to execute queries with untrusted
    // parameters securely. They are an option to mysql::with_params,
    // but work server-side.
    // They are more complex but can yield more efficiency when retrieving
    // lots of numeric data, or when executing the same query several times with the same parameters.
    // Ask the server to prepare a statement and retrieve its handle
    auto [prep_ec, prep_diag, stmt] = co_await conn.prepare_statement(
        "SELECT first_name, last_name, salary FROM employee WHERE company_id = ?"
    );
    if (prep_ec)
    {
        std::cerr << "Error preparing statement: " << prep_ec << ": " << prep_diag.server_message()
                  << std::endl;
        exit(1);
    }

    // Execute the statement. bind() must be passed as many parameters (number of ?)
    // as the statement has. bind() packages the statement handle with the parameters,
    // and execute sends them to the server
    mysql::results result;
    if (auto [ec, diag] = co_await conn.execute(stmt.bind(company_id), result); ec)
    {
        std::cerr << "Error executing statement: " << ec << ": " << diag.server_message() << std::endl;
        exit(1);
    }
    for (mysql::row_view employee : result.rows())
        print_employee(employee);

    // We can execute stmt as many times as we want, potentially with different
    // parameters, without the need to re-prepare it.

    // Once we're done with a statement, we can close it, to deallocate it from the server.
    // Closing the connection will also deallocate active statements, so this is not
    // strictly required here, but it's shown for completeness.
    // This can be relevant if you're using long-lived sessions.
    // Note that statement's destructor does NOT close the statement.
    if (auto [ec, diag] = co_await conn.close_statement(stmt); ec)
    {
        std::cerr << "Error closing statement: " << ec << ": " << diag.server_message() << std::endl;
        exit(1);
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
    if (argc != 5)
    {
        std::cerr << "Usage: " << argv[0] << " <username> <password> <server-hostname> <company-id>\n";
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
    )(main_impl(argv[3], argv[1], argv[2], argv[4]));

    // Run until the coroutine completes
    ctx.run();

    std::cout << "Done\n";
}

//]
