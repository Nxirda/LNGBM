#pragma once

#include <onodrim/detail/detail.hpp>
#include <onodrim/types/matrix.hpp>
#include <onodrim/utils/criteria.hpp>

namespace onodrim {
//! Type of a bin index: training reads one byte per (sample, feature).
using bin_t = std::uint8_t;

//! Largest number of bins of a feature.
inline constexpr std::size_t max_bins = 256;

//! @brief Per-feature cut points turning values into bin indices.
//!
//! Built once per dataset from any criteria. With cuts c_1 < ... < c_k of a
//! feature (k < max_bins), bin(x) is the number of cuts <= x, so bin b holds
//! [c_b, c_{b+1}) and the split "bin < b goes left" is exactly
//! "x < threshold(f, b) goes left" on raw values.
template <concepts::arithmetic T> class bin_mapper {
public:
  using value_type = T;

  bin_mapper() = default;

  //! Computes the cuts of every column of x with criteria. A criteria
  //! giving more than max_bins - 1 cuts is thinned to evenly spaced ones.
  template <typename C>
    requires concepts::criteria<std::remove_cvref_t<C>, T>
  bin_mapper(matrix<T> const &x, C &&criteria) {
    std::remove_cvref_t<C> c(ONODRIM_FWD(criteria));
    cuts_.reserve(x.cols());
    for (std::size_t f = 0; f < x.cols(); ++f)
      cuts_.push_back(thin(c(x.column(f))));
  }

  [[nodiscard]] std::size_t features() const noexcept { return cuts_.size(); }

  //! Number of bins of feature f, in [1, max_bins].
  [[nodiscard]] std::size_t bins(std::size_t f) const noexcept {
    return cuts_[f].size() + 1;
  }

  //! Largest number of bins over all features (0 without features).
  [[nodiscard]] std::size_t max_bins_used() const noexcept {
    std::size_t m = 0;
    for (auto const &c : cuts_)
      m = std::max(m, c.size() + 1);
    return m;
  }

  [[nodiscard]] std::span<T const> cuts(std::size_t f) const noexcept {
    return cuts_[f];
  }

  //! Bin of value x for feature f.
  [[nodiscard]] bin_t bin(std::size_t f, T x) const noexcept {
    auto const &c = cuts_[f];
    return static_cast<bin_t>(std::ranges::upper_bound(c, x) - c.begin());
  }

  //! Raw threshold equivalent to "bin < b", for b in [1, bins(f)).
  [[nodiscard]] T threshold(std::size_t f, std::size_t b) const noexcept {
    return cuts_[f][b - 1];
  }

  //! Bins every value of x, keeping its column-major layout.
  [[nodiscard]] matrix<bin_t> transform(matrix<T> const &x) const {
    if (x.cols() != features())
      throw std::invalid_argument("bin_mapper: expected " +
                                  std::to_string(features()) +
                                  " features, got " + std::to_string(x.cols()));

    matrix<bin_t> out(x.rows(), x.cols());
    for (std::size_t f = 0; f < x.cols(); ++f) {
      auto const in = x.column(f);
      auto const o = out.column(f);
      for (std::size_t r = 0; r < in.size(); ++r)
        o[r] = bin(f, in[r]);
    }
    return out;
  }

private:
  static std::vector<T> thin(std::vector<T> cuts) {
    constexpr std::size_t keep = max_bins - 1;
    if (cuts.size() <= keep)
      return cuts;

    // Strictly increasing indices, so the kept cuts stay sorted and unique
    std::vector<T> kept(keep);
    for (std::size_t i = 0; i < keep; ++i)
      kept[i] = cuts[(i * cuts.size()) / keep];
    return kept;
  }

  std::vector<std::vector<T>> cuts_;
};
} // namespace onodrim
