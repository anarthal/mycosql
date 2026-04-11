//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

//[example_tutorial_static_interface

/**
 * This example shows how to use the static interface to parse
 * the results of a query into a C++ struct.
 * Like the previous tutorial, given an employee ID,
 * it prints their full name.
 *
 * It uses Boost.Pfr for reflection, which requires C++20.
 * You can backport it to C++14 if you need by using Boost.Describe.
 *
 * This example uses the 'boost_mysql_examples' database, which you
 * can get by running db_setup.sql.
 */

#include <boost/mysql/any_address.hpp>
#include <boost/mysql/any_connection.hpp>
#include <boost/mysql/connect_params.hpp>
#include <boost/mysql/diagnostics.hpp>
#include <boost/mysql/pfr.hpp>
#include <boost/mysql/static_results.hpp>
#include <boost/mysql/with_params.hpp>

#include <boost/capy/ex/run_async.hpp>
#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/task.hpp>
#include <boost/corosio/io_context.hpp>

#include <cstdint>
#include <exception>
#include <iostream>
#include <string>

namespace mysql = boost::mysql;
namespace corosio = boost::corosio;
namespace capy = boost::capy;

//[tutorial_static_fn
void print_employee(std::string_view first_name, std::string_view last_name)
{
    std::cout << "Employee's name is: " << first_name << ' ' << last_name << std::endl;
}
//]

//[tutorial_static_struct
// Should contain a member for each field of interest present in our query.
// Declaration order doesn't need to match field order in the query.
// Field names should match the ones in our query
struct employee
{
    std::string first_name;
    std::string last_name;
};
//]

capy::task<> main_impl(
    std::string server_hostname,
    std::string username,
    std::string password,
    std::int64_t employee_id
)
{
    // Represents a connection to the MySQL server.
    // The connection will use the same executor as the coroutine
    mysql::any_connection conn(co_await capy::this_coro::executor);

    // The hostname, username, password and database to use.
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

    //[tutorial_static_execute
    // Using static_results will parse the result of our query
    // into instances of the employee type. Fields will be matched
    // by name, instead of by position.
    // pfr_by_name tells the library to use Boost.Pfr for reflection,
    // and to match fields by name.
    mysql::static_results<mysql::pfr_by_name<employee>> result;

    // Execute the query with the given parameters, performing the required
    // escaping to prevent SQL injection.
    if (auto [ec, diag] = co_await conn.execute(
            mysql::with_params("SELECT first_name, last_name FROM employee WHERE id = {}", employee_id),
            result
        );
        ec)
    {
        std::cerr << "Error executing query: " << ec << ": " << diag.server_message() << std::endl;
        exit(1);
    }
    //]

    //[tutorial_static_results
    // Did we find an employee with that ID?
    if (result.rows().empty())
    {
        std::cout << "Employee not found" << std::endl;
    }
    else
    {
        // Print the retrieved details
        const employee& emp = result.rows()[0];
        print_employee(emp.first_name, emp.last_name);
    }
    //]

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
        std::cerr << "Usage: " << argv[0] << " <username> <password> <server-hostname> <employee-id>\n";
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
    )(main_impl(argv[3], argv[1], argv[2], std::stoi(argv[4])));

    // Run until the coroutine completes
    ctx.run();
}

//]
