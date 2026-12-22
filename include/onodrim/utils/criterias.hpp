#pragma once

#include <onodrim/utils/criteria.hpp>
#include <onodrim/utils/criterias/quantiles.hpp>
#include <onodrim/utils/criterias/random_values.hpp>
#include <onodrim/utils/criterias/uniform.hpp>
#include <onodrim/utils/criterias/unique_values.hpp>

namespace onodrim {
//! The built-in criterias with their default parameters, for lookup by name.
inline auto const criterias = kumi::make_tuple(
    quartiles, deciles, percentiles, uniform{}, random_values{}, unique_values);
} // namespace onodrim
