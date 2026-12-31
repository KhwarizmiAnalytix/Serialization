// SPDX-FileCopyrightText: Copyright (c) 2024 XSigma
// SPDX-License-Identifier: MIT

#pragma once

#include "archive/numeric.h"
#include "codecs/native.h"
#include "core/error.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace serialization
{
// Register types with a named factory, including factories returning smart pointers.
template <class T> struct native_text : std::true_type
{
    using wire_type = std::string;
    static std::string to_wire(const T& value)
    {
        if constexpr (requires { value->to_string(); })
        {
            if (!value)
                throw std::invalid_argument("Cannot serialize an absent value");
            return value->to_string();
        }
        else
            return value.to_string();
    }
    static void from_wire(T& value, const std::string& text)
    {
        if constexpr (requires { T::from_string(text); })
            value = T::from_string(text);
        else
            value = T::element_type::from_string(text);
    }
};

template <class T> struct native_value
{
    using wire_type = std::string;
    std::string encode(const T& value) const { return native_serializable<T>::to_wire(value); }
    T           decode(const std::string& text) const
    {
        T result{};
        native_serializable<T>::from_wire(result, text);
        return result;
    }
};

template <class T, std::size_t N> struct labels
{
    using wire_type = std::string;
    std::pair<std::string_view, T> entries[N];
    std::string                    encode(T value) const
    {
        for (auto [label, item] : entries)
            if (item == value)
                return std::string(label);
        throw serialization_error(error_code::invalid_value, "Unknown enumerator");
    }
    T decode(std::string_view text) const
    {
        for (auto [label, item] : entries)
            if (label == text)
                return item;
        throw serialization_error(
            error_code::invalid_value, "Unknown label '" + std::string(text) + "'");
    }
};

template <auto Parse, auto Print> struct code
{
    using wire_type = std::string;
    auto decode(const std::string& text) const
    {
        auto value = Parse(text);
        if (!value)
            throw serialization_error(error_code::invalid_value, "Unknown code '" + text + "'");
        return *value;
    }
    std::string encode(auto value) const
    {
        std::string text(Print(value));
        if (text.empty())
            throw serialization_error(error_code::invalid_value, "Unknown code");
        return text;
    }
};

template <class T> struct number
{
    using wire_type = std::string;
    std::string_view suffix{};
    T                decode(std::string_view text) const
    {
        T result{};
        if (!text.ends_with(suffix) ||
            !adapter_detail::parse_number(text.substr(0, text.size() - suffix.size()), result))
            throw serialization_error(
                error_code::invalid_value, "Invalid number '" + std::string(text) + "'");
        return result;
    }
    std::string encode(T value) const
    {
        char buffer[128];
        if (!adapter_detail::format_number(value, buffer, sizeof(buffer)))
            throw serialization_error(error_code::invalid_value, "Cannot format number");
        return std::string(buffer) + std::string(suffix);
    }
};

template <class Codec> struct optional_token
{
    using wire_type = std::string;
    std::string_view token;
    Codec            codec;
    auto             decode(const std::string& text) const
    {
        using Result = std::optional<decltype(codec.decode(text))>;
        return text == token ? Result{} : Result{codec.decode(text)};
    }
    std::string encode(const auto& value) const
    {
        return value ? codec.encode(*value) : std::string(token);
    }
};
}  // namespace serialization
