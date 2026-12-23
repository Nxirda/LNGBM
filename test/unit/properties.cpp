#define TTS_MAIN
#include <onodrim/train/ensembling.hpp>
#include <onodrim/train/growth.hpp>
#include <onodrim/utils/metric.hpp>
#include <tts/tts.hpp>

#include <random>

// Properties every histogram gradient-boosting implementation has, checked on
// small random data: they hold whatever the data, so a failure is a bug.

namespace {
//! n rows: 3 continuous features, 2 integer-valued ones (ties) and a binary
//! one; the target is a non-linear function of them plus noise.
onodrim::dataset<double> sample_data(std::size_t n, std::uint64_t seed) {
  std::mt19937_64 engine(seed);
  std::uniform_real_distribution<double> u(-2, 2);
  std::uniform_int_distribution<int> k(0, 20), bit(0, 1);
  std::normal_distribution<double> noise(0, 0.1);

  onodrim::dataset<double> d;
  d.features = onodrim::matrix<double>(n, 6);
  d.target.resize(n);
  d.feature_names = {"a", "b", "c", "i", "j", "flag"};
  d.target_name = "y";
  for (std::size_t r = 0; r < n; ++r) {
    for (std::size_t c = 0; c < 3; ++c)
      d.features(r, c) = u(engine);
    d.features(r, 3) = k(engine);
    d.features(r, 4) = k(engine);
    d.features(r, 5) = bit(engine);
    auto const &x = d.features;
    d.target[r] = 3 * std::sin(x(r, 0)) + x(r, 1) * x(r, 2) +
                  0.1 * x(r, 3) * (x(r, 5) > 0 ? 1 : -1) + noise(engine);
  }
  return d;
}

//! The same data with its columns (and names) in the order perm.
onodrim::matrix<double> permute_columns(onodrim::matrix<double> const &x,
                                        std::span<std::size_t const> perm) {
  onodrim::matrix<double> o(x.rows(), x.cols());
  for (std::size_t c = 0; c < x.cols(); ++c)
    std::ranges::copy(x.column(perm[c]), o.column(c).begin());
  return o;
}

//! Training MSE of the first k trees of m, for k = 0 .. m.size().
template <typename Tree>
std::vector<double> loss_per_tree(onodrim::ensemble<Tree> const &m,
                                  onodrim::dataset<double> const &d) {
  onodrim::aligned_vector<double> p(d.rows(), m.base());
  std::vector<double> loss{onodrim::mse(d.target, p)};
  for (auto const &t : m.trees()) {
    onodrim::predict(t, d.features, std::span<double>(p), m.scale());
    loss.push_back(onodrim::mse(d.target, p));
  }
  return loss;
}

bool non_increasing(std::vector<double> const &loss) {
  for (std::size_t k = 1; k < loss.size(); ++k)
    if (loss[k] > loss[k - 1] * (1 + 1e-12))
      return false;
  return true;
}
} // namespace

TTS_CASE("boosting - the training loss never increases from a tree to the "
         "next") {
  auto const d = sample_data(1000, 1);
  for (double lambda : {0., 10.})
    for (double rate : {0.3, 1.}) {
      onodrim::boosting const b{.trees = 20, .learning_rate = rate};
      onodrim::split_params<double> const s{.lambda = lambda,
                                            .min_samples_leaf = 1};

      onodrim::ensemble const lw(
          d, b, onodrim::level_wise<double>{.max_depth = 4, .split = s});
      auto const l1 = loss_per_tree(lw, d);
      TTS_EXPECT(non_increasing(l1));
      TTS_LESS(l1.back(), l1.front() / 2);

      onodrim::ensemble const ob(
          d, b, onodrim::oblivious<double>{.depth = 4, .split = s});
      auto const l2 = loss_per_tree(ob, d);
      TTS_EXPECT(non_increasing(l2));
      TTS_LESS(l2.back(), l2.front() / 2);
    }
};

TTS_CASE("training - increasing transforms of a feature change nothing") {
  auto const d = sample_data(1000, 2);

  // Exact and strictly increasing on these values: the order, hence the
  // bins, are the same, so the trees split the same rows.
  auto t = d;
  for (std::size_t r = 0; r < d.rows(); ++r) {
    t.features(r, 0) = 4 * d.features(r, 0) - 1;
    t.features(r, 1) = d.features(r, 1) * 0.5;
    auto const i = d.features(r, 3);
    t.features(r, 3) = i * i * i;
    t.features(r, 4) = d.features(r, 4) + 1000;
  }

  onodrim::boosting const b{.trees = 20};
  onodrim::ensemble const m(d, b, onodrim::level_wise<double>{.max_depth = 5});
  onodrim::ensemble const mt(t, b, onodrim::level_wise<double>{.max_depth = 5});
  TTS_ALL_EQUAL(onodrim::predict(mt, t.features),
                onodrim::predict(m, d.features));

  onodrim::ensemble const o(d, b, onodrim::oblivious<double>{.depth = 5});
  onodrim::ensemble const ot(t, b, onodrim::oblivious<double>{.depth = 5});
  TTS_ALL_EQUAL(onodrim::predict(ot, t.features),
                onodrim::predict(o, d.features));
};

TTS_CASE("training - scaling the target scales the predictions") {
  auto const d = sample_data(1000, 3);
  onodrim::boosting const b{.trees = 20};
  onodrim::level_wise<double> const g{.max_depth = 5};
  auto const p = onodrim::predict(onodrim::ensemble(d, b, g), d.features);

  // Powers of two scale exactly: gains scale by a^2, leaf values by a
  for (double a : {2., -0.5}) {
    auto s = d;
    for (auto &y : s.target)
      y *= a;
    auto const ps = onodrim::predict(onodrim::ensemble(s, b, g), s.features);
    auto expected = p;
    for (auto &v : expected)
      v *= a;
    TTS_ALL_EQUAL(ps, expected);
  }
};

TTS_CASE("training - the order of the columns changes nothing") {
  auto const d = sample_data(1000, 4);
  std::vector<std::size_t> const perm{4, 0, 5, 2, 3, 1};
  auto p = d;
  p.features = permute_columns(d.features, perm);
  for (std::size_t c = 0; c < perm.size(); ++c)
    p.feature_names[c] = d.feature_names[perm[c]];

  // The same splits; a node's gradient sums are read from its first
  // feature's histogram, another one here, so they round differently
  onodrim::boosting const b{.trees = 20};
  onodrim::level_wise<double> const g{.max_depth = 5};
  TTS_ALL_RELATIVE_EQUAL(
      onodrim::predict(onodrim::ensemble(p, b, g), p.features),
      onodrim::predict(onodrim::ensemble(d, b, g), d.features), 1e-12);
};

TTS_CASE("training - the order of the rows changes nothing") {
  auto const d = sample_data(1000, 5);
  std::vector<std::size_t> perm(d.rows());
  std::iota(perm.begin(), perm.end(), 0);
  std::shuffle(perm.begin(), perm.end(), std::mt19937_64(5));

  auto s = d;
  for (std::size_t r = 0; r < d.rows(); ++r) {
    for (std::size_t c = 0; c < d.features_count(); ++c)
      s.features(r, c) = d.features(perm[r], c);
    s.target[r] = d.target[perm[r]];
  }

  // Sums in another order round differently: equal up to rounding
  onodrim::boosting const b{.trees = 20};
  onodrim::level_wise<double> const g{.max_depth = 5};
  auto const p = onodrim::predict(onodrim::ensemble(d, b, g), d.features);
  auto const ps = onodrim::predict(onodrim::ensemble(s, b, g), d.features);
  TTS_ALL_RELATIVE_EQUAL(ps, p, 1e-6);
};

TTS_CASE("training - depth-1 oblivious and level-wise trees are the same "
         "stump") {
  auto const d = sample_data(1000, 6);
  onodrim::split_params<double> const s{.lambda = 1, .min_samples_leaf = 5};
  onodrim::boosting const b{.trees = 10};
  onodrim::ensemble const lw(
      d, b, onodrim::level_wise<double>{.max_depth = 1, .split = s});
  onodrim::ensemble const ob(
      d, b, onodrim::oblivious<double>{.depth = 1, .split = s});
  // The same split; the two growths sum the gradients in another order
  TTS_ALL_RELATIVE_EQUAL(onodrim::predict(ob, d.features),
                         onodrim::predict(lw, d.features), 1e-12);
};
