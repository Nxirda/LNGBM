#pragma once

#include <onodrim/detail/detail.hpp>

namespace onodrim {
namespace concepts {
//! Minimal standard allocator requirements used by any_allocator.
template <typename A>
concept allocator = std::copy_constructible<A> && requires(A a, std::size_t n) {
  typename A::value_type;
  { std::allocator_traits<A>::allocate(a, n) };
  std::allocator_traits<A>::deallocate(
      a, std::allocator_traits<A>::allocate(a, n), n);
};
} // namespace concepts

//! @brief Copyable, type-erased handle on any standard allocator.
//!
//! Memory is requested in bytes. The wrapped allocator is used as is (not
//! rebound), so its alignment guarantees are kept: a request of n bytes
//! allocates ceil(n / sizeof(value_type)) elements of the allocator's
//! value_type. A default-constructed any_allocator wraps
//! std::allocator<std::byte>.
//!
//! The virtual call happens once per allocation, never per element.
class any_allocator {
private:
  struct api_t {
    virtual ~api_t() = default;
    virtual void *do_allocate(std::size_t bytes) = 0;
    virtual void do_deallocate(void *p, std::size_t bytes) noexcept = 0;
    [[nodiscard]] virtual std::unique_ptr<api_t> clone() const = 0;
  };

  template <concepts::allocator A> struct model_t final : api_t {
    using type = A;
    using traits = std::allocator_traits<A>;
    using value_type = typename traits::value_type;

    template <typename U> explicit model_t(U &&a) : allocator(ONODRIM_FWD(a)) {}

    void *do_allocate(std::size_t bytes) override {
      return traits::allocate(allocator, count(bytes));
    }

    void do_deallocate(void *p, std::size_t bytes) noexcept override {
      traits::deallocate(allocator, static_cast<value_type *>(p), count(bytes));
    }

    [[nodiscard]] std::unique_ptr<api_t> clone() const override {
      return std::make_unique<model_t>(allocator);
    }

    static constexpr std::size_t count(std::size_t bytes) noexcept {
      return (bytes + sizeof(value_type) - 1) / sizeof(value_type);
    }

    type allocator;
  };

public:
  any_allocator() : any_allocator(std::allocator<std::byte>{}) {}

  any_allocator(any_allocator &&) noexcept = default;
  any_allocator(any_allocator const &other)
      : object(other.object ? other.object->clone() : nullptr) {}

  template <typename U>
    requires(!std::same_as<std::remove_cvref_t<U>, any_allocator> &&
             concepts::allocator<std::remove_cvref_t<U>>)
  any_allocator(U &&u)
      : object(
            std::make_unique<model_t<std::remove_cvref_t<U>>>(ONODRIM_FWD(u))) {
  }

  any_allocator &operator=(any_allocator &&) noexcept = default;
  any_allocator &operator=(any_allocator const &other) {
    any_allocator that(other);
    swap(that);
    return *this;
  }

  template <typename U>
    requires(!std::same_as<std::remove_cvref_t<U>, any_allocator> &&
             concepts::allocator<std::remove_cvref_t<U>>)
  any_allocator &operator=(U &&u) {
    any_allocator that(ONODRIM_FWD(u));
    swap(that);
    return *this;
  }

  //! Allocates storage for at least bytes bytes.
  [[nodiscard]] void *allocate(std::size_t bytes) {
    return object->do_allocate(bytes);
  }

  //! Releases storage obtained from allocate(bytes) with the same bytes.
  void deallocate(void *p, std::size_t bytes) noexcept {
    object->do_deallocate(p, bytes);
  }

  void swap(any_allocator &other) noexcept { object.swap(other.object); }
  friend void swap(any_allocator &a, any_allocator &b) noexcept { a.swap(b); }

  //! False only for a moved-from any_allocator.
  [[nodiscard]] explicit operator bool() const noexcept {
    return static_cast<bool>(object);
  }

  [[nodiscard]] api_t *get() const noexcept { return object.get(); }

private:
  std::unique_ptr<api_t> object;
};
} // namespace onodrim
