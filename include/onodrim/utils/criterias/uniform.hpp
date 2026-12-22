#pragma once

#include <onodrim/utils/criteria.hpp>

namespace onodrim {
//! @brief Cuts splitting [min, max] into k intervals of equal width.
//!
//! Cut i (i = 1..k-1) is min + (max - min) * i / k, rounded up for integral
//! types. V1 "UniformDistribution", without its bugs (width truncated to an
//! integer, wrong max, a first cut at min).
struct uniform : _::criteria_base<uniform> {
  constexpr explicit uniform(std::size_t intervals = 256) noexcept
      : k(intervals) {}

  std::size_t k;
  static constexpr std::string_view name = "uniform";

  template <concepts::arithmetic T>
  std::vector<T> compute(std::span<T const> values) const {
    if (values.empty() || k < 2)
      return {};

    auto const [min, max] = _::min_max(values);
    if (!(min < max))
      return {};

    using F = std::conditional_t<std::floating_point<T>, T, double>;
    F const lo = static_cast<F>(min);
    F const width = static_cast<F>(max) - lo;

    std::vector<T> cuts;
    cuts.reserve(k - 1);
    for (std::size_t i = 1; i < k; ++i) {
      F const c = lo + width * static_cast<F>(i) / static_cast<F>(k);
      if constexpr (std::floating_point<T>)
        cuts.push_back(c);
      else
        cuts.push_back(static_cast<T>(std::ceil(c)));
    }

    return _::normalize_cuts(std::move(cuts), min);
  }
};
} // namespace onodrim
