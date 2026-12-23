#pragma once

#include <onodrim/detail/detail.hpp>

namespace onodrim {
namespace concepts {
//! @brief A twice differentiable loss l(y, p) used for boosting.
//!
//! init(y) is the best constant prediction; gradients(y, p, g, h) writes
//! the first and second derivatives with respect to p, for a whole batch.
template <typename L, typename T>
concept loss = std::floating_point<T> &&
               requires(L const &l, std::span<T const> y, std::span<T> out) {
                 { l.init(y) } -> std::convertible_to<T>;
                 l.gradients(y, std::span<T const>(out), out, out);
               };
} // namespace concepts

//! Squared loss (y - p)^2 / 2: g = p - y, h = 1, best constant = mean.
struct squared_loss_t {
  static constexpr std::string_view name = "squared";

  template <std::floating_point T> T init(std::span<T const> y) const {
    if (y.empty())
      return T{0};
    return eve::algo::reduce(y, T{0}) / static_cast<T>(y.size());
  }

  template <std::floating_point T>
  void gradients(std::span<T const> y, std::span<T const> p, std::span<T> g,
                 std::span<T> h) const {
    assert(y.size() == p.size() && g.size() == y.size() &&
           h.size() == y.size());
    eve::algo::transform_to(eve::views::zip(p, y), g,
                            [](auto py) { return get<0>(py) - get<1>(py); });
    eve::algo::fill(h, T{1});
  }
};

inline constexpr squared_loss_t squared_loss{};
} // namespace onodrim
