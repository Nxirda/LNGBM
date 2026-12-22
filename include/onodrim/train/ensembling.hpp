#pragma once

#include <onodrim/detail/detail.hpp>
#include <onodrim/model/ensemble.hpp>
#include <onodrim/train/grow_input.hpp>

namespace onodrim {
//! @brief Bagging: independent trees on bootstrap samples, averaged.
//!
//! Each tree fits the loss's gradients at a zero prediction (for the
//! squared loss, the target itself) on n * sample_ratio rows drawn with
//! replacement. V1's random forest, without the per-node re-binning.
struct bagging {
  std::size_t trees = 100;
  double sample_ratio = 1.0;
  std::uint64_t seed = 0;

  template <typename Tree, typename G, typename L>
  void operator()(ensemble<Tree> &model,
                  fit_input<typename Tree::value_type> in, G const &growth,
                  L const &loss) const {
    using T = typename Tree::value_type;
    std::size_t const n = in.data.rows();

    // Gradients at a zero prediction, the same for every tree
    aligned_vector<T> const zero(n, T{0});
    aligned_vector<T> g(n), h(n);
    loss.gradients(std::span<T const>(in.data.target), std::span<T const>(zero),
                   std::span<T>(g), std::span<T>(h));

    std::size_t const m = std::max<std::size_t>(
        1, static_cast<std::size_t>(sample_ratio * static_cast<double>(n)));
    std::mt19937_64 engine(seed);
    std::uniform_int_distribution<std::uint32_t> draw(
        0, static_cast<std::uint32_t>(n - 1));
    std::vector<std::uint32_t> rows(m);

    model = ensemble<Tree>(
        T{0}, T{1} / static_cast<T>(std::max<std::size_t>(1, trees)));
    for (std::size_t t = 0; t < trees; ++t) {
      for (auto &r : rows)
        r = draw(engine);
      model.add(Tree(grow_input<T>{in.bins, in.mapper, g, h, rows}, growth));
    }
  }
};

//! @brief Gradient boosting: each tree fits the gradients of the current
//! prediction, added with a learning rate.
//!
//! subsample < 1 trains each tree on that fraction of rows, drawn without
//! replacement (stochastic gradient boosting).
struct boosting {
  std::size_t trees = 100;
  double learning_rate = 0.1;
  double subsample = 1.0;
  std::uint64_t seed = 0;

  template <typename Tree, typename G, typename L>
  void operator()(ensemble<Tree> &model,
                  fit_input<typename Tree::value_type> in, G const &growth,
                  L const &loss) const {
    using T = typename Tree::value_type;
    std::size_t const n = in.data.rows();
    std::span<T const> const y(in.data.target);

    T const base = loss.init(y);
    T const rate = static_cast<T>(learning_rate);
    model = ensemble<Tree>(base, rate);

    aligned_vector<T> p(n, base), g(n), h(n);
    std::vector<std::uint32_t> all(n);
    std::iota(all.begin(), all.end(), 0U);
    std::size_t const m = std::clamp<std::size_t>(
        static_cast<std::size_t>(subsample * static_cast<double>(n)), 1, n);
    std::mt19937_64 engine(seed);
    std::vector<std::uint32_t> rows(m);

    for (std::size_t t = 0; t < trees; ++t) {
      loss.gradients(y, std::span<T const>(p), std::span<T>(g),
                     std::span<T>(h));

      if (m == n)
        std::ranges::copy(all, rows.begin());
      else
        std::ranges::sample(all, rows.begin(), static_cast<std::ptrdiff_t>(m),
                            engine);

      Tree tree(grow_input<T>{in.bins, in.mapper, g, h, rows}, growth);
      predict(tree, in.bins, std::span<T>(p), rate); // update on bins
      model.add(std::move(tree));
    }
  }
};
} // namespace onodrim
