#pragma once

#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <type_traits>

#include "core/error.h"

namespace serialization::adapter_detail
{
template <class T> bool parse_number(std::string_view text, T& value)
{
    if (text.empty())
    {
        return false;
    }
    if constexpr (std::is_integral_v<T>)
    {
        const auto result =
            std::from_chars(text.data(), text.data() + text.size(), value);
        return result.ec == std::errc{} &&
               result.ptr == text.data() + text.size();
    }
    else
    {
        static_assert(std::is_floating_point_v<T>);
        std::string null_terminated(text);
        char*       end = nullptr;
        errno            = 0;
        T              parsed{};
        if constexpr (std::is_same_v<T, float>)
        {
            parsed = std::strtof(null_terminated.c_str(), &end);
        }
        else if constexpr (std::is_same_v<T, double>)
        {
            parsed = std::strtod(null_terminated.c_str(), &end);
        }
        else
        {
            parsed = std::strtold(null_terminated.c_str(), &end);
        }
        if (errno == ERANGE || end != null_terminated.c_str() + null_terminated.size())
        {
            return false;
        }
        value = parsed;
        return true;
    }
}

template <class T> bool format_number(T value, char* text, std::size_t size)
{
    if constexpr (std::is_integral_v<T>)
    {
        const auto result = std::to_chars(text, text + size, value);
        if (result.ec != std::errc{})
        {
            return false;
        }
        if (result.ptr >= text + size)
        {
            return false;
        }
        *result.ptr = '\0';
        return true;
    }
    else
    {
        static_assert(std::is_floating_point_v<T>);
        const int digits = std::numeric_limits<T>::max_digits10;
        int       written{};
        if constexpr (std::is_same_v<T, long double>)
        {
            written =
                std::snprintf(text, size, "%.*Lg", digits, static_cast<long double>(value));
        }
        else
        {
            written = std::snprintf(
                text, size, "%.*g", digits, static_cast<double>(value));
        }
        return written >= 0 && static_cast<std::size_t>(written) < size;
    }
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
