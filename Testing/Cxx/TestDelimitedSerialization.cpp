// SPDX-FileCopyrightText: Copyright (c) 2024 XSigma
// SPDX-License-Identifier: MIT

#include <gmock/gmock.h>
#include <map>
#include <optional>
#include <utility>
#include <variant>

#include "TestSupport.h"

namespace delimited_test
{
struct Leg
{
    std::string           currency;
    std::optional<double> spread;
    bool                  operator==(const Leg&) const = default;

private:
    void initialize() {}
    SERIALIZATION_MACRO(Leg, currency, spread);
};
struct Trade
{
    int                        id = 0;
    std::optional<std::string> note;
    std::optional<Leg>         leg;
    std::vector<int>           fixings;
    bool                       active                         = false;
    bool                       operator==(const Trade&) const = default;

private:
    void initialize() {}
    SERIALIZATION_MACRO(Trade, id, note, leg, fixings, active);
};
struct Versioned
{
    int  value                              = 0;
    bool operator==(const Versioned&) const = default;

private:
    void initialize() {}
    SERIALIZATION_MACRO(Versioned, value);
};
struct Shadowed : Versioned
{
    int value = 0;

private:
    void initialize() {}
    SERIALIZATION_MACRO_DERIVED(Shadowed, Versioned, value);
};
}  // namespace delimited_test
namespace serialization
{
template <> struct record_info<delimited_test::Versioned>
{
    static constexpr std::string_view type_id = "versioned";
    static constexpr std::uint32_t    version = 3;
};
}  // namespace serialization

namespace
{
using namespace delimited_test;
using serialization::error_code;
using serialization::adapters::delimited_format;
using serialization::adapters::delimited_reader;
using serialization::adapters::delimited_table;
using serialization::adapters::delimited_writer;
using test_support::expect_error;

template <class T> std::string save(const T& value, delimited_format format = delimited_format::csv)
{
    delimited_table           table;
    delimited_writer          writer(table);
    serialization::serializer codec;
    codec.save(writer, value);
    std::ostringstream out;
    serialization::adapters::write_delimited(out, table, format);
    return out.str();
}
delimited_table parse(const std::string& text, delimited_format format = delimited_format::csv)
{
    std::istringstream in(text);
    return serialization::adapters::read_delimited(in, format);
}
template <class T> T load(const std::string& text, delimited_format format = delimited_format::csv)
{
    const auto                table = parse(text, format);
    delimited_reader          reader(table);
    serialization::serializer codec;
    T                         value{};
    codec.load(reader, value);
    return value;
}
template <class T> void check(const T& value)
{
    EXPECT_EQ(load<T>(save(value)), value) << save(value);
}

std::vector<Trade> trades()
{
    std::vector<Trade> value(3);
    value[0].id      = 1;
    value[0].active  = true;
    value[1].id      = 2;
    value[1].note    = "a,b \"c\"";
    value[1].leg     = Leg{{"EUR"}, {0.25}};
    value[1].fixings = {7, 8};
    value[2].id      = 3;
    value[2].note    = "";
    value[2].leg     = Leg{{"USD"}, {}};
    value[2].fixings = {9, 10, 11};
    return value;
}

TEST(DelimitedProtocol, DirectionsAreSeparate)
{
    static_assert(serialization::OutputArchive<delimited_writer>);
    static_assert(!serialization::InputArchive<delimited_writer>);
    static_assert(serialization::InputArchive<delimited_reader>);
    static_assert(!serialization::OutputArchive<delimited_reader>);
}
TEST(DelimitedProtocol, RecordsBecomeRowsWithNestedColumns)
{
    const std::string csv = "id,note,leg.currency,leg.spread,fixings.0,fixings.1,fixings.2,active\n"
                            "1,,,,,,,true\n"
                            "2,\"a,b \"\"c\"\"\",EUR,0.25,7,8,,false\n"
                            "3,\"\",USD,,9,10,11,false\n";
    EXPECT_EQ(save(trades()), csv);
    EXPECT_EQ(load<std::vector<Trade>>(csv), trades());
}
TEST(DelimitedProtocol, TsvOnlyQuotesWhatTabsRequire)
{
    const std::vector<std::string> value{"a,b", "a\tb", "line\nbreak"};
    const std::string              tsv = "$value\na,b\n\"a\tb\"\n\"line\nbreak\"\n";
    EXPECT_EQ(save(value, delimited_format::tsv), tsv);
    EXPECT_EQ(load<std::vector<std::string>>(tsv, delimited_format::tsv), value);
}
TEST(DelimitedProtocol, AcceptsFilesFromOtherPrograms)
{
    // Byte order mark, CRLF, reordered and unknown columns, a blank line, no final newline.
    const auto loaded = load<std::vector<test_support::Record>>(
        "\xEF\xBB\xBFtext_,extra,number_\r\nfirst,x,1\r\n\r\n,y,2");
    EXPECT_EQ(loaded,
        (std::vector<test_support::Record>{
            test_support::Record{1, "first"}, test_support::Record{2, ""}}));
    EXPECT_EQ(parse("a\n5\" pipe\n").rows[0][0], "5\" pipe");
    EXPECT_TRUE(load<std::vector<Trade>>("").empty());
    EXPECT_TRUE(load<std::vector<Trade>>("id,note\n").empty());
}
TEST(DelimitedProtocol, NullsAreDistinctFromEmptyStrings)
{
    check(std::vector<std::optional<std::string>>{{}, "", "x"});
    check(std::vector<std::optional<std::string>>{{}, {}});
    check(std::optional<std::string>{""});
    check(std::vector<std::vector<std::optional<int>>>{{{}, 1}, {2}, {}});
}
TEST(DelimitedProtocol, VariantsMayChangeShapeBetweenRows)
{
    using shape = std::variant<std::optional<int>, int, Leg, std::vector<int>>;
    check(std::vector<shape>{
        std::optional<int>{}, Leg{{"EUR"}, {1.5}}, 4, std::vector<int>{5, 6}, Leg{{"USD"}, {}}});
    check(std::map<std::string, shape>{{"a", 1}, {"b", std::vector<int>{}}});
}
TEST(DelimitedProtocol, TypeAndVersionAreCheckedWhenDeclared)
{
    Versioned value;
    value.value = 5;
    EXPECT_EQ(save(value), "$type,$version,value\nversioned,3,5\n");
    check(value);
    expect_error(error_code::unsupported_version,
        [] { load<Versioned>("$type,$version,value\nversioned,2,5\n"); });
    expect_error(
        error_code::unknown_type, [] { load<Versioned>("$type,$version,value\nother,3,5\n"); });
}
TEST(DelimitedProtocol, SavingAgainReplacesTheTable)
{
    delimited_table           table;
    delimited_writer          writer(table);
    serialization::serializer codec;
    codec.save(writer, trades());
    codec.save(writer, std::vector<int>{1, 2});
    EXPECT_EQ(table, (delimited_table{{"$value"}, {{"1"}, {"2"}}}));
}
TEST(DelimitedProtocol, RejectsValuesThatWouldNotReadBack)
{
    expect_error(
        error_code::invalid_value, [] { save(std::optional<std::optional<int>>{std::in_place}); });
    expect_error(
        error_code::invalid_value, [] { save(std::optional<std::vector<int>>{std::in_place}); });
    expect_error(error_code::invalid_value,
        [] { save(std::vector<std::vector<std::optional<int>>>{{1, std::nullopt}}); });
    // Base and derived members with one name would overwrite each other.
    expect_error(error_code::invalid_value, [] { save(Shadowed{}); });
}
TEST(DelimitedProtocol, CellErrorsHaveCodesAndPaths)
{
    EXPECT_THAT([] { load<std::vector<test_support::Record>>("number_,text_\n1,a\n2x,b\n"); },
        testing::Throws<serialization::serialization_error>(testing::AllOf(
            testing::Property(&serialization::serialization_error::code, error_code::invalid_value),
            testing::Property(&serialization::serialization_error::path, "$[1].number_"))));
    using records = std::vector<test_support::Record>;
    expect_error(error_code::missing_field, [] { load<records>("number_,text_\n,a\n"); });
    expect_error(error_code::missing_field, [] { load<records>("text_\na\n"); });
    expect_error(error_code::invalid_value, [] { load<std::vector<bool>>("$value\nyes\n"); });
    expect_error(error_code::invalid_value,
        [] { load<std::vector<Trade>>("id,note,leg,fixings,active\n1,,,5,true\n"); });
    expect_error(
        error_code::size_mismatch, [] { load<test_support::Record>("number_,text_\n1,a\n2,b\n"); });
}
TEST(DelimitedProtocol, RejectsMalformedText)
{
    expect_error(error_code::truncated_input, [] { parse("a\n\"open"); });
    expect_error(error_code::invalid_value, [] { parse("a\n\"b\"c\n"); });
    expect_error(error_code::invalid_value, [] { parse("a\rb\n"); });
    expect_error(error_code::invalid_value, [] { parse("a,a\n1,2\n"); });
    expect_error(error_code::size_mismatch, [] { parse("a,b\n1\n"); });
    expect_error(error_code::size_mismatch, [] { parse("a,b\n1,2,3\n"); });
    expect_error(error_code::invalid_value,
        []
        {
            std::istringstream unreadable;
            unreadable.setstate(std::ios::failbit);
            serialization::adapters::read_delimited(unreadable, delimited_format::csv);
        });
}
}  // namespace

namespace
{
struct Payment
{
    std::shared_ptr<std::string> rule;
    int                          frequency{};
};
struct Schedule
{
    Payment               payment;
    bool                  initialized = false;
    void                  initialize() { initialized = true; }
    static constexpr auto properties()
    {
        using namespace serialization;
        return std::make_tuple(field<&Schedule::payment, &Payment::frequency>("Frequency"),
            field<&Schedule::payment, &Payment::rule>(
                "Rule", nullable<std::shared_ptr<std::string>>{}));
    }
};

TEST(TypedFiles, FlatMemberPathsAndStrictColumns)
{
    using namespace serialization;
    std::istringstream input("Rule,Frequency\n,1\nNONE,2\n");
    const table_policy policy{"Schedule", false, true};
    const auto         loaded = read_csv<std::vector<Schedule>>(input, policy);
    ASSERT_EQ(loaded.size(), 2u);
    EXPECT_TRUE(loaded.front().initialized);
    EXPECT_FALSE(loaded.front().payment.rule);
    ASSERT_TRUE(loaded.back().payment.rule);
    EXPECT_EQ(*loaded.back().payment.rule, "NONE");
    std::ostringstream written;
    write_csv(written, loaded, policy);
    EXPECT_EQ(written.str(), "Frequency,Rule\n1,\n2,NONE\n");
    for (const auto* bad : {"Frequency,Rule,Extra\n1,,x\n", "Frequency\n1\n", "Frequency,Rule\n"})
    {
        std::istringstream in(bad);
        EXPECT_THROW(
            read_csv<std::vector<Schedule>>(in, policy), serialization::serialization_error);
    }
}
TEST(TypedFiles, FiltersBeforeDecodingOtherColumns)
{
    using namespace serialization;
    using Rows                       = std::vector<Schedule>;
    const std::filesystem::path path = "filtered-schedules.csv";
    std::istringstream          input("Frequency,Rule\ninvalid,other\n2,wanted\n");
    write_csv(path, read_csv<adapters::delimited_table>(input));
    const auto wanted = [](std::string_view key) { return key == "wanted"; };
    const auto rows   = read_csv<Rows>(path, "Rule", wanted);
    ASSERT_EQ(rows.size(), 1u);
    EXPECT_EQ(rows.front().payment.frequency, 2);
    EXPECT_THROW(read_csv<Rows>(path, "Unknown", wanted), serialization::serialization_error);
    std::istringstream missing("Frequency,Rule\n1,\n");
    write_csv(path, read_csv<adapters::delimited_table>(missing));
    EXPECT_THROW(read_csv<Rows>(path, "Rule", wanted), serialization::serialization_error);
    std::filesystem::remove(path);
}

TEST(TypedFiles, RawTablesAndNamedFields)
{
    using namespace serialization;
    std::istringstream input("Frequency,Rule\n1,\n2,\"\"\n");
    const auto         table = read_csv<adapters::delimited_table>(input);
    std::ostringstream output;
    write_csv(output, table);
    EXPECT_EQ(output.str(), input.str());
    EXPECT_THROW(write_csv_rows<Schedule>({}, {{{"Frequency", "1"}, {"Bad", "2"}}}, true),
        serialization::serialization_error);
    std::ostringstream empty;
    EXPECT_THROW(write_csv(empty, std::vector<Schedule>{}, {"Schedule", false, true}),
        serialization::serialization_error);
    EXPECT_TRUE(empty.str().empty());
}

TEST(TypedFiles, EveryFormatRoundTripsRecords)
{
    using namespace serialization;
    const auto value = trades();
    using Records    = std::vector<Trade>;
    {
        std::stringstream stream;
        write_csv(stream, value);
        EXPECT_EQ(read_csv<Records>(stream), value);
    }
    {
        std::stringstream stream;
        write_tsv(stream, value);
        EXPECT_EQ(read_tsv<Records>(stream), value);
    }
    {
        std::stringstream stream;
        write_json(stream, value);
        EXPECT_EQ(read_json<Records>(stream), value);
    }
    {
        std::stringstream stream;
        write_xml(stream, value);
        EXPECT_EQ(read_xml<Records>(stream), value);
    }
    {
        std::stringstream stream;
        write_binary(stream, value);
        EXPECT_EQ(read_binary<Records>(stream), value);
    }
    std::stringstream binary;
    write_binary(binary, value);
    binary << "garbage";
    EXPECT_THROW(read_binary<Records>(binary), serialization_error);
    EXPECT_THROW(read_csv<Records>(std::filesystem::path{}), serialization_error);
    std::istringstream malformed("<value/><value/>");
    EXPECT_THROW(read_xml<Records>(malformed), serialization_error);
}
}  // namespace
