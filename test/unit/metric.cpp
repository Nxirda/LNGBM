#define TTS_MAIN
#include <onodrim/utils/any_metric.hpp>
#include <onodrim/utils/metric.hpp>
#include <tts/tts.hpp>

#include <random>
#include <sstream>

namespace {
//! Reference implementations: plain loops, accumulated in long double.
template <typename T, typename F>
T naive_mean(std::vector<T> const &y, std::vector<T> const &p, F f) {
  long double s = 0;
  for (std::size_t i = 0; i < y.size(); ++i)
    s += f(static_cast<long double>(y[i]), static_cast<long double>(p[i]));
  return static_cast<T>(s / static_cast<long double>(y.size()));
}

template <typename T> std::vector<T> random_vector(std::size_t n, int seed) {
  std::mt19937 gen(seed);
  std::uniform_real_distribution<T> dist(T{0.5}, T{10});
  std::vector<T> v(n);
  for (auto &x : v)
    x = dist(gen);
  return v;
}

//! A user-defined metric: largest absolute error.
struct max_error_t {
  template <typename T>
  T operator()(std::span<T const> y, std::span<T const> p) const {
    T m = 0;
    for (std::size_t i = 0; i < y.size(); ++i)
      m = std::max(m, std::abs(y[i] - p[i]));
    return m;
  }
  template <typename T> T operator()(std::span<T const> y, T c) const {
    T m = 0;
    for (auto v : y)
      m = std::max(m, std::abs(v - c));
    return m;
  }
};
} // namespace

TTS_CASE("metric - built-ins model the concept, any_metric too") {
  using onodrim::concepts::metric;
  TTS_CONSTEXPR_EXPECT((metric<onodrim::mae_t, double>));
  TTS_CONSTEXPR_EXPECT((metric<onodrim::mse_t, float>));
  TTS_CONSTEXPR_EXPECT((metric<onodrim::rmse_t, double>));
  TTS_CONSTEXPR_EXPECT((metric<onodrim::mape_t, float>));
  TTS_CONSTEXPR_EXPECT((metric<max_error_t, double>));
  TTS_CONSTEXPR_EXPECT((metric<onodrim::any_metric<double>, double>));
  TTS_CONSTEXPR_EXPECT_NOT((metric<int, double>));
};

TTS_CASE_TPL("metric - hand-computed values",
             tts::real_types)<typename T>(tts::type<T>) {
  // y - p = {-1, 0, 2, 6}: every value below is exact but rmse
  std::vector<T> const y{1, 2, 4, 8};
  std::vector<T> const p{2, 2, 2, 2};

  TTS_IEEE_EQUAL(onodrim::mae(y, p), T(2.25));
  TTS_IEEE_EQUAL(onodrim::mse(y, p), T(10.25));
  TTS_ULP_EQUAL(onodrim::rmse(y, p), std::sqrt(T(10.25)), 0.5);
  TTS_IEEE_EQUAL(onodrim::mape(y, p), T(56.25));

  // Constant prediction overload agrees with the broadcast vector
  TTS_IEEE_EQUAL(onodrim::mae(y, T{2}), onodrim::mae(y, p));
  TTS_IEEE_EQUAL(onodrim::mse(y, T{2}), onodrim::mse(y, p));
  TTS_IEEE_EQUAL(onodrim::rmse(y, T{2}), onodrim::rmse(y, p));
  TTS_IEEE_EQUAL(onodrim::mape(y, T{2}), onodrim::mape(y, p));
};

TTS_CASE_TPL("metric - fixes over V1",
             tts::real_types)<typename T>(tts::type<T>) {
  std::vector<T> const y{1, 2, 4, 8};

  // V1 RMSE was ||y - c||_2 = sqrt(41) = 6.40...; the RMSE is sqrt(41 / 4)
  TTS_ULP_EQUAL(onodrim::rmse(y, T{2}), std::sqrt(T(41) / T(4)), 0.5);
  TTS_NOT_EQUAL(onodrim::rmse(y, T{2}), std::sqrt(T(41)));

  // V1 scalar MAPE divided by the prediction: 100/4 * 9/2 = 112.5
  TTS_NOT_EQUAL(onodrim::mape(y, T{2}), T(112.5));
  TTS_IEEE_EQUAL(onodrim::mape(y, T{2}), T(56.25));

  // V1 vector MAPE used 1/y_i, not 1/|y_i|: a negative y_i must not cancel
  std::vector<T> const signed_y{-2, 2};
  TTS_IEEE_EQUAL(onodrim::mape(signed_y, T{0}), T(100));
};

TTS_CASE_TPL("metric - match a naive implementation on long inputs",
             tts::real_types)<typename T>(tts::type<T>) {
  // Odd size, to exercise the SIMD tail
  auto const y = random_vector<T>(1003, 1);
  auto const p = random_vector<T>(1003, 2);
  T const tol = std::is_same_v<T, float> ? T(1e-5) : T(1e-12);

  auto const abs_err = [](auto a, auto b) { return std::abs(a - b); };
  auto const sq_err = [](auto a, auto b) { return (a - b) * (a - b); };
  auto const pct_err = [](auto a, auto b) {
    return std::abs(a - b) / std::abs(a);
  };

  TTS_RELATIVE_EQUAL(onodrim::mae(y, p), naive_mean(y, p, abs_err), tol);
  TTS_RELATIVE_EQUAL(onodrim::mse(y, p), naive_mean(y, p, sq_err), tol);
  TTS_RELATIVE_EQUAL(onodrim::rmse(y, p), std::sqrt(naive_mean(y, p, sq_err)),
                     tol);
  TTS_RELATIVE_EQUAL(onodrim::mape(y, p), T(100) * naive_mean(y, p, pct_err),
                     tol);

  std::vector<T> const c(y.size(), T{3});
  TTS_RELATIVE_EQUAL(onodrim::mse(y, T{3}), naive_mean(y, c, sq_err), tol);
};

TTS_CASE_TPL("metric - empty input is NaN",
             tts::real_types)<typename T>(tts::type<T>) {
  std::vector<T> const empty;
  TTS_EXPECT(std::isnan(onodrim::mae(empty, empty)));
  TTS_EXPECT(std::isnan(onodrim::rmse(empty, T{1})));
  TTS_EXPECT(std::isnan(onodrim::any_metric<T>(onodrim::mape)(empty, empty)));
};

TTS_CASE_TPL("any_metric - same results as the wrapped metric",
             tts::real_types)<typename T>(tts::type<T>) {
  auto const y = random_vector<T>(257, 3);
  auto const p = random_vector<T>(257, 4);

  kumi::for_each(
      [&](auto const &m) {
        onodrim::any_metric<T> const erased = m;
        TTS_EQUAL(erased.name(), m.name);
        TTS_IEEE_EQUAL(erased(y, p), m(y, p));
        TTS_IEEE_EQUAL(erased(y, T{5}), m(y, T{5}));
      },
      onodrim::metrics);

  onodrim::any_metric<T> const custom = max_error_t{};
  TTS_EQUAL(custom.name(), std::string_view("user-defined"));
  TTS_IEEE_EQUAL(custom(y, T{5}), max_error_t{}(std::span<T const>(y), T{5}));
};

TTS_CASE("any_metric - value semantics") {
  std::vector<double> const y{1, 2, 4, 8};

  onodrim::any_metric<double> a = onodrim::mae;
  onodrim::any_metric<double> b = a;
  TTS_EQUAL(b.name(), std::string_view("mae"));

  b = onodrim::rmse;
  TTS_EQUAL(a.name(), std::string_view("mae"));
  TTS_EQUAL(b.name(), std::string_view("rmse"));

  swap(a, b);
  TTS_EQUAL(a.name(), std::string_view("rmse"));
  TTS_IEEE_EQUAL(b(y, 2.), 2.25);

  onodrim::any_metric<double> c = std::move(a);
  TTS_EXPECT(static_cast<bool>(c));
  TTS_EXPECT_NOT(static_cast<bool>(a));

  a = c;
  TTS_EQUAL(a.name(), std::string_view("rmse"));

  std::ostringstream os;
  os << a << ' ' << onodrim::mape;
  TTS_EQUAL(os.str(), std::string("rmse mape"));
};

TTS_CASE("make_metric - lookup by name") {
  for (std::string_view name : {"mae", "mse", "rmse", "mape"}) {
    auto m = onodrim::make_metric<float>(name);
    TTS_EXPECT(m.has_value(), REQUIRED);
    TTS_EQUAL(m->name(), name);
  }
  TTS_EXPECT_NOT(onodrim::make_metric<double>("riv").has_value());
};
