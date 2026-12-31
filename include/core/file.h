// SPDX-FileCopyrightText: Copyright (c) 2024 XSigma
// SPDX-License-Identifier: MIT

#pragma once

#include "codecs/standard_types.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <utility>

namespace serialization::file_detail
{
inline void require(bool ok, const std::string& message)
{
    if (!ok)
    {
        throw serialization_error(error_code::invalid_value, message);
    }
}

template <class T, class Reader> T decode(Reader& reader)
{
    auto result = access::serializer::make_ptr<T>();
    serializer{}.load(reader, *result);
    return std::move(*result);
}

template <class F> auto from_path(const std::filesystem::path& path, F read)
{
    std::ifstream input(path, std::ios::binary);
    require(input.is_open(), "Cannot open input " + path.string());
    auto value = read(input);
    require(!input.bad(), "Cannot read " + path.string());
    return value;
}

template <class F> void to_path(const std::filesystem::path& path, F write)
{
    // Reject invalid objects before opening an existing destination for truncation.
    std::ostringstream data(std::ios::binary);
    write(data);
    require(data.good(), "Cannot serialize " + path.string());
    std::ofstream output(path, std::ios::binary);
    require(output.is_open(), "Cannot open output " + path.string());
    const auto bytes = data.str();
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    output.close();
    require(output.good(), "Cannot write " + path.string());
}
}  // namespace serialization::file_detail

namespace serialization
{
/// Compare the exact encoded bytes without opening the destination for writing.
template <class Encode> bool file_matches(const std::filesystem::path& path, Encode encode)
{
    if (!std::filesystem::exists(path))
    {
        return false;
    }
    std::ostringstream data(std::ios::binary);
    encode(data);
    file_detail::require(data.good(), "Cannot serialize " + path.string());
    return file_detail::from_path(path,
        [&](std::istream& in)
        {
            const std::string bytes{std::istreambuf_iterator<char>(in), {}};
            return bytes == data.str();
        });
}
}  // namespace serialization
