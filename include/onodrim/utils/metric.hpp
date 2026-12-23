#pragma once

#include <onodrim/detail/detail.hpp>

namespace onodrim {
namespace concepts {
//! @brief A metric scores predictions against exact values.
//!
//! m(y, p) compares y to the predictions p (same size); m(y, c) compares y
//! to the constant prediction c, which is how a tree node is scored. Both
//! return a T. The element loop must run inside the call so that a single
//! (possibly virtual) call covers a whole batch.
template <typename M, typename T>
concept metric =
    std::floating_point<T> && requires(M const &m, std::span<T const> y, T c) {
      { m(y, y) } -> std::convertible_to<T>;
      { m(y, c) } -> std::convertible_to<T>;
    };
} // namespace concepts

namespace _ {
//! Mean of f(y_i, p_i) over the batch, NaN when empty.
template <std::floating_point T, typename F>
T mean_of(std::span<T const> y, std::span<T const> p, F f) {
  assert(y.size() == p.size());
  if (y.empty())
    return std::numeric_limits<T>::quiet_NaN();

  T const sum = eve::algo::transform_reduce(
      eve::views::zip(y, p), [f](auto yp) { return f(get<0>(yp), get<1>(yp)); },
      T{0});
  return sum / static_cast<T>(y.size());
}

//! Mean of f(y_i, c) over the batch, NaN when empty.
template <std::floating_point T, typename F>
T mean_of(std::span<T const> y, T c, F f) {
  if (y.empty())
    return std::numeric_limits<T>::quiet_NaN();

  T const sum = eve::algo::transform_reduce(
      y, [f, c](auto v) { return f(v, decltype(v)(c)); }, T{0});
  return sum / static_cast<T>(y.size());
}

//! @brief Base of the built-in metrics.
//!
//! Derived (CRTP) provides a static `name` and a static `term(y, p)`
//! returning the per-element contribution, for scalars and EVE wides. The
//! metric value is the mean of the terms, optionally post-processed by
//! Derived::post.
template <typename Derived> struct metric_base {
  template <concepts::floating_range Y, concepts::floating_range P>
    requires std::same_as<std::ranges::range_value_t<Y>,
                          std::ranges::range_value_t<P>>
  auto operator()(Y const &y, P const &p) const {
    using T = std::ranges::range_value_t<Y>;
    return finish(mean_of(std::span<T const>(y), std::span<T const>(p),
                          [](auto a, auto b) { return Derived::term(a, b); }));
  }

  template <concepts::floating_range Y>
  auto operator()(Y const &y, std::ranges::range_value_t<Y> c) const {
    using T = std::ranges::range_value_t<Y>;
    return finish(mean_of(std::span<T const>(y), c,
                          [](auto a, auto b) { return Derived::term(a, b); }));
  }

  template <typename CharT, typename Traits>
  friend std::basic_ostream<CharT, Traits> &
  operator<<(std::basic_ostream<CharT, Traits> &os, Derived const &) {
    return os << Derived::name;
  }

private:
  template <typename T> static T finish(T v) {
    if constexpr (requires { Derived::post(v); })
      return Derived::post(v);
    else
      return v;
  }
};
} // namespace _

//! Mean absolute error: mean |y - p|. When scoring a node with a constant,
//! the minimizing constant is the median of y (not the mean).
struct mae_t : _::metric_base<mae_t> {
  static constexpr std::string_view name = "mae";
  static auto term(auto y, auto p) { return eve::abs(y - p); }
};

//! Mean squared error: mean (y - p)^2. With p the mean of y, this is the
//! variance of y (V1's "RIV": the reduction is computed by the split code).
struct mse_t : _::metric_base<mse_t> {
  static constexpr std::string_view name = "mse";
  static auto term(auto y, auto p) {
    auto const d = y - p;
    return d * d;
  }
};

//! Root mean squared error: sqrt(mse).
struct rmse_t : _::metric_base<rmse_t> {
  static constexpr std::string_view name = "rmse";
  static auto term(auto y, auto p) { return mse_t::term(y, p); }
  template <std::floating_point T> static T post(T v) { return std::sqrt(v); }
};

//! Mean absolute percentage error: 100 * mean |y - p| / |y|. A zero exact
//! value yields an infinite (or NaN) result.
struct mape_t : _::metric_base<mape_t> {
  static constexpr std::string_view name = "mape";
  static auto term(auto y, auto p) { return eve::abs(y - p) / eve::abs(y); }
  template <std::floating_point T> static T post(T v) { return T{100} * v; }
};

inline constexpr mae_t mae{};
inline constexpr mse_t mse{};
inline constexpr rmse_t rmse{};
inline constexpr mape_t mape{};

//! The built-in metrics, for lookup by name.
inline constexpr auto metrics = kumi::make_tuple(mae, mse, rmse, mape);
} // namespace onodrim
