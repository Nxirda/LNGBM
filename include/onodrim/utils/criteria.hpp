#pragma once

#include <onodrim/detail/detail.hpp>

namespace onodrim {
namespace concepts {
//! @brief A criteria computes the candidate split thresholds of a column.
//!
//! c(values) returns cut points that are sorted, unique and lie in
//! (min, max] of values: with the split rule "x < cut goes left", every cut
//! leaves both sides non-empty. Empty or constant input gives no cuts. The
//! call may be non-const (e.g. random criterias own their generator).
template <typename C, typename T>
concept criteria = arithmetic<T> && requires(C &c, std::span<T const> v) {
  { c(v) } -> std::same_as<std::vector<T>>;
};
} // namespace concepts

namespace _ {
//! Minimum and maximum of a non-empty range, computed with EVE.
template <concepts::arithmetic T>
std::pair<T, T> min_max(std::span<T const> values) {
  return {*eve::algo::min_value(values), *eve::algo::max_value(values)};
}

//! Enforces the cut contract: sorted, unique, strictly above min.
template <concepts::arithmetic T>
std::vector<T> normalize_cuts(std::vector<T> cuts, T min) {
  std::ranges::sort(cuts);
  auto const dup = std::ranges::unique(cuts);
  cuts.erase(dup.begin(), dup.end());
  std::erase_if(cuts, [min](T c) { return !(c > min); });
  return cuts;
}

//! @brief Base of the built-in criterias.
//!
//! Derived provides `name` (static or per instance) and
//! `compute(std::span<T const>)`; this base accepts any contiguous range.
template <typename Derived> struct criteria_base {
  template <concepts::arithmetic_range R> auto operator()(R const &values) {
    using T = std::ranges::range_value_t<R>;
    return static_cast<Derived &>(*this).compute(std::span<T const>(values));
  }

  //! Available when Derived::compute is const (stateless criterias).
  template <concepts::arithmetic_range R>
    requires requires(Derived const &d,
                      std::span<std::ranges::range_value_t<R> const> s) {
      d.compute(s);
    }
  auto operator()(R const &values) const {
    using T = std::ranges::range_value_t<R>;
    return static_cast<Derived const &>(*this).compute(
        std::span<T const>(values));
  }

  template <typename CharT, typename Traits>
  friend std::basic_ostream<CharT, Traits> &
  operator<<(std::basic_ostream<CharT, Traits> &os, Derived const &c) {
    return os << c.name;
  }
};
} // namespace _
} // namespace onodrim
