#define TTS_MAIN
#include <onodrim/io/csv.hpp>
#include <onodrim/train/ensembling.hpp>
#include <onodrim/train/growth.hpp>
#include <onodrim/utils/criterias.hpp>
#include <onodrim/utils/metric.hpp>
#include <tts/tts.hpp>

#include <random>

namespace {
//! Rows idx of d, as a new dataset.
onodrim::dataset<double> subset(onodrim::dataset<double> const &d,
                                std::span<std::size_t const> idx) {
  onodrim::dataset<double> o;
  o.features = onodrim::matrix<double>(idx.size(), d.features_count());
  o.target.resize(idx.size());
  o.feature_names = d.feature_names;
  o.target_name = d.target_name;
  for (std::size_t k = 0; k < idx.size(); ++k) {
    for (std::size_t c = 0; c < d.features_count(); ++c)
      o.features(k, c) = d.features(idx[k], c);
    o.target[k] = d.target[idx[k]];
  }
  return o;
}

//! d1.csv split 80 / 20 into train and test, with a fixed shuffle.
struct d1_split {
  onodrim::dataset<double> train, test;

  d1_split() {
    auto const ds = onodrim::read_csv<double>(ONODRIM_DATA_DIR "/d1.csv");
    std::vector<std::size_t> idx(ds.rows());
    std::iota(idx.begin(), idx.end(), 0);
    std::shuffle(idx.begin(), idx.end(), std::mt19937_64(0));
    auto const cut = idx.size() * 8 / 10;
    train = subset(ds, std::span<std::size_t const>(idx).first(cut));
    test = subset(ds, std::span<std::size_t const>(idx).subspan(cut));
  }
};

d1_split const &d1() {
  static d1_split const s;
  return s;
}

template <typename M> double test_mape(M const &m) {
  return onodrim::mape(d1().test.target,
                       onodrim::predict(m, d1().test.features));
}
} // namespace

TTS_CASE("squared loss - init and gradients") {
  std::vector<double> const y{1, 2, 3, 6};
  std::vector<double> const p{2, 2, 2, 2};
  std::vector<double> g(4), h(4);
  TTS_EQUAL(onodrim::squared_loss.init(std::span<double const>(y)), 3.);
  onodrim::squared_loss.gradients(std::span<double const>(y),
                                  std::span<double const>(p),
                                  std::span<double>(g), std::span<double>(h));
  TTS_ALL_EQUAL(g, (std::vector<double>{1, 0, -1, -4}));
  TTS_ALL_EQUAL(h, (std::vector<double>{1, 1, 1, 1}));
};

TTS_CASE("ensemble - tree type deduced from the growth policy") {
  auto const &tr = d1().train;
  onodrim::ensemble a(tr, onodrim::boosting{.trees = 2},
                      onodrim::level_wise<double>{.max_depth = 2});
  onodrim::ensemble b(tr, onodrim::bagging{.trees = 2},
                      onodrim::oblivious<double>{.depth = 2});
  TTS_TYPE_IS(decltype(a), onodrim::ensemble<onodrim::tree<double>>);
  TTS_TYPE_IS(decltype(b), onodrim::ensemble<onodrim::oblivious_tree<double>>);
  TTS_EQUAL(a.size(), std::size_t{2});
  TTS_EQUAL(b.scale(), 0.5);
};

TTS_CASE("ensemble - additive prediction, raw and binned agree") {
  auto const &tr = d1().train;
  onodrim::ensemble const m(tr, onodrim::boosting{.trees = 10},
                            onodrim::level_wise<double>{.max_depth = 4});

  // base + scale * sum of trees
  auto expected = onodrim::aligned_vector<double>(tr.rows(), m.base());
  for (auto const &t : m.trees())
    onodrim::predict(t, tr.features, std::span<double>(expected), m.scale());
  TTS_ALL_EQUAL(onodrim::predict(m, tr.features), expected);

  onodrim::bin_mapper<double> const mapper(tr.features,
                                           onodrim::quantiles{255});
  TTS_ALL_EQUAL(onodrim::predict(m, mapper.transform(tr.features)), expected);
};

TTS_CASE("ensemble - deterministic for a seed") {
  auto const &tr = d1().train;
  onodrim::bagging const policy{.trees = 5, .seed = 7};
  onodrim::level_wise<double> const growth{.max_depth = 5};
  onodrim::ensemble const a(tr, policy, growth);
  onodrim::ensemble const b(tr, policy, growth);
  onodrim::ensemble const c(tr, onodrim::bagging{.trees = 5, .seed = 8},
                            growth);
  TTS_EXPECT(a == b);
  TTS_EXPECT(a != c);

  onodrim::boosting const sub{.trees = 5, .subsample = 0.5, .seed = 3};
  TTS_EXPECT(onodrim::ensemble(tr, sub, growth) ==
             onodrim::ensemble(tr, sub, growth));
};

TTS_CASE("ensemble - accuracy on held-out d1 rows") {
  auto const &tr = d1().train;
  auto const &te = d1().test;
  onodrim::aligned_vector<double> const mean(
      te.rows(),
      onodrim::squared_loss.init(std::span<double const>(tr.target)));
  double const baseline = onodrim::mape(te.target, mean);

  // Release measurements on this split: these light settings reach
  // 14.3 % (boosting, level-wise), 17.1 % (boosting, oblivious) and 17.7 %
  // (bagging); 500 boosted trees at rate 0.1 reach 10.7 %. Predicting the
  // mean gives 114 %. The target has ~10 % measurement noise.
  onodrim::boosting const fast{.trees = 50, .learning_rate = 0.3};
  double const boost =
      test_mape(onodrim::ensemble(tr, fast, onodrim::level_wise<double>{}));
  double const boost_obl =
      test_mape(onodrim::ensemble(tr, fast, onodrim::oblivious<double>{}));
  double const bag = test_mape(onodrim::ensemble(
      tr, onodrim::bagging{.trees = 10},
      onodrim::level_wise<double>{.max_depth = 10, .split = {.lambda = 0}}));

  TTS_GREATER(baseline, 100.);
  TTS_LESS(boost, 16.);
  TTS_LESS(boost_obl, 19.);
  TTS_LESS(bag, 21.);
};

TTS_CASE("ensemble - predict checks the input columns") {
  auto const &tr = d1().train;
  onodrim::ensemble const m(tr, onodrim::boosting{.trees = 3},
                            onodrim::level_wise<double>{.max_depth = 2});
  TTS_EQUAL(m.features(), std::size_t{10});
  TTS_EQUAL(m.feature_names().size(), std::size_t{10}, REQUIRED);
  TTS_EQUAL(m.feature_names()[0], std::string("nb1"));

  auto const message = [&](auto f) {
    try {
      f();
    } catch (std::invalid_argument const &e) {
      return std::string(e.what());
    }
    return std::string();
  };
  TTS_EQUAL(message([&] {
              (void)onodrim::predict(m, onodrim::matrix<double>(5, 11));
            }),
            "predict: the model was trained on 10 features but the input has "
            "11 columns");

  // Same count but reordered columns: caught by name
  auto swapped = tr;
  std::swap(swapped.feature_names[0], swapped.feature_names[2]);
  TTS_EQUAL(message([&] { (void)onodrim::predict(m, swapped); }),
            "predict: column 0 is 'uts0' but the model expects 'nb1'");
  auto unnamed = tr;
  unnamed.feature_names.clear();
  TTS_ALL_EQUAL(onodrim::predict(m, unnamed), onodrim::predict(m, tr));

  using model_t = onodrim::ensemble<onodrim::tree<double>>;
  TTS_THROW((model_t(0., 1., 2, {"only one"})), std::invalid_argument);
};

TTS_CASE("ensemble - training data must have a target") {
  auto unlabelled = d1().train;
  unlabelled.target_name.clear();
  TTS_THROW(onodrim::ensemble(unlabelled, onodrim::boosting{},
                              onodrim::level_wise<double>{}),
            std::invalid_argument);
};
