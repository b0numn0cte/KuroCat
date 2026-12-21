// UpdateDownload.hpp — fetching the file of a release, from GitHub or from the cloud folder.
//
// Rules (see the trust model at the top of shared/UpdateVerify.hpp):
// * The file of a release comes from one of two places: the release on GitHub, or the folder of the
//   owner on the cloud disk. Both are addressed by constants and by the tag of the release; no
//   address is ever taken from an answer.
// * GitHub alone decides whether the file is the real one. The caller passes the SHA-256 (and the
//   size) GitHub published for the file of the release; a download is handed back only when the
//   whole file has arrived and its SHA-256 is that one. Nothing is read from the cloud folder as a
//   measure of anything: the folder is an open link.
// * GitHub answers a request for the file of a release with a redirect. Redirects are followed by
//   hand, to HTTPS addresses on GitHub's own hosts only, at most four times.
// * At most kMaxUpdateFileBytes are read. The download runs on a thread of its own and reports
//   its progress through a callback; the callback, or a signalled cancel event, ends it.
//
// Header-only. Windows 7 or newer, no dependencies beyond WinHTTP.
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#include <string>
#include <vector>

#include "../../shared/UpdateVerify.hpp"

namespace kuro_update {

enum class UpdateSource {
    GitHub,   // the release itself
    Cloud     // the same file in the owner's folder on the cloud disk
};

struct UpdateDownloadRequest {
    UpdateSource source = UpdateSource::Cloud;
    std::string ownerRepo;         // "user/repository" of the releases, for GitHub
    std::string tag;               // the tag of the release, as GitHub spells it
    std::string assetName;         // the file in the release, e.g. "KuroCat.exe"
    std::string expectedSha256;   // the SHA-256 GitHub published for the file (64 lowercase hex digits)
    unsigned long long expectedBytes = 0;   // its size as GitHub stated it; 0 = not stated
    std::wstring userAgent;
    std::wstring proxy;            // "host:port" from the Settings; "" = none given
};

enum class UpdateDownloadError {
    None,
    BadAddress,        // the tag or the file name cannot be a part of an address, or no checksum was given
    NoConnection,     // no server answered on any of the ways tried
    HttpError,        // a server answered, but not with the file
    BadRedirect,      // a redirect to anywhere but GitHub's own hosts over HTTPS
    TooLarge,         // more than kMaxUpdateFileBytes came
    SizeMismatch,     // not the size GitHub stated for the file
    ChecksumMismatch, // the whole file arrived, but its SHA-256 is not the one GitHub published
    CannotStart,      // the checked file could not be written as read, or the copy that installs it did not start
    Cancelled
};

struct UpdateDownloadResult {
    bool ok = false;
    UpdateDownloadError error = UpdateDownloadError::None;
    DWORD httpStatus = 0;             // for HttpError: what the server answered
    unsigned long long bytes = 0;      // how much was read before the end
    std::string sha256;               // of the whole file, when all of it arrived
    std::wstring host;                // the host that answered in the end
};

/// Called on the downloading thread while the file arrives. total is 0 while unknown. Returning
/// false ends the download (Cancelled).
using UpdateProgressFn = bool (*)(void* ctx, unsigned long long received, unsigned long long total);

inline std::string base64Text(const std::string& bytes) {
    static const char* alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        const unsigned a = (unsigned char)bytes[i];
        const unsigned b = i + 1 < bytes.size() ? (unsigned char)bytes[i + 1] : 0;
        const unsigned c = i + 2 < bytes.size() ? (unsigned char)bytes[i + 2] : 0;
        out.push_back(alphabet[a >> 2]);
        out.push_back(alphabet[((a & 3) << 4) | (b >> 4)]);
        out.push_back(i + 1 < bytes.size() ? alphabet[((b & 15) << 2) | (c >> 6)] : '=');
        out.push_back(i + 2 < bytes.size() ? alphabet[c & 63] : '=');
    }
    return out;
}

namespace detail {

inline std::wstring toWide(const std::string& s) {
    if (s.empty()) return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

/// One way to the network: a direct connection, a named proxy, or whatever Windows itself uses.
struct Route {
    enum Kind { Direct, NamedProxy, System } kind;
    std::wstring proxy;
};

/// The ways to reach a source, in the order they are tried. The cloud disk is reached directly
/// first — it is near, and needs no proxy — and then the ways the Settings know. GitHub is asked
/// the way the check for a newer version is asked, and directly as a last resort.
inline std::vector<Route> routesFor(UpdateSource source, const std::wstring& proxy) {
    std::vector<Route> routes;
    if (source == UpdateSource::Cloud) {
        routes.push_back({ Route::Direct, L"" });
        if (!proxy.empty()) routes.push_back({ Route::NamedProxy, proxy });
        routes.push_back({ Route::System, L"" });
    } else {
        if (!proxy.empty()) routes.push_back({ Route::NamedProxy, proxy });
        routes.push_back({ Route::System, L"" });
        if (!proxy.empty()) routes.push_back({ Route::Direct, L"" });
    }
    return routes;
}

inline HINTERNET openSession(const std::wstring& userAgent, const Route& route) {
    HINTERNET session = nullptr;
    switch (route.kind) {
        case Route::Direct:
            session = WinHttpOpen(userAgent.c_str(), WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            break;
        case Route::NamedProxy:
            session = WinHttpOpen(userAgent.c_str(), WINHTTP_ACCESS_TYPE_NAMED_PROXY, route.proxy.c_str(), WINHTTP_NO_PROXY_BYPASS, 0);
            break;
        case Route::System:
            session = WinHttpOpen(userAgent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            if (!session) {
                session = WinHttpOpen(userAgent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
            }
            break;
    }
    if (session) {
        // TLS 1.2, and 1.3 where the Windows has it; TLS 1.0 and 1.1 stay off.
        DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
        protocols |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
        WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols));
        // resolving, connecting, sending, receiving
        WinHttpSetTimeouts(session, 8000, 8000, 30000, 30000);
    }
    return session;
}

inline bool isCancelled(HANDLE cancelEvent) {
    return cancelEvent && WaitForSingleObject(cancelEvent, 0) == WAIT_OBJECT_0;
}

/// Reads the whole answer of an already-received request into bytesOut while measuring it.
/// Sets result.bytes, result.sha256 and result.error (or result.ok).
inline void readBody(HINTERNET request, const UpdateDownloadRequest& req, HANDLE cancelEvent,
                     UpdateProgressFn onProgress, void* progressCtx, std::string& bytesOut, UpdateDownloadResult& result) {
    unsigned long long total = 0;   // 0 = not stated
    wchar_t lengthText[32] = {};
    DWORD lengthSize = sizeof(lengthText);
    if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, lengthText, &lengthSize, WINHTTP_NO_HEADER_INDEX)) {
        unsigned long long n = 0;
        bool digits = lengthSize > sizeof(wchar_t);
        for (int i = 0; digits && i < (int)(lengthSize / sizeof(wchar_t)); ++i) {
            if (lengthText[i] == L'\0') break;
            if (lengthText[i] < L'0' || lengthText[i] > L'9' || n > kMaxUpdateFileBytes) digits = false;
            else n = n * 10 + (unsigned long long)(lengthText[i] - L'0');
        }
        if (digits && n > 0) total = n;
    }
    if (total > kMaxUpdateFileBytes) { result.error = UpdateDownloadError::TooLarge; return; }
    if (req.expectedBytes && total && total != req.expectedBytes) { result.error = UpdateDownloadError::SizeMismatch; return; }
    if (!total) total = req.expectedBytes;

    UpdateFileCheck check;
    bytesOut.clear();
    bytesOut.reserve((size_t)(total ? total : 1 << 20));
    for (;;) {
        if (isCancelled(cancelEvent)) { result.error = UpdateDownloadError::Cancelled; return; }
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request, &available)) {
            result.error = UpdateDownloadError::NoConnection;
            return;
        }
        if (available == 0) break;   // the end of the answer
        // The size of what is read at a time is decided here, not by the one who answers.
        char buffer[65536];
        const DWORD want = available < sizeof(buffer) ? available : (DWORD)sizeof(buffer);
        DWORD readBytes = 0;
        if (!WinHttpReadData(request, buffer, want, &readBytes)) { result.error = UpdateDownloadError::NoConnection; return; }
        if (readBytes == 0) break;
        if (!check.feed(buffer, readBytes)) { result.error = UpdateDownloadError::TooLarge; return; }
        bytesOut.append(buffer, readBytes);
        if (total && check.bytes() > total) { result.error = UpdateDownloadError::SizeMismatch; return; }
        if (onProgress && !onProgress(progressCtx, check.bytes(), total)) { result.error = UpdateDownloadError::Cancelled; return; }
    }
    result.bytes = check.bytes();
    result.sha256 = check.sha256Hex();
    if (req.expectedBytes && result.bytes != req.expectedBytes) { result.error = UpdateDownloadError::SizeMismatch; return; }
    if (!check.matches(req.expectedSha256, req.expectedBytes)) { result.error = UpdateDownloadError::ChecksumMismatch; return; }
    if (!beginsLikeWindowsProgram(bytesOut)) { result.error = UpdateDownloadError::ChecksumMismatch; return; }
    result.ok = true;
}

} // namespace detail

namespace detail {

/// What came of one way to the network.
enum class Outcome { Downloaded, Answered, NoAnswer, Cancelled };

/// Goes along one way: asks for the file and reads it. Returns
///   Downloaded — result.ok is set and bytesOut holds the file;
///   Answered   — a server answered, and the answer is not the file (result.error says what came);
///   NoAnswer   — no server was reached on this way (result.error is None), another way may be tried;
///   Cancelled  — the download was ended from outside.
inline Outcome runRoute(HINTERNET session, const std::string& host, const std::string& path,
                        const std::wstring& headers, const std::vector<const char*>& redirectHosts, bool followRedirects,
                        const UpdateDownloadRequest& req, HANDLE cancelEvent,
                        UpdateProgressFn onProgress, void* progressCtx, std::string& bytesOut, UpdateDownloadResult& result) {
    std::string currentHost = host;
    std::string currentPath = path;
    for (int hop = 0; hop <= 4; ++hop) {
        if (isCancelled(cancelEvent)) return Outcome::Cancelled;
        HINTERNET connection = WinHttpConnect(session, toWide(currentHost).c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (!connection) return Outcome::NoAnswer;
        HINTERNET request = WinHttpOpenRequest(connection, L"GET", toWide(currentPath).c_str(), nullptr, WINHTTP_NO_REFERER,
                                               WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (!request) { WinHttpCloseHandle(connection); return Outcome::NoAnswer; }
        // Redirects are read and followed by hand (see the top of this file).
        DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));
        Outcome outcome = Outcome::NoAnswer;
        if (!WinHttpSendRequest(request, headers.c_str(), (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
            !WinHttpReceiveResponse(request, nullptr)) {
            // No server was reached on this connection: nothing came back to look at.
            WinHttpCloseHandle(request);
            WinHttpCloseHandle(connection);
            return Outcome::NoAnswer;
        }
        {
            DWORD status = 0, statusSize = sizeof(status);
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                                &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
            result.host = toWide(currentHost);
            outcome = Outcome::Answered;
            if (status == 200) {
                readBody(request, req, cancelEvent, onProgress, progressCtx, bytesOut, result);
                if (result.ok) outcome = Outcome::Downloaded;
                else if (result.error == UpdateDownloadError::Cancelled) outcome = Outcome::Cancelled;
            } else if (status == 301 || status == 302 || status == 303 || status == 307 || status == 308) {
                wchar_t location[2048] = {};
                DWORD locationSize = sizeof(location);
                std::string nextHost, nextPath;
                bool follow = false;
                if (followRedirects && hop < 4 &&
                    WinHttpQueryHeaders(request, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, location, &locationSize, WINHTTP_NO_HEADER_INDEX)) {
                    const size_t chars = locationSize / sizeof(wchar_t);   // including the final NUL
                    std::string utf8(chars + 1, '\0');
                    int n = WideCharToMultiByte(CP_UTF8, 0, location, -1, &utf8[0], (int)utf8.size(), nullptr, nullptr);
                    utf8.resize((size_t)(n > 1 ? n - 1 : 0));
                    if (redirectTarget(utf8, redirectHosts, nextHost, nextPath)) {
                        // The next request goes to the new host and path only; the headers of this
                        // request (the name of the program, and for the cloud disk the token of the
                        // link) are sent again only to a host of the same kind.
                        if (nextHost != currentHost || nextPath != currentPath) {
                            currentHost = nextHost;
                            currentPath = nextPath;
                            follow = true;
                        }
                    }
                }
                if (follow) {
                    WinHttpCloseHandle(request);
                    WinHttpCloseHandle(connection);
                    continue;   // the next hop asks the new host and path
                } else {
                    result.error = UpdateDownloadError::BadRedirect;
                }
            } else {
                result.error = UpdateDownloadError::HttpError;
                result.httpStatus = status;
            }
        }
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connection);
        return outcome;   // Downloaded, Answered or Cancelled
    }
    result.error = UpdateDownloadError::BadRedirect;
    return Outcome::Answered;
}

} // namespace detail

/// The SHA-256 of a file, or "" when it cannot be read. The path is wide: a Windows path need not
/// fit into the system code page, and a narrow fopen would not find it.
inline std::string fileSha256(const std::wstring& path) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return std::string();
    Sha256 sha;
    char buffer[65536];
    DWORD readBytes = 0;
    while (ReadFile(file, buffer, sizeof(buffer), &readBytes, nullptr) && readBytes > 0) sha.update(buffer, readBytes);
    CloseHandle(file);
    return sha.finishHex();
}

enum class UpdateApplyResult {
    Installed,          // the checked file is in place; programPath says where the program is now
    NotTheCheckedFile,  // the file does not have the published SHA-256: nothing was touched
    CouldNotCopy        // neither place could be written to: nothing was touched
};

/// Makes the folders a file's path goes through, as far as they are missing.
inline void makeFoldersFor(const std::wstring& filePath) {
    for (size_t i = 3; i < filePath.size(); ++i) {
        if (filePath[i] == L'\\') CreateDirectoryW(filePath.substr(0, i).c_str(), nullptr);
    }
}

/// Puts the checked file of the newer version (checkedFile — the running copy of it) in place
/// of the program at targetPath. The checked file is measured once more before anything is
/// written: a file swapped for another one between the check and this start is never installed.
/// When targetPath cannot be written to (20 tries, as the old version may still hold its file for
/// a moment), the file is put to fallbackFile, when one is given. programPath receives the path
/// of the program from where the new version is to be started.
inline UpdateApplyResult placeUpdateFile(const std::wstring& checkedFile, const std::wstring& targetPath,
                                         const std::string& expectedSha256, const std::wstring& fallbackFile,
                                         std::wstring& programPath) {
    programPath.clear();
    if (!isLowerHex64(expectedSha256) || fileSha256(checkedFile) != expectedSha256) return UpdateApplyResult::NotTheCheckedFile;
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (CopyFileW(checkedFile.c_str(), targetPath.c_str(), FALSE)) {
            programPath = targetPath;
            return UpdateApplyResult::Installed;
        }
        const DWORD error = GetLastError();
        // A file held by the quitting old version is waited for; a place that is not there is not.
        if (error != ERROR_SHARING_VIOLATION && error != ERROR_ACCESS_DENIED && error != ERROR_LOCK_VIOLATION) break;
        Sleep(250);
    }
    if (!fallbackFile.empty()) {
        makeFoldersFor(fallbackFile);
        if (CopyFileW(checkedFile.c_str(), fallbackFile.c_str(), FALSE)) {
            programPath = fallbackFile;
            return UpdateApplyResult::Installed;
        }
    }
    return UpdateApplyResult::CouldNotCopy;
}

/// Downloads the file of the release named in req and hands it back in bytesOut only when it is
/// the file GitHub published: whole, of the stated size (when one was stated), with the published
/// SHA-256, and beginning like a Windows program. In every other case bytesOut is left empty and
/// result says why. Runs on the calling thread.
inline UpdateDownloadResult downloadUpdateFile(const UpdateDownloadRequest& req, std::string& bytesOut,
                                                UpdateProgressFn onProgress = nullptr, void* progressCtx = nullptr,
                                                HANDLE cancelEvent = nullptr) {
    bytesOut.clear();
    UpdateDownloadResult result;
    const bool github = req.source == UpdateSource::GitHub;
    const std::string address = github
        ? githubAssetAddress(req.ownerRepo, req.tag, req.assetName)
        : std::string("https://") + kCloudHost + cloudAssetPath(req.tag, req.assetName);
    std::string host, path;
    if (!isLowerHex64(req.expectedSha256) || !splitHttpsAddress(address, host, path)) {
        result.error = UpdateDownloadError::BadAddress;
        return result;
    }
    std::vector<const char*> redirectHosts;
    if (github) {
        for (const char* h : githubDownloadHosts()) redirectHosts.push_back(h);
    }
    // The cloud disk knows the program by the token of its link; GitHub's file of a release needs no name.
    const std::wstring headers = github
        ? std::wstring(L"Accept: application/octet-stream, */*\r\n")
        : detail::toWide("Accept: application/octet-stream, */*\r\nAuthorization: Basic "
                         + base64Text(std::string(kCloudShareToken) + ":") + "\r\n");

    for (const detail::Route& route : detail::routesFor(req.source, req.proxy)) {
        HINTERNET session = detail::openSession(req.userAgent, route);
        if (!session) continue;
        const detail::Outcome outcome = detail::runRoute(session, host, path, headers, redirectHosts, github,
                                                         req, cancelEvent, onProgress, progressCtx, bytesOut, result);
        WinHttpCloseHandle(session);
        if (outcome != detail::Outcome::NoAnswer && outcome != detail::Outcome::Cancelled) break;
        if (outcome == detail::Outcome::Cancelled) { result.error = UpdateDownloadError::Cancelled; break; }
        result = UpdateDownloadResult();   // no server on this way: the next one starts clean
    }
    if (!result.ok) {
        if (result.error == UpdateDownloadError::None) result.error = UpdateDownloadError::NoConnection;
        bytesOut.clear();
    }
    return result;
}

} // namespace kuro_update
