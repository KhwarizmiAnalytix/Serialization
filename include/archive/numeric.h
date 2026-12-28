// SPDX-FileCopyrightText: Copyright (c) 2024 QuarismAnalytix
// SPDX-License-Identifier: MIT

#pragma once

#include <cctype>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>

#if !defined(_WIN32)
#include <locale.h>
#if defined(__APPLE__) || defined(__FreeBSD__)
#include <xlocale.h>
#endif
#endif

#include "core/error.h"

namespace serialization::adapter_detail
{
// False for floating-point types on standard libraries that only provide the
// integer overloads, such as the libc++ shipped with Xcode 16.
template <class T>
concept has_from_chars =
    requires(const char* text, T& value) { std::from_chars(text, text, value); };

#if !defined(_WIN32)
// std::from_chars for floating-point types, built on strtod: same grammar, and
// independent of the global locale.
template <class T> bool parse_float_fallback(std::string_view text, T& value)
{
    static_assert(std::is_floating_point_v<T>);
    // strtod also accepts leading whitespace, a plus sign and hexadecimal.
    const auto digits = text.substr(text.starts_with('-') ? 1 : 0);
    if (digits.empty() || digits.front() == '+' ||
        std::isspace(static_cast<unsigned char>(digits.front())) != 0 || digits.starts_with("0x") ||
        digits.starts_with("0X"))
    {
        return false;
    }
    static const locale_t c_locale = newlocale(LC_ALL_MASK, "C", nullptr);
    if (c_locale == nullptr)
    {
        return false;
    }
    const std::string terminated(text);
    char*             end = nullptr;
    T                 parsed{};
    errno = 0;
    if constexpr (std::is_same_v<T, float>)
    {
        parsed = strtof_l(terminated.c_str(), &end, c_locale);
    }
    else if constexpr (std::is_same_v<T, double>)
    {
        parsed = strtod_l(terminated.c_str(), &end, c_locale);
    }
    else
    {
        parsed = strtold_l(terminated.c_str(), &end, c_locale);
    }
    // ERANGE is also reported for subnormal results, which are valid.
    const bool out_of_range = errno == ERANGE && (parsed == T{} || std::isinf(parsed));
    if (out_of_range || end != terminated.c_str() + terminated.size())
    {
        return false;
    }
    value = parsed;
    return true;
}
#endif

// Parses all of text, or returns false and leaves value unspecified.
template <class T> bool parse_number(std::string_view text, T& value)
{
#if !defined(_WIN32)
    if constexpr (!has_from_chars<T>)
    {
        return parse_float_fallback(text, value);
    }
    else
#endif
    {
        const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
        return result.ec == std::errc{} && result.ptr == text.data() + text.size();
    }
}

// Writes the shortest text that reads back as value, with a terminating null.
template <class T> bool format_number(T value, char* text, std::size_t size)
{
    if (size == 0)
    {
        return false;
    }
    const auto result = std::to_chars(text, text + size - 1, value);
    if (result.ec != std::errc{})
    {
        return false;
    }
    *result.ptr = '\0';
    return true;
}

template <class To, class From> To checked_integer(From value)
{
    static_assert(std::is_integral_v<To> && std::is_integral_v<From>);
    bool valid;
    if constexpr (std::is_signed_v<From>)
    {
        const auto signed_value = static_cast<std::intmax_t>(value);
        if (signed_value < 0)
        {
            if constexpr (std::is_signed_v<To>)
            {
                valid = signed_value >= static_cast<std::intmax_t>(std::numeric_limits<To>::min());
            }
            else
            {
                valid = false;
            }
        }
        else
        {
            valid = static_cast<std::uintmax_t>(value) <=
                    static_cast<std::uintmax_t>(std::numeric_limits<To>::max());
        }
    }
    else
    {
        valid = static_cast<std::uintmax_t>(value) <=
                static_cast<std::uintmax_t>(std::numeric_limits<To>::max());
    }
    if (!valid)
    {
        throw serialization_error(
            error_code::invalid_value, "Integer is outside destination range");
    }
    return static_cast<To>(value);
}

template <class To, class From> To checked_float(From value)
{
    const auto wide = static_cast<long double>(value);
    if (!std::isfinite(wide) || wide < std::numeric_limits<To>::lowest() ||
        wide > std::numeric_limits<To>::max())
    {
        throw serialization_error(
            error_code::invalid_value, "Floating-point value is outside destination range");
    }
    return static_cast<To>(value);
}
}  // namespace serialization::adapter_detail
