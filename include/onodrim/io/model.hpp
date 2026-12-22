#pragma once

#include <onodrim/detail/detail.hpp>
#include <onodrim/model/ensemble.hpp>
#include <onodrim/model/oblivious_tree.hpp>
#include <onodrim/model/tree.hpp>

//! @file
//! @brief Saving and loading models in a binary format, standard library
//! only.
//!
//! Version 1. Integers are little-endian whatever the machine; values are
//! IEEE 754 floats of the model's value type T (4 or 8 bytes) stored bit
//! for bit, so a loaded model is equal (==) to the saved one.
//! @code
//! header   magic "ONODRIM\0" (8 bytes), u32 version, u32 kind, u32 sizeof(T)
//! body     by kind:
//!   tree            u64 n, then the node arrays as stored in memory:
//!                   u32 feature[n] (0xFFFFFFFF for a leaf), u8 bin[n],
//!                   T threshold[n], u32 left[n], T value[n]
//!   oblivious_tree  u32 depth (<= 31), u32 feature[depth], u8 bin[depth],
//!                   T threshold[depth], T leaves[2^depth]
//!   ensemble        T base, T scale, u64 features, u64 name count (0 or
//!                   features), each name as u32 length + bytes, u64 trees,
//!                   then every tree's body
//! trailer  u64 FNV-1a hash of every byte before it
//! @endcode
//! kind is 1 for a tree, 2 for an oblivious tree, and 16 + the tree's kind
//! for an ensemble. Reading checks the header first (to report a wrong
//! model type precisely), then the hash (a change of any single byte is
//! caught), then the structure, and never allocates more than the file
//! holds.

namespace onodrim {
namespace _ {
//! Value types with a defined binary layout.
template <typename T>
concept binary_value = (std::same_as<T, float> || std::same_as<T, double>) &&
                       std::numeric_limits<T>::is_iec559;

template <typename M> inline constexpr std::uint32_t model_kind = 0;
template <typename T> inline constexpr std::uint32_t model_kind<tree<T>> = 1;
template <typename T>
inline constexpr std::uint32_t model_kind<oblivious_tree<T>> = 2;
template <typename Tree>
inline constexpr std::uint32_t model_kind<ensemble<Tree>> =
    16 + model_kind<Tree>;

inline constexpr std::string_view model_magic{"ONODRIM\0", 8};
inline constexpr std::uint32_t model_version = 1;
//! Magic, version, kind and value size.
inline constexpr std::size_t model_header_size = 8 + 3 * 4;

//! 64-bit FNV-1a. Each step is a bijection of the state, so changing any
//! single byte always changes the hash.
inline std::uint64_t fnv1a(std::string_view bytes) noexcept {
  std::uint64_t h = 0xcbf29ce484222325ULL;
  for (char const c : bytes) {
    h ^= static_cast<unsigned char>(c);
    h *= 0x100000001b3ULL;
  }
  return h;
}

//! Unsigned integer of the same size as U, holding its bits.
template <typename U>
using bits_of = std::conditional_t<
    sizeof(U) == 1, std::uint8_t,
    std::conditional_t<sizeof(U) == 4, std::uint32_t, std::uint64_t>>;

template <typename U>
concept binary_scalar =
    std::same_as<U, std::uint8_t> || std::same_as<U, std::uint32_t> ||
    std::same_as<U, std::uint64_t> || binary_value<U>;

//! Appends little-endian values to a byte buffer.
class byte_writer {
public:
  template <binary_scalar U> void put(U value) {
    auto const bits = std::bit_cast<bits_of<U>>(value);
    for (std::size_t k = 0; k < sizeof(U); ++k)
      bytes_.push_back(static_cast<char>((bits >> (8 * k)) & 0xFFU));
  }

  template <binary_scalar U> void put(std::span<U const> values) {
    for (auto const v : values)
      put(v);
  }

  //! u32 length, then the bytes.
  void put(std::string_view text) {
    if (text.size() > std::numeric_limits<std::uint32_t>::max())
      throw std::runtime_error("model: string too long");
    put(static_cast<std::uint32_t>(text.size()));
    bytes_ += text;
  }

  //! The bytes, followed by their hash.
  [[nodiscard]] std::string finish() && {
    put(fnv1a(bytes_));
    return std::move(bytes_);
  }

private:
  std::string bytes_;
};

//! Reads little-endian values; errors carry the byte offset.
class byte_reader {
public:
  explicit byte_reader(std::string_view bytes) noexcept : bytes_(bytes) {}

  [[noreturn]] void fail(std::string_view what) const {
    throw std::runtime_error("model: byte " + std::to_string(pos_) + ": " +
                             std::string(what));
  }

  template <binary_scalar U> U get(std::string_view what) {
    need(sizeof(U), what);
    bits_of<U> bits = 0;
    for (std::size_t k = 0; k < sizeof(U); ++k)
      bits |= static_cast<bits_of<U>>(
          static_cast<bits_of<U>>(static_cast<unsigned char>(bytes_[pos_ + k]))
          << (8 * k));
    pos_ += sizeof(U);
    return std::bit_cast<U>(bits);
  }

  //! n values, after checking that the file holds them all.
  template <binary_scalar U>
  std::vector<U> get(std::size_t n, std::string_view what) {
    if (n > remaining() / sizeof(U))
      fail("file truncated: " + std::to_string(n) + " " + std::string(what) +
           " do not fit in it");
    std::vector<U> values;
    values.reserve(n);
    for (std::size_t k = 0; k < n; ++k)
      values.push_back(get<U>(what));
    return values;
  }

  std::string get_string(std::string_view what) {
    auto const n = get<std::uint32_t>(what);
    need(n, what);
    std::string s(bytes_.substr(pos_, n));
    pos_ += n;
    return s;
  }

  //! A u64 count of elements taking at least min_bytes each, checked
  //! against the remaining size.
  std::size_t count(std::size_t min_bytes, std::string_view what) {
    auto const n = get<std::uint64_t>(what);
    if (n > std::numeric_limits<std::size_t>::max() ||
        (min_bytes != 0 && n > remaining() / min_bytes))
      fail("file truncated: " + std::string(what) + " " + std::to_string(n) +
           " does not fit in it");
    return static_cast<std::size_t>(n);
  }

  //! Skips n bytes that were already checked.
  void skip(std::size_t n, std::string_view what) {
    need(n, what);
    pos_ += n;
  }

  [[nodiscard]] std::size_t remaining() const noexcept {
    return bytes_.size() - pos_;
  }

  void end() const {
    if (remaining() != 0)
      fail(std::to_string(remaining()) + " unexpected bytes after the model");
  }

private:
  void need(std::size_t n, std::string_view what) const {
    if (n > remaining())
      fail("file truncated while reading " + std::string(what));
  }

  std::string_view bytes_;
  std::size_t pos_ = 0;
};

// --- tree<T> ---------------------------------------------------------------

template <binary_value T> void write_body(byte_writer &w, tree<T> const &t) {
  auto const n = t.size();
  w.put(static_cast<std::uint64_t>(n));
  std::vector<std::uint32_t> feature(n), left(n);
  std::vector<bin_t> bin(n);
  std::vector<T> threshold(n);
  for (std::size_t k = 0; k < n; ++k) {
    auto const node = t[k];
    feature[k] = node.feature;
    bin[k] = node.bin;
    threshold[k] = node.threshold;
    left[k] = node.left;
  }
  w.put(std::span<std::uint32_t const>(feature));
  w.put(std::span<bin_t const>(bin));
  w.put(std::span<T const>(threshold));
  w.put(std::span<std::uint32_t const>(left));
  w.put(t.values());
}

//! @brief Reads a tree<T>.
//!
//! The splits are replayed through tree::split in the order of their left
//! child, which is the order they were made in; every left child must then
//! be the next free index, so cycles, shared or missing children are
//! rejected. Leaves must have zero split fields.
template <binary_value T>
tree<T> read_body(byte_reader &r, std::type_identity<tree<T>>) {
  constexpr std::size_t node_bytes = 4 + 1 + sizeof(T) + 4 + sizeof(T);
  auto const n = r.count(node_bytes, "node count");
  if (n % 2 == 0)
    r.fail("a tree has an odd node count, not " + std::to_string(n));

  auto const feature = r.get<std::uint32_t>(n, "features");
  auto const bin = r.get<bin_t>(n, "bins");
  auto const threshold = r.get<T>(n, "thresholds");
  auto const left = r.get<std::uint32_t>(n, "children");
  auto const values = r.get<T>(n, "values");

  std::vector<std::size_t> splits;
  for (std::size_t k = 0; k < n; ++k) {
    if (feature[k] != tree<T>::no_feature)
      splits.push_back(k);
    else if (bin[k] != 0 || threshold[k] != T{0} || left[k] != 0)
      r.fail("leaf " + std::to_string(k) + " has split fields");
  }
  std::ranges::sort(splits, {}, [&](std::size_t k) { return left[k]; });

  tree<T> t;
  for (auto const k : splits) {
    if (k >= t.size() || left[k] != t.size())
      r.fail("node " + std::to_string(k) + ": children at " +
             std::to_string(left[k]) + " do not form a tree");
    t.split(k, feature[k], bin[k], threshold[k], T{0}, T{0});
  }
  if (t.size() != n)
    r.fail("the nodes do not form a tree");
  std::ranges::copy(values, t.values().begin());
  return t;
}

// --- oblivious_tree<T> -----------------------------------------------------

template <binary_value T>
void write_body(byte_writer &w, oblivious_tree<T> const &t) {
  auto const depth = t.depth();
  w.put(static_cast<std::uint32_t>(depth));
  for (std::size_t d = 0; d < depth; ++d)
    w.put(t[d].feature);
  for (std::size_t d = 0; d < depth; ++d)
    w.put(t[d].bin);
  for (std::size_t d = 0; d < depth; ++d)
    w.put(t[d].threshold);
  w.put(t.values());
}

template <binary_value T>
oblivious_tree<T> read_body(byte_reader &r,
                            std::type_identity<oblivious_tree<T>>) {
  auto const depth = r.get<std::uint32_t>("depth");
  if (depth > 31)
    r.fail("depth " + std::to_string(depth) + " is above 31");

  auto const feature = r.get<std::uint32_t>(depth, "level features");
  auto const bin = r.get<bin_t>(depth, "level bins");
  auto const threshold = r.get<T>(depth, "level thresholds");
  // Read before the tree allocates 2^depth leaves: get checks the size
  auto const leaves = r.get<T>(std::size_t{1} << depth, "leaves");

  oblivious_tree<T> t;
  for (std::size_t d = 0; d < depth; ++d) {
    if (feature[d] == std::numeric_limits<std::uint32_t>::max())
      r.fail("level " + std::to_string(d) + " has an invalid feature");
    t.add_level({feature[d], bin[d], threshold[d]});
  }
  std::ranges::copy(leaves, t.values().begin());
  return t;
}

// --- ensemble<Tree> --------------------------------------------------------

template <typename Tree>
void write_body(byte_writer &w, ensemble<Tree> const &m) {
  w.put(m.base());
  w.put(m.scale());
  w.put(static_cast<std::uint64_t>(m.features()));
  w.put(static_cast<std::uint64_t>(m.feature_names().size()));
  for (auto const &name : m.feature_names())
    w.put(std::string_view(name));
  w.put(static_cast<std::uint64_t>(m.size()));
  for (auto const &t : m.trees())
    write_body(w, t);
}

template <typename Tree>
ensemble<Tree> read_body(byte_reader &r, std::type_identity<ensemble<Tree>>) {
  using T = typename Tree::value_type;

  auto const base = r.get<T>("base");
  auto const scale = r.get<T>("scale");
  auto const features = r.count(0, "feature count");
  auto const named = r.count(4, "name count");
  if (named != 0 && named != features)
    r.fail(std::to_string(named) + " names for " + std::to_string(features) +
           " features");
  std::vector<std::string> names;
  for (std::size_t k = 0; k < named; ++k)
    names.push_back(r.get_string("feature name"));

  ensemble<Tree> m(base, scale, features, std::move(names));
  auto const trees = r.count(4, "tree count");
  for (std::size_t k = 0; k < trees; ++k) {
    auto t = read_body(r, std::type_identity<Tree>{});
    if (features != 0 && t.required_features() > features)
      r.fail("tree " + std::to_string(k) + " splits on feature " +
             std::to_string(t.required_features() - 1) + " of " +
             std::to_string(features));
    m.add(std::move(t));
  }
  return m;
}
} // namespace _

namespace concepts {
//! A model that write_model and read_model support.
template <typename M>
concept serializable_model =
    _::binary_value<typename M::value_type> && (_::model_kind<M> != 0) &&
    requires(_::byte_writer &w, M const &m, _::byte_reader &r) {
      _::write_body(w, m);
      { _::read_body(r, std::type_identity<M>{}) } -> std::same_as<M>;
    };
} // namespace concepts

//! @brief Writes a model in binary (see the format at the top of this
//! file). The stream must be in binary mode.
//!
//! @throws std::runtime_error when the stream fails.
template <concepts::serializable_model M>
void write_model(std::ostream &os, M const &m) {
  _::byte_writer w;
  for (char const c : _::model_magic)
    w.put(static_cast<std::uint8_t>(c));
  w.put(_::model_version);
  w.put(_::model_kind<M>);
  w.put(std::uint32_t{sizeof(typename M::value_type)});
  _::write_body(w, m);

  auto const bytes = std::move(w).finish();
  os.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  if (!os)
    throw std::runtime_error("model: write failed");
}

//! Writes a model to a file. See write_model(std::ostream&, ...).
template <concepts::serializable_model M>
void write_model(std::filesystem::path const &path, M const &m) {
  std::ofstream file(path, std::ios::binary);
  if (!file)
    throw std::runtime_error("model: cannot open '" + path.string() + "'");
  write_model(file, m);
}

//! @brief Whether bytes start with the header of a model of type M.
//!
//! Checks the magic, version, kind and value size only, without throwing:
//! to pick the type to read a file of unknown content with.
template <concepts::serializable_model M>
[[nodiscard]] bool holds_model(std::string_view bytes) noexcept {
  if (bytes.size() < _::model_header_size ||
      bytes.substr(0, _::model_magic.size()) != _::model_magic)
    return false;
  auto const field = [&](std::size_t at) {
    std::uint32_t v = 0;
    for (std::size_t k = 0; k < 4; ++k)
      v |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[at + k]))
           << (8 * k);
    return v;
  };
  return field(8) == _::model_version && field(12) == _::model_kind<M> &&
         field(16) == sizeof(typename M::value_type);
}

//! @brief Reads a model of type M from bytes written by write_model.
//!
//! @code
//! auto m = onodrim::read_model<onodrim::ensemble<onodrim::tree<double>>>(p);
//! @endcode
//!
//! @throws std::runtime_error when the bytes are not a valid model of type
//!         M (wrong kind or value type, corrupted, truncated), with the byte
//!         offset in the message.
template <concepts::serializable_model M>
[[nodiscard]] M parse_model(std::string_view bytes) {
  using T = typename M::value_type;
  _::byte_reader r(bytes);

  if (bytes.substr(0, _::model_magic.size()) != _::model_magic)
    r.fail("not an onodrim model");
  r.skip(_::model_magic.size(), "magic");
  if (auto const v = r.get<std::uint32_t>("version"); v != _::model_version)
    r.fail("unsupported version " + std::to_string(v));
  if (auto const k = r.get<std::uint32_t>("kind"); k != _::model_kind<M>)
    r.fail("the file holds a model of kind " + std::to_string(k) +
           ", expected kind " + std::to_string(_::model_kind<M>));
  if (auto const s = r.get<std::uint32_t>("value size"); s != sizeof(T))
    r.fail("the file holds " + std::to_string(s) + "-byte values, expected " +
           std::to_string(sizeof(T)));

  // The hash covers everything before the 8-byte trailer
  if (r.remaining() < 8)
    r.fail("file truncated before the hash");
  auto const payload = bytes.substr(0, bytes.size() - 8);
  _::byte_reader trailer(bytes.substr(payload.size()));
  if (trailer.get<std::uint64_t>("hash") != _::fnv1a(payload))
    r.fail("hash mismatch: the file is corrupted");

  _::byte_reader body(payload);
  body.skip(_::model_header_size, "header");
  M m = _::read_body(body, std::type_identity<M>{});
  body.end();
  return m;
}

//! Reads a model from a binary stream. See parse_model.
template <concepts::serializable_model M>
[[nodiscard]] M read_model(std::istream &is) {
  std::string const bytes{std::istreambuf_iterator<char>(is),
                          std::istreambuf_iterator<char>()};
  return parse_model<M>(bytes);
}

//! Reads a model file. See parse_model.
template <concepts::serializable_model M>
[[nodiscard]] M read_model(std::filesystem::path const &path) {
  std::ifstream file(path, std::ios::binary);
  if (!file)
    throw std::runtime_error("model: cannot open '" + path.string() + "'");
  return read_model<M>(file);
}
} // namespace onodrim
