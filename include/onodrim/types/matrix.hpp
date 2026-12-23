#pragma once

#include <onodrim/detail/detail.hpp>

namespace onodrim {
//! @brief Dense, homogeneous, column-major matrix.
//!
//! Columns (features) are stored contiguously, one after the other. Each
//! column occupies ld() elements, where ld() is rows() rounded up to a
//! multiple of the SIMD width of T. As the buffer itself is SIMD-aligned,
//! every column starts on an aligned address. Padding elements are always
//! value-initialized (zero) so SIMD loops may safely process whole columns
//! including their tail.
//!
//! The layout is the BLAS/LAPACK one: column-major, data() as the matrix and
//! ld() as its leading dimension. For float and double, view(m) gives the
//! meatballs view that the BLAS routines (mbs::gemv, mbs::gemm, ...) take,
//! and each column() is a std::span, which they take as a vector.
template <concepts::arithmetic T,
          typename Allocator = eve::aligned_allocator<T>>
class matrix {
public:
  using value_type = T;
  using size_type = std::size_t;
  using allocator_type = Allocator;

  //! Number of elements every column's storage is a multiple of.
  static constexpr size_type lanes = eve::expected_width_v<T>;

  matrix() = default;

  matrix(size_type rows, size_type cols, T value = T{})
      : rows_(rows), cols_(cols), ld_(padded(rows)), storage_(ld_ * cols, T{}) {
    if (value != T{})
      for (size_type c = 0; c < cols_; ++c)
        std::ranges::fill(column(c), value);
  }

  [[nodiscard]] size_type rows() const noexcept { return rows_; }
  [[nodiscard]] size_type cols() const noexcept { return cols_; }
  //! Leading dimension: distance, in elements, between two columns.
  [[nodiscard]] size_type ld() const noexcept { return ld_; }
  [[nodiscard]] bool empty() const noexcept { return rows_ == 0 || cols_ == 0; }

  [[nodiscard]] T &operator()(size_type r, size_type c) noexcept {
    return storage_[c * ld_ + r];
  }
  [[nodiscard]] T const &operator()(size_type r, size_type c) const noexcept {
    return storage_[c * ld_ + r];
  }

  //! View on the rows() logical elements of column c.
  [[nodiscard]] std::span<T> column(size_type c) noexcept {
    return {storage_.data() + c * ld_, rows_};
  }
  [[nodiscard]] std::span<T const> column(size_type c) const noexcept {
    return {storage_.data() + c * ld_, rows_};
  }

  [[nodiscard]] T *data() noexcept { return storage_.data(); }
  [[nodiscard]] T const *data() const noexcept { return storage_.data(); }

  //! Compares shapes and logical elements (padding is ignored).
  friend bool operator==(matrix const &a, matrix const &b) noexcept {
    if (a.rows_ != b.rows_ || a.cols_ != b.cols_)
      return false;
    for (size_type c = 0; c < a.cols_; ++c)
      if (!std::ranges::equal(a.column(c), b.column(c)))
        return false;
    return true;
  }

  //! Rounds n up to the next multiple of lanes.
  [[nodiscard]] static constexpr size_type padded(size_type n) noexcept {
    return (n + lanes - 1) / lanes * lanes;
  }

private:
  size_type rows_{0};
  size_type cols_{0};
  size_type ld_{0};
  std::vector<T, Allocator> storage_;
};

//! @brief The meatballs view of a matrix, for the BLAS routines.
//!
//! Column-major, with ld() as the leading dimension: the view covers the
//! rows() x cols() logical elements, never the padding.
template <std::floating_point T, typename A>
[[nodiscard]] mbs::matrix_view<T> view(matrix<T, A> &m) noexcept {
  return {m.data(), static_cast<std::ptrdiff_t>(m.rows()),
          static_cast<std::ptrdiff_t>(m.cols()), mbs::layout::col_major,
          static_cast<std::ptrdiff_t>(m.ld())};
}

//! @brief The read-only meatballs view of a matrix.
template <std::floating_point T, typename A>
[[nodiscard]] mbs::matrix_view<T const> view(matrix<T, A> const &m) noexcept {
  return {m.data(), static_cast<std::ptrdiff_t>(m.rows()),
          static_cast<std::ptrdiff_t>(m.cols()), mbs::layout::col_major,
          static_cast<std::ptrdiff_t>(m.ld())};
}
} // namespace onodrim
