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

/// What the "releases/latest" answer of a repository says about its newest release: only what is
/// shown to the user. A build that merely looks for a newer version needs nothing else of it.
struct LatestRelease {
    std::string tag;   // as GitHub spells it, e.g. "v1.8.6" or "v1.8.6-ru.1"
    std::string page;  // the page of the release, among the releases of the same repository only
    std::string notes; // the description of the release, as its page shows it
    // Of the file named assetName in the release, when the answer was read with an asset name:
    std::string sha256;              // the SHA-256 GitHub computed for the file; "" when it published none
    unsigned long long fileBytes = 0; // its size in bytes as GitHub states it; 0 when not stated
};

/// The numbers a version tag starts with: "v1.8.6" and "1.8.6-ru.1" both give 1, 8, 6.
/// False for a text that does not start with a version.
inline bool readVersionNumbers(const std::string& tag, std::vector<long>& parts) {
    parts.clear();
    size_t i = (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V')) ? 1 : 0;
    long value = -1;   // the part being read; -1 while no digit of it has come yet
    while (i < tag.size()) {
        char c = tag[i++];
        if (c >= '0' && c <= '9') {
            if (value < 0) value = 0;
            if (value > 1000000) return false;
            value = value * 10 + (c - '0');
        } else if (c == '.' && value >= 0) {
            parts.push_back(value);
            value = -1;
        } else {
            break;
        }
    }
    if (value >= 0) parts.push_back(value);
    return parts.size() >= 2;
}

/// True when tag names a newer version than current, number by number ("v1.8.10" is newer
/// than "v1.8.9"; "1.8.6-ru.1" is not newer than "v1.8.6"). A tag that is no version is never newer.
inline bool isNewerVersion(const std::string& tag, const std::string& current) {
    std::vector<long> a, b;
    if (!readVersionNumbers(tag, a) || !readVersionNumbers(current, b)) return false;
    // The parentheses keep the max macro of windows.h off this name: the header is included
    // after windows.h on Windows.
    const size_t n = (std::max)(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        const long va = i < a.size() ? a[i] : 0;
        const long vb = i < b.size() ? b[i] : 0;
        if (va != vb) return va > vb;
    }
    return false;
}

/// Reads the answer of GET /repos/<ownerRepo>/releases/latest. The page is taken from the answer
/// only when it lies among the releases of the same repository; otherwise it is built from the
/// tag, so the answer can never make the program open a page of somewhere else. False when the
/// answer is not a release with a version for its tag.
/// With an assetName (the file of the program, e.g. "KuroCat.exe"), the file of that name in the
/// release is read too: the SHA-256 GitHub computed for it and its size. Both come from GitHub
/// itself, which is what makes them usable as the measure of a downloaded file.
inline bool parseLatestRelease(const std::string& body, const std::string& ownerRepo, LatestRelease& out,
                               const char* assetName = nullptr) {
    out = LatestRelease();
    JsonValue root;
    if (!JsonParser(body).parse(root) || root.kind != JsonValue::Kind::JObject) return false;
    std::string tag = root.getString("tag_name");
    std::vector<long> parts;
    // No control character and nothing that could cut the page's address short.
    if (!readVersionNumbers(tag, parts) || tag.find_first_of("/\\?#") != std::string::npos) return false;
    for (unsigned char c : tag) if (c < 0x20 || c == 0x7F) return false;
    out.tag = tag;
    const std::string releasesPrefix = std::string("https://github.com/") + ownerRepo + "/releases/";
    out.page = root.getString("html_url");
    // The page from the answer is used only when it lies among the releases of the same repository
    // and is a plain address: no whitespace, control character or other mark that could make a
    // browser read it differently.
    bool plain = out.page.size() > releasesPrefix.size();
    for (char c : out.page) {
        if (c <= 0x20 || c == 0x7F || c == '\\' || static_cast<unsigned char>(c) >= 0x80) { plain = false; break; }
    }
    if (!plain || out.page.compare(0, releasesPrefix.size(), releasesPrefix) != 0) {
        out.page = releasesPrefix + "tag/" + tag;
    }
    out.notes = root.getString("body");

    if (assetName && *assetName) {
        const JsonValue* assets = root.get("assets");
        if (assets && assets->kind == JsonValue::Kind::JArray) {
            for (const JsonValue& a : assets->items) {
                if (a.getString("name") != assetName) continue;
                std::string digest = a.getString("digest");
                for (char& c : digest) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                const std::string prefix = "sha256:";
                if (digest.compare(0, prefix.size(), prefix) == 0 && isLowerHex64(digest.substr(prefix.size()))) {
                    out.sha256 = digest.substr(prefix.size());
                }
                std::string size;
                const JsonValue* sizeValue = a.get("size");
                if (sizeValue && sizeValue->kind == JsonValue::Kind::JNumber) size = sizeValue->str;
                if (!size.empty() && size.size() <= 12) {
                    unsigned long long n = 0;
                    bool digits = true;
                    for (char c : size) {
                        if (c < '0' || c > '9') { digits = false; break; }
                        n = n * 10 + (unsigned long long)(c - '0');
                    }
                    if (digits) out.fileBytes = n;
                }
                break;
            }
        }
    }
    return true;
}

// MARK: - Where the file of a release is taken from
//
// The file of the newest release can be fetched from two places:
//   * GitHub — the release itself;
//   * the folder of the owner on a cloud disk — the same file, nearer to hand where GitHub is far.
// GitHub alone says which bytes are that release: a downloaded file is only installed when its
// SHA-256 is the one GitHub published for the file of the release. That holds for a file from the
// cloud folder all the same. The cloud folder is an open link — anyone who has the link can
// replace a file in it — so nothing that is read from the folder is ever taken as a measure.

constexpr const char* kCloudHost = "cloud01.gov35.ru";
constexpr const char* kCloudShareToken = "Zbgep3bKjTZij39";   // the public link of the folder
constexpr const char* kCloudFolder = "KuroCat";               // the folder of the program inside the link
// The program of the Windows build as the release names it; the same name in both places.
constexpr const char* kWindowsProgramAsset = "KuroCat.exe";
constexpr unsigned long long kMaxUpdateFileBytes = 64ull * 1024 * 1024;   // the program is a few MB

/// A tag that can be a part of an address: Latin letters, digits, dots, underscores and hyphens
/// only ("v1.8.9", "v1.8.6-ru.1"), at most 40 characters, not beginning with a dot or a hyphen,
/// and naming a version. Any other tag gives false: no address is built from it.
inline bool isSafeTagForAddress(const std::string& tag) {
    std::vector<long> parts;
    if (!readVersionNumbers(tag, parts) || tag.size() > 40) return false;
    for (char c : tag) {
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return false;
    }
    return tag[0] != '.' && tag[0] != '-';
}

/// "https://github.com/<ownerRepo>/releases/download/<tag>/<asset>": the address is built from
/// the repository, the tag and the file name; no address is ever taken from an answer.
inline std::string githubAssetAddress(const std::string& ownerRepo, const std::string& tag, const std::string& asset) {
    if (!isSafeTagForAddress(tag) || asset.empty()) return "";
    for (char c : asset) {
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return "";
    }
    return std::string("https://github.com/") + ownerRepo + "/releases/download/" + tag + "/" + asset;
}

/// The path of the file of a release in the cloud folder, for a GET on kCloudHost with the
/// token of the link as the user name. Each release has a folder of its own, named by its tag,
/// so a file is never replaced by a newer one under the same name.
/// "" when the tag cannot be a part of an address.
inline std::string cloudAssetPath(const std::string& tag, const std::string& asset) {
    if (!isSafeTagForAddress(tag) || asset.empty()) return "";
    for (char c : asset) {
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) return "";
    }
    return std::string("/public.php/webdav/") + kCloudFolder + "/releases/" + tag + "/" + asset;
}

/// Splits "https://host/path?query" into its host (lower-case, without a port, or with :443)
/// and the rest that follows the host. False for anything else: another scheme, a host with
/// other characters than letters, digits, dots and hyphens, another port, no path, or a
/// character in the address that has no place in one (whitespace, control characters, anything
/// but printable ASCII).
inline bool splitHttpsAddress(const std::string& url, std::string& host, std::string& pathAndQuery) {
    host.clear();
    pathAndQuery.clear();
    const std::string scheme = "https://";
    if (url.size() <= scheme.size() || url.compare(0, scheme.size(), scheme) != 0) return false;
    if (url.size() > 2048) return false;
    for (unsigned char c : url) {
        if (c <= 0x20 || c >= 0x7F) return false;
    }
    size_t hostBegin = scheme.size();
    size_t hostEnd = url.find('/', hostBegin);
    if (hostEnd == std::string::npos) return false;
    std::string h = url.substr(hostBegin, hostEnd - hostBegin);
    const size_t at = h.find('@');
    if (at != std::string::npos) return false;   // "user@host" has no place here
    const size_t colon = h.rfind(':');
    if (colon != std::string::npos) {
        if (h.compare(colon, std::string::npos, ":443") != 0) return false;   // another port than the standard one
        h.erase(colon);
    }
    if (h.empty() || h.size() > 253) return false;
    for (char c : h) {
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-')) return false;
    }
    for (char& c : h) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    host = h;
    pathAndQuery = url.substr(hostEnd);
    return pathAndQuery[0] == '/';
}

/// The hosts a file of a GitHub release may be sent from. github.com answers a request for a
/// file of a release with a redirect to one of the other two, and nowhere else is followed.
inline const std::vector<const char*>& githubDownloadHosts() {
    static const std::vector<const char*> hosts = {
        "github.com", "objects.githubusercontent.com", "release-assets.githubusercontent.com"
    };
    return hosts;
}

/// Where a redirect points, when that is an HTTPS address on one of the allowed hosts. False for
/// a relative address, another scheme, or any other host: such a redirect is not followed.
inline bool redirectTarget(const std::string& location, const std::vector<const char*>& allowedHosts,
                           std::string& host, std::string& pathAndQuery) {
    if (!splitHttpsAddress(location, host, pathAndQuery)) return false;
    for (const char* allowed : allowedHosts) if (host == allowed) return true;
    return false;
}

/// A downloaded file while it arrives: its size and its SHA-256. Feed every part as it is read;
/// feed() gives false when the file has grown past limitBytes, and the download is to be cut
/// off then. matches() holds only for a whole file of the expected size (when one is expected)
/// whose SHA-256 is the expected one.
class UpdateFileCheck {
public:
    explicit UpdateFileCheck(unsigned long long limitBytes = kMaxUpdateFileBytes) : limit_(limitBytes) {}

    bool feed(const void* data, size_t len) {
        if (len > limit_ || bytes_ > limit_ - len) { over_ = true; return false; }
        sha_.update(data, len);
        bytes_ += len;
        return true;
    }

    unsigned long long bytes() const { return bytes_; }
    bool overLimit() const { return over_; }

    std::string sha256Hex() const {
        Sha256 copy = sha_;
        return copy.finishHex();
    }

    bool matches(const std::string& expectedSha256, unsigned long long expectedBytes) const {
        if (over_ || !isLowerHex64(expectedSha256)) return false;
        if (expectedBytes && bytes_ != expectedBytes) return false;
        return sha256Hex() == expectedSha256;   // the published value is public: no need to hide the comparison
    }

private:
    unsigned long long limit_;
    Sha256 sha_;
    unsigned long long bytes_ = 0;
    bool over_ = false;
};

/// The first bytes of a Windows program: "MZ" and a place for the header that follows. A file
/// that does not begin like this is not the program, whatever its checksum says.
inline bool beginsLikeWindowsProgram(const std::string& bytes) {
    return bytes.size() > 1024 && bytes[0] == 'M' && bytes[1] == 'Z';
}

/// The address of a proxy the way an HTTP client takes it: "host:port" (or "[host]:port"), at
/// most 63 characters. A leading "http://" or "https://" is dropped, spaces around are ignored.
/// Anything else — other characters, no port, a port that is not a number — gives "".
inline std::string cleanProxyAddress(const std::string& text) {
    size_t b = text.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = text.find_last_not_of(" \t\r\n");
    std::string s = text.substr(b, e - b + 1);
    if (s.compare(0, 7, "http://") == 0) s.erase(0, 7);
    else if (s.compare(0, 8, "https://") == 0) s.erase(0, 8);
    if (s.empty() || s.size() > 63) return "";
    if (s.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:[]_") != std::string::npos) return "";
    const size_t colon = s.rfind(':');
    if (colon == std::string::npos || colon + 1 >= s.size()) return "";
    for (size_t i = colon + 1; i < s.size(); ++i) {
        if (s[i] < '0' || s[i] > '9') return "";
    }
    return s;
}

/// The description of a release as plain text for a dialog. Markdown marks are dropped (headings,
/// bold, code, links; list items become "• ") and blank lines between bullets disappear. When the
/// description has a section about what is new (a short heading such as "**What's New**",
/// "Changelog" or «Что нового»), the text starts right after that heading — the part a user who
/// already has the program wants to read; otherwise at the beginning. At most maxWrappedLines
/// lines once wrapped at about 85 characters, and at most maxChars characters; "…" ends the text
/// when it was cut. Only the first 16 KB of the description are read: the dialog shows a few
/// lines, and a very long description must not take long to shorten.
inline std::string releaseNotesText(const std::string& body, size_t maxWrappedLines, size_t maxChars) {
    const size_t npos = std::string::npos;
    const size_t readLimit = 16u * 1024u;
    const std::string source = body.size() > readLimit ? body.substr(0, readLimit) : body;
    const std::string bullet = "\xE2\x80\xA2 ";   // "• "
    auto trim = [](std::string& s) {
        size_t b = 0, e = s.size();
        while (b < e && (s[b] == ' ' || s[b] == '\t')) ++b;
        while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t')) --e;
        s = s.substr(b, e - b);
    };
    auto findFold = [npos](const std::string& s, const char* needle, size_t from) {
        const size_t n = strlen(needle);
        for (size_t i = from; i + n <= s.size(); ++i) {
            size_t j = 0;
            while (j < n) {
                char a = s[i + j], b = needle[j];
                if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
                if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
                if (a != b) break;
                ++j;
            }
            if (j == n) return i;
        }
        return npos;
    };
    auto containsFold = [&findFold](const std::string& s, const char* needle) {
        return findFold(s, needle, 0) != std::string::npos;
    };
    // Markdown of one line: [text](url) shows its text, ![alt](url) disappears, the marks of
    // bold, strike and code go, and so does an HTML tag such as <summary>.
    auto stripInline = [npos](std::string s) {
        for (size_t p = s.find("!["); p != npos; p = s.find("![")) {
            const size_t close = s.find(']', p + 2);
            const size_t end = (close == npos) ? npos : s.find(')', close + 1);
            if (close == npos || end == npos || close + 1 >= s.size() || s[close + 1] != '(') break;
            s.erase(p, end - p + 1);
        }
        for (size_t p = s.find('['); p != npos; p = s.find('[', p + 1)) {
            const size_t close = s.find(']', p + 1);
            const size_t end = (close == npos) ? npos : s.find(')', close + 1);
            if (close == npos || end == npos || close + 1 >= s.size() || s[close + 1] != '(') continue;
            std::string text = s.substr(p + 1, close - p - 1);
            s.replace(p, end - p + 1, text);
            p += text.size();
        }
        for (const char* mark : { "**", "__", "~~", "`" }) {
            for (size_t p = s.find(mark); p != npos; p = s.find(mark, p)) s.erase(p, strlen(mark));
        }
        for (size_t p = s.find('<'); p != npos; p = s.find('<')) {
            const size_t close = s.find('>', p + 1);
            if (close == npos || close - p > 200) break;
            s.erase(p, close - p + 1);
        }
        return s;
    };

    // The lines of the description: <br> breaks one too, "\r" is no character of the text.
    std::string flat;
    for (char c : source) if (c != '\r') flat.push_back(c);
    for (const char* br : { "<br>", "<br/>", "<br />" }) {
        for (size_t p = findFold(flat, br, 0); p != npos; p = findFold(flat, br, p + 1)) flat.replace(p, strlen(br), "\n");
    }
    std::vector<std::string> lines;
    {
        std::string cur;
        for (char c : flat) {
            if (c == '\n') { lines.push_back(cur); cur.clear(); } else cur.push_back(c);
        }
        lines.push_back(cur);
    }

    auto isBullet = [&bullet](const std::string& s) { return s.compare(0, bullet.size(), bullet) == 0; };
    std::vector<std::string> out;
    for (std::string line : lines) {
        trim(line);
        if (line.empty()) { if (!out.empty() && !out.back().empty()) out.push_back(""); continue; }
        // A line of dashes, asterisks or underscores alone is a rule, not text.
        if (line.size() >= 3 && line.find_first_not_of("-*_ ") == npos) continue;
        // The marks of a heading or of a quote at the start go, all at once.
        size_t marks = 0;
        while (marks < line.size() && (line[marks] == '#' || line[marks] == '>' || line[marks] == ' ')) ++marks;
        line.erase(0, marks);
        trim(line);
        line = stripInline(line);
        trim(line);
        if (line.empty()) { if (!out.empty() && !out.back().empty()) out.push_back(""); continue; }
        if (line.compare(0, 2, "- ") == 0 || line.compare(0, 2, "* ") == 0 || line.compare(0, 2, "+ ") == 0) {
            line = bullet + line.substr(2);
        }
        out.push_back(line);
    }
    while (!out.empty() && out.back().empty()) out.pop_back();
    while (!out.empty() && out.front().empty()) out.erase(out.begin());

    // After a heading about what is new, when the description has one among its first lines.
    static const char* const kWhatsNew[] = {
        "what's new", "what\xE2\x80\x99s new", "whats new", "changelog",
        "\xD1\x87\xD1\x82\xD0\xBE \xD0\xBD\xD0\xBE\xD0\xB2\xD0\xBE\xD0\xB3\xD0\xBE",      // что нового
        "\xD0\xA7\xD1\x82\xD0\xBE \xD0\xBD\xD0\xBE\xD0\xB2\xD0\xBE\xD0\xB3\xD0\xBE",      // Что нового (letters other than A-Z keep their case)
        "\xD0\xB8\xD0\xB7\xD0\xBC\xD0\xB5\xD0\xBD\xD0\xB5\xD0\xBD",                     // изменени…
        "\xD0\x98\xD0\xB7\xD0\xBC\xD0\xB5\xD0\xBD\xD0\xB5\xD0\xBD",                     // Изменени…
        "\xE6\x9B\xB4\xE6\x96\xB0\xE6\x97\xA5\xE5\xBF\x97",                              // 更新日志
        "\xE6\x9B\xB4\xE6\x96\xB0\xE5\x86\x85\xE5\xAE\xB9"                               // 更新内容
    };
    size_t start = 0;
    for (size_t i = 0; i < out.size() && i < 12; ++i) {
        if (out[i].empty() || isBullet(out[i]) || out[i].size() > 60) continue;
        bool heading = false;
        for (const char* h : kWhatsNew) if (containsFold(out[i], h)) { heading = true; break; }
        if (heading) { start = i + 1; break; }
    }
    while (start < out.size() && out[start].empty()) ++start;
    if (start >= out.size()) start = 0;   // nothing followed the heading: the description from its start

    std::string text;
    size_t wrapped = 0;
    bool cut = false;
    for (size_t i = start; i < out.size(); ++i) {
        const std::string& line = out[i];
        // No blank line between two bullets.
        if (line.empty() && i + 1 < out.size() && isBullet(out[i - 1]) && isBullet(out[i + 1])) continue;
        const size_t width = line.empty() ? 1 : (line.size() + 84) / 85;
        const size_t cost = line.size() + (text.empty() ? 0 : 1);
        if (wrapped + width > maxWrappedLines || text.size() + cost > maxChars) { cut = true; break; }
        if (!text.empty()) text.push_back('\n');
        text += line;
        wrapped += width;
    }
    while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
    if (cut) text += "\xE2\x80\xA6";   // "…"
    return text;
}

/// Constant-time-ish comparison of two lowercase hex digests.
/// Constant-time-ish comparison of two lowercase hex digests.
inline bool digestsMatch(const std::string& a, const std::string& b) {
    if (a.size() != 64 || b.size() != 64) return false;
    unsigned diff = 0;
    for (size_t i = 0; i < 64; ++i) diff |= static_cast<unsigned>(a[i] ^ b[i]);
    return diff == 0;
}

} // namespace kuro_update
