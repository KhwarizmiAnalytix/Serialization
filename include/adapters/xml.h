// SPDX-FileCopyrightText: Copyright (c) 2024 XSigma
// SPDX-License-Identifier: MIT

#pragma once

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <pugixml.hpp>
#include <string>
#include <string_view>
#include <type_traits>

#include "archive/numeric.h"
#include "archive/traits.h"

namespace serialization::adapters
{
struct xml_writer
{
    pugi::xml_node node;
};
struct xml_reader
{
    pugi::xml_node node;
    // Sequence element read next, so that reading in order takes linear time.
    pugi::xml_node next_item  = {};
    std::size_t    next_index = 0;
};

// An element of an XML document that has its own schema, such as FpML, read by
// read_xml. Children point to their parent, so elements do not copy or move.
struct xml_element
{
    xml_element()                              = default;
    xml_element(const xml_element&)            = delete;
    xml_element& operator=(const xml_element&) = delete;

    std::string name;           // Without its namespace prefix.
    std::string namespace_uri;  // Empty outside any namespace.
    // Names keep their prefix. Namespace declarations are included.
    std::map<std::string, std::string, std::less<>> attributes;
    std::string                                     text;  // Without that of child elements.
    std::list<xml_element>                          children;
    const xml_element*                              parent = nullptr;
    std::size_t                                     line   = 0;  // Where it starts, from 1.
};
}  // namespace serialization::adapters
namespace serialization::adapter_detail
{
inline void require_xml(bool condition, const char* message)
{
    if (!condition)
    {
        throw serialization_error(error_code::invalid_value, message);
    }
}
inline void xml_kind(pugi::xml_node node, const char* kind)
{
    require_xml(
        std::string_view(node.attribute("kind").value()) == kind, "Unexpected XML value kind");
}
inline void start_xml(pugi::xml_node node, const char* kind)
{
    node.remove_children();
    node.remove_attributes();
    node.append_attribute("kind").set_value(kind);
}
inline std::string_view xml_attribute(pugi::xml_node node, const char* name)
{
    const auto attr = node.attribute(name);
    if (!attr)
    {
        throw serialization_error(
            error_code::missing_field, std::string("Missing XML attribute: ") + name);
    }
    return attr.value();
}
template <class T> T xml_number(std::string_view text)
{
    T value{};
    require_xml(serialization::adapter_detail::parse_number(text, value), "Invalid XML number");
    return value;
}
template <class T> void xml_write_number(pugi::xml_node node, T value)
{
    char text[128];
    require_xml(serialization::adapter_detail::format_number(value, text, sizeof(text)),
        "Cannot encode XML number");
    node.text().set(text);
}
[[noreturn]] inline void fail_xml(
    const std::string& what, std::size_t line, error_code code = error_code::invalid_value)
{
    throw serialization_error(code, what + " at line " + std::to_string(line));
}

// Copies parsed elements in document order, which counts their lines in one pass.
class xml_copier
{
public:
    // The default limit of the serializer.
    static constexpr std::size_t max_depth = 256;

    explicit xml_copier(std::string_view text) : text_(text) {}

    // Offsets must not decrease between calls.
    std::size_t line(std::ptrdiff_t offset)
    {
        line_ += static_cast<std::size_t>(
            std::count(text_.begin() + offset_, text_.begin() + offset, '\n'));
        offset_ = offset;
        return line_;
    }

    void copy(pugi::xml_node node, adapters::xml_element& element, std::size_t depth = 1)
    {
        element.line = line(node.offset_debug());
        if (depth > max_depth)
        {
            fail_xml("Maximum XML depth exceeded", element.line, error_code::depth_limit);
        }
        for (const auto attribute : node.attributes())
        {
            if (!element.attributes.emplace(attribute.name(), attribute.value()).second)
            {
                fail_xml(std::string("Duplicate XML attribute ") + attribute.name(), element.line);
            }
        }
        const std::string name  = node.name();
        const auto        colon = name.find(':');
        element.name            = colon == std::string::npos ? name : name.substr(colon + 1);
        // The nearest declaration of the prefix applies.
        const auto declaration =
            colon == std::string::npos ? "xmlns" : "xmlns:" + name.substr(0, colon);
        for (const auto* scope = &element; scope != nullptr; scope = scope->parent)
        {
            if (const auto found = scope->attributes.find(declaration);
                found != scope->attributes.end())
            {
                element.namespace_uri = found->second;
                break;
            }
        }
        for (const auto child : node.children())
        {
            if (child.type() != pugi::node_element)
            {
                element.text += child.value();
                continue;
            }
            auto& added  = element.children.emplace_back();
            added.parent = &element;
            copy(child, added, depth + 1);
        }
    }

private:
    std::string_view text_;
    std::ptrdiff_t   offset_ = 0;
    std::size_t      line_   = 1;
};
}  // namespace serialization::adapter_detail

namespace serialization::adapters
{
// Reads a UTF-8 document and returns its root element. Drops comments, processing
// instructions and text that is only whitespace. Throws serialization_error for
// malformed XML and for a document type declaration.
inline std::unique_ptr<const xml_element> read_xml(std::string_view text)
{
    using adapter_detail::require_xml;
    require_xml(
        text.find('\0') == std::string_view::npos, "XML cannot represent embedded NUL characters");
    pugi::xml_document         document;
    adapter_detail::xml_copier copier(text);
    // By default pugixml skips a document type and any text outside the root.
    const auto parsed = document.load_buffer(text.data(),
        text.size(),
        pugi::parse_default | pugi::parse_doctype | pugi::parse_fragment,
        pugi::encoding_utf8);
    if (!parsed)
    {
        adapter_detail::fail_xml(std::string("Malformed XML (") + parsed.description() + ")",
            copier.line(parsed.offset));
    }
    for (const auto node : document.children())
    {
        require_xml(node.type() != pugi::node_doctype,
            "XML document type declarations (DTD) are not supported");
    }
    const auto node = document.first_child();
    require_xml(node.type() == pugi::node_element && !node.next_sibling(),
        "XML must have one root element and no text outside it");
    auto root = std::make_unique<xml_element>();
    copier.copy(node, *root);
    return root;
}
}  // namespace serialization::adapters

namespace serialization
{
template <> struct archive_traits<adapters::xml_writer>
{
    using A = adapters::xml_writer;
    template <class T>
        requires(std::is_arithmetic_v<T> && sizeof(T) <= 8)
    static void write_scalar(A& a, T value)
    {
        if constexpr (std::is_same_v<T, bool>)
        {
            adapter_detail::start_xml(a.node, "bool");
            a.node.text().set(value ? "true" : "false");
        }
        else if constexpr (std::is_floating_point_v<T>)
        {
            adapter_detail::start_xml(a.node, "float");
            adapter_detail::xml_write_number(a.node, adapter_detail::checked_float<double>(value));
        }
        else
        {
            adapter_detail::start_xml(a.node, std::is_signed_v<T> ? "integer" : "unsigned");
            adapter_detail::xml_write_number(a.node, value);
        }
    }
    static void write_scalar(A& a, const std::string& value)
    {
        adapter_detail::require_xml(
            value.find('\0') == std::string::npos, "XML cannot represent embedded NUL characters");
        adapter_detail::start_xml(a.node, "string");
        // By default pugixml drops text that is only whitespace, but keeps CDATA.
        if (!value.empty() && value.find_first_not_of(" \t\r\n") == std::string::npos)
        {
            a.node.append_child(pugi::node_cdata).set_value(value.c_str());
            return;
        }
        a.node.text().set(value.c_str());
    }
    template <class F> static void write_object(A& a, const object_header& h, F&& body)
    {
        adapter_detail::start_xml(a.node, "object");
        a.node.append_attribute("type").set_value(h.type_id.c_str());
        a.node.append_attribute("version").set_value(h.version);
        body(a);
    }
    template <class F> static void write_field(A& a, field_key key, F&& body)
    {
        A child{a.node.append_child("field")};
        body(child);
        child.node.append_attribute("name").set_value(std::string(key.name).c_str());
    }
    template <class F> static void write_sequence(A& a, std::size_t count, F&& body)
    {
        adapter_detail::start_xml(a.node, "sequence");
        a.node.append_attribute("count").set_value(static_cast<unsigned long long>(count));
        body(a);
    }
    template <class F> static void write_element(A& a, std::size_t, F&& body)
    {
        A child{a.node.append_child("item")};
        body(child);
    }
    template <class F> static void write_tagged(A& a, const tagged_header& h, F&& body)
    {
        adapter_detail::start_xml(a.node, "tagged");
        a.node.append_attribute("tag").set_value(static_cast<unsigned>(h.kind));
        a.node.append_attribute("present").set_value(h.present ? "true" : "false");
        a.node.append_attribute("index").set_value(static_cast<unsigned long long>(h.index));
        a.node.append_attribute("type").set_value(h.type_id.c_str());
        if (h.present)
        {
            A child{a.node.append_child("value")};
            body(child);
        }
    }
};
template <> struct archive_traits<adapters::xml_reader>
{
    using A = adapters::xml_reader;
    template <class T>
        requires(std::is_arithmetic_v<T> && sizeof(T) <= 8)
    static void read_scalar(A& a, T& value)
    {
        const auto             kind = adapter_detail::xml_attribute(a.node, "kind");
        const std::string_view text = a.node.text().get();
        if constexpr (std::is_same_v<T, bool>)
        {
            adapter_detail::require_xml(
                kind == "bool" && (text == "true" || text == "false"), "Invalid XML boolean");
            value = text == "true";
        }
        else if constexpr (std::is_integral_v<T>)
        {
            adapter_detail::require_xml(
                kind == "integer" || kind == "unsigned", "Expected XML integer");
            if (kind == "integer")
            {
                value = adapter_detail::checked_integer<T>(
                    adapter_detail::xml_number<std::int64_t>(text));
            }
            else
            {
                value = adapter_detail::checked_integer<T>(
                    adapter_detail::xml_number<std::uint64_t>(text));
            }
        }
        else
        {
            adapter_detail::xml_kind(a.node, "float");
            value = adapter_detail::checked_float<T>(adapter_detail::xml_number<double>(text));
        }
    }
    static void read_scalar(A& a, std::string& value)
    {
        adapter_detail::xml_kind(a.node, "string");
        value = a.node.text().get();
    }
    template <class F> static void read_object(A& a, const object_header&, F&& body)
    {
        adapter_detail::xml_kind(a.node, "object");
        object_header h;
        h.type_id = adapter_detail::xml_attribute(a.node, "type");
        h.version = adapter_detail::xml_number<std::uint32_t>(
            adapter_detail::xml_attribute(a.node, "version"));
        for (auto field : a.node.children("field"))
        {
            (void)field;
            ++h.field_count;
        }
        body(a, h);
    }
    template <class F> static field_presence read_field(A& a, field_key key, F&& body)
    {
        pugi::xml_node found;
        for (auto field : a.node.children("field"))
        {
            if (std::string_view(field.attribute("name").value()) == key.name)
            {
                adapter_detail::require_xml(!found, "Duplicate XML field");
                found = field;
            }
        }
        if (!found)
        {
            return field_presence::missing;
        }
        A child{found};
        body(child);
        return field_presence::present;
    }
    template <class F> static void read_sequence(A& a, F&& body)
    {
        adapter_detail::xml_kind(a.node, "sequence");
        const auto count =
            adapter_detail::xml_number<std::size_t>(adapter_detail::xml_attribute(a.node, "count"));
        std::size_t actual = 0;
        for (auto item : a.node.children("item"))
        {
            (void)item;
            ++actual;
        }
        if (actual != count)
        {
            throw serialization_error(error_code::size_mismatch, "XML sequence size mismatch");
        }
        a.next_item  = a.node.child("item");
        a.next_index = 0;
        body(a, count);
    }
    template <class F> static void read_element(A& a, std::size_t index, F&& body)
    {
        if (index < a.next_index || !a.next_item)
        {
            a.next_item  = a.node.child("item");
            a.next_index = 0;
        }
        while (a.next_index < index && a.next_item)
        {
            a.next_item = a.next_item.next_sibling("item");
            ++a.next_index;
        }
        adapter_detail::require_xml(
            static_cast<bool>(a.next_item), "XML sequence index out of range");
        A child{a.next_item};
        body(child);
    }
    template <class F> static void read_tagged(A& a, tag_kind expected, F&& body)
    {
        adapter_detail::xml_kind(a.node, "tagged");
        const auto kind =
            adapter_detail::xml_number<unsigned>(adapter_detail::xml_attribute(a.node, "tag"));
        const auto present = adapter_detail::xml_attribute(a.node, "present");
        adapter_detail::require_xml(
            kind == static_cast<unsigned>(expected) && (present == "true" || present == "false"),
            "Invalid XML tag");
        tagged_header h{expected,
            present == "true",
            adapter_detail::xml_number<std::size_t>(adapter_detail::xml_attribute(a.node, "index")),
            std::string(adapter_detail::xml_attribute(a.node, "type"))};
        if (h.present)
        {
            auto node = a.node.child("value");
            adapter_detail::require_xml(static_cast<bool>(node), "Missing XML tag payload");
            A child{node};
            body(child, h);
        }
        else
        {
            body(a, h);
        }
    }
};
}  // namespace serialization

#include "core/file.h"
namespace serialization
{
template <class T> T read_xml(std::istream& in)
{
    file_detail::require(bool(in), "Cannot read XML stream");
    pugi::xml_document doc;
    const auto         parsed = doc.load(in,
        (pugi::parse_default & ~pugi::parse_eol) | pugi::parse_doctype | pugi::parse_fragment,
        pugi::encoding_utf8);
    const auto         root   = doc.first_child();
    file_detail::require(parsed && root.type() == pugi::node_element &&
                             std::string_view(root.name()) == "value" && !root.next_sibling(),
        "Expected one serialized XML value");
    adapters::xml_reader reader{root};
    return file_detail::decode<T>(reader);
}
template <class T> void write_xml(std::ostream& out, const T& value)
{
    pugi::xml_document   doc;
    adapters::xml_writer writer{doc.append_child("value")};
    serializer{}.save(writer, value);
    doc.save(out, "", pugi::format_raw | pugi::format_no_declaration, pugi::encoding_utf8);
    file_detail::require(bool(out), "Cannot write XML stream");
}
template <class T> T read_xml(const std::filesystem::path& path)
{
    return file_detail::from_path(path, [&](std::istream& in) { return read_xml<T>(in); });
}
template <class T> void write_xml(const std::filesystem::path& path, const T& value)
{
    file_detail::to_path(path, [&](std::ostream& out) { write_xml(out, value); });
}

}  // namespace serialization
