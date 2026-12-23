#define TTS_MAIN
#include <onodrim/utils/allocator.hpp>
#include <tts/tts.hpp>

#include <cstdint>

namespace {
//! Allocator recording the calls it receives.
template <typename T> struct counting_allocator {
  using value_type = T;

  struct counters {
    std::size_t allocations = 0;
    std::size_t deallocations = 0;
    std::size_t elements = 0;
  };

  std::shared_ptr<counters> stats = std::make_shared<counters>();

  counting_allocator() = default;
  template <typename U>
  counting_allocator(counting_allocator<U> const &o) : stats(o.stats) {}

  T *allocate(std::size_t n) {
    ++stats->allocations;
    stats->elements += n;
    return std::allocator<T>{}.allocate(n);
  }
  void deallocate(T *p, std::size_t n) {
    ++stats->deallocations;
    stats->elements -= n;
    std::allocator<T>{}.deallocate(p, n);
  }
};
} // namespace

TTS_CASE("any_allocator - default wraps std::allocator") {
  onodrim::any_allocator a;
  TTS_EXPECT(static_cast<bool>(a));

  void *p = a.allocate(64);
  TTS_NOT_EQUAL(p, static_cast<void *>(nullptr));
  a.deallocate(p, 64);
};

TTS_CASE("any_allocator - forwards to the wrapped allocator") {
  counting_allocator<double> counting;
  onodrim::any_allocator a = counting;

  void *p = a.allocate(3 * sizeof(double) + 1); // rounds up to 4 doubles
  TTS_EQUAL(counting.stats->allocations, std::size_t{1});
  TTS_EQUAL(counting.stats->elements, std::size_t{4});

  a.deallocate(p, 3 * sizeof(double) + 1);
  TTS_EQUAL(counting.stats->deallocations, std::size_t{1});
  TTS_EQUAL(counting.stats->elements, std::size_t{0});
};

TTS_CASE("any_allocator - keeps the alignment of the wrapped allocator") {
  using aligned = eve::aligned_allocator<float>;
  onodrim::any_allocator a = aligned{};

  for (std::size_t bytes : {1UL, 7UL, 64UL, 1000UL}) {
    void *p = a.allocate(bytes);
    TTS_EQUAL(reinterpret_cast<std::uintptr_t>(p) % aligned::alignment(),
              std::uintptr_t{0});
    a.deallocate(p, bytes);
  }
};

TTS_CASE("any_allocator - value semantics") {
  counting_allocator<int> counting;
  onodrim::any_allocator a = counting;

  // Copies share the counters through the copied allocator
  onodrim::any_allocator b = a;
  TTS_NOT_EQUAL(a.get(), b.get());
  b.deallocate(b.allocate(sizeof(int)), sizeof(int));
  TTS_EQUAL(counting.stats->allocations, std::size_t{1});

  onodrim::any_allocator c = std::move(b);
  TTS_EXPECT(static_cast<bool>(c));
  TTS_EXPECT_NOT(static_cast<bool>(b));

  onodrim::any_allocator d;
  d = a;
  d.deallocate(d.allocate(sizeof(int)), sizeof(int));
  TTS_EQUAL(counting.stats->allocations, std::size_t{2});

  auto *before = d.get();
  onodrim::any_allocator e;
  swap(d, e);
  TTS_EQUAL(e.get(), before);

  d = std::allocator<char>{};
  d.deallocate(d.allocate(3), 3);
  TTS_EQUAL(counting.stats->allocations, std::size_t{2});
};
