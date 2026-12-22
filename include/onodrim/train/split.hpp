#pragma once

#include <onodrim/detail/detail.hpp>
#include <onodrim/train/histogram.hpp>

namespace onodrim {
//! Regularization and constraints of split search.
template <std::floating_point T> struct split_params {
  //! L2 regularization of leaf values (lambda).
  T lambda = T{1};
  //! Smallest gain accepted for a split.
  T min_gain = T{0};
  //! Smallest number of samples on each side of a split.
  T min_samples_leaf = T{1};
};

//! Score G^2 / (H + lambda) of a node, 0 when H + lambda is not positive.
template <typename V, typename T> V node_score(V g, V h, T lambda) {
  auto const d = h + V(lambda);
  if constexpr (std::floating_point<V>)
    return d > V{0} ? g * g / d : V{0};
  else
    return eve::if_else(d > V{0}, g * g / d, V{0});
}

//! Optimal leaf value -G / (H + lambda), 0 when H + lambda is not positive.
template <std::floating_point T> T leaf_value(T g, T h, T lambda) {
  T const d = h + lambda;
  return d > T{0} ? -g / d : T{0};
}

//! @brief Best split of a node: samples with bin < bin go left.
//!
//! gain is -infinity when no split satisfies the constraints.
template <std::floating_point T> struct split_candidate {
  std::size_t feature = 0;
  std::size_t bin = 0;
  T gain = -std::numeric_limits<T>::infinity();
  node_stats<T> left;
  node_stats<T> right;

  [[nodiscard]] bool found() const noexcept {
    return gain > -std::numeric_limits<T>::infinity();
  }
};

//! @brief Finds the best split of a histogram: finder(h, bins).
//!
//! Per feature: inclusive scans of the gradient, hessian and count bins
//! give the left side of every split, the right side is the node total
//! minus it, and the gains of all bins are computed at once with EVE. Owns
//! its scratch buffers, so one finder serves many nodes without allocating.
template <std::floating_point T> class split_finder {
public:
  explicit split_finder(split_params<T> params = {}) : params_(params) {}

  [[nodiscard]] split_params<T> const &params() const noexcept {
    return params_;
  }

  //! @brief Gains of the splits "bin < s" of feature f, for s = 1..bins-1.
  //!
  //! gains[s - 1] is the gain of split s, -infinity when a side has fewer
  //! than min_samples_leaf samples. The span lives until the next call.
  std::span<T const> gains(histogram<T> const &h, std::size_t f,
                           std::size_t bins) {
    resize(h.stride());
    if (bins < 2)
      return {};

    eve::algo::inclusive_scan_to(h.grad(f), std::span<T>(cg_), T{0});
    eve::algo::inclusive_scan_to(h.hess(f), std::span<T>(ch_), T{0});
    eve::algo::inclusive_scan_to(h.count(f), std::span<T>(cn_), T{0});

    T const g = cg_[bins - 1];
    T const hs = ch_[bins - 1];
    T const n = cn_[bins - 1];
    T const lambda = params_.lambda;
    T const min_leaf = params_.min_samples_leaf;
    T const parent = node_score(g, hs, lambda);
    constexpr T none = -std::numeric_limits<T>::infinity();

    // Left side of split s is bins [0, s): cumulative index s - 1
    auto const out = std::span<T>(gains_).first(bins - 1);
    eve::algo::transform_to(
        eve::views::zip(std::span<T const>(cg_).first(bins - 1),
                        std::span<T const>(ch_).first(bins - 1),
                        std::span<T const>(cn_).first(bins - 1)),
        out, [=](auto left) {
          auto const gl = get<0>(left);
          auto const hl = get<1>(left);
          auto const nl = get<2>(left);
          using V = decltype(gl);
          auto const gain = node_score(gl, hl, lambda) +
                            node_score(V(g) - gl, V(hs) - hl, lambda) -
                            V(parent);
          auto const ok = (nl >= V(min_leaf)) && (V(n) - nl >= V(min_leaf));
          return eve::if_else(ok, gain, V(none));
        });
    return out;
  }

  //! Best split over all features; bins[f] is the number of bins of f.
  split_candidate<T> operator()(histogram<T> const &h,
                                std::span<std::size_t const> bins) {
    split_candidate<T> best;
    for (std::size_t f = 0; f < h.features(); ++f) {
      auto const g = gains(h, f, bins[f]);
      if (g.empty())
        continue;
      auto const it = eve::algo::max_element(g);
      if (*it > best.gain) {
        best.gain = *it;
        best.feature = f;
        best.bin = static_cast<std::size_t>(it - g.begin()) + 1;
      }
    }

    if (!best.found() || best.gain < params_.min_gain) {
      best.gain = -std::numeric_limits<T>::infinity();
      return best;
    }

    // Side statistics of the chosen split
    auto const total = totals(h);
    auto const f = best.feature;
    auto const left = [&](std::span<T const> s) {
      auto const part = s.first(best.bin); // EVE ranges must be lvalues
      return eve::algo::reduce(part, T{0});
    };
    best.left = {left(h.grad(f)), left(h.hess(f)), left(h.count(f))};
    best.right = {total.grad - best.left.grad, total.hess - best.left.hess,
                  total.count - best.left.count};
    return best;
  }

private:
  void resize(std::size_t stride) {
    if (cg_.size() < stride) {
      cg_.resize(stride);
      ch_.resize(stride);
      cn_.resize(stride);
      gains_.resize(stride);
    }
  }

  split_params<T> params_;
  aligned_vector<T> cg_, ch_, cn_, gains_;
};
} // namespace onodrim
