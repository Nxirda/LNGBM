#pragma once

#include <onodrim/detail/detail.hpp>
#include <onodrim/model/model.hpp>
#include <onodrim/train/binning.hpp>
#include <onodrim/train/grow_input.hpp>

namespace onodrim {
//! @brief Binary regression tree stored as flat arrays (structure of arrays).
//!
//! Node n is either a leaf or a split sending a sample left when
//! x[feature] < threshold, i.e. when its bin is below bin. The two children
//! of a split are adjacent: left and left + 1. Nodes are appended as they
//! are split, so a tree grown level by level is stored breadth first. No
//! pointers: prediction walks indices over a few contiguous arrays.
//!
//! Predict and scale with the free functions predict(t, x[, out, s]) and
//! scale(t, s) shared by every tree model.
template <std::floating_point T> class tree {
public:
  using value_type = T;
  static constexpr std::uint32_t no_feature =
      std::numeric_limits<std::uint32_t>::max();

  //! Read-only view of one node.
  struct node {
    std::uint32_t feature;
    bin_t bin;
    T threshold;
    std::uint32_t left;
    T value; //!< Prediction of a leaf; for a split, its value as a leaf.

    [[nodiscard]] bool is_leaf() const noexcept {
      return feature == no_feature;
    }
    [[nodiscard]] std::uint32_t right() const noexcept { return left + 1; }
  };

  //! A single leaf predicting root_value.
  explicit tree(T root_value = T{0}) { push(root_value); }

  //! Grows a tree with a growth policy (level_wise, ...).
  template <typename G>
    requires concepts::growth<G, tree>
  tree(grow_input<T> in, G const &growth) {
    push(T{0});
    growth(*this, in);
  }

  [[nodiscard]] std::size_t size() const noexcept { return value_.size(); }
  [[nodiscard]] std::size_t leaves() const noexcept { return (size() + 1) / 2; }

  //! Columns a feature matrix needs: 1 + the largest feature split on.
  [[nodiscard]] std::size_t required_features() const noexcept {
    return features_;
  }

  [[nodiscard]] node operator[](std::size_t n) const noexcept {
    return {feature_[n], bin_[n], threshold_[n], child_[n], value_[n]};
  }

  //! Node values, indexed like the nodes.
  [[nodiscard]] std::span<T> values() noexcept { return value_; }
  [[nodiscard]] std::span<T const> values() const noexcept { return value_; }

  //! Depth of the deepest leaf (0 for a single leaf).
  [[nodiscard]] std::size_t depth() const {
    std::vector<std::size_t> d(size(), 0);
    std::size_t m = 0;
    for (std::size_t n = 0; n < size(); ++n)
      if (feature_[n] != no_feature) {
        d[child_[n]] = d[child_[n] + 1] = d[n] + 1;
        m = std::max(m, d[n] + 1);
      }
    return m;
  }

  //! @brief Turns leaf n into a split; returns the index of its left child.
  //!
  //! Samples with bin < bin (equivalently x < threshold) go left.
  std::size_t split(std::size_t n, std::uint32_t feature, bin_t bin,
                    T threshold, T left_value, T right_value) {
    assert(feature_[n] == no_feature && feature != no_feature);
    features_ = std::max(features_, std::size_t{feature} + 1);
    auto const l = static_cast<std::uint32_t>(size());
    feature_[n] = feature;
    bin_[n] = bin;
    threshold_[n] = threshold;
    child_[n] = l;
    push(left_value);
    push(right_value);
    return l;
  }

  //! Leaf (node index) of every row of raw (T) or binned (bin_t) features.
  template <concepts::features_of<T> U>
  void leaf_indices(matrix<U> const &x, std::span<std::uint32_t> idx) const {
    assert(idx.size() == x.rows());
    for (std::size_t r = 0; r < x.rows(); ++r) {
      std::uint32_t n = 0;
      while (feature_[n] != no_feature)
        n = child_[n] + !(x(r, feature_[n]) < cut<U>(n));
      idx[r] = n;
    }
  }

  friend bool operator==(tree const &, tree const &) = default;

private:
  template <typename U> U cut(std::size_t n) const noexcept {
    if constexpr (std::same_as<U, bin_t>)
      return bin_[n];
    else
      return threshold_[n];
  }

  void push(T value) {
    feature_.push_back(no_feature);
    bin_.push_back(0);
    threshold_.push_back(T{0});
    child_.push_back(0);
    value_.push_back(value);
  }

  std::vector<std::uint32_t> feature_;
  std::vector<bin_t> bin_;
  std::vector<T> threshold_;
  std::vector<std::uint32_t> child_;
  std::vector<T> value_;
  std::size_t features_ = 0;
};
} // namespace onodrim
