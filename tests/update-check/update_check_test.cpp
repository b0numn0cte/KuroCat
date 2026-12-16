// What the program needs to look for a newer release of its own repository: reading GitHub's
// answer, comparing versions, turning the description of a release into text for a dialog, and
// the proxy address such a request may go through. Everything here is pure text work — no test
// touches the network.
#include "UpdateVerify.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int g_failed = 0;
static int g_checks = 0;

static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAIL: %s\n", what);
    }
}

static void checkEqual(const std::string& got, const std::string& want, const char* what) {
    ++g_checks;
    if (got != want) {
        ++g_failed;
        std::printf("FAIL: %s\n  got:  [%s]\n  want: [%s]\n", what, got.c_str(), want.c_str());
    }
}

static std::string numbers(const std::string& tag) {
    std::vector<long> parts;
    if (!kuro_update::readVersionNumbers(tag, parts)) return "no version";
    std::string s;
    for (long p : parts) {
        if (!s.empty()) s += ",";
        s += std::to_string(p);
    }
    return s;
}

static bool contains(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

// The description of the v1.8.5 release of b0numn0cte/KuroCat, shortened: the same headings,
// steps and bullets as the real one.
static const char* kReleaseBody =
    "Готовая сборка для **Windows** — интерфейс всегда на русском языке.\n"
    "\n"
    "**Скачать и запустить**\n"
    "1. Скачайте `KuroCat.exe` — один файл (2,5 МБ), установка не нужна.\n"
    "2. Если старый KuroCat.exe запущен, закройте его перед заменой файла (иначе Windows не даст перезаписать файл). При запуске из другой папки новая версия заменяет старую сама.\n"
    "3. Запустите файл: кот появится на рабочем столе, значок — в системном трее.\n"
    "\n"
    "**Что нового**\n"
    "- Меню в трее стало короче: в нём остались статус, статистика, скрытие и показ кота, выбор скина, галочка «Запускать вместе с Windows», «Настройки…» и выход.\n"
    "- Плагины, мастерская скинов, сайт и окно «Что нового» перенесены в настройки — это четыре кнопки на вкладке «Система». Кнопка «Плагины…» открывает прежнее меню плагинов.\n"
    "- Версия программы — 1.8.5. Окно «Что нового» открывается один раз при первом запуске этой версии, а позже — кнопкой на вкладке «Система».\n"
    "\n"
    "**Что уже было**\n"
    "- Меню, настройки, подсказки и сообщения об ошибках всегда на русском.\n"
    "- Программа не проверяет и не устанавливает обновления с сайта проекта.\n";

// The answer of GET /repos/b0numn0cte/KuroCat/releases/latest, the way GitHub sends it: one
// line, with the escapes of JSON in the strings.
static std::string latestAnswer(const std::string& tag, const std::string& page, const std::string& escapedBody) {
    return std::string("{\"url\":\"https://api.github.com/repos/b0numn0cte/KuroCat/releases/484297952\","
                      "\"html_url\":\"") + page + "\",\"author\":{\"login\":\"b0numn0cte\",\"html_url\":\"https://github.com/b0numn0cte\"},"
                      "\"tag_name\":\"" + tag + "\",\"name\":\"" + tag + "\",\"draft\":false,\"prerelease\":false,"
                      "\"body\":\"" + escapedBody + "\",\"assets\":[{\"name\":\"KuroCat.exe\",\"size\":2531854,"
                      "\"browser_download_url\":\"https://github.com/b0numn0cte/KuroCat/releases/download/v1.8.5/KuroCat.exe\"}]}";
}

static void testVersionNumbers() {
    checkEqual(numbers("v1.8.6"), "1,8,6", "v1.8.6 gives 1, 8, 6");
    checkEqual(numbers("1.8.6-ru.1"), "1,8,6", "the suffix of a tag is ignored");
    checkEqual(numbers("V2.0"), "2,0", "a capital V and a two-part version");
    checkEqual(numbers("v1.8.10"), "1,8,10", "two-digit part");
    checkEqual(numbers(""), "no version", "an empty tag is no version");
    checkEqual(numbers("nightly"), "no version", "a word is no version");
    checkEqual(numbers("v2"), "no version", "one number alone is no version");
    checkEqual(numbers("1.8."), "1,8", "a trailing dot ends the last part");
}

static void testNewerVersion() {
    check(kuro_update::isNewerVersion("v1.8.7", "1.8.6"), "v1.8.7 is newer than 1.8.6");
    check(kuro_update::isNewerVersion("1.8.10", "v1.8.9"), "1.8.10 is newer than v1.8.9 (numbers, not text)");
    check(kuro_update::isNewerVersion("v1.9", "1.8.9"), "1.9 is newer than 1.8.9");
    check(kuro_update::isNewerVersion("v2.0.0", "1.9.9"), "2.0.0 is newer than 1.9.9");
    check(!kuro_update::isNewerVersion("v1.8.6", "1.8.6"), "the same version is not newer");
    check(!kuro_update::isNewerVersion("1.8.6-ru.1", "v1.8.6"), "a suffix does not make a version newer");
    check(!kuro_update::isNewerVersion("v1.8.5", "1.8.6"), "an older version is not newer");
    check(!kuro_update::isNewerVersion("nightly", "1.8.6"), "a word is never newer");
    check(!kuro_update::isNewerVersion("v1.8.7", "nightly"), "nothing is newer than a text that is no version");
}

static void testParseLatestRelease() {
    const std::string owner = "b0numn0cte/KuroCat";
    kuro_update::LatestRelease r;

    // A real answer: tag, page among the releases of the repository, description with escapes
    // (the text below is what travels over the network: \n, \u2014, \" and \\ are JSON escapes in it).
    std::string body = "Line one **bold**.\\n\\n- a\\n- b \\u2014 c \\u00ABquoted\\u00BB \\\"q\\\" \\\\ back";
    check(kuro_update::parseLatestRelease(
        latestAnswer("v1.8.7", "https://github.com/b0numn0cte/KuroCat/releases/tag/v1.8.7", body), owner, r),
        "a real answer is read");
    checkEqual(r.tag, "v1.8.7", "the tag as GitHub spells it");
    checkEqual(r.page, "https://github.com/b0numn0cte/KuroCat/releases/tag/v1.8.7", "the page of the release");
    checkEqual(r.notes, "Line one **bold**.\n\n- a\n- b \xE2\x80\x94 c \xC2\xABquoted\xC2\xBB \"q\" \\ back",
        "the description with its JSON escapes decoded (unchanged otherwise)");

    // The page in the answer lies somewhere else: the page is built from the tag instead.
    check(kuro_update::parseLatestRelease(
        latestAnswer("v1.8.7", "https://evil.example/please/run", "x"), owner, r), "an answer with a foreign page is still read");
    checkEqual(r.page, "https://github.com/b0numn0cte/KuroCat/releases/tag/v1.8.7", "a page outside the releases of the repository is replaced");
    check(kuro_update::parseLatestRelease(latestAnswer("v1.8.7", "https://github.com/chanke17/KuroCat/releases/tag/v1.8.7", "x"), owner, r),
        "the page of another repository is still an answer");
    checkEqual(r.page, "https://github.com/b0numn0cte/KuroCat/releases/tag/v1.8.7", "the releases of another repository are not accepted as the page");
    check(kuro_update::parseLatestRelease(latestAnswer("v1.8.7", "", "x"), owner, r), "an answer without a page is still read");
    checkEqual(r.page, "https://github.com/b0numn0cte/KuroCat/releases/tag/v1.8.7", "the page is built from the tag when the answer has none");

    // A tag with a suffix is a version too.
    check(kuro_update::parseLatestRelease(latestAnswer("v1.8.6-ru.1", "https://github.com/b0numn0cte/KuroCat/releases/tag/v1.8.6-ru.1", "x"), owner, r),
        "a tag with a suffix is read");
    checkEqual(r.tag, "v1.8.6-ru.1", "the tag with its suffix");

    // What is not a release with a version.
    r.tag = "unchanged";
    check(!kuro_update::parseLatestRelease("{\"message\":\"Not Found\",\"documentation_url\":\"https://docs.github.com/rest\"}", owner, r),
        "an error answer is not a release");
    check(!kuro_update::parseLatestRelease(latestAnswer("nightly-2026-12-16", "https://github.com/b0numn0cte/KuroCat/releases/tag/x", "x"), owner, r),
        "a tag without a version at its start is not read");
    check(!kuro_update::parseLatestRelease(latestAnswer("v1.8.7/../../x", "https://github.com/b0numn0cte/KuroCat/releases/tag/v1.8.7", "x"), owner, r),
        "a slash in the tag would cut the page's address short: not read");
    check(!kuro_update::parseLatestRelease(latestAnswer("v1.8.7#x", "https://github.com/b0numn0cte/KuroCat/releases/tag/v1.8.7", "x"), owner, r),
        "so would a '#': not read");
    check(!kuro_update::parseLatestRelease(latestAnswer("v1.8.7 \t", "https://github.com/b0numn0cte/KuroCat/releases/tag/v1.8.7", "x"), owner, r),
        "and a tab: not read");
    check(!kuro_update::parseLatestRelease("", owner, r), "an empty answer is not a release");
    check(!kuro_update::parseLatestRelease("{\"tag_name\":", owner, r), "a cut-off answer is not a release");
    check(!kuro_update::parseLatestRelease("[1,2]", owner, r), "something that is no object is not a release");
    checkEqual(r.tag, "", "a failed answer leaves no release behind (and no page to open)");

    // Only the address of the page has to be plain; the tag itself may have spaces and brackets.
    check(kuro_update::parseLatestRelease(latestAnswer("v1.8.7 (beta)", "https://github.com/b0numn0cte/KuroCat/releases/tag/v1.8.7%20(beta)", "x"), owner, r),
        "a tag with spaces and brackets is still a version");
    checkEqual(r.page, "https://github.com/b0numn0cte/KuroCat/releases/tag/v1.8.7%20(beta)", "its page is the one GitHub gives");

    // A page among the releases of the repository, but written in a way a browser could read
    // differently: the page built from the tag is used instead. (The escapes are those of JSON.)
    const std::string prefix = "https://github.com/b0numn0cte/KuroCat/releases/tag/v1.8.7";
    const std::string built = "https://github.com/b0numn0cte/KuroCat/releases/tag/v1.8.7";
    for (const char* bad : { "\\n", "\\\\x", " (x)", "\\u0000x", "\\t" }) {
        check(kuro_update::parseLatestRelease(latestAnswer("v1.8.7", prefix + bad, "x"), owner, r),
            "an answer with a page that is not a plain address is still read");
        checkEqual(r.page, built, "a page with whitespace, a control character or a backslash in it is replaced");
    }
    check(kuro_update::parseLatestRelease(latestAnswer("v1.8.7", "https://github.com/b0numn0cte/KuroCat/releases/", "x"), owner, r),
        "a page that is only the list of releases is still read");
    checkEqual(r.page, built, "the list of releases is not the page of the release");
}

static void testReleaseNotesText() {
    // The description of the real release: the text starts after «Что нового», bullets are
    // bullets, there is no blank line between them and no markdown mark is left.
    std::string text = kuro_update::releaseNotesText(kReleaseBody, 40, 5000);
    check(!text.empty(), "the description gives text");
    check(text.compare(0, strlen("\xD1\x87\xD1\x82\xD0\xBE \xD0\xBD\xD0\xBE\xD0\xB2\xD0\xBE\xD0\xB3\xD0\xBE"), "\xD1\x87\xD1\x82\xD0\xBE \xD0\xBD\xD0\xBE\xD0\xB2\xD0\xBE\xD0\xB3\xD0\xBE") != 0,
        "the text does not start with the heading «Что нового»: the dialog has its own");
    check(!contains(text, "\xD0\xA1\xD0\xBA\xD0\xB0\xD1\x87\xD0\xB0\xD0\xB9\xD1\x82\xD0\xB5"), "the download steps are not repeated either");   // Скачайте
    check(!contains(text, "**") && !contains(text, "`"), "no bold or code marks are left");
    check(contains(text, "\xE2\x80\xA2 \xD0\x9C\xD0\xB5\xD0\xBD\xD1\x8E \xD0\xB2 \xD1\x82\xD1\x80\xD0\xB5\xD0\xB5"), "bullets start with «• »");   // • Меню в трее
    check(contains(text, "\xD0\xB2\xD1\x8B\xD1\x85\xD0\xBE\xD0\xB4.\n\xE2\x80\xA2 \xD0\x9F\xD0\xBB\xD0\xB0\xD0\xB3\xD0\xB8\xD0\xBD\xD1\x8B"),
        "no blank line between two bullets");   // выход.\n• Плагины
    check(contains(text, "\xE2\x80\xA2 \xD0\x9C\xD0\xB5\xD0\xBD\xD1\x8E, \xD0\xBD\xD0\xB0\xD1\x81\xD1\x82\xD1\x80\xD0\xBE\xD0\xB9\xD0\xBA\xD0\xB8"),
        "after the last bullet of the section the next heading follows");   // • Меню, настройки
    check(contains(text, "\xD0\xA7\xD1\x82\xD0\xBE \xD1\x83\xD0\xB6\xD0\xB5 \xD0\xB1\xD1\x8B\xD0\xBB\xD0\xBE"), "a heading that is not about what is new stays in the text");   // Что уже было

    // Too long for the dialog: the text is cut and says so.
    text = kuro_update::releaseNotesText(kReleaseBody, 4, 5000);
    check(contains(text, "\xE2\x80\xA6"), "a description that does not fit ends with «…»");
    check(text.compare(0, strlen("\xE2\x80\xA2 \xD0\x9C\xD0\xB5\xD0\xBD\xD1\x8E"), "\xE2\x80\xA2 \xD0\x9C\xD0\xB5\xD0\xBD\xD1\x8E") == 0,
        "the text that fits (here: the first bullet) is kept before the «…»");   // • Меню
    const size_t lines = 1 + (size_t)std::count(text.begin(), text.end(), '\n');
    check(lines <= 4, "no more lines than asked for");
    std::string longLine(600, 'x');
    text = kuro_update::releaseNotesText(longLine, 3, 100000);
    check(text.size() < 300 && contains(text, "\xE2\x80\xA6"), "one long line is cut as if wrapped");

    // No section about what is new: the description from its start, still cleaned.
    text = kuro_update::releaseNotesText("# Title\r\nSome *words* and [a link](https://x.y).\r\n\r\n> quoted", 40, 5000);
    checkEqual(text, "Title\nSome *words* and a link.\n\nquoted", "a description without the section, from its start, with CRLF line breaks");
    text = kuro_update::releaseNotesText("## What's New\n- first\n- second", 40, 5000);
    checkEqual(text, "\xE2\x80\xA2 first\n\xE2\x80\xA2 second", "an English heading about what is new is known too");
    text = kuro_update::releaseNotesText("Intro line\n**Changelog**\n", 40, 5000);
    checkEqual(text, "Intro line\nChangelog", "a section about what is new that is empty: the whole description");
    text = kuro_update::releaseNotesText("Only text, with one very long bullet in it that goes on and on and on and on and on and on and on.", 40, 5000);
    checkEqual(text, "Only text, with one very long bullet in it that goes on and on and on and on and on and on and on.", "a plain line is kept as it is");
    checkEqual(kuro_update::releaseNotesText("", 40, 5000), "", "no description, no text");
    checkEqual(kuro_update::releaseNotesText(" \r\n\t", 40, 5000), "", "blank lines only, no text");
    checkEqual(kuro_update::releaseNotesText("---\n* one\n* two\n<details><summary>More</summary>hidden</details>", 40, 5000),
        "\xE2\x80\xA2 one\n\xE2\x80\xA2 two\nMorehidden", "rules disappear, asterisk bullets are bullets, tags go");
    checkEqual(kuro_update::releaseNotesText("![pic](p.png) a ![pic](q.png) ![alt](r.png)", 40, 5000), "a", "images disappear altogether");
    checkEqual(kuro_update::releaseNotesText("### ### Title", 40, 5000), "Title", "all the marks of a heading go at once");

    // Only the start of a very long description is read, so none of these takes long.
    text = kuro_update::releaseNotesText(std::string(1000000, '['), 16, 1100);
    check(text.size() <= 1101, "a million brackets give a short text");
    text = kuro_update::releaseNotesText(std::string(1000000, '#'), 16, 1100);
    check(text.size() <= 1101, "a million marks of a heading give a short text");
    text = kuro_update::releaseNotesText(std::string(1000000, '<'), 16, 1100);
    check(text.size() <= 1101, "a million '<' give a short text");
    text = kuro_update::releaseNotesText(std::string(40000, 'a') + "\n- " + std::string(1000000, 'b'), 16, 1100);
    check(text.size() <= 1101 && contains(text, "\xE2\x80\xA6"), "a description far longer than what is read is cut");
    checkEqual(kuro_update::releaseNotesText(std::string(1000000, ' ') + "end", 40, 5000), "", "what comes long after the start is not read");
}

static void testCleanProxyAddress() {
    checkEqual(kuro_update::cleanProxyAddress("127.0.0.1:2080"), "127.0.0.1:2080", "an address with a port");
    checkEqual(kuro_update::cleanProxyAddress("  http://127.0.0.1:2080 \t"), "127.0.0.1:2080", "spaces and http:// are dropped");
    checkEqual(kuro_update::cleanProxyAddress("https://proxy.example:3128"), "proxy.example:3128", "https:// is dropped too");
    checkEqual(kuro_update::cleanProxyAddress("[::1]:8080"), "[::1]:8080", "an IPv6 address in brackets");
    checkEqual(kuro_update::cleanProxyAddress("proxy_corp-net.internal:8080"), "proxy_corp-net.internal:8080", "letters, digits, dots, hyphens, underscores");
    checkEqual(kuro_update::cleanProxyAddress(""), "", "nothing given");
    checkEqual(kuro_update::cleanProxyAddress("   "), "", "spaces only");
    checkEqual(kuro_update::cleanProxyAddress("localhost"), "", "a port is needed");
    checkEqual(kuro_update::cleanProxyAddress("host:"), "", "an empty port");
    checkEqual(kuro_update::cleanProxyAddress("host:abc"), "", "a port made of letters");
    checkEqual(kuro_update::cleanProxyAddress("u ser:80"), "", "a space inside is not an address");
    checkEqual(kuro_update::cleanProxyAddress("user:pass@host:80"), "", "a user name and password are not taken");
    checkEqual(kuro_update::cleanProxyAddress("host:80/path"), "", "a path is not part of it");
    checkEqual(kuro_update::cleanProxyAddress("\xD1\x85\xD0\xBE\xD1\x81\xD1\x82:80"), "", "only ASCII letters");   // хост:80
    std::string longHost(70, 'a');
    checkEqual(kuro_update::cleanProxyAddress(longHost + ":80"), "", "too long");
    checkEqual(kuro_update::cleanProxyAddress(std::string(60, 'a') + ":80"), std::string(60, 'a') + ":80", "63 characters are still allowed");
    checkEqual(kuro_update::cleanProxyAddress(std::string(61, 'a') + ":80"), "", "64 characters are not");
}

int main() {
    testVersionNumbers();
    testNewerVersion();
    testParseLatestRelease();
    testReleaseNotesText();
    testCleanProxyAddress();
    if (g_failed == 0) {
        std::printf("update-check: %d checks passed (versions, GitHub's answer, release notes as text, proxy address)\n", g_checks);
        return 0;
    }
    std::printf("update-check: %d of %d checks FAILED\n", g_failed, g_checks);
    return 1;
}
