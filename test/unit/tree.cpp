#define TTS_MAIN
#include <onodrim/train/growth.hpp>
#include <onodrim/utils/criterias.hpp>
#include <onodrim/utils/metric.hpp>
#include <tts/tts.hpp>

#include <numeric>
#include <random>

namespace {
//! n samples with 3 uniform features in [0, 1) and target y = f(x0, x1, x2).
template <typename F>
onodrim::dataset<double> synthetic(std::size_t n, int seed, F f) {
  std::mt19937 gen(seed);
  std::uniform_real_distribution<double> u(0, 1);
  onodrim::dataset<double> ds;
  ds.features = onodrim::matrix<double>(n, 3);
  ds.target.resize(n);
  for (std::size_t r = 0; r < n; ++r) {
    for (std::size_t c = 0; c < 3; ++c)
      ds.features(r, c) = u(gen);
    ds.target[r] = f(ds.features(r, 0), ds.features(r, 1), ds.features(r, 2));
  }
  return ds;
}

//! Everything a growth policy needs to fit y directly (g = -y, h = 1).
struct fit_setup {
  onodrim::bin_mapper<double> mapper;
  onodrim::matrix<onodrim::bin_t> bins;
  std::vector<double> grad, hess;
  std::vector<std::uint32_t> rows;

  explicit fit_setup(onodrim::dataset<double> const &ds)
      : mapper(ds.features, onodrim::uniform{64}),
        bins(mapper.transform(ds.features)), grad(ds.rows()),
        hess(ds.rows(), 1.), rows(ds.rows()) {
    for (std::size_t i = 0; i < ds.rows(); ++i)
      grad[i] = -ds.target[i];
    std::iota(rows.begin(), rows.end(), 0U);
  }

  onodrim::grow_input<double> input() {
    return {bins, mapper, grad, hess, rows};
  }
};

onodrim::matrix<double> rows_of(std::vector<std::vector<double>> const &v) {
  onodrim::matrix<double> x(v.size(), v.front().size());
  for (std::size_t r = 0; r < v.size(); ++r)
    for (std::size_t c = 0; c < v[r].size(); ++c)
      x(r, c) = v[r][c];
  return x;
}
} // namespace

TTS_CASE("tree - models the shared interface") {
  using onodrim::concepts::tree_model;
  TTS_CONSTEXPR_EXPECT(tree_model<onodrim::tree<double>>);
  TTS_CONSTEXPR_EXPECT(tree_model<onodrim::oblivious_tree<float>>);
  TTS_CONSTEXPR_EXPECT((onodrim::concepts::growth<onodrim::level_wise<double>,
                                                  onodrim::tree<double>>));
  TTS_CONSTEXPR_EXPECT(
      (onodrim::concepts::growth<onodrim::oblivious<double>,
                                 onodrim::oblivious_tree<double>>));
  TTS_CONSTEXPR_EXPECT_NOT(
      (onodrim::concepts::growth<onodrim::oblivious<double>,
                                 onodrim::tree<double>>));
};

TTS_CASE("tree - hand-built flat tree") {
  // root: x0 < 5 ? (x1 < 2 ? 1 : 2) : 3
  onodrim::tree<double> t(0.);
  auto const l = t.split(0, 0, 1, 5., 1.5, 3.);
  TTS_EQUAL(l, std::size_t{1});
  t.split(l, 1, 1, 2., 1., 2.);

  TTS_EQUAL(t.size(), std::size_t{5});
  TTS_EQUAL(t.leaves(), std::size_t{3});
  TTS_EQUAL(t.depth(), std::size_t{2});
  TTS_EXPECT_NOT(t[0].is_leaf());
  TTS_EQUAL(t[0].right(), std::uint32_t{2});
  TTS_EXPECT(t[2].is_leaf());
  TTS_EQUAL(t[2].value, 3.);

  auto const x = rows_of({{1, 1}, {1, 3}, {7, 0}, {5, 2}});
  TTS_ALL_EQUAL(onodrim::predict(t, x), (std::vector<double>{1, 2, 3, 3}));

  onodrim::scale(t, 2.);
  TTS_ALL_EQUAL(onodrim::predict(t, x), (std::vector<double>{2, 4, 6, 6}));

  // Accumulating form: out += s * prediction
  std::vector<double> out(4, 1.);
  onodrim::predict(t, x, std::span<double>(out), 0.5);
  TTS_ALL_EQUAL(out, (std::vector<double>{2, 3, 4, 4}));
};

TTS_CASE("tree - predict checks its input") {
  // x0 < 5 ? 1 : (x1 < 2 ? 2 : 3): splits on features 0 and 1
  onodrim::tree<double> t(0.);
  auto const r = t.split(0, 0, 1, 5., 1., 0.) + 1;
  t.split(r, 1, 1, 2., 2., 3.);
  TTS_EQUAL(t.required_features(), std::size_t{2});

  TTS_THROW((void)onodrim::predict(t, onodrim::matrix<double>(4, 1)),
            std::invalid_argument);
  std::vector<double> out(3);
  TTS_THROW(onodrim::predict(t, onodrim::matrix<double>(4, 2),
                             std::span<double>(out)),
            std::invalid_argument);
  TTS_EQUAL(onodrim::predict(t, onodrim::matrix<double>(4, 3)).size(),
            std::size_t{4});

  onodrim::oblivious_tree<double> o(0.);
  o.add_level({4, 1, 0.5});
  TTS_EQUAL(o.required_features(), std::size_t{5});
  TTS_THROW((void)onodrim::predict(o, onodrim::matrix<double>(2, 4)),
            std::invalid_argument);
};

TTS_CASE("tree - hand-built oblivious tree") {
  // leaf = [x0 >= 0.5] + 2 [x1 >= 0.5]
  onodrim::oblivious_tree<double> t(0.);
  t.add_level({0, 1, 0.5});
  t.add_level({1, 1, 0.5});
  TTS_EQUAL(t.depth(), std::size_t{2});
  TTS_EQUAL(t.leaves(), std::size_t{4});
  TTS_EQUAL(t[1].feature, std::uint32_t{1});
  std::ranges::copy(std::vector<double>{10, 11, 12, 13}, t.values().begin());

  auto const x = rows_of({{0, 0}, {1, 0}, {0, 1}, {1, 1}});
  TTS_ALL_EQUAL(onodrim::predict(t, x), (std::vector<double>{10, 11, 12, 13}));
};

TTS_CASE("level_wise - finds a step function exactly") {
  auto const ds = synthetic(
      2000, 1, [](double x0, double, double) { return x0 < 0.5 ? 1. : 3.; });
  fit_setup s(ds);

  onodrim::tree<double> const t(
      s.input(),
      onodrim::level_wise<double>{.max_depth = 1, .split = {.lambda = 0}});
  TTS_EQUAL(t.size(), std::size_t{3}, REQUIRED);
  TTS_EQUAL(t[0].feature, std::uint32_t{0});
  TTS_RELATIVE_EQUAL(t[0].threshold, 0.5, 0.02);
  TTS_RELATIVE_EQUAL(t[t[0].left].value, 1., 1e-12);
  TTS_RELATIVE_EQUAL(t[t[0].right()].value, 3., 1e-12);
};

TTS_CASE("level_wise - raw and binned predictions agree, error decreases") {
  auto const ds = synthetic(3000, 2, [](double x0, double x1, double x2) {
    return std::sin(6 * x0) + x1 * x1 + 0.1 * x2;
  });

  double previous = std::numeric_limits<double>::infinity();
  for (std::size_t depth : {0UL, 1UL, 2UL, 4UL, 6UL}) {
    fit_setup s(ds);
    onodrim::tree<double> const t(
        s.input(), onodrim::level_wise<double>{.max_depth = depth,
                                               .split = {.lambda = 0}});
    TTS_LESS_EQUAL(t.depth(), depth);

    auto const raw = onodrim::predict(t, ds.features);
    TTS_ALL_EQUAL(raw, onodrim::predict(t, s.bins));

    auto const err = onodrim::mse(ds.target, raw);
    TTS_LESS(err, previous);
    previous = err;
  }
};

TTS_CASE("level_wise - min_samples_leaf and duplicated rows") {
  auto const ds =
      synthetic(500, 3, [](double x0, double x1, double) { return x0 + x1; });
  fit_setup s(ds);

  // Bootstrap-like rows: every sample twice
  s.rows.resize(1000);
  for (std::uint32_t i = 0; i < 1000; ++i)
    s.rows[i] = i / 2;

  onodrim::tree<double> const t(
      s.input(),
      onodrim::level_wise<double>{
          .max_depth = 8, .split = {.lambda = 0, .min_samples_leaf = 50}});

  // Every leaf holds at least 50 of the 1000 (duplicated) rows
  std::vector<std::uint32_t> leaf(s.bins.rows());
  t.leaf_indices(s.bins, std::span<std::uint32_t>(leaf));
  std::vector<std::size_t> count(t.size(), 0);
  for (auto r : s.rows)
    ++count[leaf[r]];
  bool ok = true;
  for (std::size_t n = 0; n < t.size(); ++n)
    if (t[n].is_leaf())
      ok &= count[n] >= 50;
  TTS_EXPECT(ok);
  TTS_GREATER(t.leaves(), std::size_t{1});
};

TTS_CASE("oblivious - fits a two-feature table exactly") {
  auto const ds = synthetic(2000, 4, [](double x0, double x1, double) {
    return (x0 < 0.5 ? 0. : 1.) + (x1 < 0.5 ? 0. : 2.);
  });
  fit_setup s(ds);

  onodrim::oblivious_tree<double> const t(
      s.input(),
      onodrim::oblivious<double>{.depth = 2, .split = {.lambda = 0}});
  TTS_EQUAL(t.depth(), std::size_t{2}, REQUIRED);

  auto const raw = onodrim::predict(t, ds.features);
  TTS_ALL_EQUAL(raw, onodrim::predict(t, s.bins));
  TTS_LESS(onodrim::mse(ds.target, raw), 1e-3);
};

TTS_CASE("oblivious - error decreases with depth, empty leaves allowed") {
  auto const ds = synthetic(1500, 5, [](double x0, double x1, double x2) {
    return std::cos(5 * x0) * x1 + x2;
  });

  double previous = std::numeric_limits<double>::infinity();
  for (std::size_t depth : {0UL, 1UL, 3UL, 6UL, 9UL}) {
    fit_setup s(ds);
    onodrim::oblivious_tree<double> const t(
        s.input(), onodrim::oblivious<double>{.depth = depth});
    TTS_EQUAL(t.leaves(), std::size_t{1} << t.depth());
    auto const err = onodrim::mse(ds.target, onodrim::predict(t, ds.features));
    TTS_LESS(err, previous);
    previous = err;
  }
};
