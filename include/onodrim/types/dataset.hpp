#pragma once

#include <onodrim/detail/detail.hpp>
#include <onodrim/types/matrix.hpp>

namespace onodrim {
//! Aligned contiguous storage for a single column of values.
template <concepts::arithmetic T>
using aligned_vector = std::vector<T, eve::aligned_allocator<T>>;

//! @brief Features, optional target and column names of a tabular dataset.
//!
//! Pure storage: parsing lives in onodrim/io. Column names are always set
//! (generated when the source has none), so an empty target_name means the
//! dataset is unlabelled (e.g. data to predict on).
template <concepts::arithmetic T> struct dataset {
  using value_type = T;

  matrix<T> features;
  aligned_vector<T> target;
  std::vector<std::string> feature_names;
  std::string target_name;

  [[nodiscard]] std::size_t rows() const noexcept { return features.rows(); }
  [[nodiscard]] std::size_t features_count() const noexcept {
    return features.cols();
  }
  [[nodiscard]] bool has_target() const noexcept {
    return !target_name.empty();
  }

  friend bool operator==(dataset const &, dataset const &) = default;
};
} // namespace onodrim
