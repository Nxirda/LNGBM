#pragma once

#include <onodrim/utils/criteria.hpp>

namespace onodrim {
//! @brief Cuts splitting the sorted values into k groups of equal size.
//!
//! Cut i (i = 1..k-1) is sorted[floor(i * n / k)], so with "x < cut goes
//! left" exactly floor(i * n / k) values fall left when there are no ties.
//! Ties merge cuts. V1 "Percentiles" were deciles (k = 10) and V1
//! "Quartiles" k = 4.
struct quantiles : _::criteria_base<quantiles> {
  constexpr explicit quantiles(std::size_t groups = 4,
                               std::string_view label = "quantiles") noexcept
      : k(groups), name(label) {}

  std::size_t k;
  std::string_view name;

  template <concepts::arithmetic T>
  std::vector<T> compute(std::span<T const> values) const {
    if (values.empty() || k < 2)
      return {};

    std::vector<T> sorted(values.begin(), values.end());
    std::ranges::sort(sorted);

    std::size_t const n = sorted.size();
    std::vector<T> cuts;
    cuts.reserve(k - 1);
    for (std::size_t i = 1; i < k; ++i)
      cuts.push_back(sorted[i * n / k]);

    return _::normalize_cuts(std::move(cuts), sorted.front());
  }
};

inline constexpr quantiles quartiles{4, "quartiles"};
inline constexpr quantiles deciles{10, "deciles"};
inline constexpr quantiles percentiles{100, "percentiles"};
} // namespace onodrim
