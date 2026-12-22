#pragma once

#include <onodrim/detail/detail.hpp>
#include <onodrim/types/dataset.hpp>

namespace onodrim {
//! Target selector: the last column is the target.
struct last_column_t {
  friend bool operator==(last_column_t, last_column_t) = default;
};
//! Target selector: the data has no target column.
struct no_target_t {
  friend bool operator==(no_target_t, no_target_t) = default;
};

inline constexpr last_column_t last_column{};
inline constexpr no_target_t no_target{};

//! Which column holds the target: last, none, by index or by header name.
using target_column =
    std::variant<last_column_t, no_target_t, std::size_t, std::string>;

struct csv_options {
  char delimiter = ',';
  bool header = true;
  target_column target = last_column;
};

namespace _ {
[[noreturn]] inline void csv_error(std::size_t line, std::size_t column,
                                   std::string_view what) {
  std::string msg = "csv: line " + std::to_string(line);
  if (column != 0)
    msg += ", column " + std::to_string(column);
  msg += ": ";
  msg += what;
  throw std::runtime_error(msg);
}

inline std::string_view trim(std::string_view s) noexcept {
  auto const is_space = [](char c) {
    return c == ' ' || c == '\t' || c == '\r';
  };
  while (!s.empty() && is_space(s.front()))
    s.remove_prefix(1);
  while (!s.empty() && is_space(s.back()))
    s.remove_suffix(1);
  return s;
}

//! Calls f(field_index, field) for every delimited field of line.
template <typename F>
std::size_t for_each_field(std::string_view line, char delim, F &&f) {
  std::size_t i = 0;
  while (true) {
    auto const pos = line.find(delim);
    f(i++, trim(line.substr(0, pos)));
    if (pos == std::string_view::npos)
      return i;
    line.remove_prefix(pos + 1);
  }
}

//! Non-blank lines of text along with their 1-based line number.
struct numbered_line {
  std::size_t number;
  std::string_view text;
};

inline std::vector<numbered_line> split_lines(std::string_view text) {
  std::vector<numbered_line> lines;
  lines.reserve(static_cast<std::size_t>(std::ranges::count(text, '\n')) + 1);
  std::size_t number = 0;
  while (!text.empty()) {
    ++number;
    auto const pos = text.find('\n');
    auto const line = text.substr(0, pos);
    if (!trim(line).empty())
      lines.push_back({number, line});
    if (pos == std::string_view::npos)
      break;
    text.remove_prefix(pos + 1);
  }
  return lines;
}

template <concepts::arithmetic T>
T parse_value(std::string_view field, std::size_t line, std::size_t column) {
  if (!field.empty() && field.front() == '+')
    field.remove_prefix(1);

  T value{};
  auto const *const first = field.data();
  auto const *const last = field.data() + field.size();
  auto const [ptr, ec] = std::from_chars(first, last, value);

  if (field.empty() || ec == std::errc::invalid_argument || ptr != last)
    csv_error(line, column,
              "cannot parse '" + std::string(field) + "' as a number");
  if (ec == std::errc::result_out_of_range)
    csv_error(line, column,
              "value '" + std::string(field) + "' is out of range");
  return value;
}

//! Resolves the target selector into a column index (npos when none).
inline std::size_t resolve_target(target_column const &target,
                                  std::vector<std::string> const &names) {
  constexpr auto none = static_cast<std::size_t>(-1);
  std::size_t const n = names.size();

  return std::visit(
      [&]<typename S>(S const &sel) -> std::size_t {
        if constexpr (std::same_as<S, last_column_t>) {
          return n == 0 ? none : n - 1;
        } else if constexpr (std::same_as<S, no_target_t>) {
          return none;
        } else if constexpr (std::same_as<S, std::size_t>) {
          if (sel >= n)
            throw std::out_of_range("csv: target column index " +
                                    std::to_string(sel) + " is out of range");
          return sel;
        } else {
          auto const it = std::ranges::find(names, sel);
          if (it == names.end())
            throw std::out_of_range("csv: no column named '" + sel + "'");
          return static_cast<std::size_t>(it - names.begin());
        }
      },
      target);
}

template <concepts::arithmetic T> void write_value(std::ostream &os, T value) {
  char buffer[64];
  auto const [ptr, ec] = std::to_chars(buffer, buffer + sizeof(buffer), value);
  if (ec != std::errc{})
    throw std::runtime_error("csv: cannot format value");
  os.write(buffer, ptr - buffer);
}
} // namespace _

//! @brief Parses CSV text into a dataset.
//!
//! Every field must be a number of type T. Blank lines are ignored, fields
//! are trimmed and both LF and CRLF line endings are accepted. Without a
//! header, columns are named "c0", "c1", ... after their position.
//!
//! @throws std::runtime_error on ragged rows or unparsable fields (the
//!         message carries the 1-based line and column).
//! @throws std::out_of_range when the target column does not exist.
template <concepts::arithmetic T>
dataset<T> parse_csv(std::string_view text, csv_options const &opts = {}) {
  auto const lines = _::split_lines(text);
  if (lines.empty())
    return {};

  // Column names, from the header or generated
  std::vector<std::string> names;
  std::size_t first_row = 0;
  if (opts.header) {
    _::for_each_field(
        lines[0].text, opts.delimiter,
        [&](std::size_t, std::string_view f) { names.emplace_back(f); });
    first_row = 1;
  } else {
    auto const n = _::for_each_field(lines[0].text, opts.delimiter,
                                     [](std::size_t, std::string_view) {});
    for (std::size_t i = 0; i < n; ++i)
      names.push_back("c" + std::to_string(i));
  }

  std::size_t const cols = names.size();
  std::size_t const rows = lines.size() - first_row;
  std::size_t const target = _::resolve_target(opts.target, names);
  bool const has_target = target < cols;

  dataset<T> ds;
  ds.features = matrix<T>(rows, has_target ? cols - 1 : cols);
  if (has_target) {
    ds.target.resize(rows);
    ds.target_name = names[target];
    names.erase(names.begin() + static_cast<std::ptrdiff_t>(target));
  }
  ds.feature_names = std::move(names);

  for (std::size_t r = 0; r < rows; ++r) {
    auto const &[number, line] = lines[first_row + r];
    auto const fields = _::for_each_field(
        line, opts.delimiter, [&](std::size_t c, std::string_view f) {
          if (c >= cols)
            return;
          T const v = _::parse_value<T>(f, number, c + 1);
          if (c == target)
            ds.target[r] = v;
          else
            ds.features(r, has_target && c > target ? c - 1 : c) = v;
        });

    if (fields != cols)
      _::csv_error(number, 0,
                   "expected " + std::to_string(cols) + " fields, got " +
                       std::to_string(fields));
  }

  return ds;
}

//! Reads a CSV file into a dataset. See parse_csv for the format.
template <concepts::arithmetic T>
dataset<T> read_csv(std::filesystem::path const &path,
                    csv_options const &opts = {}) {
  std::ifstream file(path, std::ios::binary);
  if (!file)
    throw std::runtime_error("csv: cannot open '" + path.string() + "'");

  std::ostringstream buffer;
  buffer << file.rdbuf();
  return parse_csv<T>(buffer.view(), opts);
}

//! @brief Writes a dataset as CSV.
//!
//! Features come first, in order, followed by the target if any, so the
//! output reads back identically with the default options. Values use the
//! shortest representation that round-trips exactly. opts.target is ignored.
template <concepts::arithmetic T>
void write_csv(std::ostream &os, dataset<T> const &ds,
               csv_options const &opts = {}) {
  char const delim = opts.delimiter;
  std::size_t const cols = ds.features_count();

  if (opts.header) {
    for (std::size_t c = 0; c < cols; ++c) {
      if (c != 0)
        os << delim;
      os << ds.feature_names[c];
    }
    if (ds.has_target())
      os << (cols != 0 ? std::string(1, delim) : "") << ds.target_name;
    os << '\n';
  }

  for (std::size_t r = 0; r < ds.rows(); ++r) {
    for (std::size_t c = 0; c < cols; ++c) {
      if (c != 0)
        os << delim;
      _::write_value(os, ds.features(r, c));
    }
    if (ds.has_target()) {
      if (cols != 0)
        os << delim;
      _::write_value(os, ds.target[r]);
    }
    os << '\n';
  }
}

//! Writes a dataset to a CSV file. See write_csv(std::ostream&, ...).
template <concepts::arithmetic T>
void write_csv(std::filesystem::path const &path, dataset<T> const &ds,
               csv_options const &opts = {}) {
  std::ofstream file(path, std::ios::binary);
  if (!file)
    throw std::runtime_error("csv: cannot open '" + path.string() +
                             "' for writing");
  write_csv(file, ds, opts);
  if (!file)
    throw std::runtime_error("csv: error while writing '" + path.string() +
                             "'");
}
} // namespace onodrim
