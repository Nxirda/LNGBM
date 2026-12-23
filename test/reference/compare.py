"""Compares onodrim with LightGBM, XGBoost and CatBoost on the same folds.

Each case trains onodrim (through its command-line program) and the reference
libraries with matched settings, on the same k folds of a CSV file, on one
thread. The run fails when onodrim's mean error is more than --accuracy-margin
worse than the best reference, or its mean training time more than
--time-factor times the fastest one.

    python3 compare.py --onodrim build/gcc/Release/onodrim --data data/d1.csv

The table goes to stdout and, in GitHub Actions, to the job summary.
"""

import argparse
import os
import re
import subprocess
import sys
import tempfile
import time

import catboost
import lightgbm
import numpy as np
import xgboost

TREES = 200


def lightgbm_model(**changes):
    params = dict(objective="regression", learning_rate=0.1, max_depth=6, num_leaves=64,
                  lambda_l2=1.0, max_bin=256, min_data_in_leaf=20, min_sum_hessian_in_leaf=0.0,
                  min_gain_to_split=0.0, num_threads=1, deterministic=True, seed=0, verbose=-1)
    params.update(changes)

    def fit_predict(x, y, xt):
        data = lightgbm.Dataset(x, y, params={"max_bin": params["max_bin"]})
        return lightgbm.train(params, data, num_boost_round=TREES).predict(xt)

    return fit_predict


def xgboost_model(rounds=TREES, **changes):
    params = dict(objective="reg:squarederror", eta=0.1, max_depth=6, reg_lambda=1.0,
                  min_child_weight=20, tree_method="hist", max_bin=256, nthread=1, seed=0)
    params.update(changes)

    def fit_predict(x, y, xt):
        booster = xgboost.train(params, xgboost.DMatrix(x, y), num_boost_round=rounds)
        return booster.predict(xgboost.DMatrix(xt))

    return fit_predict


def catboost_model(**changes):
    # Plain gradient boosting on symmetric trees: no bootstrap, no random split scores
    params = dict(iterations=TREES, learning_rate=0.1, depth=6, l2_leaf_reg=1.0, border_count=255,
                  thread_count=1, random_seed=0, verbose=False, bootstrap_type="No",
                  random_strength=0, boosting_type="Plain", loss_function="RMSE",
                  allow_writing_files=False)
    params.update(changes)

    def fit_predict(x, y, xt):
        return catboost.CatBoostRegressor(**params).fit(x, y).predict(xt)

    return fit_predict


# name, onodrim options, references
CASES = [
    ("boosting, level-wise trees, depth 6",
     ["--trees", str(TREES), "--depth", "6", "--min-samples-leaf", "20"],
     {"LightGBM": lightgbm_model(), "XGBoost": xgboost_model()}),
    ("boosting, oblivious trees, depth 6",
     ["--trees", str(TREES), "--depth", "6", "--growth", "oblivious"],
     {"CatBoost": catboost_model()}),
    ("bagging, level-wise trees, depth 12",
     ["--algorithm", "bagging", "--trees", str(TREES), "--depth", "12", "--lambda", "0"],
     {"LightGBM rf": lightgbm_model(boosting="rf", bagging_fraction=0.632, bagging_freq=1,
                                    max_depth=12, num_leaves=4096, lambda_l2=0.0,
                                    min_data_in_leaf=1, learning_rate=1.0),
      "XGBoost rf": xgboost_model(rounds=1, eta=1.0, max_depth=12, reg_lambda=0.0,
                                  min_child_weight=1, num_parallel_tree=TREES,
                                  subsample=0.632)}),
]


def mape(y, p):
    return 100.0 * float(np.mean(np.abs(y - p) / np.abs(y)))


def rmse(y, p):
    return float(np.sqrt(np.mean((y - p) ** 2)))


def folds(n, k, seed):
    order = np.random.default_rng(seed).permutation(n)
    return np.array_split(order, k)


def run_onodrim(binary, options, header, train, test, workdir):
    train_csv = os.path.join(workdir, "train.csv")
    test_csv = os.path.join(workdir, "test.csv")
    model = os.path.join(workdir, "model.bin")
    predictions = os.path.join(workdir, "predictions.csv")
    np.savetxt(train_csv, train, delimiter=",", header=header, comments="", fmt="%.17g")
    np.savetxt(test_csv, test, delimiter=",", header=header, comments="", fmt="%.17g")

    out = subprocess.run([binary, "train", train_csv, "-o", model, *options],
                         check=True, capture_output=True, text=True).stdout
    seconds = float(re.search(r"trained in ([0-9.]+) s", out).group(1))
    subprocess.run([binary, "predict", model, test_csv, "-o", predictions],
                   check=True, capture_output=True, text=True)
    return np.loadtxt(predictions, skiprows=1), seconds


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--onodrim", required=True, help="the onodrim program")
    parser.add_argument("--data", required=True, help="CSV with a header, target last")
    parser.add_argument("--folds", type=int, default=3)
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--accuracy-margin", type=float, default=0.05,
                        help="relative error margin over the best reference (default 0.05)")
    parser.add_argument("--time-factor", type=float, default=4.0,
                        help="training time factor over the fastest reference (default 4)")
    args = parser.parse_args()

    with open(args.data) as f:
        header = f.readline().strip()
    data = np.loadtxt(args.data, delimiter=",", skiprows=1)
    parts = folds(len(data), args.folds, args.seed)

    lines = [f"## onodrim against LightGBM, XGBoost and CatBoost",
             "",
             f"`{os.path.basename(args.data)}`, {len(data)} rows, {args.folds}-fold means, "
             f"{TREES} trees, one thread. onodrim fails above {100 * args.accuracy_margin:g} % "
             f"more error than the best reference, or {args.time_factor:g}x its fastest time.",
             "",
             "| Case | Model | MAPE (%) | RMSE | Training (s) | |",
             "|---|---|---:|---:|---:|---|"]
    failures = []

    with tempfile.TemporaryDirectory() as workdir:
        for name, options, references in CASES:
            scores = {}
            for model in ["onodrim", *references]:
                m, r, t = [], [], []
                for k, test_rows in enumerate(parts):
                    train = data[np.concatenate([p for j, p in enumerate(parts) if j != k])]
                    test = data[test_rows]
                    if model == "onodrim":
                        pred, seconds = run_onodrim(args.onodrim, options, header, train, test,
                                                    workdir)
                    else:
                        start = time.perf_counter()
                        pred = references[model](train[:, :-1], train[:, -1], test[:, :-1])
                        seconds = time.perf_counter() - start
                    m.append(mape(test[:, -1], pred))
                    r.append(rmse(test[:, -1], pred))
                    t.append(seconds)
                scores[model] = (np.mean(m), np.mean(r), np.mean(t))

            best_mape = min(scores[ref][0] for ref in references)
            best_rmse = min(scores[ref][1] for ref in references)
            fastest = min(scores[ref][2] for ref in references)
            mine = scores["onodrim"]
            verdict = []
            if mine[0] > best_mape * (1 + args.accuracy_margin):
                verdict.append("MAPE")
            if mine[1] > best_rmse * (1 + args.accuracy_margin):
                verdict.append("RMSE")
            if mine[2] > fastest * args.time_factor:
                verdict.append("time")
            if verdict:
                failures.append(f"{name}: {', '.join(verdict)}")

            for model, (m, r, t) in scores.items():
                mark = ("**fails: " + ", ".join(verdict) + "**" if verdict else "ok") \
                    if model == "onodrim" else ""
                lines.append(f"| {name} | {model} | {m:.3f} | {r:.5f} | {t:.2f} | {mark} |")

    report = "\n".join(lines) + "\n"
    print(report)
    summary = os.environ.get("GITHUB_STEP_SUMMARY")
    if summary:
        with open(summary, "a") as f:
            f.write(report)

    if failures:
        print("onodrim drifted from the references:\n  " + "\n  ".join(failures), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
