#pragma once

#include <onodrim/detail/detail.hpp>
#include <onodrim/model/ensemble.hpp>
#include <onodrim/train/grow_input.hpp>
#include <onodrim/train/loss.hpp>
#include <onodrim/utils/metric.hpp>

namespace onodrim {
//! Outcome of a k-fold cross-validation: the metric of every fold and its
//! statistics over the folds. The metric is an error (lower is better).
template <std::floating_point T> struct cv_result {
  std::vector<T> folds; //!< Metric of each fold, in fold order.
  T mean = T{};         //!< Mean of the folds.
  T deviation = T{};    //!< Sample standard deviation of the folds.

  friend bool operator==(cv_result const &, cv_result const &) = default;
};

//! @brief Deterministic partition of rows 0..n-1 into k folds.
//!
//! The rows are shuffled with a seed and dealt round-robin into the folds,
//! so the folds are disjoint, cover every row and differ in size by at most
//! one. Two calls with the same seed produce the same folds.
[[nodiscard]] inline std::vector<std::vector<std::uint32_t>>
k_fold_partition(std::size_t n, std::size_t k, std::uint64_t seed) {
  if (k < 2)
    throw std::invalid_argument("k_fold_partition: k must be at least 2");
  if (k > n)
    throw std::invalid_argument(
        "k_fold_partition: k cannot exceed the number of rows");

  std::vector<std::uint32_t> rows(n);
  std::iota(rows.begin(), rows.end(), 0U);
  std::shuffle(rows.begin(), rows.end(), std::mt19937_64(seed));

  std::vector<std::vector<std::uint32_t>> folds(k);
  for (std::size_t i = 0; i < n; ++i)
    folds[i % k].push_back(rows[i]);
  return folds;
}

//! Rows idx of d, as a new dataset (column names are kept).
template <concepts::arithmetic T>
[[nodiscard]] dataset<T> select_rows(dataset<T> const &d,
                                     std::span<std::uint32_t const> idx) {
  dataset<T> o;
  o.features = matrix<T>(idx.size(), d.features_count());
  o.target.resize(idx.size());
  o.feature_names = d.feature_names;
  o.target_name = d.target_name;
  for (std::size_t i = 0; i < idx.size(); ++i) {
    for (std::size_t c = 0; c < d.features_count(); ++c)
      o.features(i, c) = d.features(idx[i], c);
    o.target[i] = d.target[idx[i]];
  }
  return o;
}

//! @brief k-fold cross-validation of a training configuration.
//!
//! For each fold, the model is retrained from scratch on the other folds and
//! scored on the held-out fold with the metric. The binning criteria are
//! recomputed inside every training fold too, so nothing about the held-out
//! rows leaks into the model. The same seed gives the same folds and the
//! same scores (training is deterministic for a seed).
template <std::floating_point T, typename E, typename G, typename C, typename L,
          typename M>
  requires concepts::growth<G, typename G::tree_type> &&
           concepts::ensembling<E, ensemble<typename G::tree_type>, G, L> &&
           concepts::criteria<std::remove_cvref_t<C>, T> &&
           concepts::loss<L, T> && concepts::metric<M, T>
[[nodiscard]] cv_result<T> cross_validate(dataset<T> const &data, std::size_t k,
                                          std::uint64_t seed, E const &policy,
                                          G const &growth, C const &criteria,
                                          L const &loss, M const &metric) {
  if (!data.has_target())
    throw std::invalid_argument("cross_validate: data needs a target");
  auto const folds = k_fold_partition(data.rows(), k, seed);

  cv_result<T> out;
  out.folds.reserve(folds.size());
  std::vector<std::uint8_t> held(data.rows(), 0);
  std::vector<std::uint32_t> train_rows;
  train_rows.reserve(data.rows());

  for (auto const &fold : folds) {
    for (auto const r : fold)
      held[r] = 1;
    train_rows.clear();
    for (std::size_t r = 0; r < data.rows(); ++r)
      if (!held[r])
        train_rows.push_back(static_cast<std::uint32_t>(r));
    for (auto const r : fold)
      held[r] = 0;

    auto const train_data = select_rows(data, train_rows);
    auto const held_data = select_rows(data, fold);
    ensemble<typename G::tree_type> const model(train_data, policy, growth,
                                                criteria, loss);
    auto const pred = predict(model, held_data.features);
    out.folds.push_back(
        metric(std::span<T const>(held_data.target), std::span<T const>(pred)));
  }

  out.mean = T{0};
  for (auto const v : out.folds)
    out.mean += v;
  out.mean /= static_cast<T>(out.folds.size());

  out.deviation = T{0};
  for (auto const v : out.folds) {
    auto const d = v - out.mean;
    out.deviation += d * d;
  }
  out.deviation =
      std::sqrt(out.deviation / static_cast<T>(out.folds.size() - 1));
  return out;
}

namespace concepts {
//! A candidate configuration of a hyper-parameter search: a named
//! (policy, growth) pair that cross_validate can evaluate.
template <typename C>
concept candidate = requires(C const &c) {
  { c.name } -> std::convertible_to<std::string_view>;
  c.policy;
  c.growth;
};
} // namespace concepts

//! Winning configuration of a hyper-parameter search.
template <std::floating_point T> struct best_config {
  std::size_t index = 0; //!< Index of the candidate in the input tuple.
  std::string name;      //!< Name of the winning candidate.
  cv_result<T> result;   //!< Its cross-validation result.

  friend bool operator==(best_config const &, best_config const &) = default;
};

namespace _ {
template <std::floating_point T, typename Tuple, typename C, typename L,
          typename M, std::size_t... Is>
[[nodiscard]] best_config<T>
search_impl(std::index_sequence<Is...>, dataset<T> const &data, std::size_t k,
            std::uint64_t seed, Tuple const &candidates, C const &criteria,
            L const &loss, M const &metric) {
  static_assert(
      (concepts::candidate<
           std::remove_cvref_t<decltype(kumi::get<Is>(candidates))>> &&
       ...));
  if constexpr (sizeof...(Is) == 0) {
    throw std::invalid_argument(
        "search_best: at least one candidate is required");
  } else {
    std::array<cv_result<T>, sizeof...(Is)> results{cross_validate(
        data, k, seed, kumi::get<Is>(candidates).policy,
        kumi::get<Is>(candidates).growth, criteria, loss, metric)...};
    std::array<std::string, sizeof...(Is)> names{
        std::string(kumi::get<Is>(candidates).name)...};

    best_config<T> best{0, names[0], results[0]};
    for (std::size_t i = 1; i < results.size(); ++i)
      if (results[i].mean < best.result.mean)
        best = {i, names[i], results[i]};
    return best;
  }
}
} // namespace _

//! @brief Hyper-parameter search: k-fold cross-validates every candidate and
//! returns the one with the smallest mean metric.
//!
//! candidates is a product type (e.g. a kumi::tuple) of named (policy,
//! growth) pairs, so each candidate
//! @code
//! struct candidate {
//!   std::string_view name;
//!   onodrim::boosting policy;
//!   onodrim::level_wise<double> growth;
//! };
//! @endcode
//! All candidates share the same binning criteria, loss and metric; only
//! their policy and growth vary. All built-in metrics are errors, so a
//! smaller mean is better. The folds are the same for every candidate, which
//! makes the comparison fair.
template <std::floating_point T, typename Tuple, typename C, typename L,
          typename M>
  requires kumi::is_product_type_v<std::remove_cvref_t<Tuple>>
[[nodiscard]] best_config<T>
search_best(dataset<T> const &data, std::size_t k, std::uint64_t seed,
            Tuple const &candidates, C const &criteria, L const &loss,
            M const &metric) {
  return _::search_impl(std::make_index_sequence<kumi::size_v<Tuple>>(), data,
                        k, seed, candidates, criteria, loss, metric);
}
} // namespace onodrim
