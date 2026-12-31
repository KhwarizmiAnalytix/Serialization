// SPDX-FileCopyrightText: Copyright (c) 2024 XSigma
// SPDX-License-Identifier: MIT

#include <gmock/gmock.h>
#include <iterator>
#include <string>
#include <string_view>

#include "TestSupport.h"

namespace
{
using serialization::error_code;
using serialization::adapters::read_xml;
using serialization::adapters::xml_element;

void expect_rejected(
    std::string_view text, std::string_view message, error_code code = error_code::invalid_value)
{
    using serialization::serialization_error;
    EXPECT_THAT([&] { (void)read_xml(text); },
        testing::Throws<serialization_error>(
            testing::AllOf(testing::Property(&serialization_error::code, code),
                testing::Property(
                    &serialization_error::message, testing::HasSubstr(std::string(message))))))
        << text.substr(0, 80);
}

std::string nested(int levels)
{
    std::string text;
    for (int i = 0; i < levels; ++i)
    {
        text.insert(0, "<a>").append("</a>");
    }
    return text;
}
}  // namespace

TEST(XmlDocument, KeepsElementsAttributesTextAndOrder)
{
    const auto  root  = read_xml(R"(<?xml version="1.0" encoding="UTF-8"?>
<!-- a comment -->
<trade id="t&amp;1" kind=''>
    <rate>0.03<!-- split -->125</rate>
    <note><![CDATA[a < b]]> &lt; c</note>
    <rate> 0.04 </rate>
    <empty/>
</trade>
)");
    const auto& trade = *root;
    EXPECT_EQ(trade.name, "trade");
    EXPECT_EQ(trade.parent, nullptr);
    EXPECT_EQ(trade.text, "");
    EXPECT_EQ(trade.attributes.size(), 2U);
    EXPECT_EQ(trade.attributes.at("id"), "t&1");
    EXPECT_EQ(trade.attributes.at("kind"), "");
    ASSERT_EQ(trade.children.size(), 4U);
    auto child = trade.children.begin();
    EXPECT_EQ(child->name, "rate");
    EXPECT_EQ(child->text, "0.03125");
    EXPECT_EQ(child->parent, &trade);
    ++child;
    EXPECT_EQ(child->text, "a < b < c");
    ++child;
    EXPECT_EQ(child->text, " 0.04 ");
    ++child;
    EXPECT_EQ(child->name, "empty");
    EXPECT_TRUE(child->text.empty() && child->attributes.empty() && child->children.empty());
}

TEST(XmlDocument, ResolvesNamespacesThroughTheNearestDeclaration)
{
    const auto  root = read_xml(R"(<a xmlns="urn:one" xmlns:p="urn:two" p:id="7">
    <b/><p:c><d/></p:c><p:e xmlns:p="urn:three"/><f xmlns=""/><q:g/>
</a>)");
    const auto& a    = *root;
    EXPECT_EQ(a.namespace_uri, "urn:one");
    EXPECT_EQ(a.attributes.at("p:id"), "7");
    EXPECT_EQ(a.attributes.at("xmlns:p"), "urn:two");
    std::string found;
    for (const auto& child : a.children)
    {
        found += child.name + "=" + child.namespace_uri + ";";
    }
    EXPECT_EQ(found, "b=urn:one;c=urn:two;e=urn:three;f=;g=;");
    // An unprefixed child of a prefixed element keeps the default namespace.
    EXPECT_EQ(std::next(a.children.begin())->children.front().namespace_uri, "urn:one");
}

TEST(XmlDocument, CountsLinesWithEitherLineEndAndAByteOrderMark)
{
    const std::string unix_ends =
        "\xEF\xBB\xBF<?xml version=\"1.0\"?>\n<a\n  id=\"1\">text\nmore\n<b/><c/>\n"
        "<!--\n-->\n<d>\n</d></a>";
    std::string windows_ends;
    for (const char character : unix_ends)
    {
        windows_ends += character == '\n' ? "\r\n" : std::string(1, character);
    }
    for (const auto& text : {unix_ends, windows_ends})
    {
        const auto  root  = read_xml(text);
        std::string lines = std::to_string(root->line);
        for (const auto& child : root->children)
        {
            lines += " " + child.name + std::to_string(child.line);
        }
        EXPECT_EQ(lines, "2 b5 c5 d8");
        EXPECT_EQ(root->text, "text\nmore\n");
    }
}

TEST(XmlDocument, RejectsWhatIsNotOneWellFormedElement)
{
    expect_rejected("<a>\n<b>\n</a>", "Malformed XML (Start-end tags mismatch) at line 3");
    expect_rejected("<a>\n", "Malformed XML");
    expect_rejected("<a b=1/>", "Malformed XML");
    expect_rejected(
        "<a id=\"1\">\n<b x=\"1\" y=\"2\" x=\"3\"/></a>", "Duplicate XML attribute x at line 2");
    for (const std::string_view text :
        {"", " \n", "text", "<!-- -->", "<a/><b/>", "<a/>text", "text<a/>", "<![CDATA[x]]><a/>"})
    {
        expect_rejected(text, "XML must have one root element");
    }
    expect_rejected(std::string_view("<a/>\0<b/>", 9), "NUL");
}

TEST(XmlDocument, RejectsDocumentTypesAndDeepNesting)
{
    expect_rejected("<!DOCTYPE a [<!ENTITY x SYSTEM \"file:///etc/hosts\">]><a>&x;</a>", "(DTD)");
    expect_rejected("<!DOCTYPE a><a/>", "(DTD)");
    EXPECT_EQ(read_xml(nested(256))->children.size(), 1U);
    expect_rejected(nested(257), "Maximum XML depth exceeded at line 1", error_code::depth_limit);
}
