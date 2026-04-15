//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

//[example_metadata

/**
 * This example shows how to obtain metadata from SQL queries,
 * including field and table names.
 *
 * This example uses the 'boost_mysql_examples' database, which you
 * can get by running db_setup.sql.
 */

#include <boost/mysql/any_address.hpp>
#include <boost/mysql/any_connection.hpp>
#include <boost/mysql/connect_params.hpp>
#include <boost/mysql/diagnostics.hpp>
#include <boost/mysql/metadata_mode.hpp>
#include <boost/mysql/results.hpp>

#include <boost/capy/ex/run_async.hpp>
#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/task.hpp>
#include <boost/corosio/io_context.hpp>

#include <cassert>
#include <exception>
#include <iostream>
#include <string>

namespace corosio = boost::corosio;
namespace capy = boost::capy;
namespace mysql = boost::mysql;

// The main coroutine
capy::task<> main_impl(std::string server_hostname, std::string username, std::string password)
{
    // Create a connection.
    // Will use the same executor as the coroutine.
    mysql::any_connection conn(co_await capy::this_coro::executor);

    // By default, string metadata (like column names) won't be retained.
    // This is for efficiency reasons. You can change this setting by calling
    // connection::set_meta_mode. It will affect any subsequent queries and statement executions.
    conn.set_meta_mode(mysql::metadata_mode::full);

    // The socket path, username, password and database to use.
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

    // Issue the query
    constexpr const char* sql = R"(
        SELECT comp.name AS company_name, emp.id AS employee_id
        FROM employee emp
        JOIN company comp ON (comp.id = emp.company_id)
    )";
    mysql::results result;
    if (auto [ec, diag] = co_await conn.execute(sql, result); ec)
    {
        std::cerr << "Error executing query: " << ec << ": " << diag.server_message() << std::endl;
        exit(1);
    }

    /**
     * results objects allow you to access metadata about the columns in the query
     * using the meta() function, which returns span-like object containing metadata objects
     * (one per column in the query, and in the same order as in the query).
     * You can retrieve the column name, type, number of decimals,
     * suggested display width, whether the column is part of a key...
     * These metadata objects are owned by the results object.
     */
    assert(result.meta().size() == 2);

    // <-
    // clang-format off
    // ->
    const mysql::metadata& company_name = result.meta()[0];
    assert(company_name.database() == "boost_mysql_examples");  // database name
    assert(company_name.table() == "comp");  // the alias we assigned to the table in the query
    assert(company_name.original_table() == "company");   // the original table name
    assert(company_name.column_name() == "company_name");  // the name of the column in the query
    assert(company_name.original_column_name() == "name");  // the name of the physical column in the table
    assert(company_name.type() == boost::mysql::column_type::varchar);  // we created the column as a VARCHAR
    assert(!company_name.is_primary_key());     // column is not a primary key
    assert(!company_name.is_auto_increment());  // column is not AUTO_INCREMENT
    assert(company_name.is_not_null());         // column may not be NULL

    const mysql::metadata& employee_id = result.meta()[1];
    assert(employee_id.database() == "boost_mysql_examples");  // database name
    assert(employee_id.table() == "emp");  // the alias we assigned to the table in the query
    assert(employee_id.original_table() == "employee");  // the original table name
    assert(employee_id.column_name() == "employee_id");   // the name of the column in the query
    assert(employee_id.original_column_name() == "id");  // the name of the physical column in the table
    assert(employee_id.type() == boost::mysql::column_type::int_);  // we created the column as INT
    assert(employee_id.is_primary_key()); // column is a primary key
    assert(employee_id.is_auto_increment()); // we declared the column as AUTO_INCREMENT
    assert(employee_id.is_not_null()); // column cannot be NULL
    // <-
    // clang-format on
    // avoid warnings in release mode
    static_cast<void>(company_name);
    static_cast<void>(employee_id);
    // ->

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
}

//]
