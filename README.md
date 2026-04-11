# MyCoSQL

MyCoSQL is a C++20 client for MySQL and MariaDB database servers.
It is based on the proposed Capy and Corosio, and is coroutines-only.

**Important**: not a Boost library yet. Might get proposed in the future!

Still in development, but usable. If you find any issues, or have any feedback,
please open an issue!

## Why another MySQL C++ client?

- Fully compatible with Capy/Corosio.
- Coroutines-native, optimized for these.
- Async, but thanks to coroutines as easy to use as if it were sync.
- Advanced features, like connection_pool.

## Example

TODO: place here the contents of a tutorial.

## Using the library

To use this library, you need:

- Boost (latest stable version).
- Capy/Corosio (TODO: add links).
- A C++20 capable compiler.
- OpenSSL.

The library is intended to be built within the Boost source tree.
TODO: instructions.

Consume it via CMake like if it was a Boost library:

```cmake
project(my_example LANGUAGES CXX)

find_package(boost_mycosql REQUIRED)

add_executable(main main.cpp)
target_link_libraries(main PRIVATE Boost::mycosql)
```

<!--
TODO: recover this when we add CI
## Tested with

MyCoSQL has been tested with the following compilers:

- gcc 5 to 15.
- clang 4 to 20.
- msvc 14.1, 14.2 and 14.3.

And with the following databases:

- MySQL v5.7.41.
- MySQL v8.4.1.
- MariaDB v11.4.2. -->

## Features

- Text queries (execution of text SQL queries and data retrieval).
  MySQL refers to this as the "text protocol", as all information is passed using text
  (as opposed to prepared statements, see below).
- Prepared statements. MySQL refers to this as the "binary protocol", as the result
  of executing a prepared statement is sent in binary format rather than in text.
- Stored procedures.
- Authentication methods (authentication plugins): mysql_native_password and
  caching_sha2_password. These are the default methods in MySQL 5/MariaDB and MySQL 8,
  respectively.
- Encrypted connections (TLS).
- TCP and UNIX socket transports.
- Connection pools.
- Friendly client-side generated SQL.
- Pipelines.
