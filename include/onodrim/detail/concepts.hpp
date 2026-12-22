#pragma once

#include <onodrim/detail/dependencies.hpp>

namespace onodrim::concepts {
//! Element types storable in a matrix and parsable from text.
template <typename T>
concept arithmetic =
    (std::integral<T> || std::floating_point<T>) && !std::same_as<T, bool>;

//! Contiguous, sized range of elements satisfying arithmetic.
template <typename R>
concept arithmetic_range =
    std::ranges::contiguous_range<R> && std::ranges::sized_range<R> &&
    arithmetic<std::ranges::range_value_t<R>>;

//! Contiguous, sized range of floating-point elements.
template <typename R>
concept floating_range =
    arithmetic_range<R> && std::floating_point<std::ranges::range_value_t<R>>;
} // namespace onodrim::concepts
