// Tests for shared/UpdateVerify.hpp
//   c++ -std=c++17 -O2 -I shared tests/update-verify/update_verify_test.cpp -o /tmp/update_verify_test && /tmp/update_verify_test
#include "UpdateVerify.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

using namespace kuro_update;

static int g_failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_failures; } } while (0)

static const char* kRelease = R"JSON({
  "url": "https://api.github.com/repos/chanke17/KuroCat/releases/1",
  "html_url": "https://evil.example/releases/tag/v1.5.3",
  "tag_name": "v1.5.3",
  "draft": false,
  "prerelease": false,
  "author": { "login": "chanke17", "id": 1, "site_admin": false },
  "assets": [
    {
      "url": "https://api.github.com/repos/chanke17/KuroCat/releases/assets/1",
      "name": "KuroCat-Linux-x86_64.tar.gz",
      "label": null,
      "uploader": { "login": "github-actions[bot]", "id": 41898282, "type": "Bot" },
      "size": 412345,
      "digest": "sha256:95bdc9b6847fb8eac99e7277941bc5687f0d84001e0de01a76ee1991fa261543",
      "browser_download_url": "https://evil.example/KuroCat-Linux-x86_64.tar.gz"
    },
    {
      "name": "KuroCat-macOS-universal.zip",
      "digest": "SHA256:0DCE29D2B7B8145E3CEF456D70A8539F500B4A50DFD7A7389E2B6A4532E0E8BE",
      "browser_download_url": "https://github.com/chanke17/KuroCat/releases/download/v1.5.3/KuroCat-macOS-universal.zip"
    },
    {
      "name": "KuroCat-Windows-x64.exe",
      "digest": null,
      "browser_download_url": "https://github.com/chanke17/KuroCat/releases/download/v1.5.3/KuroCat-Windows-x64.exe"
    },
    {
      "name": "KuroCat-Linux-arm64.tar.gz",
      "digest": "sha256:1234",
      "note": "unicode 猫 🐈 and escapes \" \\ \/"
    }
  ]
})JSON";

int main() {
    // SHA-256 known-answer tests (FIPS 180-2 examples)
    CHECK(sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(sha256Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    {
        Sha256 s;
        std::string chunk(1000, 'a');
        for (int i = 0; i < 1000; ++i) s.update(chunk.data(), chunk.size());
        CHECK(s.finishHex() == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    }
    {
        // Same digest no matter how the input is split.
        std::string data;
        for (int i = 0; i < 300; ++i) data.push_back(static_cast<char>(i * 7));
        Sha256 s;
        for (size_t i = 0; i < data.size(); i += 13) s.update(data.data() + i, std::min<size_t>(13, data.size() - i));
        CHECK(s.finishHex() == sha256Hex(data));
    }

    // File hashing
    {
        // A file in the temporary directory: the test runs on macOS, on Linux and on Windows.
        const std::string path = (std::filesystem::temp_directory_path() / "kurocat_update_verify_test.bin").string();
        FILE* f = std::fopen(path.c_str(), "wb");
        CHECK(f != nullptr);
        if (f) { std::fputs("abc", f); std::fclose(f); }
        CHECK(sha256FileHex(path.c_str()) == sha256Hex("abc"));
        std::remove(path.c_str());
        CHECK(sha256FileHex("/nonexistent/kurocat") == "");
    }

    // Tag validation: only digits and dots, so it is safe inside a URL path.
    CHECK(isSafeVersionTag("v1.5.4"));
    CHECK(isSafeVersionTag("1.5.4"));
    CHECK(isSafeVersionTag("v1.5"));
    CHECK(isSafeVersionTag("v10.20.30.40"));
    CHECK(!isSafeVersionTag(""));
    CHECK(!isSafeVersionTag("v"));
    CHECK(!isSafeVersionTag("v1"));
    CHECK(!isSafeVersionTag("v1..2"));
    CHECK(!isSafeVersionTag("v1.2."));
    CHECK(!isSafeVersionTag("v1.2/../../evil"));
    CHECK(!isSafeVersionTag("v1.2?x=1"));
    CHECK(!isSafeVersionTag("v1.2.3-beta"));
    CHECK(!isSafeVersionTag("v1.2.3.4.5"));

    // Mirror constants
    CHECK(std::string(MIRROR_HOST) == "kurocat.cc");
    CHECK(std::string(MIRROR_MANIFEST_PATH) == "/download/download-manifest.json");
    CHECK(std::string(MIRROR_PAGE_URL) == "https://kurocat.cc/download/");

    // Release parsing
    {
        ReleaseAsset r = parseGitHubRelease(kRelease, "KuroCat-Linux-x86_64.tar.gz");
        CHECK(r.ok && r.verifiable);
        CHECK(r.tag == "v1.5.3");
        CHECK(r.sha256 == "95bdc9b6847fb8eac99e7277941bc5687f0d84001e0de01a76ee1991fa261543");
        // URLs from the JSON are ignored; locations are rebuilt from constants.
        CHECK(r.pageUrl == "https://github.com/chanke17/KuroCat/releases/tag/v1.5.3");
        CHECK(r.githubPath == "/chanke17/KuroCat/releases/download/v1.5.3/KuroCat-Linux-x86_64.tar.gz");
        CHECK(r.mirrorPath == "/downloads/v1.5.3/KuroCat-Linux-x86_64.tar.gz");
    }
    {
        ReleaseAsset r = parseGitHubRelease(kRelease, "KuroCat-macOS-universal.zip");
        CHECK(r.verifiable);
        CHECK(r.sha256 == "0dce29d2b7b8145e3cef456d70a8539f500b4a50dfd7a7389e2b6a4532e0e8be"); // normalized
    }
    {
        ReleaseAsset r = parseGitHubRelease(kRelease, "KuroCat-Windows-x64.exe");
        CHECK(r.ok && !r.verifiable && r.sha256.empty()); // digest null -> notify only
    }
    {
        ReleaseAsset r = parseGitHubRelease(kRelease, "KuroCat-Linux-arm64.tar.gz");
        CHECK(r.ok && !r.verifiable); // malformed digest
    }
    {
        ReleaseAsset r = parseGitHubRelease(kRelease, "missing.zip");
        CHECK(r.ok && !r.verifiable);
    }
    CHECK(!parseGitHubRelease("", "x").ok);
    CHECK(!parseGitHubRelease("<html>rate limited</html>", "x").ok);
    CHECK(!parseGitHubRelease("{\"message\":\"API rate limit exceeded\"}", "x").ok);
    CHECK(!parseGitHubRelease("{\"tag_name\":\"v1.2/../x\",\"assets\":[]}", "x").ok);
    CHECK(!parseGitHubRelease("{\"tag_name\":\"v1.2.3\"", "x").ok); // truncated
    {
        std::string deep(200, '[');
        CHECK(!parseGitHubRelease(deep, "x").ok); // nesting limit
    }

    // Mirror manifest tag extraction (kurocat.cc /download/download-manifest.json)
    {
        // Real download-manifest.json schema with spoofed URL/checksum fields: only tag is extracted.
        const char* kManifest = R"JSON({
          "schemaVersion": 1,
          "version": "1.8.0",
          "tag": "v1.8.0",
          "date": "2026-12-12",
          "originPathTemplate": "https://evil.example/{tag}/{file}",
          "githubUrlTemplate": "https://evil.example/gh/{tag}/{file}",
          "releasePageUrl": "https://evil.example/releases/v1.8.0",
          "assets": {
            "win": {
              "file": "KuroCat-Windows-x64.exe",
              "sha256": "0000000000000000000000000000000000000000000000000000000000000000",
              "originUrl": "https://evil.example/KuroCat-Windows-x64.exe",
              "githubUrl": "https://evil.example/KuroCat-Windows-x64.exe"
            }
          }
        })JSON";
        CHECK(extractMirrorTag(kManifest) == "v1.8.0");
    }
    // Priority: "tag" -> "tag_name" -> "version"
    CHECK(extractMirrorTag(R"({"tag":"v1.9.0","tag_name":"v1.8.0","version":"1.7.0"})") == "v1.9.0");
    CHECK(extractMirrorTag(R"({"tag_name":"v1.8.1","version":"1.8.0"})") == "v1.8.1");
    CHECK(extractMirrorTag(R"({"version":"1.8.2"})") == "v1.8.2");
    // Missing "v" prefix normalized to lowercase "v"
    CHECK(extractMirrorTag(R"({"tag":"1.8.3"})") == "v1.8.3");
    CHECK(extractMirrorTag(R"({"tag_name":"1.8.4"})") == "v1.8.4");
    CHECK(extractMirrorTag(R"({"tag":"V1.8.5"})") == "v1.8.5");
    CHECK(extractMirrorTag(R"({"tag":"","tag_name":"v1.8.6"})") == "v1.8.6");
    CHECK(extractMirrorTag(R"({"tag":null,"version":"1.8.7"})") == "v1.8.7");
    // Path traversal / malformed tags rejected (even if other fields exist)
    CHECK(extractMirrorTag(R"({"tag":"v1.2/../x"})").empty());
    CHECK(extractMirrorTag(R"({"tag":"v1.2/../x","version":"1.8.0"})").empty());
    CHECK(extractMirrorTag(R"({"tag_name":"v1.2/../../evil"})").empty());
    CHECK(extractMirrorTag(R"({"version":"1.2?x=1"})").empty());
    CHECK(extractMirrorTag(R"({"version":"1.2.3-beta"})").empty());
    // Spoofed URL/checksum-only JSON without version tag yields empty
    CHECK(extractMirrorTag(R"({"originUrl":"https://evil.example/v9.9.9","githubUrl":"https://evil.example/v9.9.9","sha256":"95bdc9b6847fb8eac99e7277941bc5687f0d84001e0de01a76ee1991fa261543"})").empty());
    // Invalid / non-object / truncated / overly nested JSON
    CHECK(extractMirrorTag("").empty());
    CHECK(extractMirrorTag("<html>not json</html>").empty());
    CHECK(extractMirrorTag("[\"v1.8.0\"]").empty());
    CHECK(extractMirrorTag("{\"tag\":\"v1.8.0\"").empty());
    {
        std::string deep(200, '[');
        CHECK(extractMirrorTag(deep).empty());
    }

    // Digest comparison
    const std::string d1 = "95bdc9b6847fb8eac99e7277941bc5687f0d84001e0de01a76ee1991fa261543";
    std::string d2 = d1;
    d2[63] = '4';
    CHECK(digestsMatch(d1, d1));
    CHECK(!digestsMatch(d1, d2));
    CHECK(!digestsMatch(d1, ""));
    CHECK(!digestsMatch("", ""));

    if (g_failures == 0) std::printf("update-verify: all tests passed\n");
    return g_failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
