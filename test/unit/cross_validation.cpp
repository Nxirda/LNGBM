#define TTS_MAIN
#include <onodrim/io/csv.hpp>
#include <onodrim/train/cross_validation.hpp>
#include <onodrim/train/ensembling.hpp>
#include <onodrim/train/growth.hpp>
#include <onodrim/utils/criterias.hpp>
#include <onodrim/utils/metric.hpp>
#include <tts/tts.hpp>

#include <vector>

namespace {
onodrim::dataset<double> const &d1() {
  static onodrim::dataset<double> const ds =
      onodrim::read_csv<double>(ONODRIM_DATA_DIR "/d1.csv");
  return ds;
}

//! A named (policy, growth) pair for search_best. The policy type P is a
//! template so candidates may mix e.g. boosting and bagging.
template <typename P> struct cfg {
  std::string_view name;
  P policy;
  onodrim::level_wise<double> growth;
};
} // namespace

TTS_CASE("k_fold_partition - disjoint folds covering every row, balanced") {
  auto const folds = onodrim::k_fold_partition(97, 5, 42);
  TTS_EQUAL(folds.size(), std::size_t{5}, REQUIRED);

  std::vector<std::uint8_t> seen(97, 0);
  std::size_t total = 0;
  for (auto const &fold : folds) {
    for (auto const r : fold) {
      TTS_EXPECT_REQUIRED(r < 97);
      TTS_EXPECT(!seen[r]);
      seen[r] = 1;
      ++total;
    }
  }
  TTS_EQUAL(total, std::size_t{97});

  std::size_t min = folds[0].size(), max = folds[0].size();
  for (auto const &fold : folds)
    min = std::min(min, fold.size()), max = std::max(max, fold.size());
  TTS_EXPECT(max - min <= 1);
};

TTS_CASE("k_fold_partition - deterministic for a seed") {
  TTS_EXPECT(onodrim::k_fold_partition(97, 5, 42) ==
             onodrim::k_fold_partition(97, 5, 42));
  TTS_EXPECT(onodrim::k_fold_partition(97, 5, 42) !=
             onodrim::k_fold_partition(97, 5, 43));
};

TTS_CASE("k_fold_partition - rejects invalid k") {
  TTS_THROW((void)onodrim::k_fold_partition(10, 1, 0), std::invalid_argument);
  TTS_THROW((void)onodrim::k_fold_partition(10, 11, 0), std::invalid_argument);
};

TTS_CASE("select_rows - copies the selected rows and their names") {
  auto const &ds = d1();
  std::vector<std::uint32_t> const idx{0, 4, 8};
  auto const sub = onodrim::select_rows(ds, idx);

  TTS_EQUAL(sub.rows(), std::size_t{3});
  TTS_EQUAL(sub.features_count(), ds.features_count());
  TTS_EQUAL(sub.has_target(), ds.has_target());
  TTS_EQUAL(sub.target_name, ds.target_name);
  TTS_EQUAL(sub.feature_names, ds.feature_names);
  for (std::size_t c = 0; c < ds.features_count(); ++c)
    TTS_EQUAL(sub.features(0, c), ds.features(0, c));
  TTS_EQUAL(sub.features(2, 0), ds.features(8, 0));
  TTS_EQUAL(sub.target[0], ds.target[0]);
  TTS_EQUAL(sub.target[2], ds.target[8]);
};

TTS_CASE("cross_validate - deterministic for a seed, scoring every fold") {
  auto const &ds = d1();
  onodrim::boosting const policy{.trees = 5, .learning_rate = 0.3};
  onodrim::level_wise<double> const growth{.max_depth = 3};

  auto const run = [&](std::uint64_t seed) {
    return onodrim::cross_validate(ds, 3, seed, policy, growth,
                                   onodrim::quantiles{255},
                                   onodrim::squared_loss, onodrim::mape);
  };
  auto const a = run(0);
  auto const b = run(0);

  TTS_EXPECT(a == b);
  TTS_EQUAL(a.folds.size(), std::size_t{3}, REQUIRED);
  TTS_EQUAL(a.mean, (a.folds[0] + a.folds[1] + a.folds[2]) / 3.);
  for (auto const v : a.folds) {
    TTS_GREATER(v, 0.);
    // Beats predicting the mean (~114 % mape on this data)
    TTS_LESS(v, 80.);
  }
  TTS_EXPECT(a.deviation >= 0.);
};

TTS_CASE("cross_validate - rejects data without a target") {
  auto ds = d1();
  ds.target_name.clear();
  TTS_THROW((void)onodrim::cross_validate(
                ds, 3, 0, onodrim::boosting{}, onodrim::level_wise<double>{},
                onodrim::quantiles{255}, onodrim::squared_loss, onodrim::mape),
            std::invalid_argument);
};

TTS_CASE("search_best - returns the candidate with the smallest mean") {
  auto const &ds = d1();
  auto const candidates = kumi::make_tuple(
      cfg<onodrim::boosting>{
          "weak", onodrim::boosting{.trees = 1, .learning_rate = 0.5},
          onodrim::level_wise<double>{.max_depth = 1}},
      cfg<onodrim::boosting>{
          "strong", onodrim::boosting{.trees = 10, .learning_rate = 0.3},
          onodrim::level_wise<double>{.max_depth = 4}});

  auto const best =
      onodrim::search_best(ds, 2, 7, candidates, onodrim::quantiles{255},
                           onodrim::squared_loss, onodrim::mape);
  TTS_EQUAL(best.index, std::size_t{1});
  TTS_EQUAL(best.name, "strong");
  TTS_EQUAL(best.result.folds.size(), std::size_t{2}, REQUIRED);

  // The winner's score equals a direct cross_validation of its config
  auto const direct = onodrim::cross_validate(
      ds, 2, 7, kumi::get<1>(candidates).policy,
      kumi::get<1>(candidates).growth, onodrim::quantiles{255},
      onodrim::squared_loss, onodrim::mape);
  TTS_EXPECT(best.result == direct);
};

TTS_CASE("search_best - deterministic for a seed, fair folds") {
  auto const &ds = d1();
  auto const candidates = kumi::make_tuple(
      cfg<onodrim::boosting>{"a", onodrim::boosting{.trees = 3},
                             onodrim::level_wise<double>{}},
      cfg<onodrim::bagging>{"b", onodrim::bagging{.trees = 3},
                            onodrim::level_wise<double>{}});

  auto const a =
      onodrim::search_best(ds, 2, 7, candidates, onodrim::quantiles{255},
                           onodrim::squared_loss, onodrim::mape);
  auto const b =
      onodrim::search_best(ds, 2, 7, candidates, onodrim::quantiles{255},
                           onodrim::squared_loss, onodrim::mape);
  TTS_EXPECT(a == b);
  TTS_EQUAL(a.result.folds.size(), std::size_t{2}, REQUIRED);
};

TTS_CASE("search_best - rejects an empty candidate list") {
  auto const &ds = d1();
  auto const none = kumi::make_tuple();
  TTS_THROW((void)onodrim::search_best(ds, 2, 0, none, onodrim::quantiles{255},
                                       onodrim::squared_loss, onodrim::mape),
            std::invalid_argument);
};
