// update_download_test.cpp — the parts of windows/src/UpdateDownload.hpp that need no network:
// the text form of the token of the cloud link, the measuring of a file, and putting the checked
// file of a newer version in place of the program. Run after any change to the header:
//
//   cl /nologo /std:c++17 /O2 /EHsc /utf-8 /I shared /I windows/src tests\update-download\update_download_test.cpp /Fe:update_download_test.exe winhttp.lib
//   update_download_test.exe
//
// Exit code 0 when every check holds.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdio>
#include <algorithm>
#include <string>
#include <vector>

#include "UpdateDownload.hpp"

namespace {

int failures = 0;

void check(bool holds, const char* what) {
    std::printf("%s  %s\n", holds ? "ok   " : "FAIL ", what);
    if (!holds) ++failures;
}

void writeBytes(const std::wstring& path, const std::string& bytes) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(file, bytes.data(), (DWORD)bytes.size(), &written, nullptr);
        CloseHandle(file);
    }
}

/// A folder of its own under the temporary folder, with the files of the test.
struct Scratch {
    std::wstring folder;
    Scratch() {
        wchar_t temp[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, temp);
        wchar_t name[64] = {};
        swprintf(name, 64, L"kurocat-update-test-%lu-%lu", (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount());
        folder = std::wstring(temp) + name;
        RemoveAll();
        CreateDirectoryW(folder.c_str(), nullptr);
    }
    void RemoveAll() {
        // Whatever an earlier run left: the files first, then the folders, deepest first.
        std::vector<std::wstring> folders{ folder };
        std::vector<std::wstring> stack{ folder };
        while (!stack.empty()) {
            const std::wstring dir = stack.back();
            stack.pop_back();
            WIN32_FIND_DATAW data = {};
            HANDLE find = FindFirstFileW((dir + L"\\*").c_str(), &data);
            if (find != INVALID_HANDLE_VALUE) {
                do {
                    const std::wstring name = data.cFileName;
                    if (name == L"." || name == L"..") continue;
                    const std::wstring path = dir + L"\\" + name;
                    if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                        stack.push_back(path);
                        folders.push_back(path);
                    } else {
                        DeleteFileW(path.c_str());
                    }
                } while (FindNextFileW(find, &data));
                FindClose(find);
            }
        }
        // A folder goes only when its own folders are gone: the deepest ones first. Until this
        // was done, every run of the test left its empty folder in the temporary folder.
        std::sort(folders.begin(), folders.end(), [](const std::wstring& a, const std::wstring& b) { return a.size() > b.size(); });
        for (const std::wstring& dir : folders) RemoveDirectoryW(dir.c_str());
    }
    std::wstring path(const wchar_t* name) const { return folder + L"\\" + name; }
};

} // namespace

int main() {
    // The token of the cloud link goes into the request in its Basic text form.
    check(kuro_update::base64Text("") == "", "nothing in the alphabet of 64 makes nothing");
    check(kuro_update::base64Text("f") == "Zg==" && kuro_update::base64Text("fo") == "Zm8=" && kuro_update::base64Text("foo") == "Zm9v",
          "the text form of 64 is the usual one (RFC 4648)");
    check(kuro_update::base64Text(std::string(kuro_update::kCloudShareToken) + ":") == "WmJnZXAzYktqVFppajM5Og==",
          "the token of the cloud link with its empty password has its known text form");

    Scratch scratch;
    const std::string known = "The quick brown fox jumps over the lazy dog";
    writeBytes(scratch.path(L"checked.bin"), known);
    // SHA-256 of that sentence, as every reference gives it.
    const std::string knownSha = "d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592";
    check(kuro_update::fileSha256(scratch.path(L"checked.bin")) == knownSha, "a file is measured by SHA-256");
    check(kuro_update::fileSha256(scratch.path(L"not-there.bin")).empty(), "a file that is not there has no measure");
    // A path outside the ASCII range: the name of a user may hold any letters.
    const std::wstring cyrillic = scratch.path(L"\u041A\u043E\u0442 \u0442\u0435\u0441\u0442.bin");
    writeBytes(cyrillic, known);
    check(kuro_update::fileSha256(cyrillic) == knownSha, "a file whose name is not in ASCII is measured too");

    // The checked file of a newer version takes the place of the program.
    std::wstring program;
    const std::wstring target = scratch.path(L"program\\KuroCat.exe");
    CreateDirectoryW(scratch.path(L"program").c_str(), nullptr);
    writeBytes(target, "the old version");
    const std::wstring fallback = scratch.path(L"own programs\\KuroCat\\KuroCat.exe");
    check(kuro_update::placeUpdateFile(scratch.path(L"checked.bin"), target, knownSha, fallback, program) == kuro_update::UpdateApplyResult::Installed
              && program == target && kuro_update::fileSha256(target) == knownSha,
          "the checked file replaces the program where the program is");
    check(kuro_update::fileSha256(fallback).empty(), "nothing is put among the user's own programs when the program's folder can be written to");

    writeBytes(target, "the old version");
    check(kuro_update::placeUpdateFile(scratch.path(L"checked.bin"), target, std::string(64, '0'), fallback, program) == kuro_update::UpdateApplyResult::NotTheCheckedFile
              && program.empty() && kuro_update::fileSha256(target) == kuro_update::sha256Hex("the old version"),
          "a file without the published SHA-256 is not put anywhere, and the program in place stays as it was");

    // A program in a folder that cannot be: the new version goes among the user's own programs.
    writeBytes(scratch.path(L"blocker"), "a file where a folder would be needed");
    const std::wstring impossible = scratch.path(L"blocker\\program\\KuroCat.exe");
    program.clear();
    const ULONGLONG started = GetTickCount64();
    check(kuro_update::placeUpdateFile(scratch.path(L"checked.bin"), impossible, knownSha, fallback, program) == kuro_update::UpdateApplyResult::Installed
              && program == fallback && kuro_update::fileSha256(fallback) == knownSha,
          "when the program's folder cannot be written to, the new version is put among the user's own programs and started from there");
    check(GetTickCount64() - started < 2000, "a folder that cannot be there is not waited for");
    DeleteFileW(fallback.c_str());
    program.clear();
    check(kuro_update::placeUpdateFile(scratch.path(L"checked.bin"), impossible, knownSha, L"", program) == kuro_update::UpdateApplyResult::CouldNotCopy && program.empty(),
          "with no other place to put it, nothing is written and it is said so");

    check(kuro_update::kMaxUpdateFileBytes == 64ull * 1024 * 1024, "at most 64 MiB are ever read for a new version");
    check(std::string(kuro_update::cloudAssetPath("v1.8.8", "KuroCat.exe")) == "/public.php/webdav/KuroCat/releases/v1.8.8/KuroCat.exe",
          "the file of a release lies in the cloud folder under the tag of the release");

    scratch.RemoveAll();
    std::printf(failures ? "\n%d check(s) failed.\n" : "\nAll checks hold.\n", failures);
    return failures ? 1 : 0;
}
