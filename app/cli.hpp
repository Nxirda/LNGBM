#pragma once

//! @file
//! @brief The onodrim command-line program, as a testable function:
//! run(args, out, err) returns the exit status.
//!
//! Runtime names (algorithm, growth, criteria, metric) are looked up in kumi
//! tuples of entries, each building its static policy; past that lookup the
//! training code is the same templated code as in the library.

#include <onodrim/onodrim.hpp>

#include <chrono>
#include <iomanip>
#include <iostream>

namespace onodrim::cli {
//! A bad command line: reported with a hint to the help, exit status 2.
struct usage_error : std::runtime_error {
  using std::runtime_error::runtime_error;
};

struct options {
  std::string command;
  std::vector<std::string> inputs; //!< Positional arguments.
  std::string output;
  std::string algorithm = "boosting";
  std::string growth = "level_wise";
  std::size_t trees = 100;
  std::size_t depth = 6;
  double learning_rate = 0.1;
  double subsample = 1.0;
  double lambda = 1.0;
  double min_gain = 0.0;
  std::optional<std::size_t> min_samples_leaf;
  std::string criteria = "quantiles";
  std::size_t bins = 256;
  std::string metric = "mape";
  std::size_t folds = 5;
  std::uint64_t seed = 0;
  std::optional<std::string> target;
};

namespace _ {
template <typename U> U number(std::string_view flag, std::string_view text) {
  U value{};
  auto const [ptr, ec] =
      std::from_chars(text.data(), text.data() + text.size(), value);
  if (text.empty() || ec != std::errc{} || ptr != text.data() + text.size())
    throw usage_error(std::string(flag) + " expects a number, got '" +
                      std::string(text) + "'");
  return value;
}

template <typename U>
U in_range(std::string_view flag, std::string_view text, U low, U high) {
  auto const v = number<U>(flag, text);
  if (!(v >= low && v <= high)) {
    std::ostringstream os;
    os << flag << " must be in [" << low << ", " << high << "], got " << text;
    throw usage_error(os.str());
  }
  return v;
}

//! A command-line option: its name, argument, help and setter.
struct flag {
  std::string_view name;
  std::string_view argument;
  std::string_view help;
  void (*set)(options &, std::string_view);
};

constexpr std::size_t big = std::numeric_limits<std::uint32_t>::max();

inline constexpr std::array flags{
    flag{"--output", "PATH",
         "where train/search save the model, predict the "
         "predictions (default: stdout)",
         [](options &o, std::string_view v) { o.output = v; }},
    flag{"--target", "NAME|INDEX",
         "target column of the CSV (default: the last one)",
         [](options &o, std::string_view v) { o.target = std::string(v); }},
    flag{"--algorithm", "NAME", "boosting (default) or bagging",
         [](options &o, std::string_view v) { o.algorithm = v; }},
    flag{"--growth", "NAME", "level_wise (default) or oblivious",
         [](options &o, std::string_view v) { o.growth = v; }},
    flag{"--trees", "N", "number of trees (default 100)",
         [](options &o, std::string_view v) {
           o.trees = in_range<std::size_t>("--trees", v, 1, big);
         }},
    flag{"--depth", "N", "maximum tree depth (default 6)",
         [](options &o, std::string_view v) {
           o.depth = in_range<std::size_t>("--depth", v, 0, 31);
         }},
    flag{"--learning-rate", "R", "boosting learning rate (default 0.1)",
         [](options &o, std::string_view v) {
           o.learning_rate = in_range("--learning-rate", v, 1e-6, 1.0);
         }},
    flag{"--subsample", "F",
         "fraction of rows per tree (default 1; with replacement for "
         "bagging)",
         [](options &o, std::string_view v) {
           o.subsample = in_range("--subsample", v, 1e-6, 1.0);
         }},
    flag{"--lambda", "L", "L2 regularization of leaf values (default 1)",
         [](options &o, std::string_view v) {
           o.lambda = in_range("--lambda", v, 0.0, 1e12);
         }},
    flag{"--min-gain", "G", "minimum gain to split (default 0)",
         [](options &o, std::string_view v) {
           o.min_gain = in_range("--min-gain", v, 0.0, 1e300);
         }},
    flag{"--min-samples-leaf", "N",
         "minimum rows per leaf (default 1, 0 for oblivious)",
         [](options &o, std::string_view v) {
           o.min_samples_leaf =
               in_range<std::size_t>("--min-samples-leaf", v, 0, big);
         }},
    flag{"--criteria", "NAME", "binning criteria (default quantiles)",
         [](options &o, std::string_view v) { o.criteria = v; }},
    flag{"--bins", "N",
         "maximum bins per feature for quantiles, uniform and random "
         "(default 256)",
         [](options &o, std::string_view v) {
           o.bins = in_range<std::size_t>("--bins", v, 2, max_bins);
         }},
    flag{"--metric", "NAME", "evaluation metric (default mape)",
         [](options &o, std::string_view v) { o.metric = v; }},
    flag{"--folds", "K", "cross-validation folds (default 5)",
         [](options &o, std::string_view v) {
           o.folds = in_range<std::size_t>("--folds", v, 2, big);
         }},
    flag{"--seed", "S", "random seed (default 0)",
         [](options &o, std::string_view v) {
           o.seed = number<std::uint64_t>("--seed", v);
         }},
};

// --- Named entries: runtime name -> static policy --------------------------

struct boosting_entry {
  static constexpr std::string_view name = "boosting";
  static constexpr std::string_view help =
      "gradient boosting, each tree fits the residuals";
  static onodrim::boosting make(options const &o) {
    return {.trees = o.trees,
            .learning_rate = o.learning_rate,
            .subsample = o.subsample,
            .seed = o.seed};
  }
};
struct bagging_entry {
  static constexpr std::string_view name = "bagging";
  static constexpr std::string_view help =
      "averaged trees on bootstrap samples (random forest)";
  static onodrim::bagging make(options const &o) {
    return {.trees = o.trees, .sample_ratio = o.subsample, .seed = o.seed};
  }
};
struct level_wise_entry {
  static constexpr std::string_view name = "level_wise";
  static constexpr std::string_view help =
      "flat tree, the best split of every node, level by level";
  static onodrim::level_wise<double> make(options const &o) {
    return {.max_depth = o.depth,
            .split = {.lambda = o.lambda,
                      .min_gain = o.min_gain,
                      .min_samples_leaf =
                          static_cast<double>(o.min_samples_leaf.value_or(1))}};
  }
};
struct oblivious_entry {
  static constexpr std::string_view name = "oblivious";
  static constexpr std::string_view help =
      "symmetric tree, one split per level";
  static onodrim::oblivious<double> make(options const &o) {
    return {.depth = o.depth,
            .split = {.lambda = o.lambda,
                      .min_gain = o.min_gain,
                      .min_samples_leaf =
                          static_cast<double>(o.min_samples_leaf.value_or(0))}};
  }
};

inline constexpr auto algorithms =
    kumi::make_tuple(boosting_entry{}, bagging_entry{});
inline constexpr auto growths =
    kumi::make_tuple(level_wise_entry{}, oblivious_entry{});

//! A model type the program can read, with a description.
template <typename M> struct model_entry {
  using type = M;
  std::string_view name;
};
inline constexpr auto model_types = kumi::make_tuple(
    model_entry<ensemble<tree<double>>>{"level_wise"},
    model_entry<ensemble<oblivious_tree<double>>>{"oblivious"});

//! Calls f with the entry of tuple named name.
template <typename Tuple, typename F>
void with_named(Tuple const &entries, std::string_view kind,
                std::string_view name, F &&f) {
  bool found = false;
  kumi::for_each(
      [&](auto const &e) {
        if (!found && e.name == name) {
          found = true;
          f(e);
        }
      },
      entries);
  if (!found)
    throw usage_error("unknown " + std::string(kind) + " '" +
                      std::string(name) + "' (see 'onodrim list')");
}

//! Calls f(policy, growth) with the policies chosen by o.
template <typename F> void with_config(options const &o, F &&f) {
  with_named(algorithms, "algorithm", o.algorithm, [&](auto const &a) {
    with_named(growths, "growth", o.growth,
               [&](auto const &g) { f(a.make(o), g.make(o)); });
  });
}

inline any_criteria<double> make_criteria(options const &o) {
  // --bins is a number of bins: k bins need k - 1 cuts
  if (o.criteria == "quantiles")
    return onodrim::quantiles{o.bins};
  if (o.criteria == "uniform")
    return onodrim::uniform{o.bins};
  if (o.criteria == "random")
    return onodrim::random_values{o.bins - 1, o.seed};
  if (auto c = onodrim::make_criteria<double>(o.criteria))
    return std::move(*c);
  throw usage_error("unknown criteria '" + o.criteria +
                    "' (see 'onodrim list')");
}

inline any_metric<double> make_metric(options const &o) {
  if (auto m = onodrim::make_metric<double>(o.metric))
    return std::move(*m);
  throw usage_error("unknown metric '" + o.metric + "' (see 'onodrim list')");
}

// --- Helpers -----------------------------------------------------------------

inline std::string fixed(double v, int precision) {
  std::ostringstream os;
  os << std::fixed << std::setprecision(precision) << v;
  return os.str();
}

template <typename F> double seconds(F &&f) {
  auto const start = std::chrono::steady_clock::now();
  f();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - start)
      .count();
}

inline void need_inputs(options const &o, std::size_t n,
                        std::string_view what) {
  if (o.inputs.size() != n)
    throw usage_error(o.command + " expects " + std::string(what));
}

inline dataset<double> load(std::string const &path, options const &o) {
  csv_options opts;
  if (o.target) {
    auto const &t = *o.target;
    bool const index = !t.empty() && std::ranges::all_of(t, [](char c) {
      return c >= '0' && c <= '9';
    });
    opts.target = index ? target_column(number<std::size_t>("--target", t))
                        : target_column(t);
  }
  auto ds = read_csv<double>(path, opts);
  if (!ds.has_target() || ds.rows() == 0 || ds.features_count() == 0)
    throw std::runtime_error(path + ": needs rows, features and a target");
  return ds;
}

inline void describe(std::ostream &out, std::string const &path,
                     dataset<double> const &ds) {
  out << "data: " << path << ", " << ds.rows() << " rows, "
      << ds.features_count() << " features, target '" << ds.target_name
      << "'\n";
}

inline std::string describe(options const &o) {
  std::string s = o.algorithm + " of " + std::to_string(o.trees) + " " +
                  o.growth + " trees, depth " + std::to_string(o.depth);
  if (o.algorithm == boosting_entry::name)
    s += ", learning rate " + fixed(o.learning_rate, 3);
  return s;
}

template <typename Model>
void save(std::ostream &out, options const &o, Model const &m) {
  if (o.output.empty())
    return;
  write_model(std::filesystem::path(o.output), m);
  out << "saved: " << o.output << " (" << std::filesystem::file_size(o.output)
      << " bytes)\n";
}

// --- Commands ----------------------------------------------------------------

inline void train(options const &o, std::ostream &out) {
  need_inputs(o, 1, "one CSV file");
  auto const ds = load(o.inputs[0], o);
  auto const criteria = make_criteria(o);
  auto const metric = make_metric(o);
  describe(out, o.inputs[0], ds);
  out << "model: " << describe(o) << '\n';

  with_config(o, [&](auto const &policy, auto const &growth) {
    using tree_t = typename std::remove_cvref_t<decltype(growth)>::tree_type;
    std::optional<ensemble<tree_t>> m;
    auto const t = seconds([&] { m.emplace(ds, policy, growth, criteria); });
    auto const p = predict(*m, ds.features);
    out << "trained in " << fixed(t, 2) << " s, training " << o.metric << ": "
        << fixed(metric(ds.target, p), 4) << " (in-sample)\n";
    save(out, o, *m);
  });
}

inline void cross_validation(options const &o, std::ostream &out) {
  need_inputs(o, 1, "one CSV file");
  auto const ds = load(o.inputs[0], o);
  auto const criteria = make_criteria(o);
  auto const metric = make_metric(o);
  describe(out, o.inputs[0], ds);
  out << "model: " << describe(o) << '\n';

  with_config(o, [&](auto const &policy, auto const &growth) {
    cv_result<double> r;
    auto const t = seconds([&] {
      r = cross_validate(ds, o.folds, o.seed, policy, growth, criteria,
                         squared_loss, metric);
    });
    for (std::size_t k = 0; k < r.folds.size(); ++k)
      out << "fold " << k + 1 << ": " << fixed(r.folds[k], 4) << '\n';
    out << o.folds << "-fold " << o.metric << ": " << fixed(r.mean, 4) << " +- "
        << fixed(r.deviation, 4) << " (" << fixed(t, 2) << " s)\n";
  });
}

//! A configuration that search cross-validates.
template <typename P, typename G> struct candidate {
  std::string name;
  P policy;
  G growth;
};
template <typename P, typename G>
candidate(std::string, P, G) -> candidate<P, G>;

inline void search(options const &o, std::ostream &out) {
  need_inputs(o, 1, "one CSV file");
  auto const ds = load(o.inputs[0], o);
  auto const criteria = make_criteria(o);
  auto const metric = make_metric(o);
  describe(out, o.inputs[0], ds);

  // Boosting uses --trees and --learning-rate; depths and growths vary
  auto const boost = boosting_entry::make(o);
  auto at = [&](std::size_t depth, std::string_view growth, double lambda) {
    options c = o;
    c.depth = depth;
    c.lambda = lambda;
    c.growth = growth;
    return c;
  };
  auto const lw = [&](std::size_t d, double l = 1.0) {
    return level_wise_entry::make(at(d, "level_wise", l));
  };
  auto const ob = [&](std::size_t d) {
    return oblivious_entry::make(at(d, "oblivious", 1.0));
  };
  auto const bag = bagging_entry::make(o);
  auto const candidates = kumi::make_tuple(
      candidate{"boosting level_wise depth 4", boost, lw(4)},
      candidate{"boosting level_wise depth 6", boost, lw(6)},
      candidate{"boosting level_wise depth 8", boost, lw(8)},
      candidate{"boosting oblivious depth 6", boost, ob(6)},
      candidate{"boosting oblivious depth 8", boost, ob(8)},
      candidate{"bagging level_wise depth 12", bag, lw(12, 0.0)});

  out << o.folds << "-fold cross-validation of "
      << kumi::size_v<
             std::remove_cvref_t<decltype(candidates)>> << " configurations, "
      << o.trees << " trees each, metric " << o.metric << '\n';
  std::vector<double> means;
  kumi::for_each(
      [&](auto const &c) {
        cv_result<double> r;
        auto const t = seconds([&] {
          r = cross_validate(ds, o.folds, o.seed, c.policy, c.growth, criteria,
                             squared_loss, metric);
        });
        means.push_back(r.mean);
        out << "  " << std::left << std::setw(30) << c.name << std::right
            << fixed(r.mean, 4) << " +- " << fixed(r.deviation, 4) << "  ("
            << fixed(t, 2) << " s)\n";
      },
      candidates);

  auto const best =
      static_cast<std::size_t>(std::ranges::min_element(means) - means.begin());
  std::size_t k = 0;
  kumi::for_each(
      [&](auto const &c) {
        if (k++ != best)
          return;
        out << "best: " << c.name << '\n';
        if (o.output.empty())
          return;
        ensemble const m(ds, c.policy, c.growth, criteria);
        save(out, o, m);
      },
      candidates);
}

//! The features of data in the order of the model's, and the target if
//! one remains (see the help).
template <typename Model>
dataset<double> select_features(Model const &m, dataset<double> const &all,
                                options const &o) {
  auto const &names = all.feature_names;
  auto const column = [&](std::string const &name) {
    auto const it = std::ranges::find(names, name);
    if (it == names.end())
      throw std::runtime_error("the data has no column '" + name +
                               "', needed by the model");
    return static_cast<std::size_t>(it - names.begin());
  };

  std::vector<std::size_t> picked;
  if (!m.feature_names().empty()) {
    for (auto const &name : m.feature_names())
      picked.push_back(column(name));
  } else {
    if (names.size() < m.features())
      throw std::runtime_error(
          "the model needs " + std::to_string(m.features()) +
          " columns, the data has " + std::to_string(names.size()));
    for (std::size_t c = 0; c < m.features(); ++c)
      picked.push_back(c);
  }

  // Target: --target, or else the single column left over, if any
  std::optional<std::size_t> target;
  if (o.target) {
    target = column(*o.target);
  } else {
    std::vector<std::size_t> left;
    for (std::size_t c = 0; c < names.size(); ++c)
      if (std::ranges::find(picked, c) == picked.end())
        left.push_back(c);
    if (left.size() == 1)
      target = left[0];
  }

  dataset<double> out;
  out.features = matrix<double>(all.rows(), picked.size());
  for (std::size_t j = 0; j < picked.size(); ++j) {
    out.feature_names.push_back(names[picked[j]]);
    auto const src = all.features.column(picked[j]);
    std::ranges::copy(src.first(all.rows()), out.features.column(j).begin());
  }
  if (target) {
    out.target_name = names[*target];
    auto const src = all.features.column(*target);
    out.target.assign(src.begin(), src.begin() + all.rows());
  }
  return out;
}

inline void predict_command(options const &o, std::ostream &out,
                            std::ostream &err) {
  need_inputs(o, 2, "a model file and a CSV file");
  std::ifstream file(o.inputs[0], std::ios::binary);
  if (!file)
    throw std::runtime_error("cannot open '" + o.inputs[0] + "'");
  std::string const bytes{std::istreambuf_iterator<char>(file),
                          std::istreambuf_iterator<char>()};

  csv_options all_columns;
  all_columns.target = no_target;
  auto const all = read_csv<double>(o.inputs[1], all_columns);

  bool found = false;
  kumi::for_each(
      [&]<typename M>(model_entry<M> const &entry) {
        if (found || !holds_model<M>(bytes))
          return;
        found = true;
        auto const m = parse_model<M>(bytes);
        err << "model: " << o.inputs[0] << ", " << m.size() << " " << entry.name
            << " trees on " << m.features() << " features\n";

        auto const data = select_features(m, all, o);
        aligned_vector<double> p;
        auto const t = seconds([&] { p = predict(m, data); });
        err << "predicted " << data.rows() << " rows in " << fixed(t * 1e3, 2)
            << " ms\n";
        if (data.has_target())
          err << o.metric << " against '" << data.target_name
              << "': " << fixed(make_metric(o)(data.target, p), 4) << '\n';

        dataset<double> result;
        result.features = matrix<double>(p.size(), 1);
        result.feature_names = {"prediction"};
        std::ranges::copy(p, result.features.column(0).begin());
        if (o.output.empty()) {
          write_csv(out, result);
        } else {
          write_csv(std::filesystem::path(o.output), result);
          err << "saved: " << o.output << '\n';
        }
      },
      model_types);
  if (!found)
    throw std::runtime_error(o.inputs[0] + ": not an onodrim model file");
}

inline void list(std::ostream &out) {
  auto const show = [&](std::string_view title, auto const &entries) {
    out << title << ":\n";
    kumi::for_each(
        [&](auto const &e) {
          out << "  " << std::left << std::setw(12) << e.name << e.help << '\n';
        },
        entries);
  };
  show("algorithms (--algorithm)", algorithms);
  show("growths (--growth)", growths);

  out << "criterias (--criteria):\n  quantiles   (default) --bins "
         "quantiles of each feature\n  uniform     --bins equal-width "
         "intervals\n  random      --bins - 1 random cuts\n";
  kumi::for_each(
      [&](auto const &c) {
        auto const name = std::string_view{c.name};
        if (name != "uniform" && name != "random")
          out << "  " << name << '\n';
      },
      onodrim::criterias);

  out << "metrics (--metric):\n";
  kumi::for_each([&](auto const &m) { out << "  " << m.name << '\n'; },
                 onodrim::metrics);
}

inline void help(std::ostream &out) {
  out << "Usage: onodrim COMMAND [ARGS] [OPTIONS]\n\n"
         "Commands:\n"
         "  train DATA.csv [-o MODEL]     train a model, optionally save it\n"
         "  cv DATA.csv                   k-fold cross-validation\n"
         "  search DATA.csv [-o MODEL]    cross-validate a set of "
         "configurations,\n"
         "                                optionally train and save the best\n"
         "  predict MODEL DATA.csv [-o P] predict DATA.csv with a saved "
         "model; its\n"
         "                                columns are matched by name, and "
         "the one left\n"
         "                                (or --target) is scored if "
         "present\n"
         "  list                          algorithms, growths, criterias, "
         "metrics\n"
         "  help                          this help\n\n"
         "Options (--name VALUE or --name=VALUE):\n";
  for (auto const &f : flags) {
    std::string const head =
        std::string(f.name) + " " + std::string(f.argument);
    out << "  " << std::left << std::setw(26) << head << f.help << '\n';
  }
  out << "  " << std::left << std::setw(26) << "-o PATH"
      << "short for --output\n";
}

inline options parse(std::span<std::string_view const> args) {
  options o;
  o.command = args.front();
  for (std::size_t k = 1; k < args.size(); ++k) {
    auto arg = args[k];
    if (arg == "-o")
      arg = "--output";
    if (!arg.starts_with("-") || arg == "-") {
      o.inputs.emplace_back(arg);
      continue;
    }

    auto name = arg;
    std::optional<std::string_view> value;
    if (auto const eq = arg.find('='); eq != std::string_view::npos) {
      name = arg.substr(0, eq);
      value = arg.substr(eq + 1);
    }
    auto const f = std::ranges::find(flags, name, &flag::name);
    if (f == flags.end())
      throw usage_error("unknown option '" + std::string(name) + "'");
    if (!value) {
      if (k + 1 == args.size())
        throw usage_error(std::string(name) + " needs a value");
      value = args[++k];
    }
    f->set(o, *value);
  }
  return o;
}
} // namespace _

//! @brief Runs the program on args (without the program name).
//!
//! Results go to out, diagnostics to err (predict writes its predictions to
//! out, so they can be piped). Returns 0 on success, 1 on a failure, 2 on a
//! bad command line.
inline int run(std::span<std::string_view const> args, std::ostream &out,
               std::ostream &err) {
  try {
    if (args.empty()) {
      _::help(err);
      return 2;
    }
    auto const command = args.front();
    if (command == "help" || command == "--help" || command == "-h") {
      _::help(out);
      return 0;
    }

    auto const o = _::parse(args);
    if (command == "train")
      _::train(o, out);
    else if (command == "cv")
      _::cross_validation(o, out);
    else if (command == "search")
      _::search(o, out);
    else if (command == "predict")
      _::predict_command(o, out, err);
    else if (command == "list")
      _::list(out);
    else
      throw usage_error("unknown command '" + std::string(command) + "'");
    return 0;
  } catch (usage_error const &e) {
    err << "onodrim: " << e.what() << "\nTry 'onodrim help'.\n";
    return 2;
  } catch (std::exception const &e) {
    err << "onodrim: " << e.what() << '\n';
    return 1;
  }
}
} // namespace onodrim::cli
