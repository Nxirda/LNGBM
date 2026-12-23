#define TTS_MAIN
#include <onodrim/io/csv.hpp>
#include <tts/tts.hpp>

#include <filesystem>
#include <sstream>

namespace {
constexpr std::string_view sample = "a,b,y\n"
                                    "1,2.5,10\n"
                                    "-3, 4 ,20\r\n"
                                    "\n"
                                    "5,6e-1,30\n";

using names = std::vector<std::string>;

//! Message of the std::runtime_error thrown by f, empty if none.
template <typename F> std::string error_of(F f) {
  try {
    f();
  } catch (std::runtime_error const &e) {
    return e.what();
  }
  return {};
}
} // namespace

TTS_CASE_TPL("csv - parse with header, target is last column",
             tts::real_types)<typename T>(tts::type<T>) {
  auto ds = onodrim::parse_csv<T>(sample);

  TTS_EQUAL(ds.rows(), std::size_t{3}, REQUIRED);
  TTS_EQUAL(ds.features_count(), std::size_t{2}, REQUIRED);
  TTS_EXPECT(ds.has_target());
  TTS_EQUAL(ds.target_name, "y");
  TTS_EQUAL(ds.feature_names, (names{"a", "b"}));

  // from_chars rounds correctly, so parsed values equal the literals exactly
  TTS_ALL_EQUAL(ds.features.column(0), (std::vector<T>{1, -3, 5}));
  TTS_ALL_EQUAL(ds.features.column(1),
                (std::vector<T>{T(2.5), T(4), static_cast<T>(0.6)}));
  TTS_ALL_EQUAL(ds.target, (std::vector<T>{10, 20, 30}));
};

TTS_CASE("csv - target selection by name, index, or none") {
  auto by_name = onodrim::parse_csv<double>(sample, {.target = "a"});
  TTS_EQUAL(by_name.target_name, "a");
  TTS_EQUAL(by_name.feature_names, (names{"b", "y"}));
  TTS_ALL_EQUAL(by_name.target, (std::vector<double>{1, -3, 5}));
  TTS_ALL_EQUAL(by_name.features.column(1), (std::vector<double>{10, 20, 30}));

  auto by_index = onodrim::parse_csv<double>(sample, {.target = 1UL});
  TTS_EQUAL(by_index.target_name, "b");
  TTS_EQUAL(by_index.feature_names, (names{"a", "y"}));

  auto none =
      onodrim::parse_csv<double>(sample, {.target = onodrim::no_target});
  TTS_EXPECT_NOT(none.has_target());
  TTS_EQUAL(none.features_count(), std::size_t{3});
  TTS_EXPECT(none.target.empty());

  TTS_THROW(onodrim::parse_csv<double>(sample, {.target = "nope"}),
            std::out_of_range);
  TTS_THROW(onodrim::parse_csv<double>(sample, {.target = 3UL}),
            std::out_of_range);
};

TTS_CASE("csv - no header, custom delimiter") {
  auto ds = onodrim::parse_csv<int>("1;2;3\n4;5;6\n",
                                    {.delimiter = ';', .header = false});
  TTS_EQUAL(ds.rows(), std::size_t{2}, REQUIRED);
  TTS_EQUAL(ds.feature_names, (names{"c0", "c1"}));
  TTS_EQUAL(ds.target_name, "c2");
  TTS_ALL_EQUAL(ds.features.column(1), (std::vector<int>{2, 5}));
  TTS_ALL_EQUAL(ds.target, (std::vector<int>{3, 6}));
};

TTS_CASE("csv - malformed input is rejected") {
  TTS_THROW(onodrim::parse_csv<double>("a,b\n1,2\n3\n"), std::runtime_error);
  TTS_THROW(onodrim::parse_csv<double>("a,b\n1,2,3\n"), std::runtime_error);
  TTS_THROW(onodrim::parse_csv<double>("a,b\n1,x\n"), std::runtime_error);
  TTS_THROW(onodrim::parse_csv<double>("a,b\n1,\n"), std::runtime_error);
  TTS_THROW(onodrim::parse_csv<int>("a,b\n1,2.5\n"), std::runtime_error);
  TTS_THROW(onodrim::read_csv<double>("/does/not/exist.csv"),
            std::runtime_error);

  TTS_EQUAL(
      error_of([] { (void)onodrim::parse_csv<double>("a,b\n1,2\n3,oops\n"); }),
      "csv: line 3, column 2: cannot parse 'oops' as a number");
  TTS_EQUAL(
      error_of([] { (void)onodrim::parse_csv<double>("a,b\n\n1,2\n3\n"); }),
      "csv: line 4: expected 2 fields, got 1");

  TTS_EQUAL(onodrim::parse_csv<double>("").rows(), std::size_t{0});
};

TTS_CASE_TPL("csv - write then read round-trips exactly",
             tts::real_types)<typename T>(tts::type<T>) {
  auto ds = onodrim::parse_csv<T>(sample);
  ds.features(0, 0) = T(1) / T(3);
  ds.target[1] = static_cast<T>(0.1);

  std::ostringstream os;
  onodrim::write_csv(os, ds);
  TTS_EQUAL(onodrim::parse_csv<T>(os.view()), ds);

  auto const path =
      std::filesystem::temp_directory_path() / "onodrim-csv-roundtrip.csv";
  onodrim::write_csv(path, ds);
  TTS_EQUAL(onodrim::read_csv<T>(path), ds);
  std::filesystem::remove(path);

  onodrim::csv_options const unlabelled_opts{.target = onodrim::no_target};
  auto unlabelled = onodrim::parse_csv<T>(sample, unlabelled_opts);
  std::ostringstream os2;
  onodrim::write_csv(os2, unlabelled);
  TTS_EQUAL(onodrim::parse_csv<T>(os2.view(), unlabelled_opts), unlabelled);
};

TTS_CASE("csv - load data/d1.csv") {
  auto ds = onodrim::read_csv<double>(ONODRIM_DATA_DIR "/d1.csv");

  TTS_EQUAL(ds.rows(), std::size_t{30000}, REQUIRED);
  TTS_EQUAL(ds.features_count(), std::size_t{10}, REQUIRED);
  TTS_EQUAL(ds.target_name, "performance");
  TTS_EQUAL(ds.feature_names,
            (names{"nb1", "nb0_dist_to_nb1", "uts0", "uts1_dist_to_uts0",
                   "fts0", "fts1_dist_to_fts0", "ts_switch", "nb_switch",
                   "matrix_size_n", "matrix_size_m"}));

  std::vector<double> first_row(ds.features_count());
  for (std::size_t c = 0; c < ds.features_count(); ++c)
    first_row[c] = ds.features(0, c);
  TTS_ALL_EQUAL(first_row, (std::vector<double>{241, 8, 18, 25, 5, 13, 21, 66,
                                                3218, 1120}));
  TTS_EQUAL(ds.target[0], 0.137414);
};
