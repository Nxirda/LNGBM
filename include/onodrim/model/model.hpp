#pragma once

#include <onodrim/detail/detail.hpp>
#include <onodrim/train/binning.hpp>
#include <onodrim/types/dataset.hpp>

namespace onodrim {
namespace concepts {
//! Feature element types a model predicts from: raw values or bins.
template <typename U, typename T>
concept features_of = std::same_as<U, T> || std::same_as<U, bin_t>;

//! @brief A tree model maps each sample to an index into values().
//!
//! m.leaf_indices(x, idx) writes, for every row of x (raw or binned), the
//! index of its value; the prediction of the row is values()[idx].
//! m.required_features() is the number of columns x must have at least.
//! This is all the free functions predict and scale need.
template <typename M>
concept tree_model =
    requires(M &m, M const &cm, matrix<typename M::value_type> const &x,
             matrix<bin_t> const &b, std::span<std::uint32_t> idx) {
      typename M::value_type;
      { m.values() } -> std::same_as<std::span<typename M::value_type>>;
      { cm.values() } -> std::same_as<std::span<typename M::value_type const>>;
      cm.leaf_indices(x, idx);
      cm.leaf_indices(b, idx);
      { cm.required_features() } -> std::convertible_to<std::size_t>;
    };
} // namespace concepts

namespace _ {
//! Throws unless out has one element per row of x.
inline void check_output(std::size_t rows, std::size_t out) {
  if (out != rows)
    throw std::invalid_argument("predict: " + std::to_string(rows) +
                                " rows but an output of size " +
                                std::to_string(out));
}
} // namespace _

//! @brief out[r] += s * prediction of row r of x, for any tree model.
//!
//! @throws std::invalid_argument when x has fewer columns than the model
//!         splits on, or out has not one element per row.
template <concepts::tree_model M, typename U>
  requires concepts::features_of<U, typename M::value_type>
void predict(M const &m, matrix<U> const &x,
             std::span<typename M::value_type> out,
             typename M::value_type s = 1) {
  _::check_output(x.rows(), out.size());
  if (x.cols() < m.required_features())
    throw std::invalid_argument("predict: the tree splits on feature " +
                                std::to_string(m.required_features() - 1) +
                                " but the input has " +
                                std::to_string(x.cols()) + " columns");
  std::vector<std::uint32_t> idx(x.rows());
  m.leaf_indices(x, std::span<std::uint32_t>(idx));
  auto const values = m.values();
  for (std::size_t r = 0; r < idx.size(); ++r)
    out[r] += s * values[idx[r]];
}

//! Multiplies every value of a tree model by s (e.g. a learning rate).
template <concepts::tree_model M> void scale(M &m, typename M::value_type s) {
  for (auto &v : m.values())
    v *= s;
}

namespace concepts {
//! A predictor supports predict(m, x, out, s) on features of type U.
template <typename M, typename U>
concept predictor = requires(M const &m, matrix<U> const &x,
                             std::span<typename M::value_type> out) {
  predict(m, x, out, typename M::value_type{1});
};
} // namespace concepts

//! Predictions of every row of x, for any predictor (tree or ensemble).
template <typename M, typename U>
  requires concepts::predictor<M, U>
[[nodiscard]] aligned_vector<typename M::value_type>
predict(M const &m, matrix<U> const &x) {
  aligned_vector<typename M::value_type> out(x.rows(), 0);
  predict(m, x, std::span<typename M::value_type>(out));
  return out;
}
} // namespace onodrim
