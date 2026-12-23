# Training pipeline — design notes (V2)

Status: **proposal, for review before implementation.** Nothing here is implemented yet beyond
`matrix<T>`, `dataset<T>` and CSV I/O.

Notation: $n$ samples, $p$ features, $B$ bins per feature ($B \le 256$), $D$ tree depth,
$T$ trees, $X \in \mathbb{R}^{n \times p}$ features, $y \in \mathbb{R}^n$ target.

---

## 1. What V1 does, and why it is slow or wrong

Reference: `old-stuff/src/PredictionModel/Trees/HistogramTrainingElement.cpp`,
`old-stuff/src/Histogram/{Histogram,Bins}.cpp`.

| V1 behaviour | Consequence |
|---|---|
| Histograms rebuilt **and re-binned** at every node, from that node's min/max (`init_Histograms`) | $O(np)$ binning work per node instead of once per dataset; bin edges differ between nodes, so no histogram reuse is possible |
| Each sample placed with a binary search over `Bin{min,max}` objects (`add_Point`) | $O(\log B)$ branchy search per (sample, feature) instead of an array index |
| `compute_Split_Value(bin)` re-sums every bin left and right of `bin` | $O(B)$ per candidate, $O(B^2)$ per feature, where a prefix scan is $O(B)$ |
| "Residual" is `node_mean - y` (labels vs. the node's own mean), hessian hard-coded to 1 | This is a variance-reduction regression tree, **not** gradient boosting; nothing is fitted to the ensemble's residuals |
| Ensemble = bootstrap + average (`RandomForest`/`BaggingModel`) | Bagging only; no boosting loop exists |
| `left_Idx`/`right_Idx` `std::vector<size_t>` allocated at each split; whole `TrainingElement` (with all histograms) copied onto a `std::stack` | Allocation- and copy-bound; working set much larger than the data |
| Pointer tree (`unique_ptr<TreeNode>`), Boost-serialized | Pointer chasing at prediction, Boost dependency |
| Edge cases: `max` initialised to 0 and updated in an `else if` (wrong for negative or first-element maxima); a value equal to the global max falls outside the last half-open bin and is dropped; a split at bin 0 sends everything right | Silent loss of samples / degenerate splits |

The recursive structure itself is not the core problem — the per-node re-binning, the $O(B^2)$
scan, and the copies are. The fixes below are standard (LightGBM, XGBoost-hist, CatBoost) and map
well onto linear algebra and SIMD.

---

## 2. Pre-binning (once per dataset)

For each feature $j$, compute $B-1$ cut points $c_{j,1} < \dots < c_{j,B-1}$ (quantiles of
column $j$, deduplicated; features with fewer than $B$ distinct values get one bin per value). Then
store

$$
\text{bin}_{ij} = \#\{k : c_{j,k} \le X_{ij}\} \in [0, B), \qquad \mathbf{B} \in \{0..B-1\}^{n \times p}
$$

as a `matrix<std::uint8_t>`, column-major like `matrix<T>`. From then on training reads **only**
$\mathbf{B}$, $g$ and $h$: 1 byte per cell instead of 8, so 8× less memory traffic for the inner loop,
and integer comparisons for splits.

- Computing bins: `std::upper_bound` per value is fine (done once). A vectorized alternative is
  counting comparisons against the cuts: $\text{bin} = \sum_k [x \ge c_k]$, which is
  branch-free and EVE-friendly for small $B$.
- On d1.csv most features are small integer ranges (`uts0` ∈ [1,36], …), so many features are
  exactly representable with one bin per distinct value.
- Binning policy = extension point (§7): quantile, uniform (V1's), unique values (V1's
  `UniqueValues` criterion).

---

## 3. Gradient boosting with explicit $(g, h)$

Current prediction $\hat y^{(t)} = \hat y^{(0)} + \eta \sum_{s \le t} f_s(x)$. For a twice
differentiable loss $\ell(y, \hat y)$, tree $t+1$ is fitted on

$$
g_i = \partial_{\hat y}\, \ell(y_i, \hat y_i), \qquad h_i = \partial^2_{\hat y}\, \ell(y_i, \hat y_i).
$$

For squared loss $\ell = \tfrac12 (y - \hat y)^2$: $g_i = \hat y_i - y_i$, $h_i = 1$. With
$G = \sum_{i \in \text{leaf}} g_i$ and $H = \sum h_i$, the second-order objective gives

$$
w^\star = -\frac{G}{H + \lambda}, \qquad
\text{gain}(L, R) = \frac{G_L^2}{H_L + \lambda} + \frac{G_R^2}{H_R + \lambda} - \frac{(G_L+G_R)^2}{H_L + H_R + \lambda} - \gamma .
$$

(With $\lambda = 0$, $h = 1$ this is exactly V1's score $S_L^2/n_L + S_R^2/n_R$, minus the parent term,
which V1 omitted. That is harmless for ranking candidates but needed for a "no gain → stop"
criterion.)

- $g$, $h$ are two aligned `std::vector<T>` of length $n$, recomputed after each tree with one
  EVE `transform`. For squared loss $h$ is constant and can be dropped entirely (then $H = $ count).
- The loss is a policy type (§7). MAE, MAPE, RMSE, RV from V1 become **metrics** (evaluation),
  not losses, except where a loss is wanted (e.g. pseudo-Huber for the ~10 % measurement noise of
  d1).
- Bagging is still expressible: $T$ independent trees with bootstrap row weights, $\eta = 1/T$,
  $g = -y$ (fit the target directly). One training core, two ensemble policies.

---

## 4. Histograms: scatter-add, or matrix products

For a node with sample set $S$ and feature $j$:

$$
\mathcal{H}^G_j[b] = \sum_{i \in S} g_i \,[\text{bin}_{ij} = b], \qquad
\mathcal{H}^H_j[b] = \sum_{i \in S} h_i \,[\text{bin}_{ij} = b].
$$

### 4.1 Linear-algebra view (the "dot product" formulation)

Let $E_j \in \{0,1\}^{n \times B}$ be the one-hot encoding of column $j$ of $\mathbf{B}$, and
$m \in \{0,1\}^n$ the node membership mask. Then

$$
\mathcal{H}^G_j = E_j^\top (m \odot g).
$$

For a whole tree level with $K = 2^d$ nodes, stack the masks into $M \in \{0,1\}^{n \times K}$
(one-hot of the `node_id` vector, §5):

$$
\big[\mathcal{H}^G_{j,1} \cdots \mathcal{H}^G_{j,K}\big] = E_j^\top \,\operatorname{diag}(g)\, M
\quad \in \mathbb{R}^{B \times K}.
$$

That is a GEMM per feature (or one GEMM over the horizontally stacked $E = [E_1 \cdots E_p]$,
giving all histograms of the level at once, $pB \times K$). Advantages: dense, regular, trivially
parallel, maps to tensor-core / BLAS hardware. Cost: $O(n \cdot pB \cdot K)$ flops if done densely,
versus $O(np)$ for scatter-add; it is only competitive when $E$ and $M$ are kept implicit (both are
one-hot, so each row has exactly one non-zero). **Recommendation:** use this formulation as the
specification and for testing (it is easy to get right and to vectorize), and the sparse version
below as the implementation, benchmarking both on d1.

### 4.2 Sparse version (what $E^\top \operatorname{diag}(g) M$ reduces to)

```
for j in features:            // parallel over features
  for i in 0..n:              // contiguous: column j of B, g, h, node_id
    hist[node_id[i]][j][B[i,j]] += (g[i], h[i])
```

One pass over $\mathbf{B}$ per level builds **all** histograms of the level, instead of one pass
per node. SIMD notes for EVE:

- Scatter-add has conflicts (two lanes hitting the same bin). Standard fix: $L$ private
  sub-histograms (one per SIMD lane, $L \times B$ floats, fits in L1 for $B=256$), lane $\ell$
  accumulates samples $i \equiv \ell \pmod L$, then reduce the $L$ copies — the reduction is a
  plain vertical EVE sum.
- Gather of $g[i]$ is contiguous when samples are iterated in order (node-id approach), and
  becomes a gather when iterating over a partitioned index list (§5). Measure both.

### 4.3 Histogram subtraction

$\mathcal{H}_{\text{parent}} = \mathcal{H}_{L} + \mathcal{H}_{R}$ (exactly, for the same bins), so build
only the smaller child and get the sibling by one vector subtraction ($O(pB)$, EVE-trivial). This
halves histogram work and is only possible because bins are global (§2) — V1's per-node re-binning
rules it out.

---

## 5. Sample partitioning without copies

Two options, both allocation-free after setup:

1. **`node_id` vector** ($n$ × `uint16`/`uint32`): after choosing level-$d$ splits, update
   $\text{node}_i \leftarrow 2\,\text{node}_i + 1 + [\text{bin}_{i, f(\text{node}_i)} > t(\text{node}_i)]$.
   Fully vectorizable (gather of split feature/threshold per node, compare, fused multiply-add).
   Every level scans all $n$ samples; perfect for level-wise and oblivious growth (§6).
2. **In-place partitioned index array** (LightGBM `DataPartition`): one `uint32` array of sample
   ids, each node owns a contiguous range $[b, e)$; splitting a node is a stable partition of
   its range (EVE `compress_store`). Work per level is proportional to the samples actually in
   the nodes being split; required for leaf-wise growth.

Start with (1); it matches the matrix formulation in §4.1 directly.

---

## 6. Split search and tree layout

### 6.1 Split search = prefix scan

For each (node, feature): $G_L[b] = \sum_{b' \le b} \mathcal{H}^G[b']$ (inclusive scan),
$G_R[b] = G - G_L[b]$, same for $H$, then evaluate the gain formula for every $b$ and take the
arg-max. $O(B)$ per (node, feature), fully vectorizable with EVE (scan + element-wise + max
reduction), with constraints (min samples / min hessian per child) as masks. Replaces V1's
$O(B^2)$ loop.

### 6.2 Flat trees

A complete tree of depth $D$ stored as structure-of-arrays, indexed heap-style
(children of node $k$ are $2k+1$, $2k+2$):

```
feature  : uint16 [2^D - 1]
threshold: uint8  [2^D - 1]   // bin index; raw threshold kept for un-binned prediction
value    : T      [2^D]       // leaves
```

No pointers; prediction is $D$ iterations of `k = 2k + 1 + (x[feature[k]] > threshold[k])`,
branch-free and vectorizable across samples (gathers). Missing children (early stop) are
represented by a "pass-through" split (threshold = max bin).

kumi can hold the per-node fields as a `kumi::record` of named arrays for an SoA view
(`"feature"_id`, `"threshold"_id`, …), which keeps the layout declarative without changing the
memory representation.

### 6.3 Oblivious (symmetric) trees — the extreme "dot product" case

Same split $(f_d, t_d)$ for every node of level $d$ (CatBoost). Then the leaf index is

$$
\text{leaf}(x) = \sum_{d=0}^{D-1} 2^d \,[\,x_{f_d} > t_d\,],
$$

a dot product between a vector of comparison bits and $(1, 2, 4, \dots)$. For a batch of
samples this is $D$ column-wise compares (contiguous columns of the column-major matrix!) and
shifts/ors — no gathers at all, ideal for EVE. Training is also simpler: one split per level means
the per-level gain is $\sum_k \text{gain}_k$ over the $2^d$ nodes, evaluated from the same
histograms. Cost: weaker individual trees (more trees needed), usually well regularised.

### 6.4 Growth policies

| Policy | Partitioning | Prediction | Notes |
|---|---|---|---|
| Level-wise (XGBoost) | `node_id` | flat heap | simplest, balanced |
| Oblivious (CatBoost) | `node_id` | bit dot product | fastest predict, strong regularisation |
| Leaf-wise (LightGBM) | partitioned index | flat with explicit child indices | best accuracy per leaf, needs max-leaves / depth cap |

Recommendation: implement **oblivious** first (smallest, most vectorizable, matches the
dot-product goal), then level-wise sharing the same histogram and split code; leaf-wise last.

---

## 7. Static-polymorphism map (replaces V1 enums and string switches)

Each V1 runtime choice becomes a concept-constrained policy passed as a template parameter or a
tag-like `inline constexpr` object. Runtime selection goes through a type-erased `any_*` wrapper
whose single virtual call covers a whole batch. **Implemented:** `concepts::criteria` with
`any_criteria<T>` (`utils/criteria.hpp`, `utils/criterias/`), and `concepts::metric` with
`any_metric<T>` (`utils/metric.hpp`).

| Concept | Required operations | V1 equivalent |
|---|---|---|
| `criteria` (binning) | `c(column) -> std::vector<T>` cuts, sorted, unique, in (min, max] | `ICriteria` + `EnumCriteria` (quartiles, percentiles, uniform, unique, random) |
| `loss` | `gradient(y, ŷ)`, `hessian(y, ŷ)`, `init(y)` | implicit squared loss |
| `metric` | `m(y, ŷ) -> T`, `m(y, c) -> T` | `IOperator` + `EnumOperator` (MAE, MAPE, RMSE, RIV) |
| `growth` | grow one tree from $(\mathbf B, g, h)$ | `DecisionTree` / `TrainingElement` |
| `ensemble` | outer loop: boosting or bagging | `RandomForest` / `BaggingModel` |
| `model` | `fit(dataset)`, `predict(matrix) -> vector` | `PredictionModel` |

`utils/model.hpp`'s pure-virtual `model` can remain as an optional type-erased façade over a
statically-composed `booster<loss, growth, binning>` for the CLI, so the hot path stays static.

---

## 8. Implementation status

Done:
1. Pre-binning: `bin_mapper` + `matrix<bin_t>` (`train/binning.hpp`).
2. Histograms (`train/histogram.hpp`):
   - layout `[stat][feature][bin]`, with each bin run aligned and padded to the SIMD width;
   - sparse build over ordered gradients (§4.2);
   - sibling = parent − child in one EVE pass (§4.3).
3. Prefix-scan split search with EVE (`train/split.hpp`, §6.1). It is checked against a brute-force search.
4. Trees:
   - flat structure-of-arrays `tree` (§6.2) and `oblivious_tree` (§6.3);
   - `level_wise` and `oblivious` growth;
   - in-place row partitioning, the index-array variant of §5.
5. Squared loss; `bagging` and `boosting` policies; the `ensemble` model.

Measured on d1.csv (Release, one core, seeded 80/20 split, MAPE on held-out rows):

| Model | MAPE | Train time |
|---|---|---|
| predict the mean | 113.9 % | — |
| bagging, level-wise depth 12, 50 trees | 14.8 % | 2.3 s |
| boosting, oblivious depth 6, 500 trees, rate 0.1 | 11.5 % | 0.57 s |
| boosting, level-wise depth 6, 200 trees, rate 0.1 | 11.4 % | 0.24 s |
| boosting, level-wise depth 6, 500 trees, rate 0.1 | 10.7 % | 0.54 s |

The target carries ~10 % measurement noise, so boosting is close to the noise floor.

Also done:
- k-fold cross-validation and hyper-parameter search (`train/cross_validation.hpp`);
- saving and loading models (`io/model.hpp`): a versioned little-endian binary format, standard
  library only. A header (magic, version, model kind, value size), the trees' arrays as stored in
  memory, and an FNV-1a hash. Loading checks the header, then the hash, then the tree structure, so
  a wrong type, a truncated file or any changed byte is reported. A 200-tree depth-6 model of d1 is
  ~590 kB, written and read in ~1.5 ms;
- input checks: an ensemble keeps its training feature count and names, and `predict` rejects
  inputs with the wrong number of columns (or renamed or reordered columns, given a dataset);
- the `onodrim` command-line program (`app/`): `train`, `predict`, `cv`, `search`, `list`.

- verification: property tests (loss never increasing, invariance to increasing feature transforms
  and to row or column order, target scaling) and a CI comparison with LightGBM, XGBoost and
  CatBoost on the same folds of d1. onodrim matches them: 3-fold MAPE 12.38 % against 12.40 % and
  12.39 % for depth-6 boosting, 14.07 % against CatBoost's 14.13 % with oblivious trees, 14.81 %
  against 14.97 % for bagging; training times are on par except bagging (7.2 s, XGBoost 3.4 s).

Next (tracked as GitHub issues):
- benchmarks and profiling, then the histogram build (several interleaved sub-histograms to break
  store-to-load dependencies) and threading over features and trees;
- leaf-wise growth, more losses, early stopping, column sampling;
- the dense GEMM histogram (§4.1) as a test oracle;
- comparison against V1's own numbers.

Later: GOSS / EFB (LightGBM).
