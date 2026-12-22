#define TTS_MAIN
#include <onodrim/train/histogram.hpp>
#include <onodrim/train/split.hpp>
#include <tts/tts.hpp>

#include <numeric>
#include <random>

namespace {
struct problem {
  onodrim::matrix<onodrim::bin_t> bins;
  std::vector<std::size_t> nbins;
  std::vector<double> g, h;
};

//! Random problem with integer-valued gradients: every sum is exact.
problem make_problem(std::size_t n, std::size_t f, int seed) {
  std::mt19937 gen(seed);
  problem p{onodrim::matrix<onodrim::bin_t>(n, f), {}, {}, {}};
  for (std::size_t j = 0; j < f; ++j) {
    std::size_t const nb = 2 + j * 37 % 255;
    p.nbins.push_back(nb);
    std::uniform_int_distribution<int> d(0, static_cast<int>(nb) - 1);
    for (auto &b : p.bins.column(j))
      b = static_cast<onodrim::bin_t>(d(gen));
  }
  std::uniform_int_distribution<int> gd(-20, 20), hd(1, 3);
  for (std::size_t i = 0; i < n; ++i) {
    p.g.push_back(gd(gen));
    p.h.push_back(hd(gen));
  }
  return p;
}

onodrim::histogram<double> build(problem const &p,
                                 std::vector<std::uint32_t> const &rows) {
  std::vector<double> g, h;
  for (auto r : rows) {
    g.push_back(p.g[r]);
    h.push_back(p.h[r]);
  }
  return {p.bins, onodrim::max_bins, rows, std::span<double const>(g),
          std::span<double const>(h)};
}

std::vector<std::uint32_t> all_rows(std::size_t n) {
  std::vector<std::uint32_t> r(n);
  std::iota(r.begin(), r.end(), 0U);
  return r;
}
} // namespace

TTS_CASE_TPL("histogram - layout", tts::real_types)<typename T>(tts::type<T>) {
  onodrim::histogram<T> h(3, 37);
  constexpr auto lanes = eve::expected_width_v<T>;
  TTS_EQUAL(h.stride() % lanes, std::size_t{0});
  TTS_GREATER_EQUAL(h.stride(), std::size_t{37});
  TTS_EQUAL(h.data().size(), 3 * 3 * h.stride());

  // [stat][feature][bin]: runs follow each other, each one aligned
  TTS_EQUAL(h.grad(1).data(), h.grad(0).data() + h.stride());
  TTS_EQUAL(h.hess(0).data(), h.grad(2).data() + h.stride());
  TTS_EQUAL(h.count(0).data(), h.hess(2).data() + h.stride());
  for (std::size_t f = 0; f < 3; ++f)
    TTS_EQUAL(reinterpret_cast<std::uintptr_t>(h.count(f).data()) %
                  (lanes * sizeof(T)),
              std::uintptr_t{0});
};

TTS_CASE("histogram - construction matches a naive accumulation") {
  auto const p = make_problem(1000, 4, 1);
  std::vector<std::uint32_t> rows;
  for (std::uint32_t r = 0; r < 1000; r += 3)
    rows.push_back(r);
  auto const hist = build(p, rows);

  for (std::size_t f = 0; f < 4; ++f) {
    std::vector<double> g(hist.stride()), h(hist.stride()), n(hist.stride());
    for (auto r : rows) {
      auto const b = p.bins(r, f);
      g[b] += p.g[r];
      h[b] += p.h[r];
      n[b] += 1;
    }
    TTS_ALL_EQUAL(hist.grad(f), g);
    TTS_ALL_EQUAL(hist.hess(f), h);
    TTS_ALL_EQUAL(hist.count(f), n);
  }

  auto const t = onodrim::totals(hist);
  TTS_EQUAL(t.count, static_cast<double>(rows.size()));
};

TTS_CASE("histogram - sibling is parent minus child") {
  auto const p = make_problem(800, 5, 2);
  auto const rows = all_rows(800);
  std::vector<std::uint32_t> left, right;
  for (auto r : rows)
    (p.bins(r, 2) < 40 ? left : right).push_back(r);

  auto parent = build(p, rows);
  auto const child = build(p, left);

  // Integer gradients: the subtraction is exact
  TTS_EXPECT(parent - child == build(p, right));
  parent -= child;
  TTS_EXPECT(parent == build(p, right));
};

TTS_CASE("split - hand-computed gain") {
  // Bins {0,0,1,1}, g = {-1,-1,1,1}, h = 1: G = 0, so parent score is 0;
  // split 1 gives (-2)^2/2 + 2^2/2 = 4 with lambda = 0
  problem p{
      onodrim::matrix<onodrim::bin_t>(4, 1), {2}, {-1, -1, 1, 1}, {1, 1, 1, 1}};
  p.bins(2, 0) = 1;
  p.bins(3, 0) = 1;
  auto const hist = build(p, all_rows(4));

  onodrim::split_finder<double> finder({.lambda = 0});
  auto const s = finder(hist, p.nbins);
  TTS_EXPECT(s.found(), REQUIRED);
  TTS_EQUAL(s.feature, std::size_t{0});
  TTS_EQUAL(s.bin, std::size_t{1});
  TTS_EQUAL(s.gain, 4.);
  TTS_EQUAL(s.left.grad, -2.);
  TTS_EQUAL(s.left.count, 2.);
  TTS_EQUAL(s.right.grad, 2.);
  TTS_EQUAL(s.right.hess, 2.);

  TTS_EQUAL(onodrim::leaf_value(s.left.grad, s.left.hess, 0.), 1.);
  TTS_EQUAL(onodrim::leaf_value(-2., 2., 2.), 0.5);
};

TTS_CASE("split - matches a brute-force search") {
  auto const p = make_problem(600, 6, 3);
  auto const rows = all_rows(600);
  auto const hist = build(p, rows);
  onodrim::split_params<double> const params{
      .lambda = 1.5, .min_gain = 0, .min_samples_leaf = 5};

  // Brute force from raw samples
  double best_gain = -std::numeric_limits<double>::infinity();
  std::size_t best_f = 0, best_b = 0;
  double G = 0, H = 0;
  for (auto r : rows) {
    G += p.g[r];
    H += p.h[r];
  }
  auto const score = [&](double g, double h) {
    return g * g / (h + params.lambda);
  };
  for (std::size_t f = 0; f < 6; ++f)
    for (std::size_t s = 1; s < p.nbins[f]; ++s) {
      double gl = 0, hl = 0, nl = 0;
      for (auto r : rows)
        if (p.bins(r, f) < s) {
          gl += p.g[r];
          hl += p.h[r];
          nl += 1;
        }
      if (nl < 5 || 600 - nl < 5)
        continue;
      double const gain = score(gl, hl) + score(G - gl, H - hl) - score(G, H);
      if (gain > best_gain) {
        best_gain = gain;
        best_f = f;
        best_b = s;
      }
    }

  onodrim::split_finder<double> finder(params);
  auto const s = finder(hist, p.nbins);
  TTS_EXPECT(s.found(), REQUIRED);
  TTS_EQUAL(s.feature, best_f);
  TTS_EQUAL(s.bin, best_b);
  TTS_RELATIVE_EQUAL(s.gain, best_gain, 1e-12);
};

TTS_CASE("split - constraints") {
  problem p{
      onodrim::matrix<onodrim::bin_t>(4, 1), {2}, {-1, -1, 1, 1}, {1, 1, 1, 1}};
  p.bins(3, 0) = 1; // only one sample on the right
  auto const hist = build(p, all_rows(4));

  onodrim::split_finder<double> strict({.lambda = 0, .min_samples_leaf = 2});
  TTS_EXPECT_NOT(strict(hist, p.nbins).found());

  onodrim::split_finder<double> loose({.lambda = 0, .min_samples_leaf = 1});
  TTS_EXPECT(loose(hist, p.nbins).found());

  onodrim::split_finder<double> picky({.lambda = 0, .min_gain = 100});
  TTS_EXPECT_NOT(picky(hist, p.nbins).found());

  // A single bin cannot be split
  problem one{onodrim::matrix<onodrim::bin_t>(3, 1), {1}, {1, 2, 3}, {1, 1, 1}};
  TTS_EXPECT_NOT(loose(build(one, all_rows(3)), one.nbins).found());
};
