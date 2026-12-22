#define TTS_MAIN
#include <onodrim/io/csv.hpp>
#include <onodrim/utils/any_criteria.hpp>
#include <onodrim/utils/criterias.hpp>
#include <tts/tts.hpp>

#include <random>
#include <sstream>

namespace {
//! Cuts are sorted, unique and lie in (min, max] of values.
template <typename T>
bool satisfies_contract(std::span<T const> values, std::vector<T> const &cuts) {
  if (cuts.empty())
    return true;
  auto const [min, max] = std::ranges::minmax(values);
  for (std::size_t i = 0; i < cuts.size(); ++i) {
    if (!(cuts[i] > min) || !(cuts[i] <= max))
      return false;
    if (i > 0 && !(cuts[i - 1] < cuts[i]))
      return false;
  }
  return true;
}

template <typename T> std::vector<T> random_column(std::size_t n, int seed) {
  std::mt19937 gen(seed);
  std::vector<T> v(n);
  if constexpr (std::floating_point<T>) {
    std::normal_distribution<T> dist(T{0}, T{100});
    for (auto &x : v)
      x = dist(gen);
  } else {
    std::uniform_int_distribution<int> dist(-50, 50);
    for (auto &x : v)
      x = static_cast<T>(dist(gen));
  }
  return v;
}

//! A user-defined criteria: the midpoint of the range.
struct midpoint_t {
  template <typename T> std::vector<T> operator()(std::span<T const> v) {
    if (v.empty())
      return {};
    auto const [min, max] = std::ranges::minmax(v);
    if (!(min < max))
      return {};
    return {static_cast<T>(min + (max - min) / 2 + 1)};
  }
};

//! Applies f to every built-in criteria, as a mutable copy.
template <typename F> void for_each_criteria(F f) {
  kumi::for_each(
      [&](auto const &c) {
        auto copy = c;
        f(copy);
      },
      onodrim::criterias);
}
} // namespace

TTS_CASE("criteria - built-ins model the concept, any_criteria too") {
  using onodrim::concepts::criteria;
  TTS_CONSTEXPR_EXPECT((criteria<onodrim::quantiles, double>));
  TTS_CONSTEXPR_EXPECT((criteria<onodrim::uniform, float>));
  TTS_CONSTEXPR_EXPECT((criteria<onodrim::random_values, int>));
  TTS_CONSTEXPR_EXPECT((criteria<onodrim::unique_values_t, std::uint8_t>));
  TTS_CONSTEXPR_EXPECT((criteria<midpoint_t, double>));
  TTS_CONSTEXPR_EXPECT((criteria<onodrim::any_criteria<double>, double>));
  TTS_CONSTEXPR_EXPECT_NOT((criteria<int, double>));
};

TTS_CASE("criteria - quantiles hand-computed") {
  std::vector<double> const v{8, 1, 7, 2, 6, 3, 5, 4};
  TTS_ALL_EQUAL(onodrim::quartiles(v), (std::vector<double>{3, 5, 7}));
  TTS_ALL_EQUAL(onodrim::quantiles{2}(v), (std::vector<double>{5}));
  TTS_ALL_EQUAL(onodrim::deciles(v),
                (std::vector<double>{2, 3, 4, 5, 6, 7, 8}));

  // Ties merge cuts, and a cut equal to the minimum is dropped
  std::vector<int> const ties{1, 1, 1, 1, 2, 3, 4, 5};
  TTS_ALL_EQUAL(onodrim::quartiles(ties), (std::vector<int>{2, 4}));
};

TTS_CASE("criteria - uniform hand-computed") {
  std::vector<double> const d{10, 0, 4};
  TTS_ALL_EQUAL(onodrim::uniform{4}(d), (std::vector<double>{2.5, 5, 7.5}));

  // Integral cuts round up, so "x < cut" keeps the intended sides
  std::vector<int> const i{10, 0, 4};
  TTS_ALL_EQUAL(onodrim::uniform{4}(i), (std::vector<int>{3, 5, 8}));

  // V1 truncated the width to an integer: on [0, 1] every cut was 0
  std::vector<float> const unit{0.f, 1.f};
  TTS_ALL_EQUAL(onodrim::uniform{4}(unit),
                (std::vector<float>{0.25f, 0.5f, 0.75f}));
};

TTS_CASE("criteria - unique values hand-computed") {
  std::vector<double> const v{3, 1, 2, 3, 1};
  TTS_ALL_EQUAL(onodrim::unique_values(v), (std::vector<double>{2, 3}));
};

TTS_CASE_TPL("criteria - random values are seeded and reproducible", double,
             float, int, std::int8_t)<typename T>(tts::type<T>) {
  auto const v = random_column<T>(500, 7);

  onodrim::random_values a{64, 42};
  onodrim::random_values b{64, 42};
  onodrim::random_values c{64, 43};

  auto const ca = a(v);
  TTS_EXPECT(satisfies_contract<T>(v, ca));
  TTS_EXPECT_NOT(ca.empty());
  TTS_ALL_EQUAL(ca, b(v));
  TTS_ALL_EQUAL(a(v), b(v)); // still in step on the next draw
  TTS_EXPECT(ca != c(v));
};

TTS_CASE_TPL("criteria - contract on random columns", double, float, int,
             std::uint8_t)<typename T>(tts::type<T>) {
  auto const v = random_column<T>(1001, 3);
  for_each_criteria([&](auto &c) {
    auto const cuts = c(v);
    TTS_EXPECT(satisfies_contract<T>(v, cuts));
    TTS_EXPECT_NOT(cuts.empty());
  });
};

TTS_CASE("criteria - empty and constant input give no cuts") {
  std::vector<double> const empty;
  std::vector<double> const constant(17, 3.5);
  for_each_criteria([&](auto &c) {
    TTS_EXPECT(c(empty).empty());
    TTS_EXPECT(c(constant).empty());
  });
};

TTS_CASE("criteria - contract on every column of data/d1.csv") {
  auto const ds = onodrim::read_csv<double>(ONODRIM_DATA_DIR "/d1.csv");
  for (std::size_t j = 0; j < ds.features_count(); ++j) {
    auto const column = ds.features.column(j);
    for_each_criteria([&](auto &c) {
      TTS_EXPECT(satisfies_contract<double>(column, c(column)));
    });
  }

  // uts0 takes the 36 values 1..36: every split is between two of them
  auto const uts0 = ds.features.column(2);
  TTS_EQUAL(ds.feature_names[2], std::string("uts0"));
  auto const cuts = onodrim::unique_values(uts0);
  TTS_EQUAL(cuts.size(), std::size_t{35}, REQUIRED);
  TTS_EQUAL(cuts.front(), 2.);
  TTS_EQUAL(cuts.back(), 36.);
};

TTS_CASE("any_criteria - same results as the wrapped criteria") {
  auto const v = random_column<double>(777, 11);

  for_each_criteria([&](auto &c) {
    auto twin = c; // same state, so random criterias draw the same values
    onodrim::any_criteria<double> erased = c;
    TTS_EQUAL(erased.name(), std::string_view{c.name});
    TTS_ALL_EQUAL(erased(v), twin(v));
  });

  onodrim::any_criteria<double> custom = midpoint_t{};
  TTS_EQUAL(custom.name(), std::string_view("user-defined"));
  TTS_ALL_EQUAL(custom(v), midpoint_t{}(std::span<double const>(v)));
};

TTS_CASE("any_criteria - value semantics") {
  std::vector<double> const v{8, 1, 7, 2, 6, 3, 5, 4};

  onodrim::any_criteria<double> a = onodrim::quartiles;
  onodrim::any_criteria<double> b = a;
  b = onodrim::unique_values;
  TTS_EQUAL(a.name(), std::string_view("quartiles"));
  TTS_EQUAL(b.name(), std::string_view("unique"));

  swap(a, b);
  TTS_ALL_EQUAL(b(v), (std::vector<double>{3, 5, 7}));

  // A copy carries the generator state along
  onodrim::any_criteria<double> r = onodrim::random_values{8, 5};
  (void)r(v);
  onodrim::any_criteria<double> r2 = r;
  TTS_ALL_EQUAL(r(v), r2(v));

  onodrim::any_criteria<double> c = std::move(a);
  TTS_EXPECT(static_cast<bool>(c));
  TTS_EXPECT_NOT(static_cast<bool>(a));

  std::ostringstream os;
  os << c << ' ' << onodrim::deciles << ' ' << onodrim::uniform{};
  TTS_EQUAL(os.str(), std::string("unique deciles uniform"));
};

TTS_CASE("make_criteria - lookup by name") {
  for (std::string_view name :
       {"quartiles", "deciles", "percentiles", "uniform", "random", "unique"}) {
    auto c = onodrim::make_criteria<float>(name);
    TTS_EXPECT(c.has_value(), REQUIRED);
    TTS_EQUAL(c->name(), name);
  }
  TTS_EXPECT_NOT(onodrim::make_criteria<double>("UV").has_value());
};
