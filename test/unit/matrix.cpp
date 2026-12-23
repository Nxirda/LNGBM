#define TTS_MAIN
#include <onodrim/types/matrix.hpp>
#include <tts/tts.hpp>

#include <cstdint>

TTS_CASE_TPL("matrix - shape and padding",
             tts::arithmetic_types)<typename T>(tts::type<T>) {
  using mat = onodrim::matrix<T>;

  mat empty;
  TTS_EXPECT(empty.empty());
  TTS_EQUAL(empty.rows(), std::size_t{0});
  TTS_EQUAL(empty.cols(), std::size_t{0});

  mat m(5, 3);
  TTS_EXPECT_NOT(m.empty());
  TTS_EQUAL(m.rows(), std::size_t{5});
  TTS_EQUAL(m.cols(), std::size_t{3});
  TTS_GREATER_EQUAL(m.ld(), m.rows());
  TTS_EQUAL(m.ld() % mat::lanes, std::size_t{0});
  TTS_EQUAL(m.ld(), mat::padded(5));
};

TTS_CASE_TPL("matrix - column-major indexing",
             tts::arithmetic_types)<typename T>(tts::type<T>) {
  onodrim::matrix<T> m(4, 3);
  for (std::size_t c = 0; c < m.cols(); ++c)
    for (std::size_t r = 0; r < m.rows(); ++r)
      m(r, c) = static_cast<T>(10 * c + r);

  for (std::size_t c = 0; c < m.cols(); ++c) {
    auto col = m.column(c);
    TTS_EQUAL(col.data(), m.data() + c * m.ld());

    std::vector<T> expected(m.rows());
    for (std::size_t r = 0; r < m.rows(); ++r)
      expected[r] = static_cast<T>(10 * c + r);
    TTS_ALL_EQUAL(col, expected);
  }
};

TTS_CASE_TPL("matrix - columns are SIMD aligned, padding is zero",
             tts::real_types)<typename T>(tts::type<T>) {
  using mat = onodrim::matrix<T>;
  mat m(7, 4, T{1});
  constexpr auto alignment = mat::lanes * sizeof(T);

  for (std::size_t c = 0; c < m.cols(); ++c) {
    std::span<T const> padded{m.data() + c * m.ld(), m.ld()};
    TTS_EQUAL(reinterpret_cast<std::uintptr_t>(padded.data()) % alignment,
              std::uintptr_t{0});
    TTS_EQUAL(padded.size(), m.ld(), REQUIRED);

    TTS_ALL_EQUAL(padded.first(m.rows()), std::vector<T>(m.rows(), T{1}));
    TTS_ALL_EQUAL(padded.subspan(m.rows()),
                  std::vector<T>(m.ld() - m.rows(), T{0}));
  }
};

TTS_CASE_TPL("matrix - value semantics",
             tts::real_types)<typename T>(tts::type<T>) {
  onodrim::matrix<T> a(3, 2);
  a(0, 0) = 1;
  a(2, 1) = 7;

  auto b = a;
  TTS_EQUAL(a, b);
  b(1, 1) = 3;
  TTS_NOT_EQUAL(a, b);

  auto c = std::move(b);
  TTS_EQUAL(c(1, 1), T{3});

  std::swap(a, c);
  TTS_EQUAL(a(1, 1), T{3});
  TTS_EQUAL(c(1, 1), T{0});
};

TTS_CASE_TPL("matrix - meatballs view: BLAS routines see the logical matrix",
             tts::real_types)<typename T>(tts::type<T>) {
  // 5 rows: ld() > rows() on every SIMD width, so the padding must be skipped
  onodrim::matrix<T> a(5, 3);
  for (std::size_t c = 0; c < a.cols(); ++c)
    for (std::size_t r = 0; r < a.rows(); ++r)
      a(r, c) = static_cast<T>(1 + r + 10 * c);

  auto const v = onodrim::view(std::as_const(a));
  TTS_EQUAL(mbs::size(v, 0), std::ptrdiff_t{5});
  TTS_EQUAL(mbs::size(v, 1), std::ptrdiff_t{3});
  TTS_EQUAL(mbs::stride(v, 0), std::ptrdiff_t{1});
  TTS_EQUAL(mbs::stride(v, 1), static_cast<std::ptrdiff_t>(a.ld()));
  TTS_EQUAL(mbs::data(v), a.data());

  // y = A x, against the plain loop
  std::vector<T> x = {1, -2, 3}, y(5), expected(5, T{0});
  for (std::size_t r = 0; r < a.rows(); ++r)
    for (std::size_t c = 0; c < a.cols(); ++c)
      expected[r] += a(r, c) * x[c];
  mbs::gemv(T{1}, v, std::span<T const>(x), T{0}, std::span<T>(y));
  TTS_ALL_EQUAL(y, expected);

  // columns are BLAS vectors as they are
  T dot{0};
  for (std::size_t r = 0; r < a.rows(); ++r)
    dot += a(r, 0) * a(r, 2);
  TTS_EQUAL(mbs::dot(a.column(0), a.column(2)), dot);

  // and the mutable view writes through: A <- I B + A, with B a copy of A
  onodrim::matrix<T> id(5, 5);
  for (std::size_t i = 0; i < 5; ++i)
    id(i, i) = T{1};
  auto const b = a;
  mbs::gemm(T{1}, onodrim::view(id), onodrim::view(b), T{1}, onodrim::view(a));
  TTS_EQUAL(a(4, 2), static_cast<T>(2 * (1 + 4 + 20)));
  TTS_EQUAL(a.data()[a.ld() - 1], T{0});
};
