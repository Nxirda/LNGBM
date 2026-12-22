#pragma once

#include <onodrim/detail/detail.hpp>
#include <onodrim/utils/criterias.hpp>

namespace onodrim {
//! @brief Copyable, type-erased criteria over elements of type T.
//!
//! Wraps any concepts::criteria<T>. A call processes a whole column with a
//! single virtual call; the wrapped criteria is known statically inside the
//! final model and gets inlined there. any_criteria itself satisfies
//! concepts::criteria<T>. Copies duplicate the wrapped criteria, including
//! its state (e.g. a random generator). It always holds a criteria, except
//! after being moved from.
template <concepts::arithmetic T> class any_criteria {
public:
  using value_type = T;
  using span = std::span<T const>;

private:
  struct api_t {
    virtual ~api_t() = default;
    [[nodiscard]] virtual std::vector<T> eval(span values) = 0;
    [[nodiscard]] virtual std::string_view name() const noexcept = 0;
    [[nodiscard]] virtual std::unique_ptr<api_t> clone() const = 0;
  };

  template <concepts::criteria<T> C> struct model_t final : api_t {
    template <typename U> explicit model_t(U &&u) : criteria(ONODRIM_FWD(u)) {}

    [[nodiscard]] std::vector<T> eval(span values) override {
      return criteria(values);
    }

    [[nodiscard]] std::string_view name() const noexcept override {
      if constexpr (requires { std::string_view{criteria.name}; })
        return criteria.name;
      else
        return "user-defined";
    }

    [[nodiscard]] std::unique_ptr<api_t> clone() const override {
      return std::make_unique<model_t>(criteria);
    }

    C criteria;
  };

public:
  template <typename C>
    requires(!std::same_as<std::remove_cvref_t<C>, any_criteria> &&
             concepts::criteria<std::remove_cvref_t<C>, T>)
  any_criteria(C &&c)
      : object(
            std::make_unique<model_t<std::remove_cvref_t<C>>>(ONODRIM_FWD(c))) {
  }

  any_criteria(any_criteria &&) noexcept = default;
  any_criteria(any_criteria const &other)
      : object(other.object ? other.object->clone() : nullptr) {}

  any_criteria &operator=(any_criteria &&) noexcept = default;
  any_criteria &operator=(any_criteria const &other) {
    any_criteria that(other);
    swap(that);
    return *this;
  }

  template <typename C>
    requires(!std::same_as<std::remove_cvref_t<C>, any_criteria> &&
             concepts::criteria<std::remove_cvref_t<C>, T>)
  any_criteria &operator=(C &&c) {
    any_criteria that(ONODRIM_FWD(c));
    swap(that);
    return *this;
  }

  //! Cut points of values, see concepts::criteria for their contract.
  [[nodiscard]] std::vector<T> operator()(span values) {
    return object->eval(values);
  }

  //! Name of the wrapped criteria ("user-defined" if it has none).
  [[nodiscard]] std::string_view name() const noexcept {
    return object->name();
  }

  void swap(any_criteria &other) noexcept { object.swap(other.object); }
  friend void swap(any_criteria &a, any_criteria &b) noexcept { a.swap(b); }

  //! False only for a moved-from any_criteria.
  [[nodiscard]] explicit operator bool() const noexcept {
    return static_cast<bool>(object);
  }

  template <typename CharT, typename Traits>
  friend std::basic_ostream<CharT, Traits> &
  operator<<(std::basic_ostream<CharT, Traits> &os, any_criteria const &c) {
    return os << c.name();
  }

private:
  std::unique_ptr<api_t> object;
};

//! Builds the built-in criteria called name (see onodrim::criterias), with
//! its default parameters, if any.
template <concepts::arithmetic T>
std::optional<any_criteria<T>> make_criteria(std::string_view name) {
  std::optional<any_criteria<T>> found;
  kumi::for_each(
      [&](auto const &c) {
        if (!found && std::string_view{c.name} == name)
          found.emplace(c);
      },
      criterias);
  return found;
}
} // namespace onodrim
