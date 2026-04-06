//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/any_connection.hpp>
#include <boost/mysql/client_errc.hpp>
#include <boost/mysql/common_server_errc.hpp>
#include <boost/mysql/connect_params.hpp>
#include <boost/mysql/error_code.hpp>
#include <boost/mysql/results.hpp>
#include <boost/mysql/ssl_mode.hpp>

#include <boost/asio/ssl/context.hpp>
#include <boost/asio/ssl/host_name_verification.hpp>
#include <boost/asio/ssl/verify_mode.hpp>
#include <boost/assert/source_location.hpp>
#include <boost/capy/ex/this_coro.hpp>
#include <boost/capy/task.hpp>
#include <boost/core/lightweight_test.hpp>

#include <iostream>
#include <string>
#include <vector>

#include "test_common/assert_range_equals.hpp"
#include "test_common/create_basic.hpp"
#include "test_common/create_diagnostics.hpp"
#include "test_common/printing.hpp"
#include "test_common/run_coro.hpp"
#include "test_common/validate_io_result.hpp"
#include "test_common/validate_string_contains.hpp"
#include "test_integration/any_connection_fixture.hpp"
#include "test_integration/connect_params_builder.hpp"
#include "test_integration/server_ca.hpp"
#include "test_integration/server_features.hpp"

using namespace boost::mysql;
using namespace boost::mysql::test;
namespace asio = boost::asio;
namespace capy = boost::capy;

namespace {

// Check whether the connection is using SSL or not
capy::task<void> check_ssl(
    any_connection& conn,
    bool expected,
    boost::source_location loc = BOOST_CURRENT_LOCATION
)
{
    // Check that the client thinks it's using SSL
    if (!BOOST_TEST_EQ(conn.uses_ssl(), expected))
        std::cerr << "  Called from " << loc << std::endl;

    // Check that the server is using SSL
    results r;
    validate_ok(co_await conn.execute("SHOW STATUS LIKE 'ssl_version'", r), loc);
    bool server_tls = r.rows().at(0).at(1).as_string().starts_with("TLS");
    if (!BOOST_TEST_EQ(server_tls, expected))
        std::cerr << "  Called from " << loc << std::endl;
}

struct transport_test_case
{
    std::string_view name;
    connect_params params;
    bool expect_ssl;
};

std::vector<transport_test_case> make_all_transports()
{
    std::vector<transport_test_case> res{
        {"tcp",     connect_params_builder().ssl(ssl_mode::disable).build(), false},
        {"tcp_ssl", connect_params_builder().ssl(ssl_mode::require).build(), true },
    };

    // TODO
    // if (get_server_features().unix_sockets)
    // {
    //     res.push_back({"unix", connect_params_builder().set_unix().build(), false});
    // }

    return res;
}

// mysql_native_password

constexpr const char* mnp_regular_user = "mysqlnp_user";
constexpr const char* mnp_regular_passwd = "mysqlnp_password";
constexpr const char* mnp_empty_user = "mysqlnp_empty_password_user";

capy::task<void> test_mnp_regular_password()
{
    auto transports = make_all_transports();
    for (const auto& tc : transports)
    {
        std::cerr << "Running test case mnp_regular_password: " << tc.name << std::endl;

        any_connection conn{co_await capy::this_coro::executor};
        connect_params params = tc.params;
        params.username = mnp_regular_user;
        params.password = mnp_regular_passwd;
        validate_ok(co_await conn.connect(params));
        co_await check_ssl(conn, tc.expect_ssl);
    }
}

capy::task<void> test_mnp_empty_password()
{
    auto transports = make_all_transports();
    for (const auto& tc : transports)
    {
        std::cerr << "Running test case mnp_empty_password: " << tc.name << std::endl;

        any_connection conn{co_await capy::this_coro::executor};
        connect_params params = tc.params;
        params.username = mnp_empty_user;
        params.password = "";
        validate_ok(co_await conn.connect(params));
        co_await check_ssl(conn, tc.expect_ssl);
    }
}

capy::task<void> test_mnp_bad_password()
{
    auto transports = make_all_transports();
    for (const auto& tc : transports)
    {
        std::cerr << "Running test case mnp_bad_password: " << tc.name << std::endl;

        any_connection conn{co_await capy::this_coro::executor};
        connect_params params = tc.params;
        params.username = mnp_regular_user;
        params.password = "bad_password";

        auto [ec, diag] = co_await conn.connect(params);
        BOOST_TEST_EQ(ec, error_code(common_server_errc::er_access_denied_error));
        validate_string_contains(diag.server_message(), {"access denied", mnp_regular_user});
    }
}

// caching_sha2_password
// https://dev.mysql.com/doc/refman/8.4/en/caching-sha2-pluggable-authentication.html
// The plugin has a server-wide cache that influences the message exchange.
// We acquire a named lock to avoid race conditions with other test runs
// (which happens in b2 builds).

constexpr const char* csha2_regular_user = "csha2p_user";
constexpr const char* csha2_regular_passwd = "csha2p_password";
constexpr const char* csha2_empty_user = "csha2p_empty_password_user";

capy::task<void> acquire_sha256_lock(
    any_connection& lock_conn,
    boost::source_location loc = BOOST_CURRENT_LOCATION
)
{
    // Connect
    validate_ok(co_await lock_conn.connect(connect_params_builder().credentials("root", "").build()), loc);

    // Acquire the lock, using a long timeout
    results r;
    validate_ok(co_await lock_conn.execute("CALL get_lock_checked('sha256_cache', 3600)", r), loc);

    // The lock is released when lock_conn is closed/destroyed
}

capy::task<void> load_sha256_cache(
    std::string user,
    std::string password,
    boost::source_location loc = BOOST_CURRENT_LOCATION
)
{
    // Connecting as the given user loads the cache
    any_connection conn{co_await capy::this_coro::executor};
    validate_ok(
        co_await conn.connect(
            connect_params_builder().credentials(std::move(user), std::move(password)).build()
        ),
        loc
    );
}

capy::task<void> clear_sha256_cache(boost::source_location loc = BOOST_CURRENT_LOCATION)
{
    // Issuing a FLUSH PRIVILEGES clears the cache
    any_connection conn{co_await capy::this_coro::executor};
    validate_ok(co_await conn.connect(connect_params_builder().credentials("root", "").build()), loc);
    results r;
    validate_ok(co_await conn.execute("FLUSH PRIVILEGES", r), loc);
}

capy::task<void> test_csha2_cache_hit()
{
    auto transports = make_all_transports();
    for (const auto& tc : transports)
    {
        std::cerr << "Running test case csha2_cache_hit: " << tc.name << std::endl;

        any_connection conn{co_await capy::this_coro::executor};
        connect_params params = tc.params;
        params.username = csha2_regular_user;
        params.password = csha2_regular_passwd;
        co_await load_sha256_cache(csha2_regular_user, csha2_regular_passwd);

        validate_ok(co_await conn.connect(params));
        co_await check_ssl(conn, tc.expect_ssl);
    }
}

capy::task<void> test_csha2_cache_miss()
{
    auto transports = make_all_transports();
    for (const auto& tc : transports)
    {
        std::cerr << "  csha2_cache_miss: " << tc.name << std::endl;

        any_connection conn{co_await capy::this_coro::executor};
        connect_params params = tc.params;
        params.username = csha2_regular_user;
        params.password = csha2_regular_passwd;
        co_await clear_sha256_cache();

        validate_ok(co_await conn.connect(params));
        co_await check_ssl(conn, tc.expect_ssl);
    }
}

// The protocol behaves differently with empty passwords
capy::task<void> test_csha2_empty_password_cache_hit()
{
    auto transports = make_all_transports();
    for (const auto& tc : transports)
    {
        std::cerr << "Running test case csha2_empty_password_cache_hit: " << tc.name << std::endl;

        any_connection conn{co_await capy::this_coro::executor};
        connect_params params = tc.params;
        params.username = csha2_empty_user;
        params.password = "";
        co_await load_sha256_cache(csha2_empty_user, "");

        validate_ok(co_await conn.connect(params));
        co_await check_ssl(conn, tc.expect_ssl);
    }
}

capy::task<void> test_csha2_empty_password_cache_miss()
{
    auto transports = make_all_transports();
    for (const auto& tc : transports)
    {
        std::cerr << "Running test case csha2_empty_password_cache_miss: " << tc.name << std::endl;

        any_connection conn{co_await capy::this_coro::executor};
        connect_params params = tc.params;
        params.username = csha2_empty_user;
        params.password = "";
        co_await clear_sha256_cache();

        validate_ok(co_await conn.connect(params));
        co_await check_ssl(conn, tc.expect_ssl);
    }
}

// Passwords longer than the scramble work correctly.
// This is only relevant for cache misses over insecure channels.
capy::task<void> test_csha2_long_password_cache_miss()
{
    any_connection conn{co_await capy::this_coro::executor};
    auto params = connect_params_builder()
                      .ssl(ssl_mode::disable)
                      .credentials("csha2p_long_password_user", "1234567890abcdefghijklmnopqrstuvwxyz")
                      .build();
    co_await clear_sha256_cache();
    validate_ok(co_await conn.connect(params));
}

capy::task<void> test_csha2_bad_password_cache_hit()
{
    any_connection conn{co_await capy::this_coro::executor};
    auto params = connect_params_builder()
                      .ssl(ssl_mode::disable)
                      .credentials(csha2_regular_user, "bad_password")
                      .build();
    co_await load_sha256_cache(csha2_regular_user, csha2_regular_passwd);
    auto [ec, diag] = co_await conn.connect(params);
    BOOST_TEST_EQ(ec, error_code(common_server_errc::er_access_denied_error));
    validate_string_contains(diag.server_message(), {"access denied", csha2_regular_user});
}

capy::task<void> test_csha2_bad_password_cache_miss()
{
    any_connection conn{co_await capy::this_coro::executor};
    auto params = connect_params_builder()
                      .ssl(ssl_mode::disable)
                      .credentials(csha2_regular_user, "bad_password")
                      .build();
    co_await clear_sha256_cache();
    auto [ec, diag] = co_await conn.connect(params);
    BOOST_TEST_EQ(ec, error_code(common_server_errc::er_access_denied_error));
    validate_string_contains(diag.server_message(), {"access denied", csha2_regular_user});
}

// Spotcheck: an invalid DB error after a cache miss works
capy::task<void> test_csha2_bad_db_cache_miss()
{
    any_connection conn{co_await capy::this_coro::executor};
    auto params = connect_params_builder()
                      .ssl(ssl_mode::disable)
                      .credentials(csha2_regular_user, csha2_regular_passwd)
                      .database("bad_db")
                      .build();
    co_await clear_sha256_cache();
    validate_err(
        co_await conn.connect(params),
        common_server_errc::er_dbaccess_denied_error,
        create_server_diag("Access denied for user 'csha2p_user'@'%' to database 'bad_db'")
    );
}

// Spotcheck: an invalid DB error after a cache hit works
capy::task<void> test_csha2_bad_db_cache_hit()
{
    any_connection conn{co_await capy::this_coro::executor};
    auto params = connect_params_builder()
                      .ssl(ssl_mode::disable)
                      .credentials(csha2_regular_user, csha2_regular_passwd)
                      .database("bad_db")
                      .build();
    co_await load_sha256_cache(csha2_regular_user, csha2_regular_passwd);
    validate_err(
        co_await conn.connect(params),
        common_server_errc::er_dbaccess_denied_error,
        create_server_diag("Access denied for user 'csha2p_user'@'%' to database 'bad_db'")
    );
}

// TODO
// // SSL certificate validation
// // This also tests that we can pass a custom ssl::context to connections
// BOOST_AUTO_TEST_SUITE(ssl_certificate_validation)

// BOOST_AUTO_TEST_CASE(certificate_valid)
// {
//     // Setup
//     asio::ssl::context ssl_ctx(asio::ssl::context::tls_client);
//     ssl_ctx.set_verify_mode(boost::asio::ssl::verify_peer);
//     ssl_ctx.add_certificate_authority(boost::asio::buffer(CA_PEM));
//     any_connection_fixture fix(ssl_ctx);

//     // Connect works
//     fix.conn.async_connect(connect_params_builder().ssl(ssl_mode::require).build(), as_netresult)
//         .validate_no_error();
//     check_ssl(fix.conn, true);
// }

// BOOST_AUTO_TEST_CASE(certificate_invalid)
// {
//     // Setup
//     asio::ssl::context ssl_ctx(asio::ssl::context::tls_client);
//     ssl_ctx.set_verify_mode(boost::asio::ssl::verify_peer);
//     any_connection_fixture fix(ssl_ctx);

//     // Connect fails
//     auto err = fix.conn.async_connect(connect_params_builder().ssl(ssl_mode::require).build(),
//     as_netresult)
//                    .run()
//                    .err;
//     BOOST_TEST(err.message().find("certificate verify failed") != std::string::npos);
// }

// BOOST_AUTO_TEST_CASE(custom_certificate_verification_success)
// {
//     // Setup
//     asio::ssl::context ssl_ctx(asio::ssl::context::tls_client);
//     ssl_ctx.set_verify_mode(boost::asio::ssl::verify_peer);
//     ssl_ctx.add_certificate_authority(boost::asio::buffer(CA_PEM));
//     ssl_ctx.set_verify_callback(boost::asio::ssl::host_name_verification("mysql"));
//     any_connection_fixture fix(ssl_ctx);

//     // Connect succeeds
//     fix.conn.async_connect(connect_params_builder().ssl(ssl_mode::require).build(), as_netresult)
//         .validate_no_error();
//     check_ssl(fix.conn, true);
// }

// BOOST_AUTO_TEST_CASE(custom_certificate_verification_error)
// {
//     // Setup
//     asio::ssl::context ssl_ctx(asio::ssl::context::tls_client);
//     ssl_ctx.set_verify_mode(boost::asio::ssl::verify_peer);
//     ssl_ctx.add_certificate_authority(boost::asio::buffer(CA_PEM));
//     ssl_ctx.set_verify_callback(boost::asio::ssl::host_name_verification("host.name"));
//     any_connection_fixture fix(ssl_ctx);

//     // Connect fails
//     auto err = fix.conn.async_connect(connect_params_builder().ssl(ssl_mode::require).build(),
//     as_netresult)
//                    .run()
//                    .err;
//     BOOST_TEST(err.message().find("certificate verify failed") != std::string::npos);
// }

// SSL mode
// All our CI servers support SSL, so enable should behave like required
capy::task<void> test_ssl_mode_enable()
{
    any_connection conn{co_await capy::this_coro::executor};
    auto params = connect_params_builder().ssl(ssl_mode::enable).build();
    validate_ok(co_await conn.connect(params));
    co_await check_ssl(conn, true);
}

// Other handshake tests

capy::task<void> test_no_database()
{
    any_connection conn{co_await capy::this_coro::executor};
    validate_ok(co_await conn.connect(connect_params_builder().database("").build()));

    // No database selected
    results r;
    validate_ok(co_await conn.execute("SELECT DATABASE()", r));
    BOOST_MYSQL_TEST_RANGE_EQ(r.rows(), makerows(1, nullptr));
}

capy::task<void> test_bad_database()
{
    any_connection conn{co_await capy::this_coro::executor};
    validate_err(
        co_await conn.connect(connect_params_builder().database("bad_db").build()),
        common_server_errc::er_dbaccess_denied_error,
        create_server_diag("Access denied for user 'integ_user'@'%' to database 'bad_db'")
    );
}

capy::task<void> test_unknown_auth_plugin()
{
    // Note: sha256_password is not supported, so it's an unknown plugin to us
    any_connection conn{co_await capy::this_coro::executor};
    auto params = connect_params_builder()
                      .ssl(ssl_mode::require)
                      .credentials("sha2p_user", "sha2p_password")
                      .build();
    validate_err(co_await conn.connect(params), client_errc::unknown_auth_plugin);
}

capy::task<void> test_bad_user()
{
    // unreliable without SSL. If the default plugin requires SSL
    // (like SHA256), this would fail with 'ssl required'
    any_connection conn{co_await capy::this_coro::executor};
    auto params = connect_params_builder()
                      .ssl(ssl_mode::require)
                      .credentials("non_existing_user", "bad_password")
                      .build();
    auto res = co_await conn.connect(params);
    BOOST_TEST(
        (res.ec.category() == get_common_server_category() || res.ec.category() == get_client_category())
    );
    BOOST_TEST(res.ec);  // may be access denied or unknown auth plugin
}

}  // namespace

int main()
{
    const auto features = get_server_features();

    // mysql_native_password
    if (features.mnp)
    {
        run_coro(test_mnp_regular_password());
        run_coro(test_mnp_empty_password());
        run_coro(test_mnp_bad_password());
    }
    else
    {
        std::cerr << "Skipping mysql_native_password tests (not supported)" << std::endl;
    }

    // caching_sha2_password
    if (features.sha256)
    {
        // Acquire a named lock to avoid race conditions with other test runs
        // The lock is held for the duration of the csha2 tests
        // We don't use run_coro here because lock_conn must stay alive
        run_coro([&]() -> capy::task<void> {
            any_connection lock_conn{co_await capy::this_coro::executor};
            co_await acquire_sha256_lock(lock_conn);

            co_await test_csha2_cache_hit();
            co_await test_csha2_cache_miss();
            co_await test_csha2_empty_password_cache_hit();
            co_await test_csha2_empty_password_cache_miss();
            co_await test_csha2_long_password_cache_miss();
            co_await test_csha2_bad_password_cache_hit();
            co_await test_csha2_bad_password_cache_miss();
            co_await test_csha2_bad_db_cache_miss();
            co_await test_csha2_bad_db_cache_hit();
        }());
    }
    else
    {
        std::cerr << "Skipping caching_sha2_password tests (not supported)" << std::endl;
    }

    // // SSL certificate validation
    // run_coro(test_ssl_certificate_valid());
    // run_coro(test_ssl_certificate_invalid());
    // run_coro(test_ssl_custom_verification_success());
    // run_coro(test_ssl_custom_verification_error());

    // SSL mode
    run_coro(test_ssl_mode_enable());

    // Other
    run_coro(test_no_database());
    run_coro(test_bad_database());

    if (features.sha256)
        run_coro(test_unknown_auth_plugin());
    else
        std::cerr << "Skipping test_unknown_auth_plugin (sha256 not supported)" << std::endl;

    run_coro(test_bad_user());

    return boost::report_errors();
}
