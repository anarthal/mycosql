//
// Copyright (c) 2019-2025 Ruben Perez Hidalgo (rubenperez038 at gmail dot com)
//
// Distributed under the Boost Software License, Version 1.0. (See accompanying
// file LICENSE_1_0.txt or copy at http://www.boost.org/LICENSE_1_0.txt)
//

#include <boost/mysql/metadata.hpp>
#include <boost/mysql/metadata_collection_view.hpp>

#include <boost/assert/source_location.hpp>
#include <boost/core/lightweight_test.hpp>

#include <iostream>

#include "test_integration/metadata_validator.hpp"

using namespace boost::mysql::test;

#define MYSQL_TEST_FLAG_GETTER_NAME_ENTRY(getter) {#getter, &boost::mysql::metadata::getter}

static struct flag_entry
{
    const char* name;
    meta_validator::flag_getter getter;
} flag_names[] = {
    MYSQL_TEST_FLAG_GETTER_NAME_ENTRY(is_not_null),
    MYSQL_TEST_FLAG_GETTER_NAME_ENTRY(is_primary_key),
    MYSQL_TEST_FLAG_GETTER_NAME_ENTRY(is_unique_key),
    MYSQL_TEST_FLAG_GETTER_NAME_ENTRY(is_multiple_key),
    MYSQL_TEST_FLAG_GETTER_NAME_ENTRY(is_unsigned),
    MYSQL_TEST_FLAG_GETTER_NAME_ENTRY(is_zerofill),
    MYSQL_TEST_FLAG_GETTER_NAME_ENTRY(is_auto_increment),
    MYSQL_TEST_FLAG_GETTER_NAME_ENTRY(has_no_default_value),
    MYSQL_TEST_FLAG_GETTER_NAME_ENTRY(is_set_to_now_on_update)
};

static bool contains(
    meta_validator::flag_getter flag,
    const std::vector<meta_validator::flag_getter>& flagvec
)
{
    return std::find(flagvec.begin(), flagvec.end(), flag) != flagvec.end();
}

void meta_validator::validate(const boost::mysql::metadata& value, boost::source_location loc) const
{
    // Fixed fields
    bool ok = true;
    ok &= BOOST_TEST_EQ(value.database(), "boost_mysql_integtests");
    ok &= BOOST_TEST_EQ(value.table(), table_);
    ok &= BOOST_TEST_EQ(value.original_table(), org_table_);
    ok &= BOOST_TEST_EQ(value.column_name(), field_);
    ok &= BOOST_TEST_EQ(value.original_column_name(), org_field_);
    ok &= BOOST_TEST_GT(value.column_length(), 0u);
    ok &= BOOST_TEST_EQ(value.type(), type_);
    ok &= BOOST_TEST_EQ(value.decimals(), decimals_);
    if (!ok)
        std::cerr << "  Called from " << loc << std::endl;

    // Flags
    std::vector<flag_entry> all_flags(std::begin(flag_names), std::end(flag_names));

    for (flag_getter true_flag : flags_)
    {
        auto it = std::find_if(all_flags.begin(), all_flags.end(), [true_flag](const flag_entry& entry) {
            return entry.getter == true_flag;
        });
        BOOST_TEST(it != all_flags.end());                   // no repeated flag
        BOOST_TEST_NOT(contains(true_flag, ignore_flags_));  // ignore flags cannot be set to true
        if (!BOOST_TEST((value.*true_flag)()))
            std::cerr << "  Offending flag is " << it->name << ", called from " << loc << std::endl;
        all_flags.erase(it);
    }

    for (const auto& entry : all_flags)
    {
        if (!contains(entry.getter, ignore_flags_))
        {
            if (!BOOST_TEST_NOT((value.*entry.getter)()))
                std::cerr << "  Offending flag is " << entry.name << ", called from " << loc << std::endl;
        }
    }
}

void boost::mysql::test::validate_meta(
    const metadata_collection_view& actual,
    const std::vector<meta_validator>& expected,
    boost::source_location loc
)
{
    BOOST_TEST_ALL_WITH(
        actual.begin(),
        actual.end(),
        expected.begin(),
        expected.end(),
        [loc](const metadata& m, const meta_validator& v) {
            v.validate(m, loc);
            return true;
        }
    );
}

void boost::mysql::test::validate_2fields_meta(
    metadata_collection_view fields,
    std::string_view table,
    boost::source_location loc
)
{
    validate_meta(
        fields,
        {meta_validator(std::string(table), "id", column_type::int_),
         meta_validator(std::string(table), "field_varchar", column_type::varchar)},
        loc
    );
}
