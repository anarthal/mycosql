#
# Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
#
# Distributed under the Boost Software License, Version 1.0. (See accompanying
# file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
#

# Utilities
add_library(boost_mysql_integ_common STATIC
    src/server_features.cpp
    src/metadata_validator.cpp
    src/utils.cpp
)
target_include_directories(boost_mysql_integ_common PUBLIC include)
target_link_libraries(boost_mysql_integ_common PUBLIC boost_mysql_testing)
boost_mysql_test_target_settings(boost_mysql_integ_common)

function(make_test cpp_name)
    message("Hola: ${cpp_name}")
    set(target_name "boost_mysql_test_${cpp_name}")
    add_executable(${target_name} "test/${cpp_name}.cpp")
    target_link_libraries(${target_name} PUBLIC boost_mysql_integ_common)
    boost_mysql_test_target_settings(${target_name})
    add_test(NAME ${target_name} COMMAND ${target_name})
endfunction()

make_test(execution_requests)
make_test(crud)
make_test(prepared_statements)
make_test(stored_procedures)
make_test(multi_queries)
make_test(character_set_tracking)
make_test(connection_id)
make_test(pipeline)
make_test(static_interface)
make_test(db_specific)

# add_executable(
#     boost_mysql_integrationtests

#     # Actual tests
#     test/spotchecks.cpp
#     test/handshake.cpp
#     test/static_interface.cpp
#     test/multi_function.cpp
#     test/reconnect.cpp
#     test/any_connection.cpp
#     test/connection_pool.cpp
#     test/db_specific.cpp
#     test/database_types.cpp

#     # Snippets
#     test/snippets/tutorials.cpp
#     test/snippets/overview.cpp
#     test/snippets/connection_establishment.cpp
#     test/snippets/text_queries.cpp
#     test/snippets/prepared_statements.cpp
#     test/snippets/dynamic_interface.cpp
#     test/snippets/static_interface.cpp
#     test/snippets/multi_resultset.cpp
#     test/snippets/multi_function.cpp
#     test/snippets/metadata.cpp
#     test/snippets/charsets.cpp
#     test/snippets/time_types.cpp
#     test/snippets/connection_pool.cpp
#     test/snippets/interfacing_sync_async.cpp
#     test/snippets/sql_formatting_advanced.cpp
#     test/snippets/sql_formatting_advanced_2.cpp
#     test/snippets/pipeline.cpp
#     test/snippets/templated_connection.cpp
# )
# target_include_directories(
#     boost_mysql_integrationtests
#     PRIVATE
#     include
# )
# target_link_libraries(
#     boost_mysql_integrationtests
#     PRIVATE
#     boost_mysql_testing
# )
# boost_mysql_test_target_settings(boost_mysql_integrationtests)
# if (${CMAKE_VERSION} VERSION_GREATER_EQUAL 3.16)
#     target_precompile_headers(
#         boost_mysql_integrationtests
#         PRIVATE
#         pch.hpp
#     )
# endif()

# add_test(
#     NAME boost_mysql_integrationtests
#     COMMAND boost_mysql_integrationtests
# )
