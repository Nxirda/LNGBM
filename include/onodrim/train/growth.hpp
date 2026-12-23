#pragma once

#include <onodrim/detail/detail.hpp>
#include <onodrim/model/oblivious_tree.hpp>
#include <onodrim/model/tree.hpp>
#include <onodrim/train/binning.hpp>
#include <onodrim/train/grow_input.hpp>
#include <onodrim/train/histogram.hpp>
#include <onodrim/train/split.hpp>

namespace onodrim {
namespace _ {
//! Samples [begin, end) of the rows of a grow_input.
struct row_range {
  std::size_t begin = 0;
  std::size_t end = 0;
  [[nodiscard]] std::size_t size() const noexcept { return end - begin; }
};

//! Histogram builder reusing its gradient gathering buffers.
template <std::floating_point T> class histogram_builder {
public:
  explicit histogram_builder(grow_input<T> const &in)
      : in_(in), bins_(in.mapper.max_bins_used()) {}

  histogram<T> build(row_range r) {
    auto const rows = in_.rows.subspan(r.begin, r.size());
    g_.resize(rows.size());
    h_.resize(rows.size());
    for (std::size_t k = 0; k < rows.size(); ++k) {
      g_[k] = in_.grad[rows[k]];
      h_[k] = in_.hess[rows[k]];
    }
    return {in_.bins, bins_, rows, std::span<T const>(g_),
            std::span<T const>(h_)};
  }

private:
  grow_input<T> const &in_;
  std::size_t bins_;
  aligned_vector<T> g_, h_;
};

//! Moves the samples of r with bin < b on feature f first; returns the
//! end of that left part.
template <std::floating_point T>
std::size_t partition(grow_input<T> const &in, row_range r, std::size_t f,
                      std::size_t b) {
  auto const col = in.bins.column(f);
  auto const first = in.rows.begin() + static_cast<std::ptrdiff_t>(r.begin);
  auto const last = in.rows.begin() + static_cast<std::ptrdiff_t>(r.end);
  auto const mid =
      std::partition(first, last, [&](std::uint32_t s) { return col[s] < b; });
  return static_cast<std::size_t>(mid - in.rows.begin());
}

//! Number of bins of every feature.
template <std::floating_point T>
std::vector<std::size_t> bins_per_feature(bin_mapper<T> const &m) {
  std::vector<std::size_t> b(m.features());
  for (std::size_t f = 0; f < b.size(); ++f)
    b[f] = m.bins(f);
  return b;
}

//! Gradient sums of the samples r.
template <std::floating_point T>
node_stats<T> sums(grow_input<T> const &in, row_range r) {
  node_stats<T> s;
  for (std::size_t k = r.begin; k < r.end; ++k) {
    s.grad += in.grad[in.rows[k]];
    s.hess += in.hess[in.rows[k]];
    s.count += T{1};
  }
  return s;
}
} // namespace _

//! @brief Level-by-level growth of a general flat tree (XGBoost style).
//!
//! Every node of a level is split on its own best split, up to max_depth.
//! Only the smaller child's histogram is built: the larger one is the
//! parent's minus it.
template <std::floating_point T> struct level_wise {
  using tree_type = tree<T>;

  std::size_t max_depth = 6;
  split_params<T> split = {};

  //! Grows t, which must be a single leaf, on in.
  void operator()(tree<T> &t, grow_input<T> in) const {
    split_finder<T> finder(split);
    _::histogram_builder<T> builder(in);
    auto const nbins = _::bins_per_feature(in.mapper);

    struct node {
      std::size_t index;
      _::row_range rows;
      histogram<T> hist;
    };

    _::row_range const all{0, in.rows.size()};
    auto const root = _::sums(in, all);
    t.values()[0] = leaf_value(root.grad, root.hess, split.lambda);
    if (max_depth == 0 || all.size() == 0)
      return;

    std::vector<node> level;
    level.push_back({0, all, builder.build(all)});

    for (std::size_t depth = 0; depth < max_depth && !level.empty(); ++depth) {
      bool const last = depth + 1 == max_depth;
      std::vector<node> next;

      for (auto &n : level) {
        auto const s = finder(n.hist, nbins);
        if (!s.found())
          continue;

        auto const mid = _::partition(in, n.rows, s.feature, s.bin);
        auto const l = t.split(
            n.index, static_cast<std::uint32_t>(s.feature),
            static_cast<bin_t>(s.bin), in.mapper.threshold(s.feature, s.bin),
            leaf_value(s.left.grad, s.left.hess, split.lambda),
            leaf_value(s.right.grad, s.right.hess, split.lambda));
        if (last)
          continue;

        _::row_range const left{n.rows.begin, mid};
        _::row_range const right{mid, n.rows.end};
        bool const left_small = left.size() <= right.size();

        auto small = builder.build(left_small ? left : right);
        n.hist -= small; // the parent becomes the larger child
        next.push_back(
            {l, left, left_small ? std::move(small) : std::move(n.hist)});
        next.push_back(
            {l + 1, right, left_small ? std::move(n.hist) : std::move(small)});
      }
      level = std::move(next);
    }
  }
};

//! @brief Growth of an oblivious tree: one split per level, chosen to
//! maximize the sum of the gains over all nodes of the level.
//!
//! Empty nodes are allowed (they predict 0), so min_samples_leaf only
//! applies through the nodes' gains being summed.
template <std::floating_point T> struct oblivious {
  using tree_type = oblivious_tree<T>;

  std::size_t depth = 6;
  split_params<T> split = {
      .lambda = T{1}, .min_gain = T{0}, .min_samples_leaf = T{0}};

  //! Grows t, which must be of depth 0, on in.
  void operator()(oblivious_tree<T> &t, grow_input<T> in) const {
    split_finder<T> finder(split);
    _::histogram_builder<T> builder(in);
    auto const nbins = _::bins_per_feature(in.mapper);
    std::size_t const features = nbins.size();

    _::row_range const all{0, in.rows.size()};
    auto const root = _::sums(in, all);
    t.values()[0] = leaf_value(root.grad, root.hess, split.lambda);
    if (depth == 0 || all.size() == 0)
      return;

    // Nodes of the current level, indexed by their leaf bits so far
    std::vector<_::row_range> nodes{all};
    std::vector<histogram<T>> hists;
    hists.push_back(builder.build(all));
    std::vector<std::vector<T>> total(features);

    for (std::size_t d = 0; d < depth; ++d) {
      // Sum of the gains of every split over the nodes of the level
      for (std::size_t f = 0; f < features; ++f)
        total[f].assign(nbins[f] > 1 ? nbins[f] - 1 : 0, T{0});
      for (auto const &h : hists)
        for (std::size_t f = 0; f < features; ++f) {
          auto const g = finder.gains(h, f, nbins[f]);
          for (std::size_t k = 0; k < g.size(); ++k)
            total[f][k] += g[k];
        }

      T best = -std::numeric_limits<T>::infinity();
      std::size_t bf = 0, bb = 0;
      for (std::size_t f = 0; f < features; ++f)
        for (std::size_t k = 0; k < total[f].size(); ++k)
          if (total[f][k] > best) {
            best = total[f][k];
            bf = f;
            bb = k + 1;
          }
      if (!(best > split.min_gain))
        break;

      t.add_level({static_cast<std::uint32_t>(bf), static_cast<bin_t>(bb),
                   in.mapper.threshold(bf, bb)});

      // Children of node k: k (left, bit d = 0) and k | 2^d (right)
      std::size_t const width = nodes.size();
      std::vector<_::row_range> children(2 * width);
      std::vector<histogram<T>> child_hists(2 * width);
      bool const last = d + 1 == depth;
      for (std::size_t k = 0; k < width; ++k) {
        auto const mid = _::partition(in, nodes[k], bf, bb);
        children[k] = {nodes[k].begin, mid};
        children[k + width] = {mid, nodes[k].end};
        if (last)
          continue;

        bool const left_small =
            children[k].size() <= children[k + width].size();
        auto small =
            builder.build(left_small ? children[k] : children[k + width]);
        hists[k] -= small;
        child_hists[k] = left_small ? std::move(small) : std::move(hists[k]);
        child_hists[k + width] =
            left_small ? std::move(hists[k]) : std::move(small);
      }
      nodes = std::move(children);
      hists = std::move(child_hists);
    }

    auto const values = t.values();
    for (std::size_t k = 0; k < nodes.size(); ++k) {
      auto const s = _::sums(in, nodes[k]);
      values[k] = leaf_value(s.grad, s.hess, split.lambda);
    }
  }
};
} // namespace onodrim
