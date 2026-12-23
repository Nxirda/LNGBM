#pragma once

#include <onodrim/detail/detail.hpp>
#include <onodrim/train/binning.hpp>

namespace onodrim {
//! @brief What a growth policy reads to grow one tree.
//!
//! rows lists the samples of the tree (a bootstrap may repeat some); the
//! policy partitions it in place, node by node, so no index vector is ever
//! copied. grad and hess are indexed by sample.
template <std::floating_point T> struct grow_input {
  matrix<bin_t> const &bins;
  bin_mapper<T> const &mapper;
  std::span<T const> grad;
  std::span<T const> hess;
  std::span<std::uint32_t> rows;
};

namespace concepts {
//! A growth policy G grows a Tree in place: g(tree, input).
template <typename G, typename Tree>
concept growth =
    requires(G const &g, Tree &t, grow_input<typename Tree::value_type> in) {
      g(t, in);
    };
} // namespace concepts
} // namespace onodrim
