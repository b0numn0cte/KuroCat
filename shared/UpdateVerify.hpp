// UpdateVerify.hpp — integrity checks for the in-app self-updater (Windows & Linux ports).
//
// Trust model
// -----------
// * The ONLY source of truth for "which bytes are a real KuroCat release" is the GitHub Release
//   of chanke17/KuroCat. Every release asset there carries a SHA-256 digest computed by GitHub
//   ("digest": "sha256:<hex>") in the REST API response of /repos/chanke17/KuroCat/releases/latest.
// * The binary itself may be fetched from the kurocat.cc mirror (faster in mainland China) or
//   GitHub, but it is only installed when its SHA-256 matches the digest GitHub reported.
// * If the digest cannot be obtained (GitHub API unreachable, old release without digests), the
//   app may still TELL the user a new version exists, but it never installs anything by itself —
//   it only opens the download page.
//
// The macOS port implements the same rules in Swift (Sources/AppDelegate.swift) with CryptoKit.
// Header-only, no dependencies, C++17.
#pragma once

#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace kuro_update {

constexpr const char* GITHUB_OWNER_REPO = "chanke17/KuroCat";
constexpr const char* GITHUB_API_HOST = "api.github.com";
constexpr const char* GITHUB_API_LATEST_PATH = "/repos/chanke17/KuroCat/releases/latest";
constexpr const char* GITHUB_HOST = "github.com";
constexpr const char* GITHUB_RELEASES_PAGE = "https://github.com/chanke17/KuroCat/releases/latest";
constexpr const char* MIRROR_HOST = "kurocat.cc";
constexpr const char* MIRROR_MANIFEST_PATH = "/download/download-manifest.json";
constexpr const char* MIRROR_PAGE_URL = "https://kurocat.cc/download/";

// MARK: - SHA-256 (FIPS 180-4)

class Sha256 {
public:
    Sha256() { reset(); }

    void reset() {
        static const uint32_t init[8] = {
            0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
            0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
        };
        std::memcpy(h_, init, sizeof(h_));
        bufLen_ = 0;
        totalLen_ = 0;
    }

    void update(const void* data, size_t len) {
        const uint8_t* p = static_cast<const uint8_t*>(data);
        totalLen_ += len;
        while (len > 0) {
            size_t take = 64 - bufLen_;
            if (take > len) take = len;
            std::memcpy(buf_ + bufLen_, p, take);
            bufLen_ += take;
            p += take;
            len -= take;
            if (bufLen_ == 64) {
                block(buf_);
                bufLen_ = 0;
            }
        }
    }

    std::array<uint8_t, 32> finish() {
        uint64_t bitLen = totalLen_ * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        uint8_t zero = 0;
        while (bufLen_ != 56) update(&zero, 1);
        uint8_t lenBytes[8];
        for (int i = 0; i < 8; ++i) lenBytes[i] = static_cast<uint8_t>(bitLen >> (56 - 8 * i));
        update(lenBytes, 8);
        std::array<uint8_t, 32> out{};
        for (int i = 0; i < 8; ++i) {
            out[i * 4 + 0] = static_cast<uint8_t>(h_[i] >> 24);
            out[i * 4 + 1] = static_cast<uint8_t>(h_[i] >> 16);
            out[i * 4 + 2] = static_cast<uint8_t>(h_[i] >> 8);
            out[i * 4 + 3] = static_cast<uint8_t>(h_[i]);
        }
        return out;
    }

    std::string finishHex() {
        static const char* hex = "0123456789abcdef";
        auto d = finish();
        std::string s;
        s.reserve(64);
        for (uint8_t b : d) {
            s.push_back(hex[b >> 4]);
            s.push_back(hex[b & 15]);
        }
        return s;
    }

private:
    static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

    void block(const uint8_t* b) {
        static const uint32_t k[64] = {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
            0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
            0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
            0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
            0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
            0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
        };
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (uint32_t(b[i * 4]) << 24) | (uint32_t(b[i * 4 + 1]) << 16) |
                   (uint32_t(b[i * 4 + 2]) << 8) | uint32_t(b[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h_[0], bb = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], h = h_[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            uint32_t ch = (e & f) ^ (~e & g);
            uint32_t t1 = h + S1 + ch + k[i] + w[i];
            uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            uint32_t maj = (a & bb) ^ (a & c) ^ (bb & c);
            uint32_t t2 = S0 + maj;
            h = g; g = f; f = e; e = d + t1;
            d = c; c = bb; bb = a; a = t1 + t2;
        }
        h_[0] += a; h_[1] += bb; h_[2] += c; h_[3] += d;
        h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += h;
    }

    uint32_t h_[8];
    uint8_t buf_[64];
    size_t bufLen_;
    uint64_t totalLen_;
};

inline std::string sha256Hex(const std::string& bytes) {
    Sha256 s;
    s.update(bytes.data(), bytes.size());
    return s.finishHex();
}

/// Returns "" when the file cannot be read.
inline std::string sha256FileHex(const char* path) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return "";
    Sha256 s;
    std::vector<char> buf(1 << 16);
    size_t n;
    while ((n = std::fread(buf.data(), 1, buf.size(), f)) > 0) s.update(buf.data(), n);
    bool err = std::ferror(f) != 0;
    std::fclose(f);
    return err ? std::string() : s.finishHex();
}

// MARK: - Minimal JSON reader (enough for the GitHub release object)

struct JsonValue {
    // Enumerator names avoid X11's `Bool` / `None` macros (Linux port includes Xlib).
    enum class Kind { JNull, JBool, JNumber, JString, JArray, JObject } kind = Kind::JNull;
    std::string str;                                      // String
    std::vector<JsonValue> items;                         // Array
    std::vector<std::pair<std::string, JsonValue>> members; // Object

    const JsonValue* get(const char* key) const {
        if (kind != Kind::JObject) return nullptr;
        for (const auto& m : members) if (m.first == key) return &m.second;
        return nullptr;
    }
    std::string getString(const char* key) const {
        const JsonValue* v = get(key);
        return (v && v->kind == Kind::JString) ? v->str : std::string();
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& s) : s_(s) {}

    bool parse(JsonValue& out) {
        pos_ = 0;
        depth_ = 0;
        if (!value(out)) return false;
        ws();
        return pos_ == s_.size();
    }

private:
    void ws() { while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_; }

    bool lit(const char* word) {
        size_t n = std::strlen(word);
        if (s_.compare(pos_, n, word) != 0) return false;
        pos_ += n;
        return true;
    }

    static void putUtf8(std::string& o, uint32_t cp) {
        if (cp < 0x80) o.push_back(char(cp));
        else if (cp < 0x800) { o.push_back(char(0xC0 | (cp >> 6))); o.push_back(char(0x80 | (cp & 0x3F))); }
        else if (cp < 0x10000) {
            o.push_back(char(0xE0 | (cp >> 12))); o.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            o.push_back(char(0x80 | (cp & 0x3F)));
        } else {
            o.push_back(char(0xF0 | (cp >> 18))); o.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
            o.push_back(char(0x80 | ((cp >> 6) & 0x3F))); o.push_back(char(0x80 | (cp & 0x3F)));
        }
    }

    bool hex4(uint32_t& v) {
        if (pos_ + 4 > s_.size()) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= uint32_t(c - '0');
            else if (c >= 'a' && c <= 'f') v |= uint32_t(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= uint32_t(c - 'A' + 10);
            else return false;
        }
        return true;
    }

    bool string(std::string& o) {
        if (pos_ >= s_.size() || s_[pos_] != '"') return false;
        ++pos_;
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c != '\\') { o.push_back(c); continue; }
            if (pos_ >= s_.size()) return false;
            char e = s_[pos_++];
            switch (e) {
                case '"': o.push_back('"'); break;
                case '\\': o.push_back('\\'); break;
                case '/': o.push_back('/'); break;
                case 'b': o.push_back('\b'); break;
                case 'f': o.push_back('\f'); break;
                case 'n': o.push_back('\n'); break;
                case 'r': o.push_back('\r'); break;
                case 't': o.push_back('\t'); break;
                case 'u': {
                    uint32_t cp;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 6 <= s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                        pos_ += 2;
                        uint32_t lo;
                        if (!hex4(lo)) return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    putUtf8(o, cp);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }

    bool value(JsonValue& v) {
        if (++depth_ > 64) return false;
        ws();
        if (pos_ >= s_.size()) return false;
        char c = s_[pos_];
        bool ok = false;
        if (c == '{') {
            v.kind = JsonValue::Kind::JObject;
            ++pos_;
            ws();
            if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; ok = true; }
            else {
                while (true) {
                    ws();
                    std::string key;
                    if (!string(key)) break;
                    ws();
                    if (pos_ >= s_.size() || s_[pos_] != ':') break;
                    ++pos_;
                    JsonValue child;
                    if (!value(child)) break;
                    v.members.emplace_back(std::move(key), std::move(child));
                    ws();
                    if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
                    if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; ok = true; }
                    break;
                }
            }
        } else if (c == '[') {
            v.kind = JsonValue::Kind::JArray;
            ++pos_;
            ws();
            if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; ok = true; }
            else {
                while (true) {
                    JsonValue child;
                    if (!value(child)) break;
                    v.items.push_back(std::move(child));
                    ws();
                    if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
                    if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; ok = true; }
                    break;
                }
            }
        } else if (c == '"') {
            v.kind = JsonValue::Kind::JString;
            ok = string(v.str);
        } else if (lit("true") || lit("false")) {
            v.kind = JsonValue::Kind::JBool;
            ok = true;
        } else if (lit("null")) {
            v.kind = JsonValue::Kind::JNull;
            ok = true;
        } else if (c == '-' || (c >= '0' && c <= '9')) {
            v.kind = JsonValue::Kind::JNumber;
            size_t start = pos_;
            while (pos_ < s_.size() && std::strchr("+-0123456789.eE", s_[pos_])) ++pos_;
            v.str = s_.substr(start, pos_ - start);
            ok = pos_ > start;
        }
        --depth_;
        return ok;
    }

    const std::string& s_;
    size_t pos_ = 0;
    int depth_ = 0;
};

// MARK: - GitHub release metadata

/// "v1.5.4" / "1.5.4" / "v1.5" — digits and dots only, so it is safe to splice into a URL path.
inline bool isSafeVersionTag(const std::string& tag) {
    if (tag.empty() || tag.size() > 24) return false;
    size_t i = (tag[0] == 'v' || tag[0] == 'V') ? 1 : 0;
    if (i >= tag.size() || !std::isdigit(static_cast<unsigned char>(tag[i]))) return false;
    int dots = 0;
    for (; i < tag.size(); ++i) {
        char c = tag[i];
        if (c == '.') {
            if (++dots > 3 || i + 1 >= tag.size() || !std::isdigit(static_cast<unsigned char>(tag[i + 1]))) return false;
        } else if (!std::isdigit(static_cast<unsigned char>(c))) {
            return false;
        }
    }
    return dots >= 1;
}

inline bool isLowerHex64(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s) if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

struct ReleaseAsset {
    bool ok = false;          // tag is valid (we know a newer version may exist)
    bool verifiable = false;  // asset found AND GitHub published a SHA-256 for it
    std::string tag;          // e.g. "v1.5.4"
    std::string pageUrl;      // release page shown to the user
    std::string sha256;       // lowercase hex, 64 chars, only when verifiable
    std::string githubPath;   // "/chanke17/KuroCat/releases/download/<tag>/<asset>" on github.com
    std::string mirrorPath;   // "/downloads/<tag>/<asset>" on the kurocat.cc mirror
};

/// Extracts the latest version tag from the mirror's download-manifest.json (or legacy version JSON).
/// Checks "tag" -> "tag_name" -> "version", prepends "v" when omitted, and validates via
/// isSafeVersionTag(). Never reads any URL or checksum field from the mirror JSON.
inline std::string extractMirrorTag(const std::string& body) {
    JsonValue root;
    if (!JsonParser(body).parse(root) || root.kind != JsonValue::Kind::JObject) return "";
    std::string raw;
    for (const char* key : { "tag", "tag_name", "version" }) {
        raw = root.getString(key);
        if (!raw.empty()) break;
    }
    if (raw.empty() || !isSafeVersionTag(raw)) return "";
    if (raw[0] == 'V') {
        raw[0] = 'v';
    } else if (raw[0] != 'v') {
        raw.insert(raw.begin(), 'v');
    }
    return isSafeVersionTag(raw) ? raw : std::string();
}

/// Parses the body of GET https://api.github.com/repos/chanke17/KuroCat/releases/latest and picks
/// the asset named exactly `assetName`. Download locations are built from constants + the
/// validated tag; URLs inside the JSON are never followed.
inline ReleaseAsset parseGitHubRelease(const std::string& body, const std::string& assetName) {
    ReleaseAsset r;
    JsonValue root;
    if (!JsonParser(body).parse(root) || root.kind != JsonValue::Kind::JObject) return r;
    std::string tag = root.getString("tag_name");
    if (!isSafeVersionTag(tag)) return r;
    r.ok = true;
    r.tag = tag;
    r.pageUrl = std::string("https://github.com/") + GITHUB_OWNER_REPO + "/releases/tag/" + tag;

    const JsonValue* assets = root.get("assets");
    if (!assets || assets->kind != JsonValue::Kind::JArray) return r;
    for (const JsonValue& a : assets->items) {
        if (a.getString("name") != assetName) continue;
        std::string digest = a.getString("digest");
        for (char& c : digest) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const std::string prefix = "sha256:";
        if (digest.compare(0, prefix.size(), prefix) != 0) break;
        std::string hex = digest.substr(prefix.size());
        if (!isLowerHex64(hex)) break;
        r.sha256 = hex;
        r.githubPath = std::string("/") + GITHUB_OWNER_REPO + "/releases/download/" + tag + "/" + assetName;
        r.mirrorPath = std::string("/downloads/") + tag + "/" + assetName;
        r.verifiable = true;
        break;
    }
    return r;
}

/// Constant-time-ish comparison of two lowercase hex digests.
inline bool digestsMatch(const std::string& a, const std::string& b) {
    if (a.size() != 64 || b.size() != 64) return false;
    unsigned diff = 0;
    for (size_t i = 0; i < 64; ++i) diff |= static_cast<unsigned>(a[i] ^ b[i]);
    return diff == 0;
}

} // namespace kuro_update
