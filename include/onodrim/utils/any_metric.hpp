#pragma once

#include <onodrim/detail/detail.hpp>
#include <onodrim/utils/metric.hpp>

namespace onodrim {
//! @brief Copyable, type-erased metric over elements of type T.
//!
//! Wraps any concepts::metric<T>. Each call evaluates a whole batch with a
//! single virtual call: the element loop runs inside the final model, where
//! the wrapped metric is known statically and gets inlined and vectorized.
//! any_metric itself satisfies concepts::metric<T>, so code templated on a
//! metric accepts both a concrete metric (no indirection at all) and an
//! any_metric. It always holds a metric, except after being moved from.
template <std::floating_point T> class any_metric {
public:
  using value_type = T;
  using span = std::span<T const>;

private:
  struct api_t {
    virtual ~api_t() = default;
    [[nodiscard]] virtual T eval(span y, span p) const = 0;
    [[nodiscard]] virtual T eval(span y, T c) const = 0;
    [[nodiscard]] virtual std::string_view name() const noexcept = 0;
    [[nodiscard]] virtual std::unique_ptr<api_t> clone() const = 0;
  };

  template <concepts::metric<T> M> struct model_t final : api_t {
    template <typename U> explicit model_t(U &&u) : metric(ONODRIM_FWD(u)) {}

    [[nodiscard]] T eval(span y, span p) const override { return metric(y, p); }
    [[nodiscard]] T eval(span y, T c) const override { return metric(y, c); }

    [[nodiscard]] std::string_view name() const noexcept override {
      if constexpr (requires { std::string_view{M::name}; })
        return M::name;
      else
        return "user-defined";
    }

    [[nodiscard]] std::unique_ptr<api_t> clone() const override {
      return std::make_unique<model_t>(metric);
    }

    M metric;
  };

public:
  template <typename M>
    requires(!std::same_as<std::remove_cvref_t<M>, any_metric> &&
             concepts::metric<std::remove_cvref_t<M>, T>)
  any_metric(M &&m)
      : object(
            std::make_unique<model_t<std::remove_cvref_t<M>>>(ONODRIM_FWD(m))) {
  }

  any_metric(any_metric &&) noexcept = default;
  any_metric(any_metric const &other)
      : object(other.object ? other.object->clone() : nullptr) {}

  any_metric &operator=(any_metric &&) noexcept = default;
  any_metric &operator=(any_metric const &other) {
    any_metric that(other);
    swap(that);
    return *this;
  }

  template <typename M>
    requires(!std::same_as<std::remove_cvref_t<M>, any_metric> &&
             concepts::metric<std::remove_cvref_t<M>, T>)
  any_metric &operator=(M &&m) {
    any_metric that(ONODRIM_FWD(m));
    swap(that);
    return *this;
  }

  //! Scores the predictions p against the exact values y.
  [[nodiscard]] T operator()(span y, span p) const {
    return object->eval(y, p);
  }

  //! Scores the constant prediction c against the exact values y.
  [[nodiscard]] T operator()(span y, T c) const { return object->eval(y, c); }

  //! Name of the wrapped metric ("user-defined" if it has none).
  [[nodiscard]] std::string_view name() const noexcept {
    return object->name();
  }

  void swap(any_metric &other) noexcept { object.swap(other.object); }
  friend void swap(any_metric &a, any_metric &b) noexcept { a.swap(b); }

  //! False only for a moved-from any_metric.
  [[nodiscard]] explicit operator bool() const noexcept {
    return static_cast<bool>(object);
  }

  template <typename CharT, typename Traits>
  friend std::basic_ostream<CharT, Traits> &
  operator<<(std::basic_ostream<CharT, Traits> &os, any_metric const &m) {
    return os << m.name();
  }

private:
  std::unique_ptr<api_t> object;
};

//! Builds the built-in metric called name (see onodrim::metrics), if any.
template <std::floating_point T>
std::optional<any_metric<T>> make_metric(std::string_view name) {
  std::optional<any_metric<T>> found;
  kumi::for_each(
      [&](auto const &m) {
        if (!found && m.name == name)
          found.emplace(m);
      },
      metrics);
  return found;
}
} // namespace onodrim
