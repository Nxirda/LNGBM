#define TTS_MAIN
#include <onodrim/io/csv.hpp>
#include <onodrim/train/binning.hpp>
#include <onodrim/utils/criterias.hpp>
#include <tts/tts.hpp>

#include <random>

TTS_CASE("binning - bins and thresholds on a hand-made column") {
  onodrim::matrix<double> x(6, 1);
  double const values[] = {5, 1, 3, 3, 9, 7};
  for (std::size_t r = 0; r < 6; ++r)
    x(r, 0) = values[r];

  // unique_values cuts: 3, 5, 7, 9
  onodrim::bin_mapper<double> const m(x, onodrim::unique_values);
  TTS_EQUAL(m.features(), std::size_t{1});
  TTS_EQUAL(m.bins(0), std::size_t{5});
  TTS_ALL_EQUAL(m.cuts(0), (std::vector<double>{3, 5, 7, 9}));

  TTS_EQUAL(m.bin(0, 1.), onodrim::bin_t{0});
  TTS_EQUAL(m.bin(0, 2.9), onodrim::bin_t{0});
  TTS_EQUAL(m.bin(0, 3.), onodrim::bin_t{1});
  TTS_EQUAL(m.bin(0, 8.), onodrim::bin_t{3});
  TTS_EQUAL(m.bin(0, 100.), onodrim::bin_t{4});

  auto const b = m.transform(x);
  TTS_EQUAL(b.rows(), std::size_t{6}, REQUIRED);
  TTS_ALL_EQUAL(b.column(0), (std::vector<onodrim::bin_t>{2, 0, 1, 1, 4, 3}));

  TTS_EQUAL(m.threshold(0, 1), 3.);
  TTS_EQUAL(m.threshold(0, 4), 9.);
};

TTS_CASE("binning - 'bin < b' is 'x < threshold(b)' on every value") {
  std::mt19937 gen(1);
  std::normal_distribution<float> dist(0.f, 10.f);
  onodrim::matrix<float> x(2000, 3);
  for (std::size_t f = 0; f < 3; ++f)
    for (auto &v : x.column(f))
      v = dist(gen);

  onodrim::bin_mapper<float> const m(x, onodrim::uniform{64});
  auto const b = m.transform(x);
  for (std::size_t f = 0; f < 3; ++f) {
    TTS_EQUAL(m.bins(f), std::size_t{64});
    bool consistent = true;
    for (std::size_t r = 0; r < x.rows(); ++r)
      for (std::size_t s = 1; s < m.bins(f); ++s)
        consistent &= ((b(r, f) < s) == (x(r, f) < m.threshold(f, s)));
    TTS_EXPECT(consistent);
  }
};

TTS_CASE("binning - more than 255 cuts are thinned") {
  onodrim::matrix<double> x(1000, 1);
  for (std::size_t r = 0; r < x.rows(); ++r)
    x(r, 0) = static_cast<double>(r);

  onodrim::bin_mapper<double> const m(x, onodrim::unique_values);
  TTS_EQUAL(m.bins(0), onodrim::max_bins);
  auto const c = m.cuts(0);
  TTS_EXPECT(std::ranges::is_sorted(c));
  TTS_EXPECT(std::ranges::adjacent_find(c) == c.end());

  auto const b = m.transform(x);
  TTS_EQUAL(b(0, 0), onodrim::bin_t{0});
  TTS_EQUAL(b(999, 0), onodrim::bin_t{255});
};

TTS_CASE("binning - data/d1.csv") {
  auto const ds = onodrim::read_csv<double>(ONODRIM_DATA_DIR "/d1.csv");

  onodrim::bin_mapper<double> const unique(ds.features, onodrim::unique_values);
  TTS_EQUAL(unique.bins(0), std::size_t{249}); // nb1: 249 distinct values
  TTS_EQUAL(unique.bins(2), std::size_t{36});  // uts0: 1..36
  TTS_EQUAL(unique.max_bins_used(), onodrim::max_bins);

  onodrim::bin_mapper<double> const q(ds.features, onodrim::percentiles);
  TTS_LESS_EQUAL(q.max_bins_used(), std::size_t{100});

  TTS_THROW((void)unique.transform(onodrim::matrix<double>(3, 2)),
            std::invalid_argument);
};
