// gtav - the game's online services, answered inside the app (--xlive_local).
//
// The game asks its services over plain HTTP on 127.0.0.1 (online_local.cpp). This is all there is behind
// them, for one player: sign-in, the player's stats and saves, their files, the list of jobs and the job
// files, records, and the many small questions that get the same answer every time. Nothing leaves the
// device, and nothing outside Options::data is read or written. That folder holds:
//   *.xml, *.json, ...   answers and title files, by the last part of the address
//   mpstats.json         the stats a new player starts with
//   Missions1/2.xml      the lists of jobs; missions/<id>/ the job files and their pictures
//   members/<id>/        a player's stats, records and saves; cloudfiles/ other files they keep
// Request bodies are RC4 with a salt in front and a SHA-1 behind; answers are RC4 in blocks, each with its
// SHA-1. A file is written beside the old one and renamed over it, so a killed app never leaves half a save.
//
// One thread serves all connections (poll). Compiled alone (GTAV_ONLINE_SERVER_ALONE) it needs nothing of
// the project, for testing it against the server it was written after.

#include "online_server.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef GTAV_ONLINE_SERVER_ALONE
#include <rex/cvar.h>
#include <rex/logging.h>
REXCVAR_DEFINE_BOOL(gtav_online_server_log, false, "GTAV",
                    "With --xlive_local: every request to the app's own online services goes into the log, and "
                    "the ones it does not know are kept in <data>/unknown");
#endif

namespace gtav::online::server {
namespace {

namespace fs = std::filesystem;

#ifdef GTAV_ONLINE_SERVER_ALONE
bool LogOn() { return std::getenv("SERVER_LOG") != nullptr; }
void Log(const std::string& text) { std::fprintf(stderr, "%s\n", text.c_str()); }
void Warn(const std::string& text) { Log(text); }
#else
bool LogOn() { return REXCVAR_GET(gtav_online_server_log); }
void Log(const std::string& text) { REXLOG_INFO("[online] server: {}", text); }
void Warn(const std::string& text) { REXLOG_WARN("[online] server: {}", text); }
#endif

// ---- bytes ----------------------------------------------------------------------------------------

using Key = std::array<uint8_t, 16>;
// The game's own two keys. They are not part of this source: the installed game holds them (Options::secret).
Key g_platform_key{}, g_hash_key{};
constexpr Key kSalt = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};  // any will do, it is sent along
constexpr Key kSessionKey = {0x41, 0x55, 0xE4, 0xA5, 0x74, 0x56, 0x2A, 0xC4, 0x8C, 0x0F, 0x71, 0xC1, 0x6B, 0xF0, 0x7D, 0x52};
constexpr size_t kBlock = 0x400, kHashSize = 20;

Key Xor(const Key& a, const Key& b) {
  Key out;
  for (size_t i = 0; i < out.size(); ++i) out[i] = a[i] ^ b[i];
  return out;
}

struct Rc4 {
  uint8_t s[256], i = 0, j = 0;
  explicit Rc4(const Key& key) : Rc4(key.data(), key.size()) {}
  Rc4(const uint8_t* key, size_t length) {
    for (int n = 0; n < 256; ++n) s[n] = uint8_t(n);
    uint8_t k = 0;
    for (int n = 0; n < 256; ++n) {
      k = uint8_t(k + s[n] + key[size_t(n) % length]);
      std::swap(s[n], s[k]);
    }
  }
  void Crypt(char* data, size_t size) {
    for (size_t n = 0; n < size; ++n) {
      j = uint8_t(j + s[++i]);
      std::swap(s[i], s[j]);
      data[n] = char(uint8_t(data[n]) ^ s[uint8_t(s[i] + s[j])]);
    }
  }
};

struct Sha1 {
  uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
  uint8_t buffer[64];
  uint64_t size = 0;
  static uint32_t Rol(uint32_t v, int n) { return v << n | v >> (32 - n); }
  void Block(const uint8_t* p) {
    uint32_t w[80];
    for (int i = 0; i < 16; ++i) w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
    for (int i = 16; i < 80; ++i) w[i] = Rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; ++i) {
      const uint32_t f = i < 20 ? ((b & c) | (~b & d)) + 0x5A827999 : i < 40 ? (b ^ c ^ d) + 0x6ED9EBA1
                       : i < 60 ? ((b & c) | (b & d) | (c & d)) + 0x8F1BBCDC : (b ^ c ^ d) + 0xCA62C1D6;
      const uint32_t t = Rol(a, 5) + f + e + w[i];
      e = d, d = c, c = Rol(b, 30), b = a, a = t;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
  }
  void Add(const void* data, size_t count) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (; count; --count) {
      buffer[size++ % 64] = *p++;
      if (size % 64 == 0) Block(buffer);
    }
  }
  std::array<uint8_t, kHashSize> Finish() {
    const uint64_t bits = size * 8;
    const uint8_t one = 0x80, zero = 0;
    Add(&one, 1);
    while (size % 64 != 56) Add(&zero, 1);
    for (int i = 7; i >= 0; --i) buffer[size++ % 64] = uint8_t(bits >> (8 * i));
    Block(buffer);
    std::array<uint8_t, kHashSize> out;
    for (size_t i = 0; i < kHashSize; ++i) out[i] = uint8_t(h[i / 4] >> (24 - 8 * (i % 4)));
    return out;
  }
};

// A request's body: the salt, then RC4. The last 20 bytes of the text are its SHA-1.
std::optional<std::string> Decrypt(std::string_view body, bool session) {
  Key salt;
  if (body.size() < salt.size()) return std::nullopt;
  std::memcpy(salt.data(), body.data(), salt.size());
  if (session) salt = Xor(salt, kSessionKey);
  std::string text(body.substr(salt.size()));
  Rc4(Xor(salt, g_platform_key)).Crypt(text.data(), text.size());
  return text;
}

std::string Encrypt(std::string_view text, bool session) {
  const Key salt = session ? Xor(kSalt, kSessionKey) : kSalt;
  std::string out(reinterpret_cast<const char*>(salt.data()), salt.size());
  out.reserve(out.size() + 4 + text.size() + (text.size() / kBlock + 1) * kHashSize);
  Rc4 rc4(Xor(kSalt, g_platform_key));  // the session key cancels itself out
  char size[4] = {0, 0, char(kBlock >> 8), char(kBlock & 0xFF)};
  rc4.Crypt(size, 4);
  out.append(size, 4);
  for (size_t at = 0; at < text.size(); at += kBlock) {
    const size_t start = out.size();
    out.append(text.substr(at, kBlock));
    rc4.Crypt(out.data() + start, out.size() - start);
    Sha1 sha;
    sha.Add(out.data() + start, out.size() - start);
    sha.Add(g_hash_key.data(), g_hash_key.size());
    const auto hash = sha.Finish();
    out.append(reinterpret_cast<const char*>(hash.data()), hash.size());
  }
  return out;
}

std::string Base64(std::string_view in) {
  constexpr char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((in.size() + 2) / 3 * 4);
  for (size_t i = 0; i < in.size(); i += 3) {
    const size_t n = std::min<size_t>(3, in.size() - i);
    uint32_t v = 0;
    for (size_t k = 0; k < 3; ++k) v = v << 8 | (k < n ? uint8_t(in[i + k]) : 0);
    for (size_t k = 0; k < 4; ++k) out += k <= n ? kDigits[v >> (18 - 6 * k) & 63] : '=';
  }
  return out;
}

// 65 bytes in Base64: a version, the 32 that hide the other two, the platform key and the hash key.
bool ReadKeys(std::string_view secret) {
  std::string raw;
  uint32_t v = 0;
  int bits = 0;
  for (char c : secret) {
    const int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
    if (d < 0) break;
    v = v << 6 | uint32_t(d);
    if ((bits += 6) >= 8) raw += char(v >> (bits -= 8));
  }
  if (raw.size() != 65) return false;
  const auto* cover = reinterpret_cast<const uint8_t*>(raw.data()) + 1;
  Rc4(cover, 32).Crypt(raw.data() + 33, 16);
  Rc4(cover, 32).Crypt(raw.data() + 49, 16);
  std::memcpy(g_platform_key.data(), raw.data() + 33, 16);
  std::memcpy(g_hash_key.data(), raw.data() + 49, 16);
  return true;
}

void PutBE(std::string& out, uint64_t v, int bytes) {
  while (bytes--) out += char(v >> (8 * bytes));
}
uint64_t GetBE(std::string_view in, size_t at, int bytes) {
  uint64_t v = 0;
  for (int i = 0; i < bytes; ++i) v = v << 8 | uint8_t(in[at + size_t(i)]);
  return v;
}

// Deflate (RFC 1951). Data that ends early gives what there was of it, broken data gives nothing.
class Inflate {
 public:
  static std::optional<std::string> Raw(std::string_view in) {
    Inflate z(in);
    if (z.Run() == kBroken) return std::nullopt;
    return std::move(z.out_);
  }
  // With the two bytes of zlib in front and a checksum behind.
  static std::optional<std::string> Zlib(std::string_view in) {
    if (in.size() < 2) return std::string();
    const uint8_t a = uint8_t(in[0]), b = uint8_t(in[1]);
    if ((a & 15) != 8 || a >> 4 > 7 || (a << 8 | b) % 31 || b & 0x20) return std::nullopt;
    Inflate z(in.substr(2));
    const Result result = z.Run();
    if (result == kBroken) return std::nullopt;
    if (result == kDone && z.at_ + 4 <= z.in_.size()) {
      uint32_t s1 = 1, s2 = 0;
      for (char c : z.out_) s1 = (s1 + uint8_t(c)) % 65521, s2 = (s2 + s1) % 65521;
      if (GetBE(z.in_, z.at_, 4) != (s2 << 16 | s1)) return std::nullopt;
    }
    return std::move(z.out_);
  }

 private:
  enum Result { kDone, kShort, kBroken };
  static constexpr size_t kMost = 32u << 20;
  struct Codes {
    uint16_t count[16] = {}, symbol[288] = {};
    // 0 = complete, > 0 = codes are missing, < 0 = too many.
    int Build(const uint8_t* length, int n) {
      std::fill(std::begin(count), std::end(count), uint16_t(0));
      for (int i = 0; i < n; ++i) ++count[length[i]];
      if (count[0] == n) return 0;
      int left = 1;
      for (int i = 1; i < 16; ++i)
        if ((left = 2 * left - count[i]) < 0) return left;
      uint16_t start[16] = {};
      for (int i = 1; i < 15; ++i) start[i + 1] = uint16_t(start[i] + count[i]);
      for (int i = 0; i < n; ++i)
        if (length[i]) symbol[start[length[i]]++] = uint16_t(i);
      return left;
    }
  };

  explicit Inflate(std::string_view in) : in_(in) {}

  int Bits(int n) {  // -1 at the end of the data
    while (have_ < n) {
      if (at_ >= in_.size()) return -1;
      hold_ |= uint32_t(uint8_t(in_[at_++])) << have_;
      have_ += 8;
    }
    const int v = int(hold_ & ((1u << n) - 1));
    hold_ >>= n, have_ -= n;
    return v;
  }
  int Symbol(const Codes& codes) {  // -1 at the end of the data, -2 no such code
    int code = 0, first = 0, index = 0;
    for (int length = 1; length < 16; ++length) {
      const int bit = Bits(1);
      if (bit < 0) return -1;
      code |= bit;
      const int count = codes.count[length];
      if (code - count < first) return codes.symbol[index + code - first];
      index += count, first = (first + count) << 1, code <<= 1;
    }
    return -2;
  }
  Result Stored() {
    hold_ = 0, have_ = 0;
    if (at_ + 4 > in_.size()) return kShort;
    const size_t size = uint8_t(in_[at_]) | size_t(uint8_t(in_[at_ + 1])) << 8;
    const size_t check = uint8_t(in_[at_ + 2]) | size_t(uint8_t(in_[at_ + 3])) << 8;
    if (size != (~check & 0xFFFF)) return kBroken;
    at_ += 4;
    const size_t there = std::min(size, in_.size() - at_);
    out_.append(in_.substr(at_, there));
    at_ += there;
    return there == size ? kDone : kShort;
  }
  Result Coded(const Codes& literals, const Codes& distances) {
    static constexpr uint16_t kLength[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static constexpr uint8_t kLengthBits[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static constexpr uint16_t kDistance[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    for (;;) {
      int symbol = Symbol(literals);
      if (symbol < 0) return symbol == -1 ? kShort : kBroken;
      if (symbol == 256) return kDone;
      if (out_.size() > kMost) return kBroken;
      if (symbol < 256) {
        out_ += char(symbol);
        continue;
      }
      if ((symbol -= 257) >= 29) return kBroken;
      int extra = Bits(kLengthBits[symbol]);
      if (extra < 0) return kShort;
      const size_t length = kLength[symbol] + size_t(extra);
      if ((symbol = Symbol(distances)) < 0) return symbol == -1 ? kShort : kBroken;
      if (symbol >= 30) return kBroken;
      if ((extra = Bits(symbol < 4 ? 0 : symbol / 2 - 1)) < 0) return kShort;
      const size_t back = kDistance[symbol] + size_t(extra);
      if (back > out_.size()) return kBroken;
      for (size_t i = 0; i < length; ++i) out_ += out_[out_.size() - back];
    }
  }
  Result Fixed() {
    uint8_t length[288];
    for (int i = 0; i < 288; ++i) length[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
    Codes literals, distances;
    literals.Build(length, 288);
    std::fill(length, length + 30, uint8_t(5));
    distances.Build(length, 30);
    return Coded(literals, distances);
  }
  Result Dynamic() {
    static constexpr uint8_t kOrder[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    const int a = Bits(5), b = Bits(5), c = Bits(4);
    if (a < 0 || b < 0 || c < 0) return kShort;
    const int literals = a + 257, distances = b + 1, lengths = c + 4;
    if (literals > 286 || distances > 30) return kBroken;
    uint8_t length[320] = {};
    for (int i = 0; i < lengths; ++i) {
      const int v = Bits(3);
      if (v < 0) return kShort;
      length[kOrder[i]] = uint8_t(v);
    }
    Codes codes, second;
    if (codes.Build(length, 19)) return kBroken;
    for (int i = 0; i < literals + distances;) {
      const int symbol = Symbol(codes);
      if (symbol < 0) return symbol == -1 ? kShort : kBroken;
      if (symbol < 16) {
        length[i++] = uint8_t(symbol);
        continue;
      }
      if (symbol == 16 && !i) return kBroken;
      const uint8_t value = symbol == 16 ? length[i - 1] : 0;
      const int more = Bits(symbol == 16 ? 2 : symbol == 17 ? 3 : 7);
      if (more < 0) return kShort;
      int repeat = more + (symbol == 18 ? 11 : 3);
      if (i + repeat > literals + distances) return kBroken;
      while (repeat--) length[i++] = value;
    }
    if (!length[256]) return kBroken;
    int left = codes.Build(length, literals);  // only a single code may stand alone
    if (left < 0 || (left > 0 && literals != codes.count[0] + codes.count[1])) return kBroken;
    left = second.Build(length + literals, distances);
    if (left < 0 || (left > 0 && distances != second.count[0] + second.count[1])) return kBroken;
    return Coded(codes, second);
  }
  Result Run() {
    for (int last = 0; !last;) {
      if ((last = Bits(1)) < 0) return kShort;
      const int type = Bits(2);
      if (type < 0) return kShort;
      const Result result = type == 0 ? Stored() : type == 1 ? Fixed() : type == 2 ? Dynamic() : kBroken;
      if (result != kDone) return result;
    }
    return kDone;
  }

  std::string_view in_;
  std::string out_;
  size_t at_ = 0;
  uint32_t hold_ = 0;
  int have_ = 0;
};

// ---- text -----------------------------------------------------------------------------------------

void PutUtf8(std::string& out, uint32_t c) {
  if (c < 0x80) {
    out += char(c);
  } else if (c < 0x800) {
    out += char(0xC0 | c >> 6), out += char(0x80 | (c & 63));
  } else if (c < 0x10000) {
    out += char(0xE0 | c >> 12), out += char(0x80 | (c >> 6 & 63)), out += char(0x80 | (c & 63));
  } else {
    out += char(0xF0 | c >> 18), out += char(0x80 | (c >> 12 & 63)), out += char(0x80 | (c >> 6 & 63)), out += char(0x80 | (c & 63));
  }
}

// The character at `at`, which moves on; nothing for bytes that are none (then `at` is past them).
std::optional<uint32_t> NextUtf8(std::string_view in, size_t& at) {
  const uint8_t a = uint8_t(in[at++]);
  if (a < 0x80) return a;
  const int more = a >= 0xC2 && a < 0xE0 ? 1 : a >= 0xE0 && a < 0xF0 ? 2 : a >= 0xF0 && a < 0xF5 ? 3 : 0;
  if (!more) return std::nullopt;
  uint32_t c = a & (0x3F >> more);
  for (int i = 0; i < more; ++i) {
    const uint8_t b = at < in.size() ? uint8_t(in[at]) : 0;
    const uint8_t low = i ? 0x80 : a == 0xE0 ? 0xA0 : a == 0xF0 ? 0x90 : 0x80;
    const uint8_t high = i ? 0xBF : a == 0xED ? 0x9F : a == 0xF4 ? 0x8F : 0xBF;
    if (b < low || b > high) return std::nullopt;
    c = c << 6 | (b & 63), ++at;
  }
  return c;
}

bool Digit(char c) { return c >= '0' && c <= '9'; }
bool Letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
char Lower(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }
bool Same(std::string_view a, std::string_view b) {
  return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return Lower(x) == Lower(y); });
}

constexpr uint32_t Joaat(std::string_view text) {
  uint32_t h = 0;
  for (char c : text) {
    h += uint8_t(c >= 'A' && c <= 'Z' ? c + 32 : c);
    h += h << 10;
    h ^= h >> 6;
  }
  h += h << 3;
  h ^= h >> 11;
  return h + (h << 15);
}

// key=value&... as UTF-8. The first one of a name counts.
std::unordered_map<std::string, std::string> Form(std::string_view body) {
  const auto hex = [](char c) { return Digit(c) ? c - '0' : Lower(c) >= 'a' && Lower(c) <= 'f' ? Lower(c) - 'a' + 10 : -1; };
  const auto text = [&](std::string_view in) {
    std::string out;
    for (size_t i = 0; i < in.size();) {
      if (uint8_t(in[i]) >= 0x80) {
        PutUtf8(out, uint8_t(in[i++]));
        continue;
      }
      std::string bytes;
      for (; i < in.size() && uint8_t(in[i]) < 0x80; ++i) {
        if (in[i] == '%' && i + 2 < in.size() && hex(in[i + 1]) >= 0 && hex(in[i + 2]) >= 0) {
          bytes += char(hex(in[i + 1]) << 4 | hex(in[i + 2]));
          i += 2;
        } else {
          bytes += in[i] == '+' ? ' ' : in[i];
        }
      }
      for (size_t at = 0; at < bytes.size();) PutUtf8(out, NextUtf8(bytes, at).value_or(0xFFFD));
    }
    return out;
  };
  std::unordered_map<std::string, std::string> out;
  while (!body.empty()) {
    const size_t end = std::min(body.find('&'), body.size());
    const std::string_view part = body.substr(0, end);
    body.remove_prefix(std::min(end + 1, body.size()));
    if (part.empty()) continue;
    const size_t equals = std::min(part.find('='), part.size());
    out.emplace(text(part.substr(0, equals)), text(part.substr(std::min(equals + 1, part.size()))));
  }
  return out;
}

std::string_view WithoutHash(std::string_view text) { return text.substr(0, text.size() - std::min(text.size(), kHashSize)); }

std::string Escaped(std::string_view text) {
  std::string out;
  for (char c : text) {
    if (c == '&') out += "&amp;";
    else if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else out += c;
  }
  return out;
}

// As the value of an attribute, with its quotes.
std::string Quoted(std::string_view text) {
  std::string out;
  for (char c : Escaped(text)) {
    if (c == '\n') out += "&#10;";
    else if (c == '\r') out += "&#13;";
    else if (c == '\t') out += "&#9;";
    else out += c;
  }
  if (out.find('"') == std::string::npos) return '"' + out + '"';
  if (out.find('\'') == std::string::npos) return '\'' + out + '\'';
  std::string both = "\"";
  for (char c : out) c == '"' ? both += "&quot;" : both += c;
  return both + '"';
}

// The text of the first <tag>, when there is no other tag in it.
void SetXml(std::string& doc, std::string_view tag, std::string_view value) {
  const std::string open = '<' + std::string(tag) + '>', close = "</" + std::string(tag) + '>';
  for (size_t at = 0; (at = doc.find(open, at)) != std::string::npos; ++at) {
    const size_t start = at + open.size(), end = doc.find('<', start);
    if (end == std::string::npos) return;
    if (doc.compare(end, close.size(), close)) continue;
    doc.replace(start, end - start, value);
    return;
  }
}

// ---- JSON: read and written again as it was, numbers included ----------------------------------------

struct Json {
  enum Kind : uint8_t { kNull, kFalse, kTrue, kWhole, kNumber, kText, kList, kObject } kind = kNull;
  std::string text;                // a text, or a number as it is written
  std::vector<std::string> names;  // of an object's items
  std::vector<Json> items;

  static Json Whole(int64_t v) { return {kWhole, std::to_string(v), {}, {}}; }
  static Json Number(double v) {  // the shortest digits that give v again, always with a point or an exponent
    char buffer[64];
    const auto end = std::to_chars(buffer, buffer + sizeof(buffer), v, std::chars_format::scientific).ptr;
    std::string_view in(buffer, size_t(end - buffer));
    const size_t e = in.find('e');
    if (e == std::string_view::npos) return {kNumber, v != v ? "NaN" : v < 0 ? "-Infinity" : "Infinity", {}, {}};
    const int exponent = std::atoi(std::string(in.substr(e + 1)).c_str());
    std::string sign(in[0] == '-' ? "-" : ""), digits;
    for (char c : in.substr(0, e))
      if (Digit(c)) digits += c;
    std::string out;
    if (exponent < -4 || exponent >= 16) {
      out = digits.substr(0, 1) + (digits.size() > 1 ? "." + digits.substr(1) : "") + std::string(in.substr(e));
    } else if (exponent < 0) {
      out = "0." + std::string(size_t(-exponent - 1), '0') + digits;
    } else {
      const size_t whole = size_t(exponent) + 1;
      if (digits.size() < whole) digits.append(whole - digits.size(), '0');
      out = digits.substr(0, whole) + "." + (digits.size() > whole ? digits.substr(whole) : "0");
    }
    return {kNumber, sign + out, {}, {}};
  }

  Json* Find(std::string_view name) {
    if (kind != kObject) return nullptr;
    for (size_t i = 0; i < names.size(); ++i)
      if (names[i] == name) return &items[i];
    return nullptr;
  }
  Json* Find(std::string_view name, Kind wanted) {
    Json* v = Find(name);
    return v && v->kind == wanted ? v : nullptr;
  }
  void Set(std::string name, Json value) {
    if (Json* old = Find(name)) {
      *old = std::move(value);
      return;
    }
    names.push_back(std::move(name));
    items.push_back(std::move(value));
  }
  Json& Need(const std::string& name, Kind empty) {
    if (!Find(name)) Set(name, Json{empty, {}, {}, {}});
    return *Find(name);
  }
  std::optional<int64_t> Int() const {
    int64_t v = 0;
    if (kind != kWhole) return std::nullopt;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), v);
    return error == std::errc() ? std::optional(v) : std::nullopt;
  }
  std::optional<double> Real() const {
    if (kind != kWhole && kind != kNumber) return std::nullopt;
    return strtod_l(text.c_str(), nullptr, nullptr);
  }

  // Compact, or with a space after ',' and ':' and nothing but ASCII (`spaced`).
  void Write(std::string& out, bool spaced) const {
    switch (kind) {
      case kNull: out += "null"; break;
      case kFalse: out += "false"; break;
      case kTrue: out += "true"; break;
      case kWhole:
      case kNumber: out += text; break;
      case kText: WriteText(out, text, spaced); break;
      case kList:
      case kObject:
        out += kind == kList ? '[' : '{';
        for (size_t i = 0; i < items.size(); ++i) {
          if (i) out += spaced ? ", " : ",";
          if (kind == kObject) WriteText(out, names[i], spaced), out += spaced ? ": " : ":";
          items[i].Write(out, spaced);
        }
        out += kind == kList ? ']' : '}';
    }
  }
  static void WriteText(std::string& out, std::string_view in, bool ascii) {
    char hex[16];
    const auto escape = [&](uint32_t c) { std::snprintf(hex, sizeof(hex), "\\u%04x", c), out += hex; };
    out += '"';
    for (size_t at = 0; at < in.size();) {
      const char c = in[at];
      if (c == '"' || c == '\\') out += '\\', out += c, ++at;
      else if (c == '\n') out += "\\n", ++at;
      else if (c == '\r') out += "\\r", ++at;
      else if (c == '\t') out += "\\t", ++at;
      else if (c == '\b') out += "\\b", ++at;
      else if (c == '\f') out += "\\f", ++at;
      else if (uint8_t(c) < 0x20) escape(uint8_t(c)), ++at;
      else if (!ascii || uint8_t(c) < 0x7F) out += c, ++at;
      else if (const uint32_t v = NextUtf8(in, at).value_or(0xFFFD); v < 0x10000) escape(v);
      else escape(0xD800 + ((v - 0x10000) >> 10)), escape(0xDC00 + ((v - 0x10000) & 0x3FF));
    }
    out += '"';
  }

  static std::optional<Json> Parse(std::string_view in) {
    if (in.starts_with("\xEF\xBB\xBF")) in.remove_prefix(3);
    for (size_t at = 0; at < in.size();)
      if (!NextUtf8(in, at)) return std::nullopt;
    size_t at = 0;
    Json out;
    if (!ParseValue(in, at, out, 0)) return std::nullopt;
    Space(in, at);
    return at == in.size() ? std::optional(std::move(out)) : std::nullopt;
  }

 private:
  static void Space(std::string_view in, size_t& at) {
    while (at < in.size() && (in[at] == ' ' || in[at] == '\t' || in[at] == '\n' || in[at] == '\r')) ++at;
  }
  static bool Take(std::string_view in, size_t& at, std::string_view word) {
    if (in.substr(at, word.size()) != word) return false;
    at += word.size();
    return true;
  }
  static bool ParseText(std::string_view in, size_t& at, std::string& out) {
    const auto unit = [&](uint32_t& v) {
      if (at + 4 > in.size()) return false;
      const auto [end, error] = std::from_chars(in.data() + at, in.data() + at + 4, v, 16);
      at += 4;
      return error == std::errc() && end == in.data() + at;
    };
    if (!Take(in, at, "\"")) return false;
    while (at < in.size()) {
      const char c = in[at++];
      if (c == '"') return true;
      if (uint8_t(c) < 0x20) return false;
      if (c != '\\') {
        out += c;
        continue;
      }
      if (at >= in.size()) return false;
      const char e = in[at++];
      constexpr std::string_view kFrom = "\"\\/bfnrt", kTo = "\"\\/\b\f\n\r\t";
      if (const size_t i = kFrom.find(e); i != std::string_view::npos) {
        out += kTo[i];
        continue;
      }
      uint32_t v = 0, low = 0;
      if (e != 'u' || !unit(v)) return false;
      if (v >= 0xD800 && v < 0xDC00) {
        const size_t back = at;
        if (Take(in, at, "\\u") && unit(low) && low >= 0xDC00 && low < 0xE000) v = 0x10000 + ((v - 0xD800) << 10 | (low - 0xDC00));
        else at = back;
      }
      PutUtf8(out, v);
    }
    return false;
  }
  static bool ParseValue(std::string_view in, size_t& at, Json& out, int depth) {
    Space(in, at);
    if (at >= in.size() || depth > 100) return false;
    const char c = in[at];
    if (c == '"') return out.kind = kText, ParseText(in, at, out.text);
    if (c == '{' || c == '[') {
      const bool object = c == '{';
      const std::string_view close = object ? "}" : "]";
      out.kind = object ? kObject : kList;
      ++at, Space(in, at);
      if (Take(in, at, close)) return true;
      for (;;) {
        std::string name;
        Json item;
        if (object) {
          Space(in, at);
          if (!ParseText(in, at, name)) return false;
          Space(in, at);
          if (!Take(in, at, ":")) return false;
        }
        if (!ParseValue(in, at, item, depth + 1)) return false;
        if (object) out.Set(std::move(name), std::move(item));
        else out.items.push_back(std::move(item));
        Space(in, at);
        if (Take(in, at, close)) return true;
        if (!Take(in, at, ",")) return false;
      }
    }
    if (Take(in, at, "null")) return true;
    if (Take(in, at, "true")) return out.kind = kTrue, true;
    if (Take(in, at, "false")) return out.kind = kFalse, true;
    for (std::string_view word : {"NaN", "Infinity", "-Infinity"})
      if (Take(in, at, word)) return out.kind = kNumber, out.text = word, true;
    const size_t start = at;
    size_t end = at + (c == '-');
    const auto digits = [&] {
      const size_t from = end;
      while (end < in.size() && Digit(in[end])) ++end;
      return end > from;
    };
    if (end < in.size() && in[end] == '0') ++end;
    else if (!digits()) return false;
    out.kind = kWhole;
    if (const size_t back = end; end < in.size() && in[end] == '.') {
      if (++end, digits()) out.kind = kNumber;
      else end = back;
    }
    if (const size_t back = end; end < in.size() && Lower(in[end]) == 'e') {
      if (++end; end < in.size() && (in[end] == '+' || in[end] == '-')) ++end;
      if (digits()) out.kind = kNumber;
      else end = back;
    }
    out.text = in.substr(start, end - start), at = end;
    if (out.kind == kNumber) out = Number(*out.Real());
    else if (out.text == "-0") out.text = "0";
    return true;
  }
};

// ---- jobs made for packs or title versions that are not here -------------------------------------------

struct StandIn {
  uint32_t wanted, shown;
  bool later = false;  // of newer consoles only: missing with every pack of this one installed, too
};
constexpr StandIn kStandIns[] = {
    // Vehicles, by name.
    {Joaat("besra"), Joaat("lazer")}, {Joaat("miljet"), Joaat("shamal")}, {Joaat("vestra"), Joaat("velum")},
    {Joaat("swift"), Joaat("maverick")}, {Joaat("swift2"), Joaat("maverick")}, {Joaat("monster"),
    Joaat("sandking")}, {Joaat("zentorno"), Joaat("adder")}, {Joaat("turismor"), Joaat("cheetah")}, {Joaat("t20"),
    Joaat("adder")}, {Joaat("osiris"), Joaat("cheetah")}, {Joaat("sovereign"), Joaat("hexer")},
    {Joaat("innovation"), Joaat("hexer")}, {Joaat("thrust"), Joaat("vader")}, {Joaat("hakuchou"), Joaat("bati")},
    {Joaat("lectro"), Joaat("akuma")}, {Joaat("vindicator"), Joaat("vader")}, {Joaat("enduro"), Joaat("sanchez")},
    {Joaat("panto"), Joaat("issi2")}, {Joaat("rhapsody"), Joaat("issi2")}, {Joaat("speeder"), Joaat("jetmax")},
    {Joaat("huntley"), Joaat("baller2")}, {Joaat("massacro"), Joaat("ninef")}, {Joaat("massacro2"), Joaat("ninef")},
    {Joaat("jester"), Joaat("ninef")}, {Joaat("jester2"), Joaat("ninef")}, {Joaat("alpha"), Joaat("coquette")},
    {Joaat("furoregt"), Joaat("rapidgt")}, {Joaat("kuruma"), Joaat("sultan")}, {Joaat("kuruma2"), Joaat("sultan")},
    {Joaat("glendale"), Joaat("ingot")}, {Joaat("warrener"), Joaat("ingot")}, {Joaat("bifta"),
    Joaat("bfinjection")}, {Joaat("kalahari"), Joaat("rebel")}, {Joaat("paradise"), Joaat("youga")},
    {Joaat("dubsta3"), Joaat("dubsta")}, {Joaat("coquette2"), Joaat("stingergt")}, {Joaat("btype"), Joaat("ztype")},
    {Joaat("casco"), Joaat("monroe")}, {Joaat("pigalle"), Joaat("peyote")}, {Joaat("blade"), Joaat("dominator")},
    {Joaat("ratloader2"), Joaat("ratloader")}, {Joaat("slamvan"), Joaat("ratloader")}, {Joaat("slamvan2"),
    Joaat("ratloader")}, {Joaat("gburrito2"), Joaat("gburrito")}, {Joaat("insurgent"), Joaat("mesa3")},
    {Joaat("insurgent2"), Joaat("mesa3")}, {Joaat("technical"), Joaat("rebel")}, {Joaat("guardian"),
    Joaat("sandking")}, {Joaat("dinghy3"), Joaat("dinghy")}, {Joaat("hydra"), Joaat("lazer")}, {Joaat("savage"),
    Joaat("buzzard")}, {Joaat("valkyrie"), Joaat("buzzard")}, {Joaat("velum2"), Joaat("velum")},
    {Joaat("boxville4"), Joaat("boxville")}, {Joaat("mule3"), Joaat("mule")}, {Joaat("tanker2"), Joaat("tanker")},
    {Joaat("trash2"), Joaat("trash")}, {Joaat("barracks3"), Joaat("barracks")}, {Joaat("faction2"),
    Joaat("voodoo2"), true},
    // Weapons and the pickups that hold them, then people, things and doors.
    {0xBFD21232, 0x1B06D571},  // SNS pistol -> pistol
    {0xC5B72713, 0xF9AFB48F},
    {0x083839C4, 0x1B06D571},  // vintage pistol -> pistol
    {0xEBF89D5F, 0xF9AFB48F},
    {0xD205520E, 0x5EF9FEC4},  // heavy pistol -> combat pistol
    {0x9CF13918, 0x8967B4F3},
    {0xDC4DB296, 0x5EF9FEC4},  // marksman pistol -> combat pistol
    {0x8ADDEC75, 0x8967B4F3},
    {0x47757124, 0x1B06D571},  // flare gun -> pistol
    {0xBD4DE242, 0xF9AFB48F},
    {0x61012683, 0x9D07F764},  // Gusenberg -> MG
    {0x5307A4EC, 0x85CAA9B1},
    {0x0A3D4D34, 0x2BE6766B},  // combat PDW -> SMG
    {0x789576E2, 0x3A4C2AD2},
    {0xC0A3098D, 0x83BF0278},  // special carbine -> carbine
    {0x0968339D, 0xDF711959},
    {0x7F229F94, 0xAF113F99},  // bullpup rifle -> advanced rifle
    {0x815D66E8, 0xB2B5325E},
    {0xA89CB99E, 0x1D073A89},  // musket -> pump shotgun
    {0x763F7121, 0xA9355DCD},
    {0x3AABBBAA, 0xE284C527},  // heavy shotgun -> assault shotgun
    {0xBED46EC5, 0x9299C95B},
    {0xC734385A, 0x05FC3C11},  // marksman rifle -> sniper rifle
    {0x079284A9, 0xFE2A352C},
    {0x7F7497E5, 0xB1CA77B1},  // firework launcher -> RPG
    {0x22B15640, 0x4D36C349},
    {0x63AB0442, 0xB1CA77B1},  // homing launcher -> RPG
    {0xC01EB678, 0x4D36C349},
    {0xAB564B93, 0x2C3731D9},  // proximity mine -> sticky bomb
    {0x624F7213, 0x7C119D58},
    {0xF9E6AA4B, 0x958A4A8F},  // bottle -> bat
    {0xFA51ABF5, 0x81EE601E},
    {0x92A27487, 0x99B507EA},  // dagger -> knife
    {0xBFEE6C3B, 0x278D8734},
    {0xD8DF3C3C, 0x678B81B1},  // knuckle duster -> nightstick
    {0xFD9CAEDE, 0x5EA16D74},
    {0x246AF208, 0x625D6958},  // ig_agent -> s_m_m_ciasec_01
    {0xFBF98469, 0xF161D212},  // ig_mp_agent14 -> s_m_m_highsec_01
    {0xC9E5F56B, 0x72C0CAD2},  // s_m_m_ccrew_01 -> s_m_y_marine_03
    {0xEB51D959, 0xB7C61032},  // ig_karen_daniels -> a_f_y_business_04
    {0x267630FE, 0xA1435105},  // ig_popov -> a_m_y_business_03
    {0x5076A73B, 0xB3F3EE34},  // s_m_y_blackops_03 -> s_m_y_blackops_01
    {0x2A797197, 0xF63DE8E1},  // u_m_m_edtoh -> s_m_m_pilot_02
    {0x154FCF3F, 0x97F5FE8D},  // ig_paige -> a_f_y_hipster_02
    {0x43E1F3DE, 0x63588FB6},  // hei_prop_heist_binbag -> prop_cs_duffel_01
    {0xAD37DED0, 0x5293CC8D},  // hei_prop_hei_bio_panel -> prop_laptop_01a
    {0x81784F01, 0x4EBFC2E6},  // hei_prop_hei_keypad_01 -> prop_ld_keypad_01
    {0xF668491C, 0x4EBFC2E6},  // hei_prop_hei_securitypanel -> prop_ld_keypad_01
    {0x1016DFB7, 0x376C99F9},  // hei_prop_hei_cash_trolly_01 -> prop_cash_trolly
    {0x25853F1F, 0xB58259BD},  // hei_prop_hei_timetable -> prop_security_case_01
    {0x1F588A1A, 0x1F811CE1},  // hei_prop_hei_drug_pack_01a -> prop_drug_package
    {0xCAB94BE5, 0x27C67B62},  // hei_prop_cc_metalcover_01 -> prop_shuttering02
    {0xB61B0721, 0x2575D371},  // hei_prop_carrier_cargo_01a -> prop_air_cargo_04a
    {0x8C4D43C4, 0x8EAD91FC},  // hei_prop_carrier_docklight_01 -> prop_worklight_03b
    {0x6204EF38, 0x8EAD91FC},  // hei_prop_carrier_docklight_02 -> prop_worklight_03b
    {0xFB120943, 0xB131133A},  // hei_prop_heist_apecrate -> prop_box_wood04a
    {0x40E01BC1, 0x89F828EB},  // hei_prop_wall_alarm_on -> prop_fire_exting_1b
    {0x8E58F6AE, 0x89F828EB},  // hei_prop_bank_alarm_01 -> prop_fire_exting_1b
    {0x7CF20DB7, 0x52BCFBAC},  // hei_prop_hei_shack_door -> v_ilev_ss_door01
    {0x2DE41B51, 0x8F1B34FB},  // hei_prop_hei_cash_trolly_03 -> prop_pallettruck_01
    {0x1F319BE4, 0x09DDA7E0, true},  // prop_mb_sandblock_03_cr -> prop_mb_sandblock_02
    {0x65DCD413, 0x6D51EECB, true},  // prop_mb_sandblock_05_cr -> prop_mb_sandblock_04
    {0x3C5EBE3C, 0x6D51EECB, true},  // (name unknown) -> prop_mb_sandblock_04
    {0xEE80FD5A, 0x6D51EECB, true},  // (name unknown) -> prop_mb_sandblock_04
    {0x9D47AFF9, 0x683475EE, true},  // (name unknown) -> prop_bin_14a
    {0x3AA93E76, 0x4B444DBC, true},  // (name unknown) -> prop_cons_crate
    {0xCBAB5795, 0x51B12338, true},  // (name unknown) -> prop_watercrate_01
    {0xF676077C, 0x306BE0C4, true},  // prop_tyre_wall_02c -> prop_offroad_tyres02
    {0xF79A0AF4, 0x306BE0C4, true},  // prop_tyre_wall_03c -> prop_offroad_tyres02
    {0x8D4F9114, 0x9866A5DB},  // (name unknown, dprop) -> prop_barrel_01a
    {0xC25DE433, 0x9866A5DB},  // (name unknown, dprop) -> prop_barrel_01a
    {0x0694BE16, 0x4F97336B},  // hei_prop_hei_bankdoor_new -> v_ilev_j2_door
    {0xFC36768D, 0x7E6CAA3B},  // hei_prop_heist_sec_door -> v_ilev_gb_vauldr
    {0x89BA59F5, 0x2C634FBD, true},  // havok -> frogger
    {0x8FD54EBB, 0x843B73DE, true},  // trailersmall2 -> tractor2
    {0xB7D9F7F1, 0x04CE68AC, true},  // tampa3 -> dominator
    {0xFE141DA6, 0x84F42E51, true},  // halftrack -> mesa3
    {0x866BCE26, 0xD756460C, true},  // faction3 -> buccaneer
    {0x779B4F2D, 0x81634188, true},  // voodoo -> manana
    {0xAED64A63, 0xD7278283, true},  // chino2 -> emperor
};

// The models, weapons and pickups of a job file that are not there, replaced: every whole number of 7 to 10
// digits is looked up, since a model can stand anywhere in it.
std::string WithStandIns(std::string_view doc, bool packs) {
  std::string out;
  out.reserve(doc.size());
  size_t copied = 0;
  for (size_t at = 0; at < doc.size();) {
    if (!Digit(doc[at])) {
      ++at;
      continue;
    }
    const size_t start = at;
    while (at < doc.size() && Digit(doc[at])) ++at;
    if (at - start < 7 || at - start > 10 || (at < doc.size() && doc[at] == '.') || (start && doc[start - 1] == '.')) continue;
    const bool minus = start && doc[start - 1] == '-' && (start < 2 || (!Digit(doc[start - 2]) && doc[start - 2] != '.'));
    int64_t number = 0;
    for (size_t i = start; i < at; ++i) number = number * 10 + (doc[i] - '0');
    const uint32_t model = uint32_t(minus ? -number : number);
    for (const StandIn& s : kStandIns) {
      if (s.wanted != model || (packs && !s.later)) continue;
      out.append(doc.substr(copied, start - minus - copied)).append(std::to_string(int32_t(s.shown)));
      copied = at;
      break;
    }
  }
  return out.append(doc.substr(copied));
}

// What a job file may hold: the sizes of the arrays this title version loads them into. Files edited later
// for newer consoles go past them, and the title ends the script that reads such a file.
constexpr std::pair<std::string_view, int> kJobLimits[] = {{"prop", 50}, {"veh", 30}, {"weap", 40}, {"ene", 58}, {"obj", 20},
                                                           {"zone", 10}, {"usj", 10}, {"dhprop", 25}, {"cover", 5}, {"door", 15}};

bool FitLists(Json& node) {
  bool changed = false;
  for (size_t i = 0; i < node.items.size(); ++i) {
    Json& value = node.items[i];
    if (value.kind != Json::kObject) continue;
    for (const auto& [name, most] : kJobLimits) {
      Json* count = name == node.names[i] ? value.Find("no") : nullptr;
      if (count && count->Int().value_or(0) > most) *count = Json::Whole(most), changed = true;
    }
    changed |= FitLists(value);
  }
  return changed;
}

bool FitJob(Json& mission) {
  bool changed = false;
  Json* end = mission.Find("endcon");
  if (Json* messages = end ? end->Find("sms", Json::kList) : nullptr; messages && messages->items.size() > 1)
    messages->items.resize(1), changed = true;
  Json* gen = mission.Find("gen");
  if (Json* most = gen ? gen->Find("num") : nullptr; most && most->Int().value_or(0) > 16) *most = Json::Whole(16), changed = true;
  return FitLists(mission) || changed;
}

double Round3(double v) {
  char buffer[400];
  const auto end = std::to_chars(buffer, buffer + sizeof(buffer) - 1, v, std::chars_format::fixed, 3).ptr;
  *end = 0;
  return strtod_l(buffer, nullptr, nullptr);
}

// The yacht with rooms in it belongs to an add-on pack; the one of the story, at the same place, has only
// decks. What lies in a room is put beside what lies on deck. Never with the pack: the walls of the one would
// stand in the doors of the other.
bool WithoutRooms(Json& mission) {
  Json *gen = mission.Find("gen"), *obj = mission.Find("obj");
  if (!gen || !obj) return false;
  Json *parts = gen->Find("iplop"), *rooms = obj->Find("obint", Json::kList), *places = obj->Find("loc", Json::kList);
  Json *names = obj->Find("obrom", Json::kList), *count = obj->Find("no");
  if (!parts || !rooms || !places || !count) return false;
  const int64_t flags = parts->Int().value_or(0), things = count->Int().value_or(0);
  if (!(flags & 16) || flags & 4 || things < 0 || size_t(things) > rooms->items.size()) return false;
  std::vector<size_t> inside, outside;
  for (size_t i = 0; i < size_t(things); ++i) (rooms->items[i].Int() == -1 ? outside : inside).push_back(i);
  if (!outside.empty()) {
    if (!inside.empty() && (!names || names->items.size() < size_t(things))) return false;
    if (places->items.size() < size_t(things)) return false;
    for (size_t i = 0; i < size_t(things); ++i)
      for (const char* axis : {"x", "y", "z"})
        if (Json* v = places->items[i].Find(axis); !v || !v->Real()) return false;
    for (size_t n = 0; n < inside.size(); ++n) {
      Json& near = places->items[outside[n % outside.size()]];
      const int side = n < outside.size() ? 1 : -1;
      Json place{Json::kObject, {}, {}, {}};
      place.Set("x", Json::Number(Round3(*near.Find("x")->Real() + 1.43 * side)));
      place.Set("y", Json::Number(Round3(*near.Find("y")->Real() - 0.47 * side)));
      place.Set("z", *near.Find("z"));
      places->items[inside[n]] = std::move(place);
      rooms->items[inside[n]] = names->items[inside[n]] = Json::Whole(-1);
    }
  }
  *parts = Json::Whole(flags | 4);
  return true;
}

std::string JobFile(std::string doc, bool packs) {
  if (auto job = Json::Parse(doc)) {
    Json* mission = job->Find("mission", Json::kObject);
    const bool fitted = mission && FitJob(*mission), moved = mission && !packs && WithoutRooms(*mission);
    if (fitted || moved) {
      doc.clear();
      job->Write(doc, false);
    }
  }
  return WithStandIns(doc, packs);
}

// ---- files ------------------------------------------------------------------------------------------

// A file name of the game's: one step, inside the folder it is put in. Empty when it is none.
std::string SafeName(std::string_view name) {
  if (name.empty() || name == "." || name == ".." || name.size() > 200) return {};
  std::string out(name);
  for (char& c : out)
    if (!Letter(c) && !Digit(c) && c != '_' && c != '.' && c != '-') c = '_';
  return out;
}

bool IsFile(const fs::path& path) {
  std::error_code e;
  return fs::is_regular_file(path, e);
}

std::optional<std::string> ReadFile(const fs::path& path) {
  const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return std::nullopt;
  struct stat info {};
  std::string out;
  bool ok = ::fstat(fd, &info) == 0 && S_ISREG(info.st_mode);
  if (ok) out.resize(size_t(info.st_size));
  for (size_t at = 0; ok && at < out.size();) {
    const ssize_t n = ::read(fd, out.data() + at, out.size() - at);
    if (n > 0) at += size_t(n);
    else if (n == 0) out.resize(at);
    else if (errno != EINTR) ok = false;
  }
  ::close(fd);
  return ok ? std::optional(std::move(out)) : std::nullopt;
}

bool WriteFile(const fs::path& path, std::string_view data) {
  const std::string temporary = path.string() + ".tmp";
  const int fd = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  bool ok = fd >= 0;
  for (size_t at = 0; ok && at < data.size();) {
    const ssize_t n = ::write(fd, data.data() + at, data.size() - at);
    if (n > 0) at += size_t(n);
    else if (errno != EINTR) ok = false;
  }
  if (fd >= 0) ok &= ::fsync(fd) == 0, ok &= ::close(fd) == 0;
  if (ok && ::rename(temporary.c_str(), path.c_str()) == 0) return true;
  const int error = errno;
  if (fd >= 0) ::unlink(temporary.c_str());
  Warn("could not write " + path.string() + ": " + std::strerror(error));
  return false;
}

bool MakeFolder(const fs::path& path) {
  std::error_code e;
  fs::create_directories(path, e);
  return fs::is_directory(path, e);
}

// ---- the services -------------------------------------------------------------------------------------

struct Request {
  std::string method, path, host;  // the path without what follows '?'
  std::string body;
};

enum class Cover { kNone, kTicket, kSession };  // how an answer is encrypted
struct Reply {
  int status = 200;
  std::string body;
  Cover cover = Cover::kSession;
};
Reply Failed() { return {500, {}, Cover::kNone}; }

struct Stat {
  uint32_t name;
  enum Type : uint8_t { kLong = 0, kFloat = 3, kInt = 4, kOther = 0xFF } type;  // as they are sent
  int64_t value;  // a float: its bits
};

// Answers that never change and are made here.
struct Made {
  std::string_view name, inner, space = "http://services.ros.rockstargames.com/";
  int status = 1;
};
constexpr Made kMade[] = {
    {"GetMine", R"(<Memberships Count="0" MaxCount="0"></Memberships>)", "GetMine"},
    {"GetMembershipFor", R"(<Memberships Count="0" MaxCount="0"></Memberships>)", "GetMembershipFor"},
    {"GetPrimaryClans", R"(<Members Count="0" MaxCount="0"></Members>)", "GetPrimaryClans"},
    {"SetPlayerData", ""},
    {"SetBookmarked", ""},
    {"AwardAchievement", ""},
    {"GetSaveMigrationStatus", "<Result><InProgress>false</InProgress><TransactionId>-1</TransactionId></Result>", "GetSaveMigrationStatus"},
    {"GetAppInfo", R"(<Error Code="DoesNotExist"></Error>)", "http://services.ros.rockstargames.com/", 0},
    {"Query", R"(<Results Count="0"></Results>)", "Query"},
};
// And those that are files.
constexpr std::pair<std::string_view, const char*> kFiles[] = {
    {"GetInvites", "ClanInviteResponse.xml"},
    {"GetMetadataForClan", "ClanMetadataEnumResponse.xml"},
    {"GetLocationInfoFromIP", "RegionBucketLookUpResponse.xml"},
    {"GetPresenceServers", "GetPresenceServersResponse.xml"},
    {"GetAttributes", "GetAttributes.xml"},
    {"SetAttributes", "ServicesSuccess.xml"},
    {"ReplaceAttributes", "ServicesSuccess.xml"},
    {"MultiPostMessage", "ServicesSuccess.xml"},
    {"Subscribe", "ServicesSuccess.xml"},
    {"GetPasswordRequirements", "GetPasswordRequirements.xml"},
    {"CheckText", "CheckText.xml"},
    {"GetUnreadMessages", "InboxGetMessagesResponse.xml"},
    {"ReadStatsByGamer2", "ReadStatsResponse.xml"},
    {"ResetStats", "ServicesSuccess.xml"},
    {"SubmitRealTime", "OK.txt"},
    {"SubmitCompressed", "OK.txt"},
    {"GetPackValueUSDE", "CashValueUSDEResponse.xml"},
    {"Synchronize", "ServicesSuccess.xml"},
    {"GetMessages", "InboxGetMessagesResponse.xml"},
    {"CreateContent", "CreateContent.xml"},
};

constexpr std::string_view kMembers = "/cloud/11/cloudservices/members/";

class Services {
 public:
  explicit Services(const Options& options) : data_(options.data), packs_(options.packs) {
    // Restarted while the game runs: it won't ask for a ticket again. The one player there is, is it.
    std::error_code e;
    std::vector<std::string> known;
    for (const auto& entry : fs::directory_iterator(data_ / "members", e))
      if (entry.is_directory(e)) known.push_back(entry.path().filename().string());
    if (known.size() == 1) member_ = Member{known[0], "Player"};
  }

  Reply Answer(const Request& request) {
    if (request.method == "GET") return Get(request.path);
    const std::string_view name = std::string_view(request.path).substr(request.path.rfind('/') + 1);
    using Handler = Reply (Services::*)(const Request&);
    constexpr std::pair<std::string_view, Handler> kHandlers[] = {
        {"CreateTicketXbl2", &Services::CreateTicket},
        {"ReadStatsByGroups", &Services::ReadStats},
        {"WriteStats", &Services::WriteStats},
        {"QueryContent", &Services::QueryContent},
        {"ReadPlayersByRank", &Services::ReadRecord},
        {"ReadByPlayers", &Services::ReadRecord},
        {"SubmitUpdate", &Services::SubmitRecords},
        {"mpstats", &Services::SaveGame},
        {"mpchars", &Services::SavePicture},
    };
    for (const auto& [known, handler] : kHandlers)
      if (name == known) return (this->*handler)(request);
    for (const Made& made : kMade)
      if (name == made.name) return MadeReply(made.inner, made.space, made.status);
    for (const auto& [known, file] : kFiles)
      if (name == known) return FileReply(file);
    if (request.path.starts_with(kMembers)) return SaveCloudFiles(request);
    if (LogOn()) {
      Log("unknown request " + request.path);
      std::string file = SafeName(request.path.size() > 80 ? request.path.substr(request.path.size() - 80) : request.path);
      if (!file.empty() && MakeFolder(data_ / "unknown")) WriteFile(data_ / "unknown" / file, request.body);
    }
    return {404, {}, Cover::kNone};
  }

 private:
  struct Member {
    std::string id, name;  // the number of the profile, and what the player is called
  };

  static Reply MadeReply(std::string_view inner = {}, std::string_view space = "http://services.ros.rockstargames.com/", int status = 1) {
    std::string doc = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><Response xmlns:xsd=\"http://www.w3.org/2001/XMLSchema\" "
                      "xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" xmlns=\"";
    doc.append(space).append("\"><Status>").append(std::to_string(status)).append("</Status>").append(inner).append("</Response>");
    return {200, std::move(doc)};
  }
  Reply FileReply(const char* name, int status = 200) {
    auto file = ReadFile(data_ / name);
    return file ? Reply{status, std::move(*file)} : Failed();
  }
  Reply Missing() { return FileReply("DoesNotExist.xml", 404); }

  // The player's own folder, with the stats of a new player in it the first time.
  std::optional<fs::path> MemberFolder(std::string_view id) {
    std::string name;
    for (char c : id)
      if (Letter(c) || Digit(c)) name += c;
    if (name.empty()) name = "0";
    const fs::path folder = data_ / "members" / name.substr(0, 64);
    if (!MakeFolder(folder)) return std::nullopt;
    if (!IsFile(folder / "mpstats.json")) {
      const auto fresh = ReadFile(data_ / "mpstats.json");
      if (!fresh || !WriteFile(folder / "mpstats.json", *fresh)) return std::nullopt;
    }
    return folder;
  }
  std::optional<fs::path> PlayerFolder() { return MemberFolder(member_ ? member_->id : "0"); }

  // ---- sign-in

  Reply CreateTicket(const Request& request) {
    const auto text = Decrypt(request.body, false);
    if (!text) return Failed();
    auto form = Form(WithoutHash(*text));
    member_ = Member{form.contains("xuid") ? form["xuid"] : "0", form.contains("gamertag") ? form["gamertag"] : "Player"};
    auto doc = MemberFolder(member_->id) ? ReadFile(data_ / "CreateTicketResponse.xml") : std::nullopt;
    if (!doc) return Failed();
    std::random_device random;
    std::string ticket;
    for (int i = 0; i < 15; ++i) PutBE(ticket, random(), 4);
    SetXml(*doc, "PosixTime", std::to_string(std::time(nullptr)));
    SetXml(*doc, "PlayerAccountId", "1");
    SetXml(*doc, "SessionId", std::to_string((uint64_t(random()) << 32 | random()) >> 2));
    SetXml(*doc, "SessionTicket", Base64(ticket));
    SetXml(*doc, "RockstarId", "1");
    SetXml(*doc, "Age", "21");
    SetXml(*doc, "Nickname", Escaped(member_->name));
    return {200, std::move(*doc), Cover::kTicket};
  }

  // ---- the player's stats

  // Kept in memory: the file has 25,000 of them.
  std::vector<Stat>* Stats() {
    const auto folder = PlayerFolder();
    if (!folder) return nullptr;
    if (*folder == stats_folder_) return &stats_;
    const auto file = ReadFile(*folder / "mpstats.json");
    auto list = file ? Json::Parse(*file) : std::nullopt;
    if (!list || list->kind != Json::kList) return nullptr;
    stats_.clear(), stats_index_.clear();
    for (Json& entry : list->items) {
      const Json *name = entry.Find("HashKey", Json::kText), *type = entry.Find("Type", Json::kText), *value = entry.Find("Value");
      if (!name || !type || !value) return nullptr;
      const auto kind = type->text == "int64" ? Stat::kLong : type->text == "int32" ? Stat::kInt : type->text == "float" ? Stat::kFloat : Stat::kOther;
      const uint32_t hash = uint32_t(std::strtoul(name->text.c_str(), nullptr, 16));
      stats_index_[hash] = stats_.size();
      stats_.push_back({hash, kind, value->Int().value_or(0)});
    }
    stats_folder_ = *folder;
    return &stats_;
  }

  bool SaveStats() {
    std::string out = "[";
    out.reserve(stats_.size() * 72 + 8);
    char line[128];
    for (size_t i = 0; i < stats_.size(); ++i) {
      const Stat& s = stats_[i];
      const char* type = s.type == Stat::kLong ? "int64" : s.type == Stat::kInt ? "int32" : s.type == Stat::kFloat ? "float" : "other";
      std::snprintf(line, sizeof(line), "%s\n {\n  \"HashKey\": \"%08X\",\n  \"Type\": \"%s\",\n  \"Value\": %lld\n }", i ? "," : "", s.name, type,
                    static_cast<long long>(s.value));
      out += line;
    }
    out += stats_.empty() ? "]" : "\n]";
    return WriteFile(stats_folder_ / "mpstats.json", out);
  }

  Reply ReadStats(const Request&) {
    const auto* stats = Stats();
    auto doc = stats ? ReadFile(data_ / "ReadStatsByGroupsResponse.xml") : std::nullopt;
    if (!doc) return Failed();
    std::string out;
    out.reserve(stats->size() * 13);
    for (const Stat& s : *stats) {
      PutBE(out, s.name, 4), out += char(s.type);
      // When the saves were written, as the stats remember it. A save that is older than that (the game
      // was closed between the two) would be refused, and with it the way in; here is only one copy of
      // everything, so it is never out of date.
      if (s.type == Stat::kLong) PutBE(out, uint64_t(s.value > 1300000000 && s.value < 4000000000 ? 1 : s.value), 8);
      else if (s.type != Stat::kOther) PutBE(out, uint32_t(s.value), 4);
    }
    SetXml(*doc, "Values", Base64(out));
    return {200, std::move(*doc)};
  }

  // The new values in a deflated list, after 6 bytes: the name, then 8 bytes or 4. How many there were.
  int TakeStats(std::string_view blob) {
    std::optional<std::string> list;
    for (const auto& [skip, zlib] : {std::pair(1, false), {0, true}, {2, false}, {0, false}}) {
      const std::string_view from = blob.substr(std::min(blob.size(), size_t(skip)));
      if ((list = zlib ? Inflate::Zlib(from) : Inflate::Raw(from))) break;
    }
    auto* stats = list ? Stats() : nullptr;
    if (!stats) {
      Warn("the game's stats could not be read");
      return 0;
    }
    std::vector<std::pair<size_t, int64_t>> values;
    for (size_t at = 6; at + 4 <= list->size();) {
      const auto known = stats_index_.find(uint32_t(GetBE(*list, at, 4)));
      at += 4;
      if (known == stats_index_.end()) continue;
      const int size = (*stats)[known->second].type == Stat::kLong ? 8 : 4;
      if (at + size_t(size) > list->size()) return 0;  // cut off: nothing of it counts
      const uint64_t v = GetBE(*list, at, size);
      values.emplace_back(known->second, size == 8 ? int64_t(v) : int32_t(uint32_t(v)));
      at += size_t(size);
    }
    bool changed = false;
    for (const auto& [index, value] : values) changed |= std::exchange((*stats)[index].value, value) != value;
    if (changed && !SaveStats()) {
      stats_folder_.clear();  // what is on the disk counts
      return 0;
    }
    return int(values.size());
  }

  Reply WriteStats(const Request& request) {
    const auto text = Decrypt(request.body, true);
    if (!text) return Failed();
    const size_t at = text->find("data=");
    const int count = at == std::string::npos ? 0 : TakeStats(std::string_view(*text).substr(at + 5));
    auto doc = ReadFile(data_ / "WriteStatsResponse.xml");
    if (!doc) return Failed();
    SetXml(*doc, "NumWritten", std::to_string(count));
    return {200, std::move(*doc)};
  }

  // ---- files the game sends

  // Each file of a multipart body, into the folder.
  Reply SaveFiles(const Request& request, const std::optional<fs::path>& folder) {
    const auto text = Decrypt(request.body, true);
    if (!text || !folder || !MakeFolder(*folder)) return Failed();
    const std::string_view all = *text;
    const size_t line = all.find_first_of("\r\n");
    if (all.starts_with("--") && line != std::string_view::npos && line > 2 && all.substr(line, 2) == "\r\n") {
      const std::string_view boundary = all.substr(0, line);
      for (size_t at = line; at != std::string_view::npos;) {
        const size_t next = all.find(boundary, at);
        std::string_view part = all.substr(at, next == std::string_view::npos ? next : next - at);
        at = next == std::string_view::npos ? next : next + boundary.size();
        if (part.starts_with("--")) break;
        const size_t split = part.find("\r\n\r\n");
        const std::string_view head = part.substr(0, split);
        constexpr std::string_view kName = "filename=\"";
        const size_t from = head.find(kName), to = from == std::string_view::npos ? from : head.find('"', from + kName.size());
        if (to == std::string_view::npos || to == from + kName.size()) continue;
        std::string_view name = head.substr(from + kName.size(), to - from - kName.size());
        name.remove_prefix(name.rfind('/') + 1);
        std::string_view content = split == std::string_view::npos ? std::string_view() : part.substr(split + 4);
        if (content.ends_with("\r\n")) content.remove_suffix(2);
        const std::string file = SafeName(name);
        if (file.empty() || !WriteFile(*folder / file, content)) return Failed();
        if (*folder == stats_folder_) stats_folder_.clear();  // it may have been the stats
        if (LogOn()) Log("saved " + (*folder / file).string() + ", " + std::to_string(content.size()) + " bytes");
      }
    }
    return FileReply("ServicesSuccess.xml");
  }
  Reply SaveGame(const Request& request) { return SaveFiles(request, PlayerFolder()); }
  Reply SavePicture(const Request& request) {
    auto folder = PlayerFolder();
    if (folder) *folder /= "mpchars";
    return SaveFiles(request, folder);
  }

  // A player's other files are below cloudfiles, by the rest of the address (<platform>/<id>/<path>).
  fs::path CloudPath(std::string_view path) {
    fs::path out = data_ / "cloudfiles";
    for (std::string_view rest = path.substr(kMembers.size()); !rest.empty();) {
      const size_t end = std::min(rest.find('/'), rest.size());
      if (const std::string name = SafeName(rest.substr(0, end)); !name.empty()) out /= name;
      rest.remove_prefix(std::min(end + 1, rest.size()));
    }
    return out;
  }
  Reply SaveCloudFiles(const Request& request) { return SaveFiles(request, CloudPath(request.path)); }

  // ---- the list of jobs

  Reply QueryContent(const Request& request) {
    const auto text = Decrypt(request.body, true);
    if (!text) return Failed();
    auto form = Form(WithoutHash(*text));
    const std::string &query = form["queryName"], &asked = form["queryParams"];
    if (LogOn()) Log("content " + form["contentType"] + " " + query + " " + asked.substr(0, 200));
    if (form["contentType"] == "gta5mission") {
      if (query == "GetContentByCategory") return FileReply(asked.find("verif") != std::string::npos ? "Missions2.xml" : "Missions1.xml");
      if (query == "GetLatestVersionByContentId" || query == "GetContentByContentId") return JobsById(asked);
    }
    if (form["contentType"] == "gta5playlist") return Playlists(query, asked);
    return FileReply("NoContent.xml");
  }

  // Jobs one after another. All rows of the list for Rockstar's own, else those that are asked for by their ids.
  Reply Playlists(std::string_view query, std::string_view asked) {
    constexpr std::string_view kRow = "<r c=\"", kRootEnd = "</Result>";
    constexpr size_t kId = 22;
    const auto file = ReadFile(data_ / "Playlists.xml");
    const std::string_view text = file ? std::string_view(*file) : std::string_view();
    const bool all = query == "GetContentByCategory";
    std::string rows;
    int count = 0;
    for (size_t start = text.find(kRow); start != std::string_view::npos;) {
      const size_t next = text.find(kRow, start + kRow.size()), end = next != std::string_view::npos ? next : text.find(kRootEnd, start);
      if (end == std::string_view::npos) break;
      const std::string_view id = text.substr(start + kRow.size(), kId);
      if (all ? asked.find("rstar") != std::string_view::npos && asked.find("rstarcan") == std::string_view::npos : asked.find(id) != std::string_view::npos)
        rows += text.substr(start, end - start), ++count;
      start = next;
    }
    const std::string many = std::to_string(count);
    return MadeReply("<Result Count=\"" + many + "\" Total=\"" + many + "\" Hash=\"0\">" + rows + "</Result>", "QueryContent");
  }

  // Every row of the two lists by its id, and by the id of the job it is a version of. A list that is not
  // there fails once; after that its jobs are just not found.
  bool ReadJobs() {
    if (std::exchange(jobs_read_, true)) return true;
    for (int list = 0; list < 2; ++list) {
      auto file = ReadFile(data_ / (list ? "Missions2.xml" : "Missions1.xml"));
      if (!file) return false;
      job_text_[list] = std::move(*file);
      const std::string_view text = job_text_[list];
      constexpr std::string_view kRow = "<r c=\"", kRowEnd = "</r>", kRoot = "rci=\"";
      for (size_t start = 0; (start = text.find(kRow, start)) != std::string_view::npos;) {
        const size_t id = start + kRow.size(), id_end = text.find('"', id);
        if (id_end == std::string_view::npos) break;
        if (id_end == id || text.substr(id_end, 2) != "\">") {
          ++start;
          continue;
        }
        size_t end = id_end;
        for (;;) {  // to the </r> that another row or the end of the list follows
          if ((end = text.find(kRowEnd, end)) == std::string_view::npos) break;
          end += kRowEnd.size();
          while (end < text.size() && std::isspace(uint8_t(text[end]))) ++end;
          if (text.substr(end).starts_with("<r c=") || text.substr(end).starts_with("</Result>")) break;
        }
        if (end == std::string_view::npos) break;
        const std::string_view row = text.substr(start, end - start);
        jobs_[text.substr(id, id_end - id)] = row;
        if (const size_t root = row.find(kRoot); root != std::string_view::npos) {
          const size_t from = root + kRoot.size(), to = row.find('"', from);
          if (to != std::string_view::npos && to > from) jobs_.try_emplace(row.substr(from, to - from), row);
        }
        start = end;
      }
    }
    return true;
  }

  Reply JobsById(std::string_view asked) {
    if (!ReadJobs()) return Failed();
    std::vector<std::string_view> ids;
    for (size_t at = 0; at < asked.size();) {
      size_t end = at;
      while (end < asked.size() && end < at + 22 && (Letter(asked[end]) || Digit(asked[end]) || asked[end] == '_' || asked[end] == '-')) ++end;
      const std::string_view id = asked.substr(at, end - at);
      if (id.size() == 22 && std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
      at = std::max(end, at + 1);
    }
    std::string rows;
    int found = 0;
    for (const auto id : ids)
      if (const auto job = jobs_.find(id); job != jobs_.end()) rows += job->second, ++found;
      else if (LogOn()) Log("no job " + std::string(id));
    const std::string count = std::to_string(found);
    return MadeReply("<Result Count=\"" + count + "\" Total=\"" + count + "\" Hash=\"0\">" + rows + "</Result>", "QueryContent");
  }

  // ---- records: one player, so the player's own best is also the record

  std::optional<Json> Records(fs::path& file) {
    const auto folder = member_ ? PlayerFolder() : std::nullopt;
    if (!folder) return std::nullopt;
    file = *folder / "leaderboards.json";
    if (!IsFile(file)) return Json{Json::kObject, {}, {}, {}};
    const auto text = ReadFile(file);
    return text ? Json::Parse(*text) : std::nullopt;
  }

  // updates = "L=815,C=,G=Mission:<id>,131=-48296,2=48296,..." (one L= section for each board).
  Reply SubmitRecords(const Request& request) {
    fs::path file;
    const auto text = Decrypt(request.body, true);
    auto boards = Records(file);
    if (!text || !boards) return Failed();
    const std::string updates = Form(WithoutHash(*text))["updates"];
    const auto digits = [](std::string_view in, size_t at) {
      const size_t from = at;
      while (at < in.size() && Digit(in[at])) ++at;
      return at - from;
    };
    for (size_t start = updates.find("L="); start != std::string::npos;) {
      const size_t next = updates.find("L=", start + 2);
      const std::string_view part = std::string_view(updates).substr(start, next == std::string::npos ? next : next - start);
      start = next;
      const size_t board = digits(part, 2);
      if (!board) continue;
      std::string group;
      for (size_t at = 0; (at = part.find("G=", at)) != std::string_view::npos;) {
        const size_t colon = part.find_first_of(":,", at + 2);
        if (colon == std::string_view::npos || part[colon] != ':' || colon == at + 2) {
          ++at;
          continue;
        }
        const size_t end = std::min(part.find(',', colon), part.size());
        if (!group.empty()) group += ',';
        group.append(part.substr(at + 2, colon - at - 2)).append("=").append(part.substr(colon + 1, end - colon - 1));
        at = end;
      }
      Json columns{Json::kObject, {}, {}, {}};
      for (size_t at = 0; (at = part.find(',', at)) != std::string_view::npos;) {
        const size_t name = ++at, name_size = digits(part, name), value = name + name_size + 1;
        if (!name_size || value > part.size() || part[value - 1] != '=') continue;
        const size_t minus = value < part.size() && part[value] == '-', value_size = digits(part, value + minus);
        if (!value_size) continue;
        std::string_view number = part.substr(value + minus, value_size);
        while (number.size() > 1 && number[0] == '0') number.remove_prefix(1);
        columns.Set(std::string(part.substr(name, name_size)),
                    Json{Json::kWhole, (minus && number != "0" ? "-" : "") + std::string(number), {}, {}});
        at = value + minus + value_size;
      }
      boards->Need(std::string(part.substr(2, board)), Json::kObject).Need(group, Json::kList).items.push_back(std::move(columns));
    }
    std::string out;
    boards->Write(out, true);
    return WriteFile(file, out) ? MadeReply() : Failed();
  }

  // The player's best on a race board (column 131: the time, negative); any other board is empty.
  Reply ReadRecord(const Request& request) {
    fs::path file;
    const auto text = Decrypt(request.body, true);
    auto boards = Records(file);
    if (!text || !boards) return Failed();
    auto form = Form(WithoutHash(*text));
    const std::string& group = form["categoryIdentifiers"];
    Json* board = boards->Find(form["leaderboardId"], Json::kObject);
    int64_t best = 0;
    if (Json* tries = board && !group.empty() ? board->Find(group, Json::kList) : nullptr)
      for (Json& columns : tries->items)
        if (Json* time = columns.Find("131"))
          if (const int64_t v = time->Int().value_or(0); v < 0 && (!best || v > best)) best = v;
    if (!best) return MadeReply(R"(<Results count="0" total="0"></Results>)", "ReadLeaderboard");
    char id[24];
    std::snprintf(id, sizeof(id), "%llX", std::strtoull(member_->id.c_str(), nullptr, 10));
    size_t end = 0;
    for (int i = 0; i < 15 && end < member_->name.size(); ++i) NextUtf8(member_->name, end);
    return MadeReply("<Results count=\"1\" total=\"1\"><Row r=\"1\" v=\"" + std::to_string(best) + "\" ph=\"XBL " + id + "\" pn=" +
                         Quoted(member_->name.substr(0, end)) + " group=" + Quoted(group) + "></Row></Results>",
                     "ReadLeaderboard");
  }

  // ---- files the game asks for

  Reply Get(std::string_view path) {
    std::vector<std::string_view> steps;
    for (size_t at = 1; at <= path.size();) {
      const size_t end = std::min(path.find('/', at), path.size());
      steps.push_back(path.substr(at, end - at));
      at = end + 1;
    }
    const auto is = [&](size_t from, std::initializer_list<std::string_view> names) {
      for (std::string_view name : names)
        if (from >= steps.size() || !Same(steps[from++], name)) return false;
      return true;
    };
    const auto word = [](std::string_view text, std::string_view also) {
      return !text.empty() && std::all_of(text.begin(), text.end(), [&](char c) { return Letter(c) || also.find(c) != also.npos; });
    };
    constexpr std::string_view kFileName = "0123456789_.";
    const std::string name = steps.empty() ? std::string() : SafeName(steps.back());
    if (name.empty() || name != steps.back()) return {404, {}, Cover::kNone};
    const bool member = is(0, {"cloud", "11", "cloudservices", "members"}) && steps.size() == 10 && word(steps[4], "") && !steps[5].empty();
    // A save, or a picture of a character.
    const bool save = member && is(6, {"GTA5", "saves", "mpstats"}) && word(name, kFileName);
    if (save || (member && is(6, {"share", "gta5", "mpchars"}) && name.size() == 5 && Digit(name[0]) && Same(name.substr(1), ".dds"))) {
      const auto folder = MemberFolder(steps[5]);
      if (!folder) return Failed();
      const fs::path file = save ? *folder / name : *folder / "mpchars" / name;
      return IsFile(file) ? FileAt(file) : Missing();
    }
    // A job, or its picture.
    if (is(0, {"cloud", "11", "cloudservices", "ugc", "gta5mission"}) && steps.size() == 7 && word(name, kFileName)) {
      const std::string job = SafeName(steps[5]);
      const bool file = name.ends_with(".json");
      if (auto doc = job.empty() ? std::nullopt : ReadFile(data_ / "missions" / job / name))
        return {200, file ? JobFile(std::move(*doc), packs_) : std::move(*doc)};
      // A picture has a stand-in; a job file does not (an empty one would start an empty job).
      return name.ends_with(".jpg") && IsFile(data_ / name) ? FileAt(data_ / name) : Missing();
    }
    if (path.starts_with(kMembers)) {
      // The files of the phone app that went with the game (GTA5/dog, GTA5/car) are kept but not handed
      // back: the title crashed reading its own upload, and "not there" is what it gets with no app linked.
      const fs::path file = CloudPath(path);
      return path.find("/GTA5/") == path.npos && IsFile(file) ? FileAt(file) : Missing();
    }
    if (name != "mpstats.json" && IsFile(data_ / name)) return FileAt(data_ / name);
    return {404, {}, Cover::kNone};
  }
  static Reply FileAt(const fs::path& path) {
    auto file = ReadFile(path);
    return file ? Reply{200, std::move(*file)} : Failed();
  }

  const fs::path data_;
  const bool packs_;
  std::optional<Member> member_;
  fs::path stats_folder_;  // whose stats are in memory
  std::vector<Stat> stats_;
  std::unordered_map<uint32_t, size_t> stats_index_;
  bool jobs_read_ = false;
  std::string job_text_[2];
  std::unordered_map<std::string_view, std::string_view> jobs_;  // parts of job_text_
};

// ---- HTTP -------------------------------------------------------------------------------------------

constexpr size_t kMostHead = 64u << 10, kMostBody = 64u << 20, kMostConnections = 64;

struct Connection {
  int fd;
  std::string in, out;
  size_t sent = 0, need = 0;  // `need`: no use looking at `in` before it has this much
  bool close = false, told_to_send = false;
};

const char* Reason(int status) {
  return status == 200 ? "OK" : status == 400 ? "Bad Request" : status == 404 ? "Not Found" : status == 501 ? "Not Implemented" : "Internal Server Error";
}

void Send(Connection& c, const Request& request, const Reply& reply) {
  std::string_view type = "text/xml; charset=utf-8";
  if (request.method == "GET") {
    const size_t dot = request.path.rfind('.');
    const std::string_view end = dot == std::string::npos ? std::string_view() : std::string_view(request.path).substr(dot + 1);
    if (!Same(end, "xml")) type = Same(end, "json") ? "application/json" : "application/octet-stream";
  }
  const bool cover = reply.cover != Cover::kNone && (request.method != "GET" || !reply.body.empty());
  const std::string body = cover ? Encrypt(reply.body, reply.cover == Cover::kSession) : reply.body;
  char date[64];
  const std::time_t now = std::time(nullptr);
  std::tm utc{};
  gmtime_r(&now, &utc);
  strftime_l(date, sizeof(date), "%a, %d %b %Y %H:%M:%S GMT", &utc, nullptr);
  c.out.append("HTTP/1.1 ").append(std::to_string(reply.status)).append(" ").append(Reason(reply.status));
  c.out.append("\r\nServer: V-Metal\r\nDate: ").append(date).append("\r\nContent-Type: ").append(type);
  c.out.append("\r\nContent-Length: ").append(std::to_string(body.size())).append("\r\n\r\n").append(body);
  if (LogOn()) Log(request.method + " " + request.host + request.path + " (" + std::to_string(request.body.size()) + " B) -> " +
                   std::to_string(reply.status) + " (" + std::to_string(reply.body.size()) + " B)");
}

// The address without host, question and parameters.
std::string PathOf(std::string_view target) {
  if (const size_t scheme = target.find("://"); !target.starts_with('/') && scheme != std::string_view::npos) {
    const size_t slash = target.find('/', scheme + 3);
    target = slash == std::string_view::npos ? std::string_view() : target.substr(slash);
  }
  target = target.substr(0, target.find_first_of("?#"));
  while (target.starts_with("//")) target.remove_prefix(1);
  if (const size_t semicolon = target.find(';', target.rfind('/') + 1); semicolon != std::string_view::npos) target = target.substr(0, semicolon);
  return std::string(target);
}

// A chunked body from `at` on. The size of what it takes up; 0 = more is to come, -1 = it is none.
ssize_t Chunks(std::string_view in, size_t at, std::string& body) {
  const size_t start = at;
  for (;;) {
    const size_t line = in.find("\r\n", at);
    if (line == std::string_view::npos) return in.size() - at > 1024 ? -1 : 0;
    size_t size = 0;
    const auto [end, error] = std::from_chars(in.data() + at, in.data() + line, size, 16);
    if (error != std::errc() || size > kMostBody || body.size() + size > kMostBody) return -1;
    at = line + 2;
    if (!size) {  // lines may follow, an empty one is the end
      const size_t last = in.substr(at, 2) == "\r\n" ? at : in.find("\r\n\r\n", at);
      return last == std::string_view::npos || in.size() < at + 2 ? 0 : ssize_t(last + (last == at ? 2 : 4) - start);
    }
    if (in.size() < at + size + 2) return 0;
    body.append(in.substr(at, size));
    at += size + 2;
  }
}

// Answers the next request when all of it is there.
bool Next(Connection& c, Services& services) {
  if (c.close || c.in.size() < std::max<size_t>(c.need, 1)) return false;
  const std::string_view in = c.in;
  const auto refuse = [&](int status) {
    c.in.clear(), c.close = true;
    Send(c, {}, {status, {}, Cover::kNone});
    return true;
  };
  const size_t head_end = in.find("\r\n\r\n");
  if (head_end == std::string_view::npos) return in.size() > kMostHead ? refuse(400) : false;
  std::string_view head = in.substr(0, head_end);
  const size_t body = head_end + 4;
  const std::string_view first = head.substr(0, head.find("\r\n"));
  const size_t a = first.find(' '), b = first.rfind(' ');
  if (a == std::string_view::npos || a == b) return refuse(400);
  Request request;
  request.method = first.substr(0, a);
  request.path = PathOf(first.substr(a + 1, b - a - 1));
  bool keep = first.substr(b + 1) != "HTTP/1.0", chunked = false, asks = false;
  size_t size = 0;
  for (size_t at = first.size(); at < head.size();) {
    at += 2;
    const size_t end = std::min(head.find("\r\n", at), head.size());
    const std::string_view line = head.substr(at, end - at);
    at = end;
    const size_t colon = line.find(':');
    if (colon == std::string_view::npos) continue;
    const std::string_view name = line.substr(0, colon);
    std::string_view value = line.substr(colon + 1);
    while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.remove_prefix(1);
    while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) value.remove_suffix(1);
    if (Same(name, "Content-Length")) {
      const auto [stop, error] = std::from_chars(value.data(), value.data() + value.size(), size);
      if (error != std::errc() || stop != value.data() + value.size() || size > kMostBody) return refuse(400);
    } else if (Same(name, "Connection")) {
      keep = Same(value, "close") ? false : Same(value, "keep-alive") ? true : keep;
    } else if (Same(name, "Transfer-Encoding")) {
      chunked = Same(value, "chunked");
    } else if (Same(name, "Expect")) {
      asks = Same(value, "100-continue");
    } else if (Same(name, "Host")) {
      request.host = value;
    }
  }
  size_t used = size;
  if (chunked) {
    const ssize_t taken = Chunks(in, body, request.body);
    if (taken < 0 || in.size() > 2 * kMostBody) return refuse(400);
    used = size_t(taken);
  }
  if (chunked ? !used : in.size() < body + size) {
    c.need = chunked ? 0 : body + size;
    if (asks && !std::exchange(c.told_to_send, true)) c.out += "HTTP/1.1 100 Continue\r\n\r\n";
    return false;
  }
  if (!chunked) request.body = in.substr(body, size);
  if (request.method != "GET" && request.method != "POST") return refuse(501);
  c.in.erase(0, body + used);
  c.need = 0, c.told_to_send = false, c.close = !keep;
  Send(c, request, services.Answer(request));
  return true;
}

int Listen(uint16_t port) {
  const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return -1;
  const int one = 1;
  ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(port);
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (::fcntl(fd, F_SETFL, O_NONBLOCK) == 0 && ::fcntl(fd, F_SETFD, FD_CLOEXEC) == 0 &&
      ::bind(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 && ::listen(fd, 64) == 0)
    return fd;
  const int error = errno;
  ::close(fd);
  errno = error;
  return -1;
}

uint16_t PortOf(int fd) {
  sockaddr_in address{};
  socklen_t size = sizeof(address);
  return ::getsockname(fd, reinterpret_cast<sockaddr*>(&address), &size) == 0 ? ntohs(address.sin_port) : 0;
}

class Server {
 public:
  Server(const Options& options, int listener) : services_(options), listener_(listener), port_(PortOf(listener)) {
    if (::pipe(wake_) == 0) {
      for (int fd : wake_) ::fcntl(fd, F_SETFD, FD_CLOEXEC);
      thread_ = std::thread([this] { Run(); });
    }
  }
  ~Server() {
    if (thread_.joinable()) {
      while (::write(wake_[1], "", 1) < 0 && errno == EINTR) {}
      thread_.join();
    }
    for (int fd : {wake_[0], wake_[1], listener_})
      if (fd >= 0) ::close(fd);
  }
  uint16_t port() const { return thread_.joinable() ? port_ : 0; }

 private:
  void Run() {
#ifdef __APPLE__
    pthread_setname_np("Online server");
    pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);  // the game comes first
#endif
    std::vector<Connection> open;
    std::vector<pollfd> polls;
    std::string buffer(64 << 10, 0);
    for (;;) {
      polls.assign({{wake_[0], POLLIN, 0}, {listener_, POLLIN, 0}});
      for (const Connection& c : open) polls.push_back({c.fd, short(c.out.empty() ? POLLIN : POLLOUT), 0});
      // Without a listener (below) it tries again after a moment.
      if (::poll(polls.data(), nfds_t(polls.size()), listener_ < 0 ? 250 : -1) < 0 && errno != EINTR) break;
      if (polls[0].revents) break;
      for (size_t i = 0; i < open.size(); ++i)
        if (polls[i + 2].revents && !Serve(open[i], polls[i + 2].revents, buffer)) ::close(std::exchange(open[i].fd, -1));
      std::erase_if(open, [](const Connection& c) { return c.fd < 0; });
      if (listener_ < 0 || polls[1].revents) Accept(open, polls[1].revents);
    }
    for (const Connection& c : open) ::close(c.fd);
  }

  void Accept(std::vector<Connection>& open, short events) {
    bool dead = listener_ < 0 || events & (POLLERR | POLLHUP | POLLNVAL);
    while (!dead) {
      const int fd = ::accept(listener_, nullptr, nullptr);
      if (fd < 0) {
        dead = errno == EBADF || errno == EINVAL || errno == ENOTCONN || errno == ENOTSOCK;
        break;
      }
      const int one = 1;
#ifdef SO_NOSIGPIPE
      ::setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
      ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
      ::fcntl(fd, F_SETFL, O_NONBLOCK);
      ::fcntl(fd, F_SETFD, FD_CLOEXEC);
      if (open.size() >= kMostConnections) {  // the one that has been quiet the longest makes room
        ::close(open.front().fd);
        open.erase(open.begin());
      }
      open.push_back({fd, {}, {}});
    }
    if (!dead) return;
    // iOS takes the sockets of an app that sleeps; the game knows only this port, so it is opened again.
    if (listener_ >= 0) ::close(listener_);
    if ((listener_ = Listen(port_)) >= 0) Warn("listening again");
  }

  // Reads, answers and sends what it can without waiting. False when the connection is over.
  bool Serve(Connection& c, short events, std::string& buffer) {
    if (events & POLLNVAL) return false;
    if (c.out.empty()) {
      const ssize_t n = ::recv(c.fd, buffer.data(), buffer.size(), 0);
      if (n < 0) return errno == EAGAIN || errno == EINTR;
      if (n == 0) return false;
      c.in.append(buffer, 0, size_t(n));
    }
    for (;;) {
      while (c.out.empty() && Next(c, services_)) {}
      if (c.out.empty()) return true;
      while (c.sent < c.out.size()) {
        const ssize_t n = ::send(c.fd, c.out.data() + c.sent, c.out.size() - c.sent, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return errno == EAGAIN;
        c.sent += size_t(n);
      }
      c.out.clear(), c.sent = 0;
      if (c.close) return false;
    }
  }

  Services services_;
  int listener_;
  const uint16_t port_;
  int wake_[2] = {-1, -1};
  std::thread thread_;
};

std::unique_ptr<Server> g_server;

}  // namespace

uint16_t Start(const Options& options) {
  Stop();
  if (options.data.empty() || !MakeFolder(options.data)) {
    Warn("no folder for its data: \"" + options.data.string() + "\"");
    return 0;
  }
  if (!ReadKeys(options.secret)) {
    Warn("the game's keys are not where they should be: another version of the game");
    return 0;
  }
  const int listener = Listen(options.port);
  if (listener < 0) {
    Warn("cannot listen on port " + std::to_string(options.port) + ": " + std::strerror(errno));
    return 0;
  }
  g_server = std::make_unique<Server>(options, listener);
  const uint16_t port = g_server->port();
  if (!port) g_server.reset();
  return port;
}

void Stop() { g_server.reset(); }

}  // namespace gtav::online::server
