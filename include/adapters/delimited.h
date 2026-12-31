// SPDX-FileCopyrightText: Copyright (c) 2024 XSigma
// SPDX-License-Identifier: MIT

#pragma once

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <istream>
#include <iterator>
#include <map>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

#include "archive/numeric.h"
#include "archive/traits.h"

namespace serialization::adapters
{
// Text formats that differ only in their delimiter, which is the enum's value.
enum class delimited_format : char
{
    csv = ',',
    tsv = '\t'
};

// In-memory CSV/TSV document. An empty cell is null, which is distinct from an
// empty string (written as ""). Cells missing from the end of a row are null.
struct delimited_table
{
    using cell = std::optional<std::string>;

    std::vector<std::string>       columns;
    std::vector<std::vector<cell>> rows;

    bool operator==(const delimited_table&) const = default;
};
}  // namespace serialization::adapters

namespace serialization::adapter_detail
{
using column_index = std::map<std::string, std::size_t, std::less<>>;

// Column of a value that has no field name, such as each row of a vector<int>.
inline constexpr std::string_view unnamed_column = "$value";

inline void require_delimited(
    bool condition, const std::string& message, error_code code = error_code::invalid_value)
{
    if (!condition)
    {
        throw serialization_error(code, message);
    }
}

// Where an archive is in a table: the whole table, or a column path in one row.
class delimited_position
{
public:
    bool               in_row() const noexcept { return in_row_; }
    std::size_t        row() const noexcept { return row_; }
    const std::string& path() const noexcept { return path_; }
    std::string column() const { return path_.empty() ? std::string(unnamed_column) : path_; }

    template <class F> void enter_row(std::size_t row, F&& f)
    {
        const restore guard{*this, path_.size()};
        in_row_ = true;
        row_    = row;
        std::forward<F>(f)();
    }
    template <class F> void enter_column(std::string_view component, F&& f)
    {
        const restore guard{*this, path_.size()};
        if (!path_.empty())
        {
            path_ += '.';
        }
        path_ += component;
        std::forward<F>(f)();
    }

private:
    struct restore
    {
        restore(delimited_position& position, std::size_t size)
            : position_(position), size_(size), in_row_(position.in_row_), row_(position.row_)
        {
        }
        restore(const restore&)            = delete;
        restore& operator=(const restore&) = delete;
        ~restore()
        {
            while (position_.path_.size() > size_)
            {
                position_.path_.pop_back();
            }
            position_.in_row_ = in_row_;
            position_.row_    = row_;
        }

        delimited_position& position_;
        std::size_t         size_;
        bool                in_row_;
        std::size_t         row_;
    };

    std::string path_;
    bool        in_row_ = false;
    std::size_t row_    = 0;
};

// Whether any column at path, or nested below it, satisfies the predicate.
template <class F>
bool any_column(const column_index& index, const std::string& path, F&& predicate)
{
    if (path.empty())
    {
        for (const auto& entry : index)
        {
            if (predicate(entry.second))
            {
                return true;
            }
        }
        return false;
    }
    if (const auto exact = index.find(path); exact != index.end() && predicate(exact->second))
    {
        return true;
    }
    const std::string prefix = path + '.';
    for (auto it = index.lower_bound(prefix);
        it != index.end() && std::string_view(it->first).starts_with(prefix);
        ++it)
    {
        if (predicate(it->second))
        {
            return true;
        }
    }
    return false;
}

template <class T> std::string delimited_number(T value)
{
    char text[128];
    require_delimited(serialization::adapter_detail::format_number(value, text, sizeof(text)),
        "Cannot encode number");
    return text;
}

template <class T> T parse_delimited_number(std::string_view text)
{
    T value{};
    require_delimited(
        serialization::adapter_detail::parse_number(text, value), "Invalid number in cell");
    return value;
}

class delimited_parser
{
public:
    using cell = adapters::delimited_table::cell;

    delimited_parser(std::string_view text, char delimiter) : text_(text), delimiter_(delimiter) {}

    bool done() const noexcept { return position_ == text_.size(); }

    std::vector<cell> record()
    {
        std::vector<cell> cells;
        while (true)
        {
            cells.push_back(field());
            if (done())
            {
                return cells;
            }
            const char end = text_[position_++];
            if (end == delimiter_)
            {
                continue;
            }
            if (end == '\r')
            {
                require_delimited(
                    !done() && text_[position_++] == '\n', "Carriage return outside quotes");
                return cells;
            }
            require_delimited(end == '\n', "Unexpected text after a closing quote");
            return cells;
        }
    }

private:
    cell field()
    {
        if (!done() && text_[position_] == '"')
        {
            return quoted();
        }
        const char        stops[] = {delimiter_, '\r', '\n'};
        const std::size_t end     = std::min(
            text_.find_first_of(std::string_view(stops, sizeof(stops)), position_), text_.size());
        const auto value = text_.substr(position_, end - position_);
        position_        = end;
        return value.empty() ? cell{} : cell{value};
    }
    std::string quoted()
    {
        std::string value;
        while (true)
        {
            const auto begin = ++position_;
            const auto end   = text_.find('"', begin);
            require_delimited(end != std::string_view::npos,
                "Unterminated quoted cell",
                error_code::truncated_input);
            value += text_.substr(begin, end - begin);
            position_ = end + 1;
            if (done() || text_[position_] != '"')
            {
                return value;
            }
            value += '"';
        }
    }

    std::string_view text_;
    char             delimiter_;
    std::size_t      position_ = 0;
};
}  // namespace serialization::adapter_detail

namespace serialization::adapters
{
// Writes RFC 4180 quoting with '\n' line ends. Open files in binary mode so
// that line breaks inside quoted cells are not translated on Windows.
inline void write_delimited(
    std::ostream& out, const delimited_table& table, delimited_format format)
{
    const char        delimiter  = static_cast<char>(format);
    const std::string special    = std::string("\"\r\n") + delimiter;
    const auto        write_cell = [&](std::string_view text)
    {
        if (!text.empty() && text.find_first_of(special) == std::string_view::npos)
        {
            out << text;
            return;
        }
        out << '"';
        for (const char c : text)
        {
            if (c == '"')
            {
                out << '"';
            }
            out << c;
        }
        out << '"';
    };
    if (!table.columns.empty() || !table.rows.empty())
    {
        for (std::size_t i = 0; i < table.columns.size(); ++i)
        {
            if (i != 0)
            {
                out << delimiter;
            }
            write_cell(table.columns[i]);
        }
        out << '\n';
    }
    for (const auto& row : table.rows)
    {
        adapter_detail::require_delimited(row.size() <= table.columns.size(),
            "Row has more cells than columns",
            error_code::size_mismatch);
        for (std::size_t i = 0; i < table.columns.size(); ++i)
        {
            if (i != 0)
            {
                out << delimiter;
            }
            if (i < row.size())
            {
                if (const auto& cell = row[i])
                {
                    write_cell(*cell);
                }
            }
        }
        out << '\n';
    }
    adapter_detail::require_delimited(static_cast<bool>(out), "Cannot write to output stream");
}

// Reads a header row and its records. Accepts LF or CRLF line ends, a UTF-8
// byte order mark, and blank lines between records of more than one column.
inline delimited_table read_delimited(std::istream& in, delimited_format format)
{
    // An unopened file would otherwise be indistinguishable from an empty table.
    adapter_detail::require_delimited(static_cast<bool>(in), "Cannot read from input stream");
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    std::string_view  body = text;
    if (body.starts_with("\xEF\xBB\xBF"))
    {
        body.remove_prefix(3);
    }

    const auto is_blank = [](const std::vector<delimited_table::cell>& cells)
    { return cells.size() == 1 && !cells.front(); };

    delimited_table                  table;
    adapter_detail::delimited_parser parser(body, static_cast<char>(format));
    if (parser.done())
    {
        return table;
    }
    // A blank header is a table of records that have no fields.
    if (auto header = parser.record(); !is_blank(header))
    {
        std::unordered_set<std::string> names;
        for (auto& name : header)
        {
            table.columns.push_back(std::move(name).value_or(std::string{}));
            adapter_detail::require_delimited(names.insert(table.columns.back()).second,
                "Duplicate column: " + table.columns.back());
        }
    }
    while (!parser.done())
    {
        auto cells = parser.record();
        if (table.columns.size() != 1 && is_blank(cells))
        {
            if (!table.columns.empty())
            {
                continue;
            }
            cells.clear();
        }
        adapter_detail::require_delimited(cells.size() == table.columns.size(),
            "Record " + std::to_string(table.rows.size() + 1) + " has " +
                std::to_string(cells.size()) + " cells, expected " +
                std::to_string(table.columns.size()),
            error_code::size_mismatch);
        table.rows.push_back(std::move(cells));
    }
    return table;
}

// Saves one value per table: a sequence becomes one row per element, anything
// else a single row. Saving again replaces the table.
class delimited_writer
{
public:
    explicit delimited_writer(delimited_table& table) : table_(&table) {}

    adapter_detail::delimited_position& position() noexcept { return position_; }
    std::size_t                         cells_written() const noexcept { return cells_written_; }
    // Whether the nested sequence element that finished last wrote any cells.
    bool last_element_written() const noexcept { return last_element_written_; }
    void set_last_element_written(bool written) noexcept { last_element_written_ = written; }

    void clear()
    {
        table_->columns.clear();
        table_->rows.clear();
        index_.clear();
    }
    template <class F> void append_row(F&& f)
    {
        table_->rows.emplace_back();
        cursor_ = 0;
        position_.enter_row(table_->rows.size() - 1, std::forward<F>(f));
    }
    // Runs f in the current row, or in the only row of a new table.
    template <class F> void in_row(F&& f)
    {
        if (position_.in_row())
        {
            std::forward<F>(f)();
            return;
        }
        clear();
        append_row(std::forward<F>(f));
    }
    void put(std::string text)
    {
        const auto at  = column(position_.column());
        auto&      row = table_->rows[position_.row()];
        if (row.size() <= at)
        {
            row.resize(at + 1);
        }
        adapter_detail::require_delimited(
            !row[at], "Two values share the column " + position_.column());
        row[at] = std::move(text);
        cursor_ = at + 1;
        ++cells_written_;
    }
    // Gives a value that wrote no cells a column, so that it is null, not missing.
    void ensure_column()
    {
        if (!adapter_detail::any_column(index_, position_.path(), [](std::size_t) { return true; }))
        {
            cursor_ = column(position_.column()) + 1;
        }
    }

private:
    std::size_t column(const std::string& name)
    {
        if (const auto it = index_.find(name); it != index_.end())
        {
            return it->second;
        }
        // A value that was null until now only has a column of its own: reuse it.
        for (auto dot = name.rfind('.'); dot != std::string::npos; dot = name.rfind('.', dot - 1))
        {
            const auto parent = index_.find(std::string_view(name).substr(0, dot));
            if (parent != index_.end() && is_null(parent->second))
            {
                const auto at = parent->second;
                index_.erase(parent);
                index_.emplace(name, at);
                table_->columns[at] = name;
                return at;
            }
        }
        // Insert next to the previous cell of this row to keep related columns together.
        if (cursor_ < table_->columns.size())
        {
            for (auto& entry : index_)
            {
                entry.second += entry.second >= cursor_ ? 1 : 0;
            }
            for (auto& row : table_->rows)
            {
                if (row.size() > cursor_)
                {
                    row.emplace(row.begin() + static_cast<std::ptrdiff_t>(cursor_));
                }
            }
        }
        table_->columns.insert(
            table_->columns.begin() + static_cast<std::ptrdiff_t>(cursor_), name);
        index_.emplace(name, cursor_);
        return cursor_;
    }
    bool is_null(std::size_t at) const
    {
        for (const auto& row : table_->rows)
        {
            if (at < row.size() && row[at])
            {
                return false;
            }
        }
        return true;
    }

    delimited_table*                   table_;
    adapter_detail::column_index       index_;
    adapter_detail::delimited_position position_;
    std::size_t                        cursor_               = 0;
    std::size_t                        cells_written_        = 0;
    bool                               last_element_written_ = false;
};

// Loads from a table that must outlive the reader. Columns are matched by name,
// so their order does not matter and unknown columns are ignored.
class delimited_reader
{
public:
    explicit delimited_reader(const delimited_table& table) : table_(&table)
    {
        for (std::size_t i = 0; i < table.columns.size(); ++i)
        {
            adapter_detail::require_delimited(index_.emplace(table.columns[i], i).second,
                "Duplicate column: " + table.columns[i]);
        }
    }

    adapter_detail::delimited_position& position() noexcept { return position_; }
    std::size_t                         row_count() const noexcept { return table_->rows.size(); }

    // Runs f in the current row, or in the only row of the table.
    template <class F> void in_row(F&& f)
    {
        if (position_.in_row())
        {
            std::forward<F>(f)();
            return;
        }
        adapter_detail::require_delimited(row_count() == 1,
            "Expected a table with exactly one record",
            error_code::size_mismatch);
        position_.enter_row(0, std::forward<F>(f));
    }
    // The cell at the current position, or nullptr if it is null.
    const std::string* cell() const
    {
        const auto it = index_.find(position_.column());
        return it == index_.end() ? nullptr : cell(it->second);
    }
    const std::string& required_cell() const
    {
        const auto* value = cell();
        adapter_detail::require_delimited(value != nullptr,
            "Empty or missing cell: " + position_.column(),
            error_code::missing_field);
        return *value;
    }
    bool has_column() const
    {
        return adapter_detail::any_column(
            index_, position_.path(), [](std::size_t) { return true; });
    }
    bool has_value() const
    {
        return adapter_detail::any_column(
            index_, position_.path(), [&](std::size_t at) { return cell(at) != nullptr; });
    }

private:
    const std::string* cell(std::size_t at) const
    {
        const auto& row = table_->rows[position_.row()];
        if (at >= row.size())
        {
            return nullptr;
        }
        const auto& value = row[at];
        return value ? &*value : nullptr;
    }

    const delimited_table*             table_;
    adapter_detail::column_index       index_;
    adapter_detail::delimited_position position_;
};
}  // namespace serialization::adapters

namespace serialization
{
// Column names are paths: "leg.notional" for a nested field and "fixings.0" for
// a nested sequence element. "$" marks metadata that cannot be a field name.
template <> struct archive_traits<adapters::delimited_writer>
{
    using A = adapters::delimited_writer;
    template <class T>
        requires(std::is_arithmetic_v<T> && sizeof(T) <= 8)
    static void write_scalar(A& a, T value)
    {
        if constexpr (std::is_same_v<T, bool>)
        {
            write_scalar(a, std::string(value ? "true" : "false"));
        }
        else if constexpr (std::is_floating_point_v<T>)
        {
            write_scalar(
                a, adapter_detail::delimited_number(adapter_detail::checked_float<double>(value)));
        }
        else
        {
            using wide = std::conditional_t<std::is_signed_v<T>, std::int64_t, std::uint64_t>;
            write_scalar(a, adapter_detail::delimited_number(static_cast<wide>(value)));
        }
    }
    static void write_scalar(A& a, const std::string& value)
    {
        a.in_row([&] { a.put(value); });
    }
    template <class F> static void write_object(A& a, const object_header& h, F&& body)
    {
        a.in_row(
            [&]
            {
                // Absent metadata reads back as these defaults.
                if (!h.type_id.empty())
                {
                    a.position().enter_column("$type", [&] { a.put(h.type_id); });
                }
                if (h.version != 0)
                {
                    a.position().enter_column(
                        "$version", [&] { a.put(adapter_detail::delimited_number(h.version)); });
                }
                body(a);
            });
    }
    template <class F> static void write_field(A& a, field_key key, F&& body)
    {
        adapter_detail::require_delimited(!key.name.empty() && key.name.front() != '$' &&
                                              key.name.find('.') == std::string_view::npos,
            "Field name cannot be a column name");
        a.position().enter_column(key.name,
            [&]
            {
                body(a);
                a.ensure_column();
            });
    }
    template <class F> static void write_sequence(A& a, std::size_t count, F&& body)
    {
        if (!a.position().in_row())
        {
            a.clear();
            body(a);
            return;
        }
        body(a);
        adapter_detail::require_delimited(count == 0 || a.last_element_written(),
            "A nested sequence ending in a null element would read back shorter");
    }
    template <class F> static void write_element(A& a, std::size_t index, F&& body)
    {
        if (!a.position().in_row())
        {
            a.append_row([&] { body(a); });
            return;
        }
        a.position().enter_column(std::to_string(index),
            [&]
            {
                const auto before = a.cells_written();
                body(a);
                a.ensure_column();
                a.set_last_element_written(a.cells_written() != before);
            });
    }
    template <class F> static void write_tagged(A& a, const tagged_header& h, F&& body)
    {
        a.in_row(
            [&]
            {
                if (!h.present)
                {
                    return;
                }
                const auto before = a.cells_written();
                if (h.kind == tag_kind::nullable)
                {
                    body(a);
                }
                else
                {
                    if (h.kind == tag_kind::variant)
                    {
                        a.position().enter_column("$index",
                            [&]
                            { a.put(adapter_detail::delimited_number(std::uint64_t{h.index})); });
                    }
                    else if (!h.type_id.empty())
                    {
                        a.position().enter_column("$type", [&] { a.put(h.type_id); });
                    }
                    a.position().enter_column("$value", [&] { body(a); });
                }
                adapter_detail::require_delimited(a.cells_written() != before,
                    "A present value without any cells would read back as null");
            });
    }
};

template <> struct archive_traits<adapters::delimited_reader>
{
    using A = adapters::delimited_reader;
    template <class T>
        requires(std::is_arithmetic_v<T> && sizeof(T) <= 8)
    static void read_scalar(A& a, T& value)
    {
        a.in_row(
            [&]
            {
                const std::string& text = a.required_cell();
                if constexpr (std::is_same_v<T, bool>)
                {
                    adapter_detail::require_delimited(
                        text == "true" || text == "false", "Expected true or false in cell");
                    value = text == "true";
                }
                else if constexpr (std::is_floating_point_v<T>)
                {
                    value = adapter_detail::checked_float<T>(
                        adapter_detail::parse_delimited_number<double>(text));
                }
                else
                {
                    using wide =
                        std::conditional_t<std::is_signed_v<T>, std::int64_t, std::uint64_t>;
                    value = adapter_detail::checked_integer<T>(
                        adapter_detail::parse_delimited_number<wide>(text));
                }
            });
    }
    // Most programs write an empty string as an empty cell, so accept both.
    static void read_scalar(A& a, std::string& value)
    {
        a.in_row(
            [&]
            {
                const auto* text = a.cell();
                value            = text ? *text : std::string{};
            });
    }
    template <class F> static void read_object(A& a, const object_header& expected, F&& body)
    {
        a.in_row(
            [&]
            {
                object_header h{{}, 0, expected.field_count};
                a.position().enter_column("$type",
                    [&]
                    {
                        if (const auto* type = a.cell())
                        {
                            h.type_id = *type;
                        }
                    });
                a.position().enter_column("$version",
                    [&]
                    {
                        if (const auto* version = a.cell())
                        {
                            h.version =
                                adapter_detail::parse_delimited_number<std::uint32_t>(*version);
                        }
                    });
                body(a, h);
            });
    }
    template <class F> static field_presence read_field(A& a, field_key key, F&& body)
    {
        auto presence = field_presence::missing;
        a.position().enter_column(key.name,
            [&]
            {
                if (a.has_column())
                {
                    presence = field_presence::present;
                    body(a);
                }
            });
        return presence;
    }
    template <class F> static void read_sequence(A& a, F&& body)
    {
        if (!a.position().in_row())
        {
            body(a, a.row_count());
            return;
        }
        adapter_detail::require_delimited(
            a.cell() == nullptr, "Expected one numbered column per sequence element");
        // Shorter sequences leave the last numbered columns of their row empty.
        std::size_t count = 0;
        std::size_t next  = 0;
        bool        more  = true;
        while (more)
        {
            a.position().enter_column(std::to_string(next++),
                [&]
                {
                    more = a.has_column();
                    if (more && a.has_value())
                    {
                        count = next;
                    }
                });
        }
        body(a, count);
    }
    template <class F> static void read_element(A& a, std::size_t index, F&& body)
    {
        if (!a.position().in_row())
        {
            adapter_detail::require_delimited(index < a.row_count(), "Row index out of range");
            a.position().enter_row(index, [&] { body(a); });
            return;
        }
        a.position().enter_column(std::to_string(index), [&] { body(a); });
    }
    template <class F> static void read_tagged(A& a, tag_kind expected, F&& body)
    {
        a.in_row(
            [&]
            {
                tagged_header h{expected, a.has_value(), 0, {}};
                if (expected == tag_kind::nullable || !h.present)
                {
                    body(a, h);
                    return;
                }
                if (expected == tag_kind::variant)
                {
                    a.position().enter_column("$index",
                        [&]
                        {
                            h.index = adapter_detail::checked_integer<std::size_t>(
                                adapter_detail::parse_delimited_number<std::uint64_t>(
                                    a.required_cell()));
                        });
                }
                else
                {
                    a.position().enter_column("$type",
                        [&]
                        {
                            if (const auto* type = a.cell())
                            {
                                h.type_id = *type;
                            }
                        });
                }
                a.position().enter_column("$value", [&] { body(a, h); });
            });
    }
};
}  // namespace serialization

#include "core/file.h"
namespace serialization
{
struct table_policy
{
    std::string_view name{};
    bool             required_cells  = false;
    bool             require_records = false;
};

template <class T> inline constexpr table_policy csv_policy{};
namespace file_detail
{
template <class T> struct record_of
{
    using type = T;
};
template <class T, class Allocator> struct record_of<std::vector<T, Allocator>>
{
    using type = T;
};
template <class T> using row_type = typename record_of<T>::type;
}  // namespace file_detail

template <class T> std::vector<std::string> column_names()
{
    std::vector<std::string> names;
    std::apply(
        [&](const auto&... f)
        {
            auto add = [&](const auto& descriptor)
            {
                if constexpr (std::remove_cvref_t<decltype(descriptor)>::has_member)
                {
                    const auto name = descriptor.name();
                    file_detail::require(
                        !name.empty() && name.front() != '$' &&
                            name.find('.') == std::string_view::npos &&
                            std::find(names.begin(), names.end(), name) == names.end(),
                        "Invalid or duplicate column " + std::string(name));
                    names.emplace_back(name);
                }
            };
            (add(f), ...);
        },
        macro_metadata::properties<T>());
    return names;
}

inline void validate_table(const adapters::delimited_table& table,
    const std::vector<std::string>&                         names,
    table_policy                                            policy)
{
    const auto fail = [&](const std::string& reason)
    {
        throw serialization_error(
            error_code::invalid_value, std::string(policy.name) + ": " + reason);
    };
    for (const auto& name : table.columns)
    {
        if (std::find(names.begin(), names.end(), name) == names.end())
        {
            fail("Unknown column " + name);
        }
    }
    for (const auto& name : names)
    {
        if (std::find(table.columns.begin(), table.columns.end(), name) == table.columns.end())
        {
            fail("Missing column " + name);
        }
    }
    if (policy.require_records && table.rows.empty())
    {
        fail("No records");
    }
    if (policy.required_cells)
    {
        const auto missing = [](const auto& cell) { return !cell || cell->empty(); };
        for (std::size_t row = 0; row < table.rows.size(); ++row)
        {
            for (std::size_t col = 0; col < table.columns.size(); ++col)
            {
                const auto& cells = table.rows[row];
                if (col >= cells.size() || missing(cells[col]))
                {
                    fail("Missing " + table.columns[col] + " in record " + std::to_string(row + 1));
                }
            }
        }
    }
}

template <class T>
T read_table(const adapters::delimited_table& table,
    table_policy                              policy = csv_policy<file_detail::row_type<T>>)
{
    using Row = file_detail::row_type<T>;
    if constexpr (HasMetadata<macro_metadata, Row>)
    {
        if (!policy.name.empty())
        {
            validate_table(table, column_names<Row>(), policy);
        }
    }
    else
    {
        file_detail::require(policy.name.empty(), "Exact columns require record metadata");
    }
    adapters::delimited_reader reader(table);
    return file_detail::decode<T>(reader);
}
template <class T>
T read_table(std::istream&     in,
    adapters::delimited_format format,
    table_policy               policy = csv_policy<file_detail::row_type<T>>)
{
    if constexpr (std::same_as<T, adapters::delimited_table>)
    {
        return adapters::read_delimited(in, format);
    }
    else
    {
        return read_table<T>(adapters::read_delimited(in, format), policy);
    }
}
template <class T>
void write_table(std::ostream& out,
    const T&                   value,
    adapters::delimited_format format,
    table_policy               policy = csv_policy<file_detail::row_type<T>>)
{
    if constexpr (std::same_as<T, adapters::delimited_table>)
    {
        adapters::write_delimited(out, value, format);
    }
    else
    {
        adapters::delimited_table  table;
        adapters::delimited_writer writer(table);
        serializer{}.save(writer, value);
        using Row = file_detail::row_type<T>;
        if constexpr (HasMetadata<macro_metadata, Row>)
        {
            if (!policy.name.empty())
            {
                const auto names = column_names<Row>();
                if (table.rows.empty())
                {
                    table.columns = names;
                }
                validate_table(table, names, policy);
            }
        }
        else
        {
            file_detail::require(policy.name.empty(), "Exact columns require record metadata");
        }
        adapters::write_delimited(out, table, format);
    }
}

template <class T> T parse_scalar(std::string_view text)
{
    return adapter_detail::parse_delimited_number<T>(text);
}

template <class T>
T read_csv(std::istream& input, table_policy policy = csv_policy<file_detail::row_type<T>>)
{
    return read_table<T>(input, adapters::delimited_format::csv, policy);
}
template <class T>
void write_csv(std::ostream& output,
    const T&                 value,
    table_policy             policy = csv_policy<file_detail::row_type<T>>)
{
    write_table(output, value, adapters::delimited_format::csv, policy);
}

template <class T>
T read_csv(
    const std::filesystem::path& path, table_policy policy = csv_policy<file_detail::row_type<T>>)
{
    return file_detail::from_path(path, [&](std::istream& in) { return read_csv<T>(in, policy); });
}
/// Select records by a named field before decoding their other fields.
/// A missing key is malformed even when the record would otherwise be skipped.
template <class T, class Predicate>
T read_csv(const std::filesystem::path& path, std::string_view column, Predicate keep)
{
    auto       table = read_csv<adapters::delimited_table>(path);
    const auto found = std::ranges::find(table.columns, column);
    if (found == table.columns.end())
    {
        throw serialization_error(
            error_code::missing_field, "Missing column " + std::string(column));
    }
    const auto pos = static_cast<std::size_t>(found - table.columns.begin());
    std::erase_if(table.rows,
        [&](const auto& cells)
        {
            if (pos >= cells.size() || !cells[pos].has_value() || cells[pos].value().empty())
            {
                throw serialization_error(
                    error_code::missing_field, "Missing " + std::string(column));
            }
            return !keep(cells[pos].value());
        });
    return read_table<T>(table);
}

template <class T>
void write_csv(const std::filesystem::path& path,
    const T&                                value,
    table_policy                            policy = csv_policy<file_detail::row_type<T>>)
{
    file_detail::to_path(path, [&](std::ostream& out) { write_csv(out, value, policy); });
}
/// Export named source fields in metadata order, before domain references are available.
template <class Row>
bool write_csv_rows(const std::filesystem::path&           path,
    const std::vector<std::map<std::string, std::string>>& records,
    bool                                                   check = false)
{
    adapters::delimited_table table{column_names<Row>(), {}};
    for (const auto& record : records)
    {
        if (record.size() != table.columns.size())
        {
            throw serialization_error(error_code::invalid_value, "Incorrect number of fields");
        }
        auto& cells = table.rows.emplace_back();
        for (const auto& name : table.columns)
        {
            const auto field = record.find(name);
            if (field == record.end())
            {
                throw serialization_error(error_code::invalid_value, "Missing column " + name);
            }
            cells.emplace_back(field->second);
        }
    }
    validate_table(table, table.columns, csv_policy<Row>);
    if (check)
    {
        return file_matches(path, [&](auto& out) { write_csv(out, table); });
    }
    write_csv(path, table);
    return true;
}

template <class T>
T read_tsv(std::istream& input, table_policy policy = csv_policy<file_detail::row_type<T>>)
{
    return read_table<T>(input, adapters::delimited_format::tsv, policy);
}
template <class T>
void write_tsv(std::ostream& output,
    const T&                 value,
    table_policy             policy = csv_policy<file_detail::row_type<T>>)
{
    write_table(output, value, adapters::delimited_format::tsv, policy);
}

template <class T>
T read_tsv(
    const std::filesystem::path& path, table_policy policy = csv_policy<file_detail::row_type<T>>)
{
    return file_detail::from_path(path, [&](std::istream& in) { return read_tsv<T>(in, policy); });
}
template <class T>
void write_tsv(const std::filesystem::path& path,
    const T&                                value,
    table_policy                            policy = csv_policy<file_detail::row_type<T>>)
{
    file_detail::to_path(path, [&](std::ostream& out) { write_tsv(out, value, policy); });
}

}  // namespace serialization
