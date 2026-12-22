#pragma once

#include <onodrim/detail/detail.hpp>
#include <onodrim/train/binning.hpp>
#include <onodrim/types/dataset.hpp>

namespace onodrim {
//! Gradient sums of a node, or of one side of a split.
template <std::floating_point T> struct node_stats {
  T grad{0};
  T hess{0};
  T count{0};

  friend bool operator==(node_stats const &, node_stats const &) = default;
};

//! @brief Gradient statistics of one tree node, per feature and bin.
//!
//! Layout: one aligned buffer [stat][feature][bin] with the stats gradient
//! sum, hessian sum and sample count, all stored as T. Each (stat, feature)
//! run holds stride() bins, a multiple of the SIMD width of T, so it starts
//! aligned and its padding (zero) can be processed by whole SIMD registers.
//! Consequences:
//! - split search scans contiguous, aligned bins of one feature;
//! - the histogram of a sibling, parent - child, is one SIMD pass over the
//!   whole buffer.
template <std::floating_point T> class histogram {
public:
  using value_type = T;
  static constexpr std::size_t stats = 3;

  histogram() = default;

  //! Empty (zero) histogram of features features with up to bins bins.
  histogram(std::size_t features, std::size_t bins)
      : features_(features), stride_(matrix<T>::padded(bins)),
        data_(stats * features * stride_, T{0}) {}

  //! @brief Histogram of the samples rows.
  //!
  //! @param bins     Binned features of all samples.
  //! @param bins_used Largest number of bins of a feature.
  //! @param rows     Samples of the node.
  //! @param g        Gradients in the order of rows: g[k] belongs to rows[k]
  //!                 (gathered once per node, so feature loops read them
  //!                 sequentially).
  //! @param h        Hessians in the order of rows.
  histogram(matrix<bin_t> const &bins, std::size_t bins_used,
            std::span<std::uint32_t const> rows, std::span<T const> g,
            std::span<T const> h)
      : histogram(bins.cols(), bins_used) {
    assert(g.size() == rows.size() && h.size() == rows.size());
    for (std::size_t f = 0; f < features_; ++f) {
      auto const col = bins.column(f);
      T *const gs = grad(f).data();
      T *const hs = hess(f).data();
      T *const ns = count(f).data();
      for (std::size_t k = 0; k < rows.size(); ++k) {
        auto const b = col[rows[k]];
        gs[b] += g[k];
        hs[b] += h[k];
        ns[b] += T{1};
      }
    }
  }

  [[nodiscard]] std::size_t features() const noexcept { return features_; }
  //! Distance, in elements, between two consecutive bin runs.
  [[nodiscard]] std::size_t stride() const noexcept { return stride_; }

  [[nodiscard]] std::span<T> grad(std::size_t f) noexcept { return run(0, f); }
  [[nodiscard]] std::span<T> hess(std::size_t f) noexcept { return run(1, f); }
  [[nodiscard]] std::span<T> count(std::size_t f) noexcept { return run(2, f); }
  [[nodiscard]] std::span<T const> grad(std::size_t f) const noexcept {
    return run(0, f);
  }
  [[nodiscard]] std::span<T const> hess(std::size_t f) const noexcept {
    return run(1, f);
  }
  [[nodiscard]] std::span<T const> count(std::size_t f) const noexcept {
    return run(2, f);
  }

  //! The whole buffer.
  [[nodiscard]] std::span<T> data() noexcept { return data_; }
  [[nodiscard]] std::span<T const> data() const noexcept { return data_; }

  //! In place: this (a parent) becomes this - child, the sibling of child.
  histogram &operator-=(histogram const &child) {
    assert(data_.size() == child.data_.size());
    auto const self = data();
    eve::algo::transform_to(eve::views::zip(self, child.data()), self,
                            [](auto pc) { return get<0>(pc) - get<1>(pc); });
    return *this;
  }

  //! Sibling of child: parent - child.
  friend histogram operator-(histogram parent, histogram const &child) {
    parent -= child;
    return parent;
  }

  friend bool operator==(histogram const &, histogram const &) = default;

private:
  [[nodiscard]] std::span<T> run(std::size_t stat, std::size_t f) noexcept {
    return {data_.data() + (stat * features_ + f) * stride_, stride_};
  }
  [[nodiscard]] std::span<T const> run(std::size_t stat,
                                       std::size_t f) const noexcept {
    return {data_.data() + (stat * features_ + f) * stride_, stride_};
  }

  std::size_t features_{0};
  std::size_t stride_{0};
  aligned_vector<T> data_;
};

//! Totals of the node described by h.
template <std::floating_point T> node_stats<T> totals(histogram<T> const &h) {
  if (h.features() == 0)
    return {};
  auto const sum = [](std::span<T const> s) {
    return eve::algo::reduce(s, T{0});
  };
  return {sum(h.grad(0)), sum(h.hess(0)), sum(h.count(0))};
}
} // namespace onodrim
