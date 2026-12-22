#pragma once

#include <onodrim/detail/detail.hpp>
#include <onodrim/model/model.hpp>
#include <onodrim/train/binning.hpp>
#include <onodrim/train/grow_input.hpp>
#include <onodrim/train/loss.hpp>
#include <onodrim/types/dataset.hpp>
#include <onodrim/utils/criterias/quantiles.hpp>

namespace onodrim {
//! What an ensembling policy trains on: the data and its binned features.
template <std::floating_point T> struct fit_input {
  dataset<T> const &data;
  bin_mapper<T> const &mapper;
  matrix<bin_t> const &bins;
};

namespace concepts {
//! An ensembling policy E trains a Model: e(model, input, growth, loss).
template <typename E, typename Model, typename G, typename L>
concept ensembling =
    requires(E const &e, Model &m, fit_input<typename Model::value_type> in,
             G const &g, L const &l) { e(m, in, g, l); };
} // namespace concepts

//! @brief Additive model: base + scale * sum of the trees' predictions.
//!
//! Bagging uses base 0 and scale 1 / trees (an average); boosting uses the
//! loss's initial constant as base and the learning rate as scale. Tree is
//! any concepts::tree_model, such as tree<T> or oblivious_tree<T>.
//!
//! Trained by its constructor, the tree type being deduced from the growth
//! policy:
//! @code
//! onodrim::ensemble model(data, onodrim::boosting{.trees = 200},
//!                         onodrim::level_wise<double>{.max_depth = 6});
//! auto p = onodrim::predict(model, data.features);
//! @endcode
template <concepts::tree_model Tree> class ensemble {
public:
  using tree_type = Tree;
  using value_type = typename Tree::value_type;
  using T = value_type;

  //! An empty model predicting base, for inputs of any width.
  explicit ensemble(T base = T{0}, T scale = T{1})
      : base_(base), scale_(scale) {}

  //! @brief An empty model predicting base, for inputs of features columns.
  //!
  //! names is empty or holds one name per feature.
  ensemble(T base, T scale, std::size_t features,
           std::vector<std::string> names = {})
      : base_(base), scale_(scale), features_(features),
        feature_names_(std::move(names)) {
    if (!feature_names_.empty() && feature_names_.size() != features_)
      throw std::invalid_argument(
          "ensemble: " + std::to_string(feature_names_.size()) +
          " feature names for " + std::to_string(features_) + " features");
  }

  //! @brief Trains a model.
  //!
  //! @param data     Training data, with a target.
  //! @param policy   Ensembling policy (bagging, boosting).
  //! @param growth   Tree growth policy (level_wise, oblivious).
  //! @param criteria Binning criteria (default: 255 quantile cuts).
  //! @param loss     Loss to minimize (default: squared loss).
  template <typename E, typename G, typename C = quantiles,
            typename L = squared_loss_t>
    requires concepts::growth<G, Tree> &&
             concepts::criteria<std::remove_cvref_t<C>, T> &&
             concepts::loss<L, T> && concepts::ensembling<E, ensemble, G, L>
  ensemble(dataset<T> const &data, E const &policy, G const &growth,
           C &&criteria = quantiles{255}, L const &loss = {})
      : ensemble() {
    if (!data.has_target() || data.rows() == 0)
      throw std::invalid_argument(
          "ensemble: training data needs a target and rows");

    bin_mapper<T> const mapper(data.features, ONODRIM_FWD(criteria));
    auto const bins = mapper.transform(data.features);
    policy(*this, fit_input<T>{data, mapper, bins}, growth, loss);

    // After the policy, which builds the model from scratch
    features_ = data.features_count();
    if (data.feature_names.size() == features_)
      feature_names_ = data.feature_names;
  }

  void add(Tree t) { trees_.push_back(std::move(t)); }

  [[nodiscard]] std::size_t size() const noexcept { return trees_.size(); }
  [[nodiscard]] std::span<Tree const> trees() const noexcept { return trees_; }
  [[nodiscard]] T base() const noexcept { return base_; }
  [[nodiscard]] T scale() const noexcept { return scale_; }
  //! Number of input columns, from training; 0 when unknown.
  [[nodiscard]] std::size_t features() const noexcept { return features_; }
  //! Names of the input columns, from training; may be empty.
  [[nodiscard]] std::span<std::string const> feature_names() const noexcept {
    return feature_names_;
  }

  friend bool operator==(ensemble const &, ensemble const &) = default;

private:
  T base_;
  T scale_;
  std::vector<Tree> trees_;
  std::size_t features_ = 0;
  std::vector<std::string> feature_names_;
};

template <std::floating_point T, typename E, typename G, typename... Rest>
ensemble(dataset<T> const &, E const &, G const &, Rest &&...)
    -> ensemble<typename G::tree_type>;

//! @brief out[r] += s * (base + scale * sum of the trees' predictions of
//! row r).
//!
//! @throws std::invalid_argument when x has not as many columns as the
//!         training data, or out has not one element per row.
template <typename Tree, typename U>
  requires concepts::features_of<U, typename Tree::value_type>
void predict(ensemble<Tree> const &m, matrix<U> const &x,
             std::span<typename Tree::value_type> out,
             typename Tree::value_type s = 1) {
  _::check_output(x.rows(), out.size());
  if (m.features() != 0 && x.cols() != m.features())
    throw std::invalid_argument(
        "predict: the model was trained on " + std::to_string(m.features()) +
        " features but the input has " + std::to_string(x.cols()) + " columns");
  for (auto &o : out)
    o += s * m.base();
  for (auto const &t : m.trees())
    predict(t, x, out, s * m.scale());
}

//! @brief Predictions of every row of data, checking its columns by name.
//!
//! When both the model and data have feature names, they must be the same,
//! in the same order: this catches reordered or renamed columns, which the
//! column count alone cannot.
//!
//! @throws std::invalid_argument on a name or column count mismatch.
template <typename Tree>
[[nodiscard]] aligned_vector<typename Tree::value_type>
predict(ensemble<Tree> const &m,
        dataset<typename Tree::value_type> const &data) {
  auto const names = m.feature_names();
  auto const &given = data.feature_names;
  if (!names.empty() && given.size() == data.features_count()) {
    auto const [a, b] = std::ranges::mismatch(names, given);
    if (a != names.end() || b != given.end()) {
      auto const k = static_cast<std::size_t>(a - names.begin());
      throw std::invalid_argument(
          "predict: column " + std::to_string(k) + " is '" +
          (b != given.end() ? *b : std::string("<missing>")) +
          "' but the model expects '" +
          (a != names.end() ? *a : std::string("<none>")) + "'");
    }
  }
  return predict(m, data.features);
}
} // namespace onodrim
