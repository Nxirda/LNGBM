#define TTS_MAIN
#include <onodrim/io/model.hpp>
#include <onodrim/train/ensembling.hpp>
#include <onodrim/train/growth.hpp>
#include <tts/tts.hpp>

#include <random>

namespace {
template <typename E = std::runtime_error, typename F>
std::string error_of(F f) {
  try {
    f();
  } catch (E const &e) {
    return e.what();
  }
  return {};
}

//! n samples with 3 uniform features in [0, 1) and a smooth labelled target.
template <typename T> onodrim::dataset<T> synthetic(std::size_t n) {
  std::mt19937 gen(42);
  std::uniform_real_distribution<T> u(0, 1);
  onodrim::dataset<T> ds;
  ds.features = onodrim::matrix<T>(n, 3);
  ds.target.resize(n);
  ds.feature_names = {"a", "b", "c"};
  ds.target_name = "y";
  for (std::size_t r = 0; r < n; ++r) {
    for (std::size_t c = 0; c < 3; ++c)
      ds.features(r, c) = u(gen);
    ds.target[r] = std::sin(T{6} * ds.features(r, 0)) +
                   ds.features(r, 1) * ds.features(r, 2);
  }
  return ds;
}

template <typename M> std::string bytes_of(M const &m) {
  std::ostringstream os(std::ios::binary);
  onodrim::write_model(os, m);
  return os.str();
}

//! Recomputes the trailing hash after a deliberate edit.
std::string rehash(std::string bytes) {
  auto const h =
      onodrim::_::fnv1a(std::string_view(bytes).substr(0, bytes.size() - 8));
  for (std::size_t k = 0; k < 8; ++k)
    bytes[bytes.size() - 8 + k] = static_cast<char>((h >> (8 * k)) & 0xFF);
  return bytes;
}

void put_u32(std::string &bytes, std::size_t at, std::uint32_t v) {
  for (std::size_t k = 0; k < 4; ++k)
    bytes[at + k] = static_cast<char>((v >> (8 * k)) & 0xFF);
}

//! A hand-built tree: x0 < 0.5 ? (x1 < 0.25 ? 1 : 2) : 3.
onodrim::tree<double> small_tree() {
  onodrim::tree<double> t(0.5);
  auto const l = t.split(0, 0, 12, 0.5, 1.5, 3.);
  t.split(l, 1, 3, 0.25, 1., 2.);
  return t;
}

// Byte offsets in the file of small_tree(): header (20), node count (8),
// then 5 nodes of 4 + 1 + 8 + 4 + 8 bytes, then the hash (8)
constexpr std::size_t count_at = 20, features_at = 28, bins_at = 48,
                      thresholds_at = 53, left_at = 93, file_size = 161;

using tree_d = onodrim::tree<double>;
} // namespace

TTS_CASE("model io - concept") {
  using onodrim::concepts::serializable_model;
  TTS_CONSTEXPR_EXPECT(serializable_model<onodrim::tree<double>>);
  TTS_CONSTEXPR_EXPECT(serializable_model<onodrim::oblivious_tree<float>>);
  TTS_CONSTEXPR_EXPECT(
      serializable_model<onodrim::ensemble<onodrim::tree<double>>>);
  TTS_CONSTEXPR_EXPECT_NOT(serializable_model<onodrim::tree<long double>>);
  TTS_CONSTEXPR_EXPECT_NOT(serializable_model<onodrim::dataset<double>>);
};

TTS_CASE("model io - binary layout of a tree") {
  auto const bytes = bytes_of(small_tree());
  TTS_EQUAL(bytes.size(), file_size, REQUIRED);
  TTS_EQUAL(bytes.substr(0, 8), std::string("ONODRIM\0", 8));
  // version 1, kind 1 (tree), 8-byte values, 5 nodes: all little-endian
  TTS_EQUAL(bytes.substr(8, 12), std::string("\1\0\0\0\1\0\0\0\x08\0\0\0", 12));
  TTS_EQUAL(bytes.substr(count_at, 8), std::string("\5\0\0\0\0\0\0\0", 8));
  TTS_EQUAL(bytes.substr(bins_at, 5), std::string("\x0c\x03\0\0\0", 5));

  TTS_EXPECT(onodrim::parse_model<tree_d>(bytes) == small_tree());

  TTS_EXPECT(onodrim::holds_model<tree_d>(bytes));
  TTS_EXPECT_NOT(onodrim::holds_model<onodrim::tree<float>>(bytes));
  TTS_EXPECT_NOT(onodrim::holds_model<onodrim::ensemble<tree_d>>(bytes));
  TTS_EXPECT_NOT(onodrim::holds_model<tree_d>(bytes.substr(0, 19)));
  TTS_EXPECT_NOT(onodrim::holds_model<tree_d>("a,b\n1,2\n"));
};

TTS_CASE("model io - oblivious tree") {
  onodrim::oblivious_tree<float> t(0.f);
  t.add_level({2, 7, 3.5f});
  std::ranges::copy(std::vector<float>{0.1f, -0.2f}, t.values().begin());

  auto const bytes = bytes_of(t);
  // header, depth, one level (4 + 1 + 4), 2 leaves, hash
  TTS_EQUAL(bytes.size(), std::size_t{20 + 4 + 9 + 8 + 8});
  auto const loaded =
      onodrim::parse_model<onodrim::oblivious_tree<float>>(bytes);
  TTS_EXPECT(loaded == t);
  TTS_EQUAL(loaded.required_features(), std::size_t{3});
};

TTS_CASE_TPL("model io - trained ensembles round-trip exactly",
             tts::real_types)<typename T>(tts::type<T>) {
  auto const ds = synthetic<T>(800);

  onodrim::ensemble const boosted(ds, onodrim::boosting{.trees = 15},
                                  onodrim::level_wise<T>{.max_depth = 4});
  onodrim::ensemble const bagged(ds, onodrim::bagging{.trees = 5},
                                 onodrim::oblivious<T>{.depth = 4});
  using boosted_t = std::remove_const_t<decltype(boosted)>;
  using bagged_t = std::remove_const_t<decltype(bagged)>;

  auto const b1 = onodrim::parse_model<boosted_t>(bytes_of(boosted));
  auto const b2 = onodrim::parse_model<bagged_t>(bytes_of(bagged));

  TTS_EXPECT(b1 == boosted);
  TTS_EXPECT(b2 == bagged);
  TTS_EQUAL(b1.features(), std::size_t{3});
  TTS_EQUAL(b1.feature_names().size(), std::size_t{3}, REQUIRED);
  TTS_EQUAL(b1.feature_names()[2], std::string("c"));
  TTS_ALL_EQUAL(onodrim::predict(b1, ds.features),
                onodrim::predict(boosted, ds.features));
  TTS_ALL_EQUAL(onodrim::predict(b2, ds), onodrim::predict(bagged, ds));
};

TTS_CASE("model io - files and special values") {
  onodrim::ensemble<tree_d> m(-0.0, std::numeric_limits<double>::denorm_min(),
                              2, {"x0", "x1"});
  m.add(small_tree());
  m.add(tree_d(std::numeric_limits<double>::max()));
  m.add(tree_d(-std::numeric_limits<double>::infinity()));

  auto const path =
      std::filesystem::temp_directory_path() / "onodrim-model-io-test.bin";
  onodrim::write_model(path, m);
  auto const loaded = onodrim::read_model<decltype(m)>(path);
  std::filesystem::remove(path);

  TTS_EXPECT(loaded == m);
  TTS_EXPECT(std::signbit(loaded.base()));

  TTS_EQUAL(error_of([] {
              (void)onodrim::read_model<tree_d>(
                  std::filesystem::path("/nonexistent/dir/model.bin"));
            }),
            std::string("model: cannot open '/nonexistent/dir/model.bin'"));
};

TTS_CASE("model io - wrong file or model type") {
  auto const bytes = bytes_of(small_tree());
  auto const fails = [](std::string const &b) {
    return error_of([&] { (void)onodrim::parse_model<tree_d>(b); });
  };

  TTS_EQUAL(fails(""), "model: byte 0: not an onodrim model");
  TTS_EQUAL(fails("ONODRIM"), "model: byte 0: not an onodrim model");
  TTS_EQUAL(fails("a,b\n1,2\n"), "model: byte 0: not an onodrim model");

  auto future = bytes;
  put_u32(future, 8, 2);
  TTS_EQUAL(fails(future), "model: byte 12: unsupported version 2");

  TTS_EQUAL(error_of([&] {
              (void)onodrim::parse_model<onodrim::oblivious_tree<double>>(
                  bytes);
            }),
            "model: byte 16: the file holds a model of kind 1, expected kind "
            "2");
  TTS_EQUAL(error_of([&] {
              (void)onodrim::parse_model<onodrim::ensemble<tree_d>>(bytes);
            }),
            "model: byte 16: the file holds a model of kind 1, expected kind "
            "17");
  TTS_EQUAL(error_of([&] {
              (void)onodrim::parse_model<onodrim::tree<float>>(bytes);
            }),
            "model: byte 20: the file holds 8-byte values, expected 4");
};

TTS_CASE("model io - every truncation and every corrupted byte is caught") {
  using model = onodrim::ensemble<tree_d>;
  model m(1., 0.5, 2, {"x0", "x1"});
  m.add(small_tree());
  m.add(small_tree());
  auto const bytes = bytes_of(m);
  TTS_EXPECT(onodrim::parse_model<model>(bytes) == m);

  auto const rejected = [](std::string const &b) {
    return !error_of([&] { (void)onodrim::parse_model<model>(b); }).empty();
  };
  std::size_t truncations = 0, corruptions = 0;
  for (std::size_t n = 0; n < bytes.size(); ++n)
    truncations += rejected(bytes.substr(0, n));
  for (std::size_t k = 0; k < bytes.size(); ++k) {
    auto bad = bytes;
    bad[k] = static_cast<char>(bad[k] ^ 0x10);
    corruptions += rejected(bad);
  }
  TTS_EQUAL(truncations, bytes.size());
  TTS_EQUAL(corruptions, bytes.size());
  TTS_EXPECT(rejected(bytes + '\0'));

  // Past the header, a changed byte is reported by the hash
  auto bad = bytes;
  bad[40] = static_cast<char>(bad[40] ^ 1);
  TTS_EQUAL(error_of([&] { (void)onodrim::parse_model<model>(bad); }),
            "model: byte 20: hash mismatch: the file is corrupted");
};

TTS_CASE("model io - invalid structure with a valid hash") {
  auto const bytes = bytes_of(small_tree());
  auto const fails = [](std::string const &b) {
    return error_of([&] { (void)onodrim::parse_model<tree_d>(rehash(b)); });
  };

  auto even = bytes;
  even[count_at] = 4;
  TTS_EQUAL(fails(even), "model: byte 28: a tree has an odd node count, not 4");

  auto huge = bytes;
  huge[count_at + 7] = 1;
  TTS_EQUAL(fails(huge), "model: byte 28: file truncated: node count "
                         "72057594037927941 does not fit in it");

  auto wrong_child = bytes;
  put_u32(wrong_child, left_at, 2);
  TTS_EQUAL(fails(wrong_child),
            "model: byte 153: node 0: children at 2 do not form a tree");

  auto cycle = bytes;
  put_u32(cycle, left_at + 4, 1); // node 1's children at 1: itself
  TTS_EQUAL(fails(cycle),
            "model: byte 153: node 1: children at 1 do not form a tree");

  auto leaf_bin = bytes;
  leaf_bin[bins_at + 2] = 1; // node 2 is a leaf
  TTS_EQUAL(fails(leaf_bin), "model: byte 153: leaf 2 has split fields");

  // Node 1 turned into a leaf: nodes 3 and 4 have no parent
  auto orphans = bytes;
  put_u32(orphans, features_at + 4, 0xFFFFFFFF);
  orphans[bins_at + 1] = 0;
  for (std::size_t k = 0; k < 8; ++k)
    orphans[thresholds_at + 8 + k] = 0;
  put_u32(orphans, left_at + 4, 0);
  TTS_EQUAL(fails(orphans), "model: byte 153: the nodes do not form a tree");

  // An ensemble's trees may not split on more features than it has
  onodrim::ensemble<tree_d> narrow(0., 1., 1);
  narrow.add(small_tree());
  TTS_EQUAL(error_of([&] {
              (void)onodrim::parse_model<decltype(narrow)>(bytes_of(narrow));
            }),
            "model: byte 193: tree 0 splits on feature 1 of 1");
};
