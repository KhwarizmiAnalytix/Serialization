// SPDX-FileCopyrightText: Copyright (c) 2024 XSigma
// SPDX-License-Identifier: MIT

#pragma once

#include <stdexcept>
#include <string>
#include <utility>

namespace serialization
{
// NOLINTNEXTLINE(performance-enum-size): retain the public enum's existing int ABI.
enum class error_code
{
    missing_field,
    invalid_value,
    size_mismatch,
    unsupported_version,
    unknown_type,
    duplicate_type,
    truncated_input,
    depth_limit,
    cycle,
    invalid_registry
};

namespace error_detail
{
/// Field path of the value this thread is serializing; an error raised without a path takes it.
inline thread_local const std::string* current_path = nullptr;
}  // namespace error_detail

class serialization_error : public std::runtime_error
{
public:
    serialization_error(error_code code, std::string message, std::string path = {})
        : std::runtime_error(located(message, path)), code_(code), message_(std::move(message)),
          path_(path.empty() && error_detail::current_path ? *error_detail::current_path
                                                           : std::move(path))
    {
    }

    error_code         code() const noexcept { return code_; }
    const std::string& path() const noexcept { return path_; }
    const std::string& message() const noexcept { return message_; }

private:
    static std::string located(const std::string& message, const std::string& path)
    {
        const auto* at = path.empty() ? error_detail::current_path : &path;
        return at ? *at + ": " + message : message;
    }

    error_code  code_;
    std::string message_;
    std::string path_;
};
}  // namespace serialization
