//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

//[example_tutorial_connection_pool

/**
 * This example demonstrates how to use connection_pool
 * to implement a server for a simple custom TCP-based protocol.
 *
 * The protocol can be used to retrieve the full name of an
 * employee, given their ID. It works as follows:
 *   - The client connects.
 *   - The client sends the employee ID, as a big-endian 64-bit signed int.
 *   - The server responds with a string containing the employee full name.
 *   - The connection is closed.
 *
 * This tutorial doesn't include proper error handling.
 * We will build it in the next one.
 *
 * It uses Boost.Pfr for reflection, which requires C++20.
 *
 * This example uses the 'boost_mysql_examples' database, which you
 * can get by running db_setup.sql.
 */

#include <boost/mysql/any_address.hpp>
#include <boost/mysql/connection_pool.hpp>
#include <boost/mysql/diagnostics.hpp>
#include <boost/mysql/pfr.hpp>
#include <boost/mysql/pool_params.hpp>
#include <boost/mysql/static_results.hpp>
#include <boost/mysql/with_params.hpp>

#include <boost/capy/buffers.hpp>
#include <boost/capy/ex/run_async.hpp>
#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/read.hpp>
#include <boost/capy/task.hpp>
#include <boost/capy/timeout.hpp>
#include <boost/capy/when_any.hpp>
#include <boost/capy/write.hpp>
#include <boost/corosio/endpoint.hpp>
#include <boost/corosio/io_context.hpp>
#include <boost/corosio/signal_set.hpp>
#include <boost/corosio/tcp_acceptor.hpp>
#include <boost/corosio/tcp_socket.hpp>
#include <boost/endian/conversion.hpp>

#include <csignal>
#include <cstdint>
#include <exception>
#include <iostream>
#include <string>

namespace mysql = boost::mysql;
namespace corosio = boost::corosio;
namespace capy = boost::capy;
using namespace std::chrono_literals;

// Should contain a member for each field of interest present in our query
struct employee
{
    std::string first_name;
    std::string last_name;
};

//[tutorial_connection_pool_db
// Encapsulates the database access logic.
// Given an employee_id, retrieves the employee details to be sent to the client.
capy::io_task<std::string> get_employee_details(mysql::connection_pool& pool, std::int64_t employee_id)
{
    //[tutorial_connection_pool_with_connection
    // Get a connection from the pool using with_connection.
    // This will wait until a healthy connection is ready to be used.
    // The connection is available inside the callback and is returned
    // to the pool when the callback completes.
    //]
    std::string response;
    auto [ec] = co_await pool.with_connection(
        [&](mysql::any_connection& conn) -> capy::task<mysql::with_connection_result> {
            //[tutorial_connection_pool_use
            // Use the connection normally to query the database.
            mysql::static_results<mysql::pfr_by_name<employee>> result;
            if (auto [ec, diag] = co_await conn.execute(
                    mysql::with_params(
                        "SELECT first_name, last_name FROM employee WHERE id = {}",
                        employee_id
                    ),
                    result
                );
                ec)
            {
                std::cerr << "Error executing query: " << ec << ": " << diag.server_message() << std::endl;
                response = "ERROR";
                co_return {};
            }
            //]

            // Compose the message to be sent back to the client
            if (result.rows().empty())
            {
                response = "NOT_FOUND";
                co_return {};
            }
            else
            {
                const auto& emp = result.rows()[0];
                response = emp.first_name + ' ' + emp.last_name;
                co_return {};
            }
        }
    );

    if (ec)
    {
        std::cerr << "Error getting connection: " << ec << std::endl;
        response = "ERROR";
    }

    // When the callback returns, the connection is returned
    // to the pool, so it can be re-used.
    co_return {{}, response};
}
//]

//[tutorial_connection_pool_session
capy::task<> handle_session(mysql::connection_pool& pool, corosio::tcp_socket sock)
{
    // Read the request from the client.
    // capy::read ensures that the 8-byte buffer is filled, handling partial reads.
    unsigned char message[8]{};
    auto [ec, n] = co_await capy::timeout(
        capy::read(sock, capy::mutable_buffer(message, sizeof(message))),
        30s
    );
    if (ec)
        co_return;

    // Parse the 64-bit big-endian int into a native int64_t
    std::int64_t employee_id = boost::endian::load_big_s64(message);

    // Invoke the database handling logic
    auto [ec2, response] = co_await capy::timeout(get_employee_details(pool, employee_id), 30s);
    static_cast<void>(ec2);

    // Write the response back to the client.
    // capy::write ensures that the entire message is written, handling partial writes
    (void)(co_await capy::timeout(
        capy::write(sock, capy::const_buffer(response.data(), response.size())),
        30s
    ));

    // Cleanly close the connection
    sock.shutdown(corosio::tcp_socket::shutdown_both);
}
//]

//[tutorial_connection_pool_listener
capy::task<> listener(mysql::connection_pool& pool, unsigned short port)
{
    // An object that accepts incoming TCP connections.
    // The convenience constructor opens, sets SO_REUSEADDR, binds and listens.
    corosio::tcp_acceptor acc(co_await capy::this_coro::executor, corosio::endpoint(port));
    std::cout << "Server listening at port " << acc.local_endpoint().port() << std::endl;

    // Start the accept loop
    while (true)
    {
        // Accept a new connection
        corosio::tcp_socket sock(co_await capy::this_coro::executor);
        auto [ec] = co_await acc.accept(sock);
        if (ec)
        {
            std::cerr << "Accept error: " << ec << std::endl;
            co_return;
        }

        // Launch a coroutine that runs our session logic.
        // We don't co_await this coroutine so we can listen
        // to new connections while the session is running.
        capy::run_async(co_await capy::this_coro::executor)(handle_session(pool, std::move(sock)));
    }
}
//]

capy::task<> main_impl(
    std::string server_hostname,
    std::string username,
    std::string password,
    unsigned short listener_port
)
{
    //[tutorial_connection_pool_create
    // pool_params contains configuration for the pool.
    // You must specify enough information to establish a connection,
    // including the server address and credentials.
    // You can configure a lot of other things, like pool limits
    mysql::pool_params params;
    params.server_address.emplace_host_and_port(std::move(server_hostname));
    params.username = std::move(username);
    params.password = std::move(password);
    params.database = "boost_mysql_examples";

    // Construct the pool.
    mysql::connection_pool pool(co_await capy::this_coro::executor, std::move(params));
    //]

    //[tutorial_connection_pool_run
    // You need to call run on the pool before doing anything useful with it.
    // run creates connections and keeps them healthy. It must be called
    // only once per pool.
    // We use when_any to run the pool and the listener concurrently.
    // When the listener finishes (e.g. due to a signal), the pool is cancelled.
    //]

    //[tutorial_connection_pool_signals
    // signal_set is an I/O object that allows waiting for signals
    corosio::signal_set signals((co_await capy::this_coro::executor).context(), SIGINT, SIGTERM);
    //]

    // Run the pool, the listener and the signal handler concurrently.
    // when_any cancels the remaining tasks when any one of them finishes.
    co_await capy::when_any(
        pool.run(),
        [&]() -> capy::io_task<> {
            co_await listener(pool, listener_port);
            co_return {};
        }(),
        [&]() -> capy::io_task<> {
            auto [ec, signum] = co_await signals.wait();
            std::cout << "Received signal " << signum << ", shutting down..." << std::endl;
            co_return {};
        }()
    );
    //]
}

int main(int argc, char** argv)
{
    if (argc != 5)
    {
        std::cerr << "Usage: " << argv[0] << " <username> <password> <server-hostname> <listener-port>\n";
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
    )(main_impl(argv[3], argv[1], argv[2], static_cast<unsigned short>(std::stoi(argv[4]))));

    // Run until all coroutines complete
    ctx.run();
}

//]
