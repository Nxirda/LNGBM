# Goals

The original V2 goals, all reached. Open work is tracked in the GitHub issues.

## Operators
[x] - Operators should use CRTP and be an extension point, they also probably have a misleading name
      → `metric` functors (`utils/metric.hpp`), CRTP `metric_base`, `any_metric` for runtime choice.
[x] - Enum operators should probably not exist, use a concept instead and do not make it be bounded to implemented types
      → `concepts::metric`; built-ins listed in the `onodrim::metrics` kumi tuple.

## Criterias
[x] - Criterias should use CRTP and be an extension point, they also probably have a misleading name
      → `criteria` functors, CRTP `criteria_base`, `any_criteria`.
[x] - Enum criterias should probably not exist, use a concept instead and do not make it be bounded to implemented types
      → `concepts::criteria`; `onodrim::criterias` kumi tuple.
[x] - Code could probably be mutualized and only require a simple object.
      → one output contract (sorted, unique cuts in (min, max]) shared by all criterias.

## Types
[x] - Implement dataset as a proper type with minimal data storage → `matrix<T>`, `dataset<T>`.
[x] - Parsing the data and filling the dataset should be separated → `io/csv.hpp`.
[x] - dataset, tree, forest, histogram should be specified in term of optimal memory representation
      → column-major padded matrix, flat trees, `[stat][feature][bin]` histograms.
[x] - Use simpler types than unordered maps in critical sections.
[x] - Bin type shall be simpler → one byte per value (`bin_t`).
[x] - Model itself might be fine as a pure virtual base class
      → decided against: `concepts::tree_model` and free `predict`/`scale`.
[x] - Training elements are not in the correct place → `train/` (growth, ensembling) vs `model/`.

## Code
[x] - Lot of switch case on strings to select model, criteria. This should be simplified
      → policies are types; runtime names are looked up in kumi tuples (`make_metric`, CLI).
[x] - Remove boost dependency → standard library, EVE and kumi only.
[x] - Refactor serializer and timer → `io/model.hpp` (binary, checked); timing lives in the CLI.
