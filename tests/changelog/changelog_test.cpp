// changelog_test.cpp — the texts of the window «Что нового» (shared/Changelog.hpp):
//   1. they are for the version the platforms carry, so that the window never shows the list of
//      an older version under a newer number;
//   2. the three languages of a list are alike: as many lines, each of the same kind;
//   3. every line says something: a paragraph, one of its details, or the gap between two.
//
//   c++ -std=c++17 -O2 -I shared tests/changelog/changelog_test.cpp -o changelog_test && changelog_test
//
// Exit code 0 when every check holds. The repository files are found from this file's place.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "Changelog.hpp"

namespace {

int failures = 0;

void check(bool holds, const std::string& what) {
    if (!holds) ++failures;
    std::printf("%s  %s\n", holds ? "ok  " : "FAIL", what.c_str());
}

/// The repository root: this file lies in tests/changelog/ under it.
std::string repositoryRoot() {
    std::string here = __FILE__;                      // .../tests/changelog/changelog_test.cpp
    for (int directory = 0; directory < 3; ++directory) {
        const size_t slash = here.find_last_of("/\\");
        if (slash == std::string::npos) break;
        here.erase(slash);
    }
    return here;
}

std::string fileContents(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    std::ostringstream text;
    text << f.rdbuf();
    return text.str();
}

/// What a source writes between `before` and `after` first after `start` in the file.
std::string textBetween(const std::string& file, const std::string& start, const std::string& before,
                        const std::string& after) {
    const std::string text = fileContents(file);
    const size_t from0 = start.empty() ? 0 : text.find(start);
    if (from0 == std::string::npos) return "";
    const size_t at = text.find(before, from0);
    if (at == std::string::npos) return "";
    const size_t from = at + before.size();
    const size_t end = text.find(after, from);
    return end == std::string::npos ? "" : text.substr(from, end - from);
}

std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> lines;
    size_t from = 0;
    for (;;) {
        const size_t nl = text.find('\n', from);
        if (nl == std::string::npos) break;
        lines.push_back(text.substr(from, nl - from));
        from = nl + 1;
    }
    return lines;
}

/// "paragraph" for a line that begins one, "detail" for one line of its details, "" for the rest.
std::string kindOf(const std::string& line) {
    if (line.rfind("\xE2\x80\xA2 ", 0) == 0) return "paragraph";   // begins with "• "
    if (line.rfind("\xE2\x80\x94 ", 0) == 0) return "detail";     // begins with "— "
    return "";
}

} // namespace

int main() {
    std::string root = repositoryRoot();
    if (fileContents(root + "/shared/Changelog.hpp").empty()) root = ".";   // compiled from the repository root

    // 1. the texts are for the version the platforms carry
    const std::string windowsVersion = textBetween(root + "/windows/src/main.cpp", "", "APP_VERSION = L\"", "\"");
    const std::string linuxVersion = textBetween(root + "/linux/src/main.cpp", "", "KUROCAT_VERSION_STR \"", "\"");
    const std::string macVersion = textBetween(root + "/Resources/Info.plist", "CFBundleShortVersionString", "<string>", "</string>");
    check(windowsVersion == kuro_changelog::kVersion, "the texts are for the version of the Windows program (" + windowsVersion + ")");
    check(linuxVersion == kuro_changelog::kVersion, "the texts are for the version of the Linux program (" + linuxVersion + ")");
    check(macVersion == kuro_changelog::kVersion, "the macOS program carries the same version (" + macVersion + ")");

    // 2 and 3: the languages of a list are alike, and every line says something
    struct List { const char* name; const char* (*text)(int); };
    const List lists[] = { {"Windows", kuro_changelog::windowsText}, {"Linux", kuro_changelog::linuxText} };
    const char* languageNames[] = {"Chinese", "English", "Russian"};
    for (const List& list : lists) {
        std::vector<std::vector<std::string>> lines(kuro_i18n::LANG_COUNT);
        for (int language = 0; language < kuro_i18n::LANG_COUNT; ++language) {
            const std::string text(list.text(language));
            const std::string name = std::string(list.name) + ", " + languageNames[language];
            check(text.size() > 1 && text[text.size() - 1] == '\n' && text[text.size() - 2] != '\n',
                  name + ": the text ends with one line feed");
            lines[language] = splitLines(text);
            check(!lines[language].empty() && kindOf(lines[language].front()) == "paragraph",
                  name + ": the text begins with a paragraph");
            for (size_t i = 0; i < lines[language].size(); ++i) {
                const std::string kind = kindOf(lines[language][i]);
                check(kind.empty() ? lines[language][i].empty() : lines[language][i].size() > 3,
                      name + ": line " + std::to_string(i + 1) + " is a paragraph, one of its details, or the gap between two");
            }
        }
        for (int language = 1; language < kuro_i18n::LANG_COUNT; ++language) {
            const std::string name = std::string(list.name) + ": " + languageNames[language] + " and Chinese";
            check(lines[language].size() == lines[0].size(), name + " have as many lines");
            const size_t count = (std::min)(lines[language].size(), lines[0].size());
            bool alike = true;
            for (size_t i = 0; i < count; ++i) alike = alike && kindOf(lines[language][i]) == kindOf(lines[0][i]);
            check(alike, name + " have a paragraph, a detail or a gap on the same lines");
        }
    }

    if (failures) std::printf("\n%d check(s) failed.\n", failures);
    else std::printf("\nchangelog-test: all checks passed.\n");
    return failures ? 1 : 0;
}
