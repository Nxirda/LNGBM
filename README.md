# Onodrim - Decision Trees

Onodrim is a header-only C++20 library of gradient-boosted and bagged decision trees, with a
command-line program on top.

It was refurbished to experiment with library design, focusing on the right abstraction for each
component at each level of the hierarchy: concepts and policies instead of virtual interfaces,
flat trees instead of pointer trees, and SIMD through [EVE](https://github.com/jfalcou/eve).

The topic comes from a university project (V1, kept in `old-stuff/`): predicting the performance of
LAPACK `DGETRF` from its tuning parameters (`data/d1.csv`). It has been kept because it is both an
interesting and a useful problem.

## Principles

### Boosting vs bagging

Both build an additive model `base + scale * sum of trees`:

- **Bagging** grows independent trees on bootstrap samples and averages them (a random forest).
  It reduces variance; trees are deep.
- **Boosting** grows each tree on the gradients of the loss at the current prediction, and adds it
  with a learning rate. It reduces bias; trees are shallow. On `d1.csv` it reaches ~11 % MAPE on
  held-out rows against ~15 % for bagging (the data has ~10 % measurement noise).

### Trees

Trees are flat: nodes are a few contiguous arrays (feature, bin, threshold, left child, value),
children are adjacent, and there are no pointers. Two kinds:

- `tree`: the best split of every node, grown level by level;
- `oblivious_tree`: one split per level for the whole level, so the leaf of a sample is a sum of
  comparison bits, computed over whole columns without branches.

### Forests

`ensemble<Tree>` holds the trees, the base and the scale, and the names of the features it was
trained on. It is trained by its constructor with an ensembling policy (`bagging`, `boosting`) and a
growth policy (`level_wise`, `oblivious`), and saved or loaded in a checked binary format.

### Histograms

Features are binned once, to one byte per value. A node then sums the gradients and hessians of its
rows per feature and bin, in a `[stat][feature][bin]` buffer padded to the SIMD width. Split search
is a prefix scan over the bins (O(bins) per feature), and the histogram of a node's larger child is
its parent's minus the smaller child's. See `docs/design/training.md` for the full design.

## Build

Requires CMake 3.24 and a C++20 compiler (tested with GCC 15 and 16, Clang 22 and 23). Dependencies (EVE, kumi,
meatballs, TTS, copacabana) are fetched by CMake through CPM.

    cmake -S . -B build [-DONONDRIM_BUILD_TEST=ON]
    cmake --build build -j
    ctest --test-dir build      # with the tests on

Builds default to Release: unoptimized SIMD code is several hundred times slower.

The CMake presets build the tests in `build/<preset>`:

    cmake --preset gcc                # or clang, gcc-sanitize, clang-sanitize, gcc-coverage
    cmake --build --preset gcc        # Release; add --config Debug for Debug
    ctest --preset gcc

CI runs on every pull request: pre-commit on all files, the tests under ASan and UBSan with GCC and
Clang, a coverage report, then GCC 15, GCC 16 and Clang 22 in Debug and Release.

## Command line

    ./build/onodrim train data/d1.csv --trees 200 -o model.bin
    ./build/onodrim predict model.bin new.csv -o predictions.csv
    ./build/onodrim cv data/d1.csv --growth oblivious --folds 5
    ./build/onodrim search data/d1.csv -o best.bin
    ./build/onodrim list        # algorithms, growths, criterias, metrics
    ./build/onodrim help        # every option

`predict` matches the CSV's columns to the model's features by name, and scores the predictions when
the target column is present.

## Library

```cpp
#include <onodrim/onodrim.hpp>

auto data = onodrim::read_csv<double>("data/d1.csv");   // last column is the target

onodrim::ensemble model(data, onodrim::boosting{.trees = 200, .learning_rate = 0.1},
                        onodrim::level_wise<double>{.max_depth = 6});

auto p = onodrim::predict(model, data);                 // checks the columns by name
double error = onodrim::mape(data.target, p);

auto cv = onodrim::cross_validate(data, 5, /*seed*/ 0, onodrim::boosting{},
                                  onodrim::oblivious<double>{}, onodrim::quantiles{256},
                                  onodrim::squared_loss, onodrim::mape);

onodrim::write_model("model.bin", model);
auto loaded = onodrim::read_model<decltype(model)>("model.bin");
```

## Verification

Besides the unit tests, two kinds of checks run in CI:

- **Properties** (`test/unit/properties.cpp`), true of any correct gradient boosting whatever the
  data: the training loss never increases from one tree to the next; increasing transforms of a
  feature, and the order of rows or columns, change nothing; scaling the target scales the
  predictions.
- **References** (`test/reference/compare.py`): onodrim against LightGBM, XGBoost and CatBoost on
  the same folds of `data/d1.csv`, with matched settings, on one thread. CI fails when onodrim's
  error gets 5 % worse than the best reference, or its training time 4 times the fastest.

The 3-fold means on `data/d1.csv` (200 trees, 256 bins, lambda 1 for boosting):

| Case | Model | MAPE (%) | RMSE | Training (s) |
|---|---|---:|---:|---:|
| Boosting, depth 6, 20 rows per leaf | onodrim | 12.38 | 0.0748 | 0.20 |
| | LightGBM | 12.40 | 0.0763 | 0.21 |
| | XGBoost | 12.39 | 0.0752 | 0.25 |
| Boosting, oblivious trees, depth 6 | onodrim | 14.07 | 0.0757 | 0.20 |
| | CatBoost | 14.13 | 0.0783 | 0.35 |
| Bagging, depth 12 | onodrim | 14.81 | 0.0936 | 7.24 |
| | LightGBM (rf) | 14.97 | 0.0957 | 6.84 |
| | XGBoost (rf) | 14.97 | 0.0960 | 3.38 |

To run the comparison locally:

    python3 -m venv venv && venv/bin/pip install -r test/reference/requirements.txt
    venv/bin/python test/reference/compare.py --onodrim build/gcc/Release/onodrim --data data/d1.csv

## Layout

- `include/onodrim/`: the library: `types/` (matrix, dataset; `view(m)` gives the
  [meatballs](https://github.com/jfalcou/meatballs) view of a matrix for the BLAS routines),
  `io/` (CSV, models), `utils/` (metrics, binning criterias, allocator), `train/` (binning,
  histograms, splits, growth, losses, ensembling, cross-validation), `model/` (trees, ensembles,
  prediction).
- `app/`: the command-line program.
- `test/unit/`: one test program per file; `test/reference/`: the comparison with other libraries.
- `docs/design/training.md`: the training design and its status.
- `old-stuff/`: V1, for reference.
