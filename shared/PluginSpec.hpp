// KuroCat `.kuroplugin` v1 parser, schema validator, permission whitelist, and config normalizer.
// Shared by Windows, Linux, and C++ unit tests; Sources/PluginSpec.swift mirrors this for macOS.
// Aligned with KuroCat-Workshop/plugin-schema.js (v1). Header-only, C++17, zero external deps.
#pragma once
#include "SkinSpec.hpp"
#include <cctype>
#include <iomanip>
#include <locale>
#include <set>
#include <sstream>

namespace kuro_plugin {

enum class SettingType { Boolean, Number, Select, Color };

struct ConfigValue {
    // Avoid X11 macro names (Bool, None, Status, etc.) since Linux includes <X11/Xlib.h>.
    enum class Kind { VNull, VBool, VNumber, VString } kind = Kind::VNull;
    bool b = false;
    double n = 0.0;
    std::string s;

    static ConfigValue makeBool(bool v) { ConfigValue c; c.kind = Kind::VBool; c.b = v; return c; }
    static ConfigValue makeNumber(double v) { ConfigValue c; c.kind = Kind::VNumber; c.n = v; return c; }
    static ConfigValue makeString(const std::string& v) { ConfigValue c; c.kind = Kind::VString; c.s = v; return c; }

    bool asBool(bool fallback = false) const { return kind == Kind::VBool ? b : fallback; }
    double asNumber(double fallback = 0.0) const { return kind == Kind::VNumber ? n : fallback; }
    std::string asString(const std::string& fallback = "") const { return kind == Kind::VString ? s : fallback; }

    bool operator==(const ConfigValue& o) const {
        if (kind != o.kind) return false;
        if (kind == Kind::VBool) return b == o.b;
        if (kind == Kind::VNumber) return std::fabs(n - o.n) < 1e-9;
        if (kind == Kind::VString) return s == o.s;
        return true;
    }
};

using ConfigMap = std::map<std::string, ConfigValue>;

struct SettingOption {
    std::string value;
    std::string label;
    std::string labelEn;
};

struct VisibleWhen {
    bool set = false;
    std::string key;
    bool hasEquals = false;
    ConfigValue equalsVal;
    std::vector<ConfigValue> inVals;
};

struct SettingItem {
    std::string key;
    SettingType type = SettingType::Boolean;
    std::string label;
    std::string labelEn;
    std::string group;   // "", "main", "appearance"
    std::string unit;
    std::string widget;  // "", "duration"
    double minVal = 0.0;
    double maxVal = 1.0;
    double stepVal = 0.0;
    bool hasStep = false;
    std::vector<double> presets;
    std::vector<SettingOption> options;
    VisibleWhen visibleWhen;
};

struct WebPreviewInfo {
    bool supported = true;
    std::string reason;
    std::string reasonEn;
    std::vector<std::string> requiredNativeCapabilities;
};

struct PluginManifest {
    int formatVersion = 1;
    std::string id;
    std::string name;
    std::string nameEn;
    std::string version;
    std::string author;
    std::string authorUrl;
    std::string category;
    std::string description;
    std::string descriptionEn;
    std::vector<std::string> tags;
    std::vector<std::string> tagsEn;
    std::vector<std::string> permissions;
    bool interactiveOverlay = false;
    WebPreviewInfo webPreview;
    ConfigMap defaultConfig;
    std::vector<SettingItem> settingsSchema;
    std::string entry;
    std::string createdAt;

    bool hasPermission(const std::string& perm) const {
        for (const auto& p : permissions) if (p == perm) return true;
        return false;
    }

    bool hasNativeCapability(const std::string& cap) const {
        for (const auto& c : webPreview.requiredNativeCapabilities) if (c == cap) return true;
        return false;
    }

    /// True when `s` carries CJK text (UTF-8 lead bytes of U+3000–U+9FFF scripts and fullwidth forms).
    static bool hasCjkText(const std::string& s) {
        for (unsigned char c : s) if (c == 0xE3 || (c >= 0xE4 && c <= 0xE9) || c == 0xEF) return true;
        return false;
    }

    // The interface is always Russian, so only the English variant of a manifest is ever shown;
    // a manifest that carries just a Chinese name falls back to the plugin id instead of CJK text.
    std::string localizedName(int lang = -1) const {
        int l = (lang < 0) ? kuro_i18n::currentLanguage() : kuro_i18n::clampLanguage(lang);
        if (l == kuro_i18n::LANG_ZH) return name.empty() ? nameEn : name;
        if (!nameEn.empty()) return nameEn;
        if (!hasCjkText(name)) return name;
        return id.empty() ? std::string("Без названия") : id;
    }

    std::string localizedDescription(int lang = -1) const {
        int l = (lang < 0) ? kuro_i18n::currentLanguage() : kuro_i18n::clampLanguage(lang);
        if (l == kuro_i18n::LANG_ZH) return description.empty() ? descriptionEn : description;
        if (!descriptionEn.empty()) return descriptionEn;
        return hasCjkText(description) ? std::string() : description;
    }
};

struct PluginSpec {
    static constexpr int FormatVersion = 1;
    static constexpr size_t MaxManifestBytes = 32 * 1024;
    static constexpr size_t MaxEntryBytes = 256 * 1024;
    static constexpr size_t MaxBundleBytes = 512 * 1024;

    std::string format;       // "kuroplugin"
    int formatVersion = 1;
    std::string packageType;  // optional ("web-and-desktop" / "desktop-example")
    PluginManifest manifest;
    std::string pluginHtml;
    std::string exportedAt;

    static bool isAllowedCategory(const std::string& c) {
        return c == "productivity" || c == "fx" || c == "visual" || c == "privacy" || c == "stream";
    }

    static bool isAllowedPermission(const std::string& p) {
        return p == "events:typing-rhythm"
            || p == "events:hover"
            || p == "events:password-state"
            || p == "events:capslock"
            || p == "events:skin-swap"
            || p == "overlay:render"
            || p == "cat:visual-state";
    }

    static bool isKnownNativeCapability(const std::string& c) {
        return c == "os:active-window-process"
            || c == "os:frontmost-app-bundle-id"
            || c == "desktop:auto-skin-switcher"
            || c == "desktop:always-on-top"
            || c == "desktop:global-shortcut"
            || c == "desktop:system-tray"
            || c == "os:media-session";
    }

    static std::string trim(const std::string& s) {
        size_t a = 0;
        while (a < s.size() && std::isspace((unsigned char)s[a])) ++a;
        size_t b = s.size();
        while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
        return s.substr(a, b - a);
    }

    static std::string toLowerAscii(std::string s) {
        for (char& c : s) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        return s;
    }

    static size_t utf8Length(const std::string& s) {
        size_t count = 0;
        for (unsigned char c : s) if ((c & 0xC0) != 0x80) ++count;
        return count;
    }

    static bool isValidSlug(const std::string& id) {
        if (id.size() < 2 || id.size() > 49) return false;
        auto isAlnumLower = [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); };
        if (!isAlnumLower(id[0])) return false;
        for (size_t i = 1; i < id.size(); ++i) {
            if (!isAlnumLower(id[i]) && id[i] != '-') return false;
        }
        return true;
    }

    static bool isValidSemver(const std::string& v) {
        if (v.empty() || v.size() > 48) return false;
        size_t i = 0;
        for (int part = 0; part < 3; ++part) {
            if (part > 0) {
                if (i >= v.size() || v[i] != '.') return false;
                ++i;
            }
            size_t start = i;
            while (i < v.size() && v[i] >= '0' && v[i] <= '9') ++i;
            if (i == start) return false;
        }
        if (i == v.size()) return true;
        if (v[i] != '-') return false;
        ++i;
        if (i == v.size()) return false;
        for (; i < v.size(); ++i) {
            char c = v[i];
            bool ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' || c == '-';
            if (!ok) return false;
        }
        return true;
    }

    static bool isValidCalendarDate(const std::string& s) {
        if (s.size() != 10 || s[4] != '-' || s[7] != '-') return false;
        for (size_t i : {0u, 1u, 2u, 3u, 5u, 6u, 8u, 9u}) {
            if (s[i] < '0' || s[i] > '9') return false;
        }
        int y = (s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0');
        int mo = (s[5] - '0') * 10 + (s[6] - '0');
        int d = (s[8] - '0') * 10 + (s[9] - '0');
        if (y < 2020 || y > 2100 || mo < 1 || mo > 12 || d < 1) return false;
        static const int mdays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        int maxD = mdays[mo - 1];
        if (mo == 2 && ((y % 4 == 0 && y % 100 != 0) || (y % 400 == 0))) maxD = 29;
        return d <= maxD;
    }

    static bool isValidSettingKey(const std::string& k) {
        if (k.empty() || k.size() > 40) return false;
        auto isAlpha = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
        if (!isAlpha(k[0])) return false;
        for (size_t i = 1; i < k.size(); ++i) {
            char c = k[i];
            if (!isAlpha(c) && !(c >= '0' && c <= '9') && c != '_') return false;
        }
        return true;
    }

    static bool normalizeHexColor(const std::string& raw, std::string& out) {
        std::string s = trim(raw);
        if (s.size() != 4 && s.size() != 7) return false;
        if (s[0] != '#') return false;
        for (size_t i = 1; i < s.size(); ++i) {
            if (!std::isxdigit((unsigned char)s[i])) return false;
        }
        if (s.size() == 4) {
            out.clear();
            out.reserve(7);
            out.push_back('#');
            for (size_t i = 1; i < 4; ++i) {
                char u = (char)std::toupper((unsigned char)s[i]);
                out.push_back(u);
                out.push_back(u);
            }
            return true;
        }
        out = s;
        for (size_t i = 1; i < out.size(); ++i) out[i] = (char)std::toupper((unsigned char)out[i]);
        return true;
    }

    static bool isStepAligned(double val, double minVal, double stepVal) {
        if (!std::isfinite(stepVal) || stepVal <= 0.0) return true;
        double offset = (val - minVal) / stepVal;
        return std::fabs(offset - std::round(offset)) < 1e-6;
    }

    static bool isIdentChar(char c) {
        return std::isalnum((unsigned char)c) || c == '_' || c == '$';
    }

    static bool containsWord(const std::string& hay, const std::string& word) {
        size_t pos = 0;
        while ((pos = hay.find(word, pos)) != std::string::npos) {
            bool leftOk = (pos == 0) || !isIdentChar(hay[pos - 1]);
            bool rightOk = (pos + word.size() >= hay.size()) || !isIdentChar(hay[pos + word.size()]);
            if (leftOk && rightOk) return true;
            pos += word.size();
        }
        return false;
    }

    static bool containsWordCall(const std::string& hay, const std::string& word) {
        size_t pos = 0;
        while ((pos = hay.find(word, pos)) != std::string::npos) {
            bool leftOk = (pos == 0) || !isIdentChar(hay[pos - 1]);
            size_t j = pos + word.size();
            while (j < hay.size() && std::isspace((unsigned char)hay[j])) ++j;
            if (leftOk && j < hay.size() && hay[j] == '(') return true;
            pos += word.size();
        }
        return false;
    }

    static bool containsNewFunction(const std::string& hay) {
        size_t pos = 0;
        while ((pos = hay.find("new", pos)) != std::string::npos) {
            bool leftOk = (pos == 0) || !isIdentChar(hay[pos - 1]);
            size_t j = pos + 3;
            if (leftOk && j < hay.size() && std::isspace((unsigned char)hay[j])) {
                while (j < hay.size() && std::isspace((unsigned char)hay[j])) ++j;
                if (hay.compare(j, 8, "Function") == 0) {
                    j += 8;
                    while (j < hay.size() && std::isspace((unsigned char)hay[j])) ++j;
                    if (j < hay.size() && hay[j] == '(') return true;
                }
            }
            pos += 3;
        }
        return false;
    }

    static bool hasTagWithAttr(const std::string& lowerHtml, const std::string& tagName, const std::string& attrName, bool remoteOnly) {
        std::string needle = "<" + tagName;
        size_t pos = 0;
        while ((pos = lowerHtml.find(needle, pos)) != std::string::npos) {
            size_t after = pos + needle.size();
            if (after < lowerHtml.size() && (std::isspace((unsigned char)lowerHtml[after]) || lowerHtml[after] == '>' || lowerHtml[after] == '/')) {
                size_t close = lowerHtml.find('>', after);
                if (close == std::string::npos) close = lowerHtml.size();
                std::string tag = lowerHtml.substr(after, close - after);
                size_t ap = 0;
                while ((ap = tag.find(attrName, ap)) != std::string::npos) {
                    bool leftOk = (ap == 0) || !isIdentChar(tag[ap - 1]);
                    size_t j = ap + attrName.size();
                    while (j < tag.size() && std::isspace((unsigned char)tag[j])) ++j;
                    if (leftOk && j < tag.size() && tag[j] == '=') {
                        ++j;
                        while (j < tag.size() && std::isspace((unsigned char)tag[j])) ++j;
                        if (j < tag.size() && (tag[j] == '"' || tag[j] == '\'')) ++j;
                        while (j < tag.size() && std::isspace((unsigned char)tag[j])) ++j;
                        if (!remoteOnly) return true;
                        if (tag.compare(j, 7, "http://") == 0 || tag.compare(j, 8, "https://") == 0 || tag.compare(j, 2, "//") == 0) {
                            return true;
                        }
                    }
                    ap += attrName.size();
                }
            }
            pos += needle.size();
        }
        return false;
    }

    static bool hasTag(const std::string& lowerHtml, const std::string& tagName) {
        std::string needle = "<" + tagName;
        size_t pos = 0;
        while ((pos = lowerHtml.find(needle, pos)) != std::string::npos) {
            size_t after = pos + needle.size();
            if (after < lowerHtml.size() && (std::isspace((unsigned char)lowerHtml[after]) || lowerHtml[after] == '>' || lowerHtml[after] == '/')) {
                return true;
            }
            pos += needle.size();
        }
        return false;
    }

    static bool hasMetaRefresh(const std::string& lowerHtml) {
        size_t pos = 0;
        while ((pos = lowerHtml.find("<meta", pos)) != std::string::npos) {
            size_t after = pos + 5;
            if (after < lowerHtml.size() && std::isspace((unsigned char)lowerHtml[after])) {
                size_t close = lowerHtml.find('>', after);
                if (close == std::string::npos) close = lowerHtml.size();
                std::string tag = lowerHtml.substr(after, close - after);
                size_t hp = tag.find("http-equiv");
                if (hp != std::string::npos && tag.find("refresh", hp) != std::string::npos) return true;
            }
            pos += 5;
        }
        return false;
    }

    static bool hasRemoteCssImport(const std::string& lowerHtml) {
        size_t pos = 0;
        while ((pos = lowerHtml.find("@import", pos)) != std::string::npos) {
            size_t j = pos + 7;
            while (j < lowerHtml.size() && std::isspace((unsigned char)lowerHtml[j])) ++j;
            if (lowerHtml.compare(j, 4, "url(") == 0) {
                j += 4;
                while (j < lowerHtml.size() && std::isspace((unsigned char)lowerHtml[j])) ++j;
            }
            if (j < lowerHtml.size() && (lowerHtml[j] == '"' || lowerHtml[j] == '\'')) ++j;
            while (j < lowerHtml.size() && std::isspace((unsigned char)lowerHtml[j])) ++j;
            if (lowerHtml.compare(j, 7, "http://") == 0 || lowerHtml.compare(j, 8, "https://") == 0 || lowerHtml.compare(j, 2, "//") == 0) {
                return true;
            }
            pos += 7;
        }
        return false;
    }

    static bool hasRemoteEsModuleImport(const std::string& html) {
        size_t pos = 0;
        while ((pos = html.find("import", pos)) != std::string::npos) {
            bool leftOk = (pos == 0) || !isIdentChar(html[pos - 1]);
            size_t j = pos + 6;
            bool rightOk = (j >= html.size()) || !isIdentChar(html[j]);
            if (leftOk && rightOk) {
                while (j < html.size() && std::isspace((unsigned char)html[j])) ++j;
                if (j < html.size() && html[j] == '(') {
                    // Dynamic import("https://...") or import(`https://...`) or import('//...')
                    ++j;
                    while (j < html.size() && std::isspace((unsigned char)html[j])) ++j;
                    if (j < html.size() && (html[j] == '"' || html[j] == '\'' || html[j] == '`')) {
                        ++j;
                        while (j < html.size() && std::isspace((unsigned char)html[j])) ++j;
                        std::string head = toLowerAscii(html.substr(j, 8));
                        if (head.rfind("http://", 0) == 0 || head.rfind("https://", 0) == 0 || head.rfind("//", 0) == 0) {
                            return true;
                        }
                    }
                } else if (j < html.size() && (html[j] == '"' || html[j] == '\'')) {
                    // Bare side-effect ES import "https://..." or import '//...'
                    ++j;
                    while (j < html.size() && std::isspace((unsigned char)html[j])) ++j;
                    std::string head = toLowerAscii(html.substr(j, 8));
                    if (head.rfind("http://", 0) == 0 || head.rfind("https://", 0) == 0 || head.rfind("//", 0) == 0) {
                        return true;
                    }
                } else {
                    // Static ES import ... from "https://..." (bounded scan to semicolon or newline*2)
                    size_t limit = std::min(html.size(), j + 256);
                    size_t semi = html.find(';', j);
                    if (semi != std::string::npos && semi < limit) limit = semi;
                    size_t fp = html.find("from", j);
                    if (fp != std::string::npos && fp < limit) {
                        bool fLeft = !isIdentChar(html[fp - 1]);
                        size_t k = fp + 4;
                        bool fRight = (k < html.size()) && !isIdentChar(html[k]);
                        if (fLeft && fRight) {
                            while (k < limit && std::isspace((unsigned char)html[k])) ++k;
                            if (k < limit && (html[k] == '"' || html[k] == '\'')) {
                                ++k;
                                while (k < limit && std::isspace((unsigned char)html[k])) ++k;
                                std::string head = toLowerAscii(html.substr(k, 8));
                                if (head.rfind("http://", 0) == 0 || head.rfind("https://", 0) == 0 || head.rfind("//", 0) == 0) {
                                    return true;
                                }
                            }
                        }
                    }
                }
            }
            pos += 6;
        }
        return false;
    }

    static bool validatePluginHtml(const std::string& html, bool required, std::string& error) {
        if (html.size() > MaxEntryBytes) {
            error = kuro_i18n::tr("插件入口 HTML 超过 256 KB 上限", "Plugin HTML exceeds the 256 KB limit", "HTML плагина превышает лимит 256 КБ");
            return false;
        }
        std::string trimmed = trim(html);
        if (trimmed.empty()) {
            if (required) {
                error = kuro_i18n::tr("插件缺少有效的 plugin.html 内容", "Plugin is missing valid plugin.html content", "В плагине отсутствует содержимое plugin.html");
                return false;
            }
            return true;
        }
        std::string lower = toLowerAscii(html);
        if (hasTagWithAttr(lower, "script", "src", false)) {
            error = kuro_i18n::tr("插件安全检查未通过：禁止引用外部脚本 (<script src>)", "Security check failed: external <script src> is not allowed", "Проверка безопасности не пройдена: запрещён внешний <script src>");
            return false;
        }
        if (hasTagWithAttr(lower, "link", "href", true) || hasRemoteCssImport(lower)) {
            error = kuro_i18n::tr("插件安全检查未通过：禁止外部远程样式或资源", "Security check failed: remote stylesheets/resources are not allowed", "Проверка безопасности не пройдена: запрещены удалённые стили и ресурсы");
            return false;
        }
        if (hasRemoteEsModuleImport(html)) {
            error = kuro_i18n::tr("插件安全检查未通过：禁止远程 ES Module import", "Security check failed: remote ES module import is not allowed", "Проверка безопасности не пройдена: запрещён удалённый ES Module import");
            return false;
        }
        if (containsWord(html, "fetch") || containsWord(html, "XMLHttpRequest") ||
            containsWord(html, "WebSocket") || containsWord(html, "EventSource") ||
            html.find("navigator.sendBeacon") != std::string::npos) {
            error = kuro_i18n::tr("插件安全检查未通过：禁止网络请求 API", "Security check failed: network request APIs are not allowed", "Проверка безопасности не пройдена: запрещены сетевые API");
            return false;
        }
        if (containsWordCall(html, "eval") || containsNewFunction(html)) {
            error = kuro_i18n::tr("插件安全检查未通过：禁止动态执行代码 (eval / Function)", "Security check failed: dynamic code execution (eval / Function) is not allowed", "Проверка безопасности не пройдена: запрещено динамическое выполнение кода (eval / Function)");
            return false;
        }
        if (html.find("window.top") != std::string::npos || html.find("top.document") != std::string::npos ||
            html.find("parent.document") != std::string::npos || html.find("document.cookie") != std::string::npos ||
            html.find("document.domain") != std::string::npos) {
            error = kuro_i18n::tr("插件安全检查未通过：禁止访问跨沙箱宿主上下文", "Security check failed: cross-sandbox host access is not allowed", "Проверка безопасности не пройдена: запрещён доступ к контексту хоста");
            return false;
        }
        if (hasTag(lower, "iframe") || hasTag(lower, "object") || hasTag(lower, "embed")) {
            error = kuro_i18n::tr("插件安全检查未通过：禁止内嵌子帧或外部对象", "Security check failed: nested <iframe>/<object>/<embed> is not allowed", "Проверка безопасности не пройдена: запрещены <iframe>/<object>/<embed>");
            return false;
        }
        if (hasMetaRefresh(lower) || hasTag(lower, "base")) {
            error = kuro_i18n::tr("插件安全检查未通过：禁止文档跳转或 <base>", "Security check failed: meta refresh or <base> is not allowed", "Проверка безопасности не пройдена: запрещены meta refresh и <base>");
            return false;
        }
        if (html.find("location.href") != std::string::npos || html.find("location.assign") != std::string::npos ||
            html.find("location.replace") != std::string::npos || html.find("window.open") != std::string::npos) {
            error = kuro_i18n::tr("插件安全检查未通过：禁止脚本导航或弹窗", "Security check failed: script navigation or window.open is not allowed", "Проверка безопасности не пройдена: запрещена навигация скриптом или window.open");
            return false;
        }
        return true;
    }

    static ConfigValue coerceSettingValue(const SettingItem& item, const ConfigValue* rawVal, const ConfigValue& fallback) {
        if (!rawVal || rawVal->kind == ConfigValue::Kind::VNull) return fallback;
        switch (item.type) {
            case SettingType::Boolean:
                return rawVal->kind == ConfigValue::Kind::VBool ? *rawVal : ConfigValue::makeBool(fallback.asBool());
            case SettingType::Number: {
                if (rawVal->kind != ConfigValue::Kind::VNumber || !std::isfinite(rawVal->n)) return fallback;
                double clamped = std::max(item.minVal, std::min(item.maxVal, rawVal->n));
                if (item.hasStep && item.stepVal > 0.0) {
                    double steps = std::round((clamped - item.minVal) / item.stepVal);
                    double snapped = std::max(item.minVal, std::min(item.maxVal, item.minVal + steps * item.stepVal));
                    // Round small floating-point noise
                    double rounded = std::round(snapped * 1000000.0) / 1000000.0;
                    return ConfigValue::makeNumber(rounded);
                }
                return ConfigValue::makeNumber(clamped);
            }
            case SettingType::Color: {
                if (rawVal->kind == ConfigValue::Kind::VString) {
                    std::string norm;
                    if (normalizeHexColor(rawVal->s, norm)) return ConfigValue::makeString(norm);
                }
                std::string fb;
                if (normalizeHexColor(fallback.asString("#B45309"), fb)) return ConfigValue::makeString(fb);
                return ConfigValue::makeString("#B45309");
            }
            case SettingType::Select: {
                if (rawVal->kind == ConfigValue::Kind::VString) {
                    for (const auto& opt : item.options) {
                        if (opt.value == rawVal->s) return *rawVal;
                    }
                }
                return fallback;
            }
        }
        return fallback;
    }

    static ConfigMap normalizeConfig(const std::vector<SettingItem>& schema, const ConfigMap& defaults, const ConfigMap& patch) {
        ConfigMap out;
        for (const auto& item : schema) {
            auto dit = defaults.find(item.key);
            ConfigValue defVal = (dit != defaults.end()) ? dit->second : ConfigValue{};
            defVal = coerceSettingValue(item, &defVal, defVal);
            auto pit = patch.find(item.key);
            if (pit != patch.end()) {
                out[item.key] = coerceSettingValue(item, &pit->second, defVal);
            } else {
                out[item.key] = defVal;
            }
        }
        return out;
    }

    static std::string jsonEscape(const std::string& s) {
        std::string out;
        out.reserve(s.size() + 2);
        out.push_back('"');
        for (unsigned char c : s) {
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (c < 0x20) {
                        char buf[7];
                        std::snprintf(buf, sizeof buf, "\\u%04x", (unsigned)c);
                        out += buf;
                    } else {
                        out.push_back((char)c);
                    }
            }
        }
        out.push_back('"');
        return out;
    }

    static std::string formatJsonNumber(double v) {
        if (!std::isfinite(v)) return "0";
        if (std::fabs(v - std::round(v)) < 1e-9 && std::fabs(v) < 1e12) {
            long long iv = std::llround(v);
            if (iv == 0) return "0";
            return std::to_string(iv);
        }
        // Strictly locale-independent C formatting so ru_RU.UTF-8 / de_DE.UTF-8 never emit comma decimals!
        std::ostringstream oss;
        oss.imbue(std::locale::classic());
        oss << std::setprecision(6) << v;
        std::string out = oss.str();
        // Extra safety belt: normalize any non-dot decimal separator just in case.
        for (char& ch : out) {
            if (ch == ',') ch = '.';
        }
        return out;
    }

    static std::string serializeConfigJson(const ConfigMap& cfg) {
        std::string out = "{";
        bool first = true;
        for (const auto& kv : cfg) {
            if (!first) out += ",";
            first = false;
            out += jsonEscape(kv.first);
            out += ":";
            if (kv.second.kind == ConfigValue::Kind::VBool) {
                out += kv.second.b ? "true" : "false";
            } else if (kv.second.kind == ConfigValue::Kind::VNumber) {
                out += formatJsonNumber(kv.second.n);
            } else if (kv.second.kind == ConfigValue::Kind::VString) {
                out += jsonEscape(kv.second.s);
            } else {
                out += "null";
            }
        }
        out += "}";
        return out;
    }

    static bool jsonToConfigValue(const skinjson::Value& v, ConfigValue& out) {
        if (v.type == skinjson::Value::JBool) { out = ConfigValue::makeBool(v.b); return true; }
        if (v.type == skinjson::Value::JNumber && std::isfinite(v.n)) { out = ConfigValue::makeNumber(v.n); return true; }
        if (v.type == skinjson::Value::JString) { out = ConfigValue::makeString(v.s); return true; }
        return false;
    }

    static bool parseManifest(const skinjson::Value& raw, PluginManifest& out, std::string& error) {
        if (raw.type != skinjson::Value::JObject) {
            error = kuro_i18n::tr("插件 manifest 必须是 JSON 对象", "Plugin manifest must be a JSON object", "Manifest плагина должен быть объектом JSON");
            return false;
        }
        const auto* fv = raw.get("formatVersion");
        if (!fv || fv->type != skinjson::Value::JNumber || std::fabs(fv->n - FormatVersion) > 1e-9) {
            error = kuro_i18n::tr("不支持的插件 manifest formatVersion（仅支持 v1）", "Unsupported plugin manifest formatVersion (only v1 is supported)", "Неподдерживаемая версия formatVersion плагина (поддерживается только v1)");
            return false;
        }
        out = PluginManifest{};
        out.formatVersion = FormatVersion;

        auto reqStr = [&](const char* key, size_t maxLen, std::string& dst, const char* errZh, const char* errEn, const char* errRu) -> bool {
            const auto* v = raw.get(key);
            if (!v || v->type != skinjson::Value::JString) { error = kuro_i18n::tr(errZh, errEn, errRu); return false; }
            dst = trim(v->s);
            if (dst.empty() || utf8Length(dst) > maxLen) { error = kuro_i18n::tr(errZh, errEn, errRu); return false; }
            return true;
        };

        if (!reqStr("id", 49, out.id, "插件 id 缺失或格式无效", "Plugin id is missing or invalid", "Отсутствует или некорректен id плагина")) return false;
        if (!isValidSlug(out.id)) {
            error = kuro_i18n::tr("插件 id 仅支持小写字母、数字和连字符（2–49 字符）", "Plugin id must use lowercase letters, digits, and hyphens (2–49 chars)", "id плагина может содержать только строчные латинские буквы, цифры и дефисы (2–49 символов)");
            return false;
        }
        if (!reqStr("name", 40, out.name, "插件名称 name 必填且不超过 40 字", "Plugin name is required (max 40 chars)", "Требуется название плагина name (до 40 символов)")) return false;
        if (!reqStr("nameEn", 60, out.nameEn, "插件英文名 nameEn 必填且不超过 60 字符", "Plugin nameEn is required (max 60 chars)", "Требуется nameEn плагина (до 60 символов)")) return false;
        if (!reqStr("version", 48, out.version, "插件 version 缺失", "Plugin version is missing", "Отсутствует version плагина")) return false;
        if (!isValidSemver(out.version)) {
            error = kuro_i18n::tr("插件 version 必须符合语义化版本（如 1.0.0）", "Plugin version must be semantic version (e.g. 1.0.0)", "version плагина должна соответствовать SemVer (например 1.0.0)");
            return false;
        }
        if (!reqStr("author", 40, out.author, "插件 author 必填且不超过 40 字", "Plugin author is required (max 40 chars)", "Требуется author плагина (до 40 символов)")) return false;

        if (const auto* au = raw.get("authorUrl")) {
            if (au->type != skinjson::Value::JString) {
                error = kuro_i18n::tr("authorUrl 必须是字符串", "authorUrl must be a string", "authorUrl должен быть строкой");
                return false;
            }
            out.authorUrl = trim(au->s);
            if (!out.authorUrl.empty()) {
                std::string low = toLowerAscii(out.authorUrl);
                if (low.rfind("http://", 0) != 0 && low.rfind("https://", 0) != 0) {
                    error = kuro_i18n::tr("authorUrl 必须是 http(s):// 链接或空字符串", "authorUrl must be http(s):// URL or empty", "authorUrl должен быть ссылкой http(s):// или пустой строкой");
                    return false;
                }
            }
        }

        if (!reqStr("category", 24, out.category, "插件 category 必填", "Plugin category is required", "Требуется category плагина")) return false;
        if (!isAllowedCategory(out.category)) {
            error = kuro_i18n::tr("不支持的插件分类 category", "Unsupported plugin category", "Неподдерживаемая категория плагина");
            return false;
        }
        if (!reqStr("description", 180, out.description, "插件描述 description 必填且不超过 180 字", "Plugin description is required (max 180 chars)", "Требуется description плагина (до 180 символов)")) return false;
        if (!reqStr("descriptionEn", 220, out.descriptionEn, "插件英文描述 descriptionEn 必填且不超过 220 字符", "Plugin descriptionEn is required (max 220 chars)", "Требуется descriptionEn плагина (до 220 символов)")) return false;

        if (const auto* tagsV = raw.get("tags")) {
            if (tagsV->type == skinjson::Value::JArray) {
                for (const auto& t : tagsV->items) {
                    if (t.type == skinjson::Value::JString) {
                        std::string ts = trim(t.s);
                        if (!ts.empty() && out.tags.size() < 6) out.tags.push_back(ts);
                    }
                }
            }
        }
        if (const auto* tagsEnV = raw.get("tagsEn")) {
            if (tagsEnV->type == skinjson::Value::JArray) {
                for (const auto& t : tagsEnV->items) {
                    if (t.type == skinjson::Value::JString) {
                        std::string ts = trim(t.s);
                        if (!ts.empty() && out.tagsEn.size() < 6) out.tagsEn.push_back(ts);
                    }
                }
            }
        }
        if (out.tagsEn.empty()) out.tagsEn = out.tags;

        // Permissions whitelist (strict)
        const auto* permsV = raw.get("permissions");
        if (!permsV || permsV->type != skinjson::Value::JArray || permsV->items.empty()) {
            error = kuro_i18n::tr("permissions 必须是非空权限数组", "permissions must be a non-empty array", "permissions должен быть непустым массивом");
            return false;
        }
        std::set<std::string> seenPerms;
        for (const auto& pv : permsV->items) {
            if (pv.type != skinjson::Value::JString || !isAllowedPermission(pv.s)) {
                error = kuro_i18n::tr("插件申请了未授权的权限", "Plugin requested a permission outside the allowed whitelist", "Плагин запросил неразрешённое право доступа");
                return false;
            }
            if (!seenPerms.insert(pv.s).second) {
                error = kuro_i18n::tr("插件权限列表存在重复项", "Plugin permissions contain duplicate entries", "Список разрешений плагина содержит дубликаты");
                return false;
            }
            out.permissions.push_back(pv.s);
        }

        if (const auto* ioV = raw.get("interactiveOverlay")) {
            if (ioV->type != skinjson::Value::JBool) {
                error = kuro_i18n::tr("interactiveOverlay 必须是布尔值", "interactiveOverlay must be a boolean", "interactiveOverlay должен быть булевым значением");
                return false;
            }
            out.interactiveOverlay = ioV->b;
            if (out.interactiveOverlay && !out.hasPermission("overlay:render")) {
                error = kuro_i18n::tr("interactiveOverlay 为 true 时必须声明 overlay:render 权限", "interactiveOverlay=true requires overlay:render permission", "interactiveOverlay=true требует право overlay:render");
                return false;
            }
        }

        // webPreview
        if (const auto* wpV = raw.get("webPreview")) {
            if (wpV->type != skinjson::Value::JObject) {
                error = kuro_i18n::tr("webPreview 必须是对象", "webPreview must be an object", "webPreview должен быть объектом");
                return false;
            }
            const auto* supV = wpV->get("supported");
            if (!supV || supV->type != skinjson::Value::JBool) {
                error = kuro_i18n::tr("webPreview.supported 必须是布尔值", "webPreview.supported must be a boolean", "webPreview.supported должен быть булевым значением");
                return false;
            }
            out.webPreview.supported = supV->b;
            if (const auto* rV = wpV->get("reason")) if (rV->type == skinjson::Value::JString) out.webPreview.reason = trim(rV->s);
            if (const auto* reV = wpV->get("reasonEn")) if (reV->type == skinjson::Value::JString) out.webPreview.reasonEn = trim(reV->s);
            if (!out.webPreview.supported) {
                if (out.webPreview.reason.empty() || out.webPreview.reasonEn.empty()) {
                    error = kuro_i18n::tr("webPreview.supported 为 false 时必须提供 reason 与 reasonEn", "webPreview.supported=false requires reason and reasonEn", "При webPreview.supported=false требуются reason и reasonEn");
                    return false;
                }
                const auto* capsV = wpV->get("requiredNativeCapabilities");
                if (!capsV || capsV->type != skinjson::Value::JArray || capsV->items.empty() || capsV->items.size() > 10) {
                    error = kuro_i18n::tr("webPreview.supported 为 false 时必须声明 1–10 项原生能力", "webPreview.supported=false requires 1–10 requiredNativeCapabilities", "При webPreview.supported=false требуется 1–10 элементов requiredNativeCapabilities");
                    return false;
                }
                for (const auto& cv : capsV->items) {
                    if (cv.type != skinjson::Value::JString || !isKnownNativeCapability(trim(cv.s))) {
                        error = kuro_i18n::tr("插件声明了未知的桌面原生能力", "Plugin declares an unknown native capability", "Плагин указывает неизвестную системную возможность");
                        return false;
                    }
                    std::string cap = trim(cv.s);
                    if (!out.hasNativeCapability(cap)) out.webPreview.requiredNativeCapabilities.push_back(cap);
                }
            }
        }

        // entry
        if (const auto* enV = raw.get("entry")) {
            if (enV->type != skinjson::Value::JString) {
                error = kuro_i18n::tr("entry 必须是字符串", "entry must be a string", "entry должен быть строкой");
                return false;
            }
            out.entry = trim(enV->s);
        }
        if (out.webPreview.supported) {
            if (!out.hasPermission("overlay:render") && !out.interactiveOverlay) {
                error = kuro_i18n::tr("支持网页预览的插件必须声明 overlay:render 权限", "Web-previewable plugins must declare overlay:render permission", "Плагины с веб-предпросмотром должны запрашивать overlay:render");
                return false;
            }
            if (out.entry != "plugin.html") {
                error = kuro_i18n::tr("插件 entry 必须为 \"plugin.html\"", "Plugin entry must be \"plugin.html\"", "entry плагина должен быть \"plugin.html\"");
                return false;
            }
        } else if (!out.entry.empty() && out.entry != "plugin.html") {
            error = kuro_i18n::tr("插件 entry 若填写则必须为 \"plugin.html\"", "Plugin entry, if provided, must be \"plugin.html\"", "Если entry указан, он должен быть \"plugin.html\"");
            return false;
        }

        // createdAt (optional on third-party bundles if omitted, validated when present)
        if (const auto* caV = raw.get("createdAt")) {
            if (caV->type != skinjson::Value::JString || !isValidCalendarDate(trim(caV->s))) {
                error = kuro_i18n::tr("createdAt 必须是有效的 YYYY-MM-DD 日期", "createdAt must be a valid YYYY-MM-DD date", "createdAt должна быть корректной датой YYYY-MM-DD");
                return false;
            }
            out.createdAt = trim(caV->s);
        }

        // defaultConfig & settingsSchema (accept configSchema alias gracefully)
        const auto* defV = raw.get("defaultConfig");
        if (!defV || defV->type != skinjson::Value::JObject) {
            error = kuro_i18n::tr("defaultConfig 必须是 JSON 对象", "defaultConfig must be a JSON object", "defaultConfig должен быть объектом JSON");
            return false;
        }
        const auto* schemaV = raw.get("settingsSchema");
        if (!schemaV) schemaV = raw.get("configSchema");
        if (!schemaV || schemaV->type != skinjson::Value::JArray || schemaV->items.size() > 24) {
            error = kuro_i18n::tr("settingsSchema 必须是最多 24 项的数组", "settingsSchema must be an array of at most 24 items", "settingsSchema должен быть массивом не более 24 элементов");
            return false;
        }

        std::set<std::string> seenKeys;
        for (const auto& itemV : schemaV->items) {
            if (itemV.type != skinjson::Value::JObject) {
                error = kuro_i18n::tr("settingsSchema 配置项必须是对象", "Each settingsSchema item must be an object", "Каждый элемент settingsSchema должен быть объектом");
                return false;
            }
            SettingItem item;
            const auto* kV = itemV.get("key");
            if (!kV || kV->type != skinjson::Value::JString || !isValidSettingKey(trim(kV->s))) {
                error = kuro_i18n::tr("配置项 key 格式无效", "Invalid setting key format", "Некорректный формат ключа настройки");
                return false;
            }
            item.key = trim(kV->s);
            if (!seenKeys.insert(item.key).second) {
                error = kuro_i18n::tr("配置项 key 重复", "Duplicate setting key", "Повторяющийся ключ настройки");
                return false;
            }
            const auto* tV = itemV.get("type");
            if (!tV || tV->type != skinjson::Value::JString) {
                error = kuro_i18n::tr("配置项缺少有效 type", "Setting item is missing type", "У элемента настройки отсутствует type");
                return false;
            }
            if (tV->s == "boolean") item.type = SettingType::Boolean;
            else if (tV->s == "number") item.type = SettingType::Number;
            else if (tV->s == "select") item.type = SettingType::Select;
            else if (tV->s == "color") item.type = SettingType::Color;
            else {
                error = kuro_i18n::tr("不支持的配置项类型", "Unsupported setting type", "Неподдерживаемый тип настройки");
                return false;
            }
            if (const auto* lV = itemV.get("label")) if (lV->type == skinjson::Value::JString) item.label = trim(lV->s);
            if (const auto* leV = itemV.get("labelEn")) if (leV->type == skinjson::Value::JString) item.labelEn = trim(leV->s);
            if (item.label.empty() || item.labelEn.empty()) {
                error = kuro_i18n::tr("配置项缺少 label 或 labelEn", "Setting item is missing label or labelEn", "У элемента настройки отсутствует label или labelEn");
                return false;
            }
            if (const auto* gV = itemV.get("group")) if (gV->type == skinjson::Value::JString) item.group = trim(gV->s);
            if (const auto* uV = itemV.get("unit")) if (uV->type == skinjson::Value::JString) item.unit = trim(uV->s);
            if (const auto* wV = itemV.get("widget")) if (wV->type == skinjson::Value::JString) item.widget = trim(wV->s);

            const auto* defItemV = defV->get(item.key.c_str());
            if (!defItemV) {
                error = kuro_i18n::tr("defaultConfig 缺少与配置项对应的默认值", "defaultConfig is missing a default value for a schema key", "В defaultConfig отсутствует значение по умолчанию");
                return false;
            }

            if (item.type == SettingType::Boolean) {
                if (defItemV->type != skinjson::Value::JBool) {
                    error = kuro_i18n::tr("布尔配置默认值类型错误", "Boolean setting default must be a boolean", "Значение по умолчанию для boolean должно быть булевым");
                    return false;
                }
                out.defaultConfig[item.key] = ConfigValue::makeBool(defItemV->b);
            } else if (item.type == SettingType::Number) {
                const auto* minV = itemV.get("min");
                const auto* maxV = itemV.get("max");
                if (!minV || !maxV || minV->type != skinjson::Value::JNumber || maxV->type != skinjson::Value::JNumber ||
                    !std::isfinite(minV->n) || !std::isfinite(maxV->n) || !(minV->n < maxV->n)) {
                    error = kuro_i18n::tr("数值配置必须提供有效范围 min < max", "Number setting requires valid min < max", "Числовой параметр требует корректных min < max");
                    return false;
                }
                item.minVal = minV->n;
                item.maxVal = maxV->n;
                if (const auto* stepV = itemV.get("step")) {
                    if (stepV->type != skinjson::Value::JNumber || !std::isfinite(stepV->n) || stepV->n <= 0.0) {
                        error = kuro_i18n::tr("数值配置 step 必须是正数", "Number setting step must be positive", "Шаг step должен быть положительным числом");
                        return false;
                    }
                    item.stepVal = stepV->n;
                    item.hasStep = true;
                }
                if (const auto* preV = itemV.get("presets")) {
                    if (preV->type == skinjson::Value::JArray) {
                        for (const auto& pv : preV->items) {
                            if (pv.type == skinjson::Value::JNumber && std::isfinite(pv.n)) item.presets.push_back(pv.n);
                        }
                    }
                }
                if (defItemV->type != skinjson::Value::JNumber || !std::isfinite(defItemV->n) ||
                    defItemV->n < item.minVal || defItemV->n > item.maxVal ||
                    (item.hasStep && !isStepAligned(defItemV->n, item.minVal, item.stepVal))) {
                    error = kuro_i18n::tr("数值配置默认值超出范围或未对齐步进", "Number setting default is out of range or not step-aligned", "Числовое значение по умолчанию вне диапазона или не кратно шагу");
                    return false;
                }
                out.defaultConfig[item.key] = ConfigValue::makeNumber(defItemV->n);
            } else if (item.type == SettingType::Color) {
                std::string norm;
                if (defItemV->type != skinjson::Value::JString || !normalizeHexColor(defItemV->s, norm)) {
                    error = kuro_i18n::tr("颜色配置默认值必须是合法 #RRGGBB 或 #RGB", "Color setting default must be a valid #RRGGBB or #RGB hex", "Цвет по умолчанию должен быть корректным #RRGGBB или #RGB");
                    return false;
                }
                out.defaultConfig[item.key] = ConfigValue::makeString(norm);
            } else if (item.type == SettingType::Select) {
                const auto* optsV = itemV.get("options");
                if (!optsV || optsV->type != skinjson::Value::JArray || optsV->items.size() < 2 || optsV->items.size() > 12) {
                    error = kuro_i18n::tr("select 配置必须包含 2–12 个选项", "Select setting requires 2–12 options", "Параметр select должен содержать от 2 до 12 вариантов");
                    return false;
                }
                std::set<std::string> optVals;
                for (const auto& ov : optsV->items) {
                    if (ov.type != skinjson::Value::JObject) {
                        error = kuro_i18n::tr("select 选项必须是对象", "Select option must be an object", "Вариант select должен быть объектом");
                        return false;
                    }
                    const auto* vV = ov.get("value");
                    const auto* olV = ov.get("label");
                    const auto* oleV = ov.get("labelEn");
                    if (!vV || vV->type != skinjson::Value::JString || !olV || olV->type != skinjson::Value::JString || !oleV || oleV->type != skinjson::Value::JString) {
                        error = kuro_i18n::tr("select 选项缺少 value / label / labelEn", "Select option is missing value / label / labelEn", "У варианта select отсутствует value / label / labelEn");
                        return false;
                    }
                    SettingOption opt{trim(vV->s), trim(olV->s), trim(oleV->s)};
                    if (opt.value.empty() || opt.label.empty() || opt.labelEn.empty() || !optVals.insert(opt.value).second) {
                        error = kuro_i18n::tr("select 选项值无效或重复", "Select option value is invalid or duplicated", "Значение варианта select некорректно или повторяется");
                        return false;
                    }
                    item.options.push_back(std::move(opt));
                }
                if (defItemV->type != skinjson::Value::JString || optVals.find(defItemV->s) == optVals.end()) {
                    error = kuro_i18n::tr("select 默认值不在 options 列表中", "Select default value is not in options", "Значение по умолчанию select отсутствует в options");
                    return false;
                }
                out.defaultConfig[item.key] = ConfigValue::makeString(defItemV->s);
            }

            if (const auto* vwV = itemV.get("visibleWhen")) {
                if (vwV->type == skinjson::Value::JObject) {
                    if (const auto* rk = vwV->get("key")) {
                        if (rk->type == skinjson::Value::JString && !trim(rk->s).empty()) {
                            item.visibleWhen.set = true;
                            item.visibleWhen.key = trim(rk->s);
                            if (const auto* eq = vwV->get("equals")) {
                                item.visibleWhen.hasEquals = jsonToConfigValue(*eq, item.visibleWhen.equalsVal);
                            }
                            if (const auto* inv = vwV->get("in")) {
                                if (inv->type == skinjson::Value::JArray) {
                                    for (const auto& iv : inv->items) {
                                        ConfigValue cv;
                                        if (jsonToConfigValue(iv, cv)) item.visibleWhen.inVals.push_back(cv);
                                    }
                                }
                            }
                        }
                    }
                }
            }

            out.settingsSchema.push_back(std::move(item));
        }

        // Ensure defaultConfig has no undeclared extra keys
        for (const auto& dk : defV->keys) {
            if (seenKeys.find(dk) == seenKeys.end()) {
                error = kuro_i18n::tr("defaultConfig 包含未在 settingsSchema 中声明的字段", "defaultConfig contains an undeclared key", "defaultConfig содержит необъявленный ключ");
                return false;
            }
        }
        return true;
    }

    static bool parse(const std::string& bytes, PluginSpec& out, std::string& error) {
        if (bytes.empty()) {
            error = kuro_i18n::tr("插件文件为空", "The plugin file is empty", "Файл плагина пуст");
            return false;
        }
        if (bytes.size() > MaxBundleBytes) {
            error = kuro_i18n::tr("插件文件超过 512 KB 上限", "The plugin file exceeds the 512 KB limit", "Файл плагина превышает лимит 512 КБ");
            return false;
        }
        skinjson::Value root;
        skinjson::Parser parser(bytes);
        if (!parser.parseDocument(root, error)) return false;
        if (root.type != skinjson::Value::JObject) {
            error = kuro_i18n::tr("插件包必须是 JSON 对象", "The plugin bundle must be a JSON object", "Пакет плагина должен быть объектом JSON");
            return false;
        }
        const auto* fmtV = root.get("format");
        if (!fmtV || fmtV->type != skinjson::Value::JString || fmtV->s != "kuroplugin") {
            error = kuro_i18n::tr("不是有效的 .kuroplugin 文件（format 必须为 \"kuroplugin\"）", "Not a valid .kuroplugin file (format must be \"kuroplugin\")", "Некорректный файл .kuroplugin (format должен быть \"kuroplugin\")");
            return false;
        }
        const auto* fv = root.get("formatVersion");
        if (!fv || fv->type != skinjson::Value::JNumber || std::fabs(fv->n - FormatVersion) > 1e-9) {
            error = kuro_i18n::tr("不支持的 .kuroplugin 格式版本（当前支持 v1）", "Unsupported .kuroplugin formatVersion (v1 is supported)", "Неподдерживаемая версия .kuroplugin (поддерживается v1)");
            return false;
        }
        const auto* manV = root.get("manifest");
        if (!manV || manV->type != skinjson::Value::JObject) {
            error = kuro_i18n::tr("插件包缺少 manifest 字段", "The plugin bundle is missing manifest", "В пакете плагина отсутствует manifest");
            return false;
        }

        PluginSpec spec;
        spec.format = fmtV->s;
        spec.formatVersion = FormatVersion;
        if (const auto* ptV = root.get("packageType")) if (ptV->type == skinjson::Value::JString) spec.packageType = ptV->s;
        if (const auto* exV = root.get("exportedAt")) if (exV->type == skinjson::Value::JString) spec.exportedAt = exV->s;

        if (!parseManifest(*manV, spec.manifest, error)) return false;

        // Extract pluginHtml (prefer top-level pluginHtml, fallback to files["plugin.html"])
        if (const auto* htmlV = root.get("pluginHtml")) {
            if (htmlV->type != skinjson::Value::JString) {
                error = kuro_i18n::tr("pluginHtml 必须是字符串", "pluginHtml must be a string", "pluginHtml должен быть строкой");
                return false;
            }
            spec.pluginHtml = htmlV->s;
        } else if (const auto* filesV = root.get("files")) {
            if (filesV->type == skinjson::Value::JObject) {
                if (const auto* fh = filesV->get("plugin.html")) {
                    if (fh->type == skinjson::Value::JString) spec.pluginHtml = fh->s;
                }
            }
        }

        if (!validatePluginHtml(spec.pluginHtml, spec.manifest.webPreview.supported, error)) return false;

        out = std::move(spec);
        return true;
    }

    static bool loadFile(const std::string& path, PluginSpec& out, std::string& error) {
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) {
            error = kuro_i18n::tr("无法打开这个插件文件", "Couldn't open this plugin file", "Не удалось открыть файл плагина");
            return false;
        }
        std::string bytes;
        char buf[32768];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) {
            bytes.append(buf, n);
            if (bytes.size() > MaxBundleBytes) {
                std::fclose(f);
                error = kuro_i18n::tr("插件文件超过 512 KB 上限", "The plugin file exceeds the 512 KB limit", "Файл плагина превышает лимит 512 КБ");
                return false;
            }
        }
        std::fclose(f);
        return parse(bytes, out, error);
    }
};

} // namespace kuro_plugin
