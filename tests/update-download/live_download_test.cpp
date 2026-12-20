// live_download_test.cpp — fetches the file of the newest release through the very code the
// program uses (windows/src/UpdateDownload.hpp), from GitHub and from the cloud folder, and
// checks both against the SHA-256 GitHub published. It needs the network, so it is run by hand:
//
//   g++ -std=c++17 -O2 -I shared tests\update-download\live_download_test.cpp -o live_download_test.exe
//   live_download_test.exe [owner/repository]
//
// Exit code 0 when every check holds. A release whose files are not in the cloud folder yet
// makes the cloud check fail: put them there with scripts\publish-cloud.ps1 first.
#include <windows.h>
#include <winhttp.h>

#include <cstdio>
#include <string>
#include <utility>

#include "UpdateVerify.hpp"
#include "../../windows/src/UpdateDownload.hpp"

namespace {

std::wstring toWide(const std::string& s) {
    std::wstring w(s.size(), L'\0');
    for (size_t i = 0; i < s.size(); ++i) w[i] = (unsigned char)s[i];
    return w;
}

/// The answer of api.github.com to /repos/<ownerRepo>/releases/latest (one request, no redirect).
std::string latestReleaseJson(const std::string& ownerRepo) {
    std::string body;
    HINTERNET session = WinHttpOpen(L"KuroCat-update-download-test/1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                   WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) return body;
    WinHttpSetTimeouts(session, 8000, 8000, 15000, 15000);
    HINTERNET connection = WinHttpConnect(session, L"api.github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (connection) {
        const std::wstring path = toWide("/repos/" + ownerRepo + "/releases/latest");
        HINTERNET request = WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                               WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (request) {
            if (WinHttpSendRequest(request, L"Accept: application/vnd.github+json\r\n", (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(request, nullptr)) {
                for (;;) {
                    DWORD available = 0;
                    if (!WinHttpQueryDataAvailable(request, &available) || available == 0) break;
                    char buffer[65536];
                    DWORD readBytes = 0;
                    if (!WinHttpReadData(request, buffer, sizeof(buffer), &readBytes) || readBytes == 0) break;
                    if (body.size() + readBytes > (1u << 20)) { body.clear(); break; }
                    body.append(buffer, readBytes);
                }
            }
            WinHttpCloseHandle(request);
        }
        WinHttpCloseHandle(connection);
    }
    WinHttpCloseHandle(session);
    return body;
}

/// The same call as the program makes, with the seconds it took written before its line.
double g_lastSeconds = 0;
template <class... A> kuro_update::UpdateDownloadResult timedDownload(A&&... args) {
    const DWORD started = GetTickCount();
    kuro_update::UpdateDownloadResult r = kuro_update::downloadUpdateFile(std::forward<A>(args)...);
    g_lastSeconds = (GetTickCount() - started) / 1000.0;
    return r;
}

struct Progress {
    unsigned long long calls = 0;
    unsigned long long lastReceived = 0;
    unsigned long long lastTotal = 0;
};

bool onProgress(void* ctx, unsigned long long received, unsigned long long total) {
    Progress* p = static_cast<Progress*>(ctx);
    ++p->calls;
    p->lastReceived = received;
    p->lastTotal = total;
    return true;
}

int failures = 0;

void check(bool holds, const char* what) {
    std::printf("%s  %s\n", holds ? "ok   " : "FAIL ", what);
    if (!holds) ++failures;
}

const char* errorName(kuro_update::UpdateDownloadError error) {
    switch (error) {
        case kuro_update::UpdateDownloadError::None: return "None";
        case kuro_update::UpdateDownloadError::BadAddress: return "BadAddress";
        case kuro_update::UpdateDownloadError::NoConnection: return "NoConnection";
        case kuro_update::UpdateDownloadError::HttpError: return "HttpError";
        case kuro_update::UpdateDownloadError::BadRedirect: return "BadRedirect";
        case kuro_update::UpdateDownloadError::TooLarge: return "TooLarge";
        case kuro_update::UpdateDownloadError::SizeMismatch: return "SizeMismatch";
        case kuro_update::UpdateDownloadError::ChecksumMismatch: return "ChecksumMismatch";
        case kuro_update::UpdateDownloadError::Cancelled: return "Cancelled";
    }
    return "?";
}

} // namespace

int main(int argc, char** argv) {
    const std::string ownerRepo = argc > 1 ? argv[1] : "b0numn0cte/KuroCat";
    kuro_update::LatestRelease release;
    if (!kuro_update::parseLatestRelease(latestReleaseJson(ownerRepo), ownerRepo, release, kuro_update::kWindowsProgramAsset) ||
        release.sha256.empty()) {
        std::printf("GitHub did not name the release with its file %s, or cannot be reached.\n", kuro_update::kWindowsProgramAsset);
        return 2;
    }
    std::printf("Newest release on GitHub: %s, %s %llu bytes, SHA-256 %s\n", release.tag.c_str(),
                kuro_update::kWindowsProgramAsset, release.fileBytes, release.sha256.c_str());

    kuro_update::UpdateDownloadRequest request;
    request.ownerRepo = ownerRepo;
    request.tag = release.tag;
    request.assetName = kuro_update::kWindowsProgramAsset;
    request.expectedSha256 = release.sha256;
    request.expectedBytes = release.fileBytes;
    request.userAgent = L"KuroCat-update-download-test/1";

    std::string fromGitHub, fromCloud;
    Progress gitHubProgress, cloudProgress;

    request.source = kuro_update::UpdateSource::GitHub;
    kuro_update::UpdateDownloadResult gitHub = timedDownload(request, fromGitHub, onProgress, &gitHubProgress);
    std::string line = "from GitHub: ";
    line += gitHub.ok ? "ok" : errorName(gitHub.error);
    if (gitHub.httpStatus) { char s[40]; std::snprintf(s, sizeof(s), " (HTTP %lu)", gitHub.httpStatus); line += s; }
    line += ", " + std::to_string(gitHub.bytes) + " bytes, host ";
    for (wchar_t c : gitHub.host) line += (char)c;
    char took[30]; std::snprintf(took, sizeof(took), " in %.1f s", g_lastSeconds); line += took;
    std::printf("%s\n", line.c_str());
    check(gitHub.ok, "the file of the release downloads from GitHub and has the SHA-256 GitHub published");
    check(gitHubProgress.calls > 0 && gitHubProgress.lastReceived == gitHub.bytes, "the progress was reported while downloading from GitHub");

    request.source = kuro_update::UpdateSource::Cloud;
    kuro_update::UpdateDownloadResult cloud = timedDownload(request, fromCloud, onProgress, &cloudProgress);
    line = "from the cloud folder: ";
    line += cloud.ok ? "ok" : errorName(cloud.error);
    if (cloud.httpStatus) { char s[40]; std::snprintf(s, sizeof(s), " (HTTP %lu)", cloud.httpStatus); line += s; }
    line += ", " + std::to_string(cloud.bytes) + " bytes, host ";
    for (wchar_t c : cloud.host) line += (char)c;
    char took2[30]; std::snprintf(took2, sizeof(took2), " in %.1f s", g_lastSeconds); line += took2;
    std::printf("%s\n", line.c_str());
    check(cloud.ok, "the same file downloads from the cloud folder and has the SHA-256 GitHub published");
    check(gitHub.ok && cloud.ok && fromGitHub == fromCloud, "both places hand out the same bytes");
    check(cloud.ok || cloud.error != kuro_update::UpdateDownloadError::NoConnection, "the cloud disk can be reached without a proxy");

    // A file that is not the one GitHub published is never handed back.
    if (cloud.ok) {
        std::string bytes;
        kuro_update::UpdateDownloadRequest wrong = request;
        wrong.expectedSha256[0] = wrong.expectedSha256[0] == '0' ? '1' : '0';
        kuro_update::UpdateDownloadResult r = timedDownload(wrong, bytes);
        check(!r.ok && r.error == kuro_update::UpdateDownloadError::ChecksumMismatch && bytes.empty(),
              "a download whose SHA-256 is not the published one is rejected and nothing is handed back");

        kuro_update::UpdateDownloadRequest sized = request;
        ++sized.expectedBytes;
        r = timedDownload(sized, bytes);
        check(!r.ok && r.error == kuro_update::UpdateDownloadError::SizeMismatch && bytes.empty(),
              "a file of another size than GitHub stated is rejected");

        kuro_update::UpdateDownloadRequest missing = request;
        const std::string realTag = missing.tag;
        missing.tag = realTag + "-missing0";
        r = timedDownload(missing, bytes);
        check(!r.ok && r.error == kuro_update::UpdateDownloadError::HttpError && r.httpStatus == 404 && bytes.empty(),
              "a release whose files are not in the cloud folder is reported as not found there (404)");
        missing.tag = realTag;
    }

    {
        std::string bytes;
        kuro_update::UpdateDownloadRequest bad = request;
        bad.tag = "v1.8.8/../..";
        kuro_update::UpdateDownloadResult r = timedDownload(bad, bytes);
        check(!r.ok && r.error == kuro_update::UpdateDownloadError::BadAddress && bytes.empty(), "a tag that cannot be an address gives no download");
        bad.tag = release.tag;
        bad.expectedSha256.clear();
        r = timedDownload(bad, bytes);
        check(!r.ok && r.error == kuro_update::UpdateDownloadError::BadAddress && bytes.empty(), "no download without the SHA-256 from GitHub");
    }

    std::printf(failures ? "\n%d check(s) failed.\n" : "\nAll checks hold.\n", failures);
    return failures ? 1 : 0;
}
