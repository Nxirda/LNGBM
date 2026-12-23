#pragma once

#include <onodrim/utils/criteria.hpp>

namespace onodrim {
//! @brief Every distinct value but the minimum: all possible splits.
//!
//! V1 "UniqueValues" returned them unsorted (unordered_set) and kept the
//! minimum, whose split leaves the left side empty.
struct unique_values_t : _::criteria_base<unique_values_t> {
  static constexpr std::string_view name = "unique";

  template <concepts::arithmetic T>
  std::vector<T> compute(std::span<T const> values) const {
    if (values.empty())
      return {};

    std::vector<T> cuts(values.begin(), values.end());
    T const min = *std::ranges::min_element(cuts);
    return _::normalize_cuts(std::move(cuts), min);
  }
};

inline constexpr unique_values_t unique_values{};
} // namespace onodrim
