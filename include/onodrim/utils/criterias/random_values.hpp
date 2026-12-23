#pragma once

#include <onodrim/utils/criteria.hpp>

namespace onodrim {
//! @brief k cuts drawn uniformly in (min, max], from a seeded generator.
//!
//! Reproducible: two criterias built with the same seed produce the same
//! sequence of results. V1 "RandomValues" reseeded from std::random_device
//! and always added min and max as cuts.
struct random_values : _::criteria_base<random_values> {
  static constexpr std::string_view name = "random";

  explicit random_values(std::size_t count = 256, std::uint64_t seed = 0)
      : k(count), engine(seed) {}

  template <concepts::arithmetic T>
  std::vector<T> compute(std::span<T const> values) {
    if (values.empty() || k == 0)
      return {};

    auto const [min, max] = _::min_max(values);
    if (!(min < max))
      return {};

    std::vector<T> cuts(k);
    if constexpr (std::floating_point<T>) {
      // max - u * (max - min) with u in [0, 1) lies in (min, max]
      std::uniform_real_distribution<T> u(T{0}, T{1});
      for (auto &c : cuts)
        c = max - u(engine) * (max - min);
    } else {
      // Distribution over a wide type: 8-bit types are not allowed by <random>
      using W = std::conditional_t<std::is_signed_v<T>, long long,
                                   unsigned long long>;
      std::uniform_int_distribution<W> u(static_cast<W>(min) + 1,
                                         static_cast<W>(max));
      for (auto &c : cuts)
        c = static_cast<T>(u(engine));
    }

    return _::normalize_cuts(std::move(cuts), min);
  }

  std::size_t k;
  std::mt19937_64 engine;
};
} // namespace onodrim
