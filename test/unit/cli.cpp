#define TTS_MAIN
#include <cli.hpp>
#include <tts/tts.hpp>

#include <random>

namespace {
//! Output, diagnostics and exit status of one run of the program.
struct result {
  int status;
  std::string out;
  std::string err;
};

result run(std::vector<std::string> const &args) {
  std::vector<std::string_view> const views(args.begin(), args.end());
  std::ostringstream out, err;
  int const status = onodrim::cli::run(views, out, err);
  return {status, out.str(), err.str()};
}

bool contains(std::string const &text, std::string_view part) {
  return text.find(part) != std::string::npos;
}

//! A scratch directory with a small labelled CSV, removed at the end.
struct workspace {
  std::filesystem::path dir;

  workspace() {
    dir = std::filesystem::temp_directory_path() / "onodrim-cli-test";
    std::filesystem::create_directories(dir);
    std::mt19937 gen(3);
    std::uniform_real_distribution<double> u(0, 1);
    std::ofstream train(dir / "train.csv"), test(dir / "test.csv");
    train << "a,b,c,y\n";
    test << "c,a,b\n"; // reordered, no target
    for (int r = 0; r < 400; ++r) {
      double const a = u(gen), b = u(gen), c = u(gen);
      double const y = 1 + (a < 0.5 ? a : 2 * b) + 0.1 * c;
      train << a << ',' << b << ',' << c << ',' << y << '\n';
      if (r < 50)
        test << c << ',' << a << ',' << b << '\n';
    }
  }
  ~workspace() { std::filesystem::remove_all(dir); }

  [[nodiscard]] std::string path(std::string_view name) const {
    return (dir / name).string();
  }
};
} // namespace

TTS_CASE("cli - help and list") {
  auto const help = run({"help"});
  TTS_EQUAL(help.status, 0);
  TTS_EXPECT(contains(help.out, "Usage: onodrim COMMAND"));
  TTS_EXPECT(contains(help.out, "--learning-rate R"));

  auto const none = run({});
  TTS_EQUAL(none.status, 2);
  TTS_EXPECT(contains(none.err, "Usage:"));

  auto const list = run({"list"});
  TTS_EQUAL(list.status, 0);
  for (auto const *name : {"boosting", "bagging", "level_wise", "oblivious",
                           "quantiles", "unique", "mape", "rmse"})
    TTS_EXPECT(contains(list.out, name));
};

TTS_CASE("cli - train, save, then predict on reordered columns") {
  workspace const w;
  auto const model = w.path("model.bin");
  auto const train = run({"train", w.path("train.csv"), "--trees", "20",
                          "--depth", "4", "-o", model});
  TTS_EQUAL(train.status, 0);
  TTS_EXPECT(contains(train.out, "400 rows, 3 features, target 'y'"));
  TTS_EXPECT(contains(train.out, "boosting of 20 level_wise trees"));
  TTS_EXPECT(std::filesystem::exists(model));

  // Predictions to stdout, diagnostics to stderr
  auto const p = run({"predict", model, w.path("test.csv")});
  TTS_EQUAL(p.status, 0);
  TTS_EXPECT(contains(p.err, "20 level_wise trees on 3 features"));
  TTS_EXPECT_NOT(contains(p.err, "mape against"));
  TTS_EQUAL(std::ranges::count(p.out, '\n'), 51);
  TTS_EXPECT(p.out.starts_with("prediction\n"));

  // On the training file the target is the column left over: scored
  auto const scored =
      run({"predict", model, w.path("train.csv"), "-o", w.path("p.csv")});
  TTS_EQUAL(scored.status, 0);
  TTS_EXPECT(contains(scored.err, "mape against 'y'"));
  TTS_EXPECT(std::filesystem::exists(w.path("p.csv")));
};

TTS_CASE("cli - oblivious bagging, cv and search") {
  workspace const w;
  auto const bag = run({"train", w.path("train.csv"), "--algorithm=bagging",
                        "--growth=oblivious", "--trees=5", "--criteria",
                        "uniform", "--bins", "32", "-o", w.path("bag.bin")});
  TTS_EQUAL(bag.status, 0);
  auto const p = run({"predict", w.path("bag.bin"), w.path("test.csv")});
  TTS_EQUAL(p.status, 0);
  TTS_EXPECT(contains(p.err, "5 oblivious trees"));

  auto const cv = run({"cv", w.path("train.csv"), "--trees", "10", "--folds",
                       "3", "--metric", "rmse"});
  TTS_EQUAL(cv.status, 0);
  TTS_EXPECT(contains(cv.out, "fold 3: "));
  TTS_EXPECT(contains(cv.out, "3-fold rmse: "));

  auto const search = run({"search", w.path("train.csv"), "--trees", "5",
                           "--folds", "2", "-o", w.path("best.bin")});
  TTS_EQUAL(search.status, 0);
  TTS_EXPECT(contains(search.out, "best: "));
  TTS_EXPECT(contains(search.out, "bagging level_wise depth 12"));
  TTS_EXPECT(std::filesystem::exists(w.path("best.bin")));
};

TTS_CASE("cli - errors") {
  workspace const w;
  auto const data = w.path("train.csv");

  auto const fails = [](result const &r, int status, std::string_view what) {
    return r.status == status && contains(r.err, what);
  };
  TTS_EXPECT(fails(run({"fly"}), 2, "unknown command 'fly'"));
  TTS_EXPECT(fails(run({"train", data, "--colour", "red"}), 2,
                   "unknown option '--colour'"));
  TTS_EXPECT(fails(run({"train", data, "--trees", "ten"}), 2,
                   "--trees expects a number, got 'ten'"));
  TTS_EXPECT(fails(run({"train", data, "--depth", "40"}), 2,
                   "--depth must be in [0, 31], got 40"));
  TTS_EXPECT(
      fails(run({"train", data, "--trees"}), 2, "--trees needs a value"));
  TTS_EXPECT(fails(run({"train", data, "--growth", "wide"}), 2,
                   "unknown growth 'wide'"));
  TTS_EXPECT(
      fails(run({"train", data, "--metric", "r2"}), 2, "unknown metric 'r2'"));
  TTS_EXPECT(fails(run({"train"}), 2, "train expects one CSV file"));
  TTS_EXPECT(
      fails(run({"train", w.path("missing.csv")}), 1, "csv: cannot open"));
  TTS_EXPECT(fails(run({"predict", data, data}), 1, "not an onodrim model"));

  // A model needing a column the data lacks
  TTS_EQUAL(run({"train", data, "--trees", "2", "-o", w.path("m.bin")}).status,
            0);
  std::ofstream(w.path("narrow.csv")) << "a,b\n1,2\n";
  TTS_EXPECT(fails(run({"predict", w.path("m.bin"), w.path("narrow.csv")}), 1,
                   "the data has no column 'c', needed by the model"));
};
