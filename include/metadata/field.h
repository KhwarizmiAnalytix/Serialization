/* Copyright 2018 The Serialization Authors. All Rights Reserved.

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

    http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.
==============================================================================*/

#pragma once

#include <optional>
#include <string_view>
#include <type_traits>
#include <utility>

namespace serialization
{

// Helper to iterate over integer sequences
template <typename T, T... S, typename F>
constexpr void for_sequence(std::integer_sequence<T, S...>, F&& f)
{
    (f(std::integral_constant<T, S>{}), ...);
}

// Reflection for class members
template <typename Class, typename T> class reflection_impl
{
public:
    using class_type   = Class;
    using member_type  = T;
    using pointer_type = T Class::*;

    static constexpr bool has_member = true;

    constexpr reflection_impl(
        pointer_type member, std::string_view name, std::string_view description = "") noexcept
        : member_(member), name_(name), description_(description)
    {
    }

    constexpr pointer_type     member() const noexcept { return member_; }
    constexpr std::string_view name() const noexcept { return name_; }
    constexpr std::string_view description() const noexcept { return description_; }

private:
    pointer_type     member_;
    std::string_view name_;
    std::string_view description_;
};

// Factory function
template <typename Class, typename T>
constexpr auto reflection(
    T Class::* member, std::string_view name, std::string_view description = "") noexcept
{
    return reflection_impl<Class, T>{member, name, description};
}

// For empty classes
template <typename Class> class reflection_empty
{
public:
    using class_type = Class;

    static constexpr bool has_member = false;

    constexpr reflection_empty(std::string_view name = "") noexcept : name_(name) {}

    constexpr std::string_view name() const noexcept { return name_; }

private:
    std::string_view name_;
};

template <typename Class> constexpr auto reflection_no_member(std::string_view name = "") noexcept
{
    return reflection_empty<Class>{name};
}

// A path follows member pointers without requiring an intermediate record or copy.
template <auto... Members> struct member_path
{
    static constexpr bool                     has_member = true;
    std::string_view                          label;
    constexpr auto                            name() const { return label; }
    template <class T> static decltype(auto)  get(T& value) { return (value.*....*Members); }
    template <class C, class A, class T> void save(C& ctx, A& a, const T& value) const
    {
        ctx.save(a, get(value));
    }
    template <class C, class A, class T> void load(C& ctx, A& a, T& value) const
    {
        ctx.load(a, get(value));
    }
};

template <auto... Members> constexpr auto field(std::string_view name)
{
    return member_path<Members...>{name};
}

// Project a typed member through an explicitly selected wire representation.
template <class Path, class Codec> struct mapped_member : Path
{
    Codec                                     codec;
    template <class C, class A, class T> void save(C& ctx, A& a, const T& value) const
    {
        ctx.save(a, codec.encode(Path::get(value)));
    }
    template <class C, class A, class T> void load(C& ctx, A& a, T& value) const
    {
        typename Codec::wire_type wire{};
        ctx.load(a, wire);
        Path::get(value) = codec.decode(std::move(wire));
    }
};
template <auto... Members, class Codec> constexpr auto field(std::string_view name, Codec codec)
{
    return mapped_member<member_path<Members...>, Codec>{{name}, codec};
}

template <class T> struct nullable
{
    using wire_type = std::optional<T>;
    wire_type encode(const T& value) const { return value ? wire_type(value) : std::nullopt; }
    T         decode(const wire_type& value) const { return value.value_or(T{}); }
};
}  // namespace serialization
