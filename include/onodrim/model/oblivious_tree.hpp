#pragma once

#include <onodrim/detail/detail.hpp>
#include <onodrim/model/model.hpp>
#include <onodrim/train/binning.hpp>
#include <onodrim/train/grow_input.hpp>

namespace onodrim {
//! @brief Oblivious (symmetric) tree: one split per level.
//!
//! Level d tests x[feature] >= threshold (bin >= bin) for every node, so
//! the leaf of a sample is
//!   leaf = sum_d 2^d * [x[feature_d] >= threshold_d],
//! a dot product of comparison bits with powers of two. Leaf indices are
//! computed level by level over whole contiguous columns: branch-free, no
//! gathers on the features, vectorizable.
//!
//! Predict and scale with the free functions predict(t, x[, out, s]) and
//! scale(t, s) shared by every tree model.
template <std::floating_point T> class oblivious_tree {
public:
  using value_type = T;

  //! Split of one level.
  struct level {
    std::uint32_t feature;
    bin_t bin;
    T threshold;

    friend bool operator==(level const &, level const &) = default;
  };

  //! A tree of depth 0: one leaf predicting root_value.
  explicit oblivious_tree(T root_value = T{0}) : leaf_(1, root_value) {}

  //! Grows a tree with a growth policy (oblivious, ...).
  template <typename G>
    requires concepts::growth<G, oblivious_tree>
  oblivious_tree(grow_input<T> in, G const &growth) : leaf_(1, T{0}) {
    growth(*this, in);
  }

  [[nodiscard]] std::size_t depth() const noexcept { return levels_.size(); }
  [[nodiscard]] std::size_t leaves() const noexcept { return leaf_.size(); }

  //! Columns a feature matrix needs: 1 + the largest feature split on.
  [[nodiscard]] std::size_t required_features() const noexcept {
    return features_;
  }

  [[nodiscard]] level const &operator[](std::size_t d) const noexcept {
    return levels_[d];
  }

  //! Leaf values, indexed by the leaf bits.
  [[nodiscard]] std::span<T> values() noexcept { return leaf_; }
  [[nodiscard]] std::span<T const> values() const noexcept { return leaf_; }

  //! Adds a level; leaves double, each keeping its value on both sides.
  void add_level(level l) {
    features_ = std::max(features_, std::size_t{l.feature} + 1);
    levels_.push_back(l);
    auto const n = leaf_.size();
    leaf_.resize(2 * n);
    std::copy_n(leaf_.begin(), n,
                leaf_.begin() + static_cast<std::ptrdiff_t>(n));
  }

  //! Leaf index of every row of raw (T) or binned (bin_t) features.
  template <concepts::features_of<T> U>
  void leaf_indices(matrix<U> const &x, std::span<std::uint32_t> idx) const {
    assert(idx.size() == x.rows());
    std::ranges::fill(idx, 0U);
    for (std::size_t d = 0; d < depth(); ++d) {
      auto const col = x.column(levels_[d].feature);
      U const t = cut<U>(d);
      // Contiguous column, no branch: auto-vectorized
      for (std::size_t r = 0; r < idx.size(); ++r)
        idx[r] |= static_cast<std::uint32_t>(!(col[r] < t)) << d;
    }
  }

  friend bool operator==(oblivious_tree const &,
                         oblivious_tree const &) = default;

private:
  template <typename U> U cut(std::size_t d) const noexcept {
    if constexpr (std::same_as<U, bin_t>)
      return levels_[d].bin;
    else
      return levels_[d].threshold;
  }

  std::vector<level> levels_;
  aligned_vector<T> leaf_;
  std::size_t features_ = 0;
};
} // namespace onodrim
