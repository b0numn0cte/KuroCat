// Unit tests for shared/PluginSpec.hpp, shared/PluginLibrary.hpp, and shared/PluginRuntime.hpp.
#include "PluginRuntime.hpp"
#include <cassert>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <sstream>

using namespace kuro_plugin;

static std::string makeValidBundle(
    const std::string& id = "hover-transparent",
    const std::string& permsJson = R"(["events:hover","cat:visual-state","overlay:render"])",
    const std::string& html = "<!DOCTYPE html><html><body><div>ok</div></body></html>",
    const std::string& formatVer = "1",
    const std::string& extraManifest = "",
    const std::string& webPreviewJson = R"({"supported":true})",
    const std::string& defaultCfgJson = R"({"hoverOpacity":0.3,"showIndicator":true,"accentColor":"#f80","mode":"soft"})",
    const std::string& schemaJson = R"([
        {"key":"hoverOpacity","type":"number","label":"透明度","labelEn":"Opacity","min":0.15,"max":0.85,"step":0.05},
        {"key":"showIndicator","type":"boolean","label":"显示胶囊","labelEn":"Show Pill"},
        {"key":"accentColor","type":"color","label":"颜色","labelEn":"Color"},
        {"key":"mode","type":"select","label":"模式","labelEn":"Mode","options":[
            {"value":"soft","label":"柔和","labelEn":"Soft"},
            {"value":"fast","label":"快速","labelEn":"Fast"}
        ]}
    ])"
) {
    std::ostringstream oss;
    oss << "{"
        << "\"format\":\"kuroplugin\","
        << "\"formatVersion\":" << formatVer << ","
        << "\"manifest\":{"
        << "\"formatVersion\":" << formatVer << ","
        << "\"id\":\"" << id << "\","
        << "\"name\":\"测试插件\","
        << "\"nameEn\":\"Test Plugin\","
        << "\"version\":\"1.1.0\","
        << "\"author\":\"KuroCat\","
        << "\"authorUrl\":\"https://workshop.kurocat.cc\","
        << "\"category\":\"visual\","
        << "\"description\":\"一个用于测试的插件\","
        << "\"descriptionEn\":\"A test plugin for unit tests\","
        << "\"tags\":[\"测试\"],"
        << "\"permissions\":" << permsJson << ","
        << extraManifest
        << "\"defaultConfig\":" << defaultCfgJson << ","
        << "\"settingsSchema\":" << schemaJson << ","
        << "\"webPreview\":" << webPreviewJson << ","
        << "\"entry\":\"plugin.html\","
        << "\"createdAt\":\"2026-12-12\""
        << "},"
        << "\"pluginHtml\":" << PluginSpec::jsonEscape(html)
        << "}";
    return oss.str();
}

static void testValidParseAndConfigNormalization() {
    PluginSpec spec;
    std::string err;
    std::string raw = makeValidBundle();
    assert(PluginSpec::parse(raw, spec, err) && err.empty());
    assert(spec.manifest.id == "hover-transparent");
    assert(spec.manifest.hasPermission("events:hover"));
    assert(!spec.manifest.hasPermission("events:capslock"));
    // #f80 normalized to #FF8800
    assert(spec.manifest.defaultConfig.at("accentColor").asString() == "#FF8800");

    // Merge & coerce patch (out-of-range clamped + step snapped + invalid select ignored)
    ConfigMap patch;
    patch["hoverOpacity"] = ConfigValue::makeNumber(0.99);
    patch["accentColor"] = ConfigValue::makeString("#0aF");
    patch["mode"] = ConfigValue::makeString("invalid-option");
    patch["showIndicator"] = ConfigValue::makeBool(false);
    ConfigMap merged = PluginSpec::normalizeConfig(spec.manifest.settingsSchema, spec.manifest.defaultConfig, patch);
    assert(std::fabs(merged.at("hoverOpacity").asNumber() - 0.85) < 1e-6);
    assert(merged.at("accentColor").asString() == "#00AAFF");
    assert(merged.at("mode").asString() == "soft");
    assert(merged.at("showIndicator").asBool() == false);
}

static void testRejectionCases() {
    PluginSpec spec;
    std::string err;

    // 1. Bad formatVersion
    assert(!PluginSpec::parse(makeValidBundle("bad-ver", R"(["overlay:render"])", "<div>ok</div>", "2"), spec, err));
    assert(!err.empty());

    // 2. Unauthorized permission
    err.clear();
    assert(!PluginSpec::parse(makeValidBundle("bad-perm", R"(["events:raw-keylogger","overlay:render"])"), spec, err));
    assert(!err.empty());

    // 3. Duplicate permission
    err.clear();
    assert(!PluginSpec::parse(makeValidBundle("dup-perm", R"(["overlay:render","overlay:render"])"), spec, err));

    // 4. interactiveOverlay without overlay:render
    err.clear();
    assert(!PluginSpec::parse(makeValidBundle("bad-io", R"(["events:hover"])", "<div>ok</div>", "1", "\"interactiveOverlay\":true,"), spec, err));

    // 5. Oversized pluginHtml (> 256 KB)
    err.clear();
    std::string hugeHtml(PluginSpec::MaxEntryBytes + 128, 'a');
    assert(!PluginSpec::parse(makeValidBundle("huge-html", R"(["overlay:render"])", hugeHtml), spec, err));

    // 6. Dangerous HTML patterns (including P2-1 ES module imports)
    const char* badHtmls[] = {
        "<script src=\"https://evil.example/x.js\"></script>",
        "<script>fetch('https://evil.example')</script>",
        "<script>eval('1+1')</script>",
        "<script>new Function('return 1')()</script>",
        "<script>window.open('https://evil.example')</script>",
        "<iframe src=\"about:blank\"></iframe>",
        "<meta http-equiv=\"refresh\" content=\"0;url=https://evil.example\">",
        "<script>console.log(window.top)</script>",
        "<script>import('https://evil.example/a.js')</script>",
        "<script type=\"module\">import x from \"https://evil.example/a.js\"</script>",
        "<script type=\"module\">import 'http://evil.example/a.js'</script>",
        "<script type=\"module\">import {a} from '//evil.example/a.js'</script>"
    };
    for (const char* bh : badHtmls) {
        err.clear();
        assert(!PluginSpec::parse(makeValidBundle("bad-html", R"(["overlay:render"])", bh), spec, err));
    }

    // 6b. Non-dangerous UI copy containing capitalized "Fetch" must NOT trigger false positive
    err.clear();
    assert(PluginSpec::parse(
        makeValidBundle("safe-copy", R"(["overlay:render"])", "<div><p>Fetch status ready</p></div>"),
        spec, err));
    assert(err.empty());

    // 7. Desktop-only plugin (webPreview.supported == false) with valid native capabilities succeeds
    err.clear();
    std::string desktopOnly = makeValidBundle(
        "app-focus-mood",
        R"(["cat:visual-state","overlay:render"])",
        "<div>desktop</div>",
        "1",
        "",
        R"({"supported":false,"reason":"仅桌面端","reasonEn":"Desktop only","requiredNativeCapabilities":["os:active-window-process","desktop:auto-skin-switcher"]})",
        R"({})",
        R"([])"
    );
    assert(PluginSpec::parse(desktopOnly, spec, err));
    assert(!spec.manifest.webPreview.supported);
    assert(spec.manifest.hasNativeCapability("os:active-window-process"));
}

static void testLibraryPersistenceAndRuntime() {
    std::string tmpDir = "/tmp/kurocat_plugin_test_" + std::to_string(std::rand());
    PluginLibrary lib;
    lib.setDirectoryOverride(tmpDir);

    // Import hover-transparent + paw-cover-privacy + pomodoro-timer + typing-combo-fx + caps + theater + app-focus
    std::string idOut, err;
    assert(lib.importBytes(makeValidBundle("hover-transparent"), idOut, err, true));
    assert(idOut == "hover-transparent");
    assert(lib.isEnabled("hover-transparent"));

    // Patch config & reload into a fresh PluginLibrary instance to verify plugins-state.json persistence
    ConfigMap patch;
    patch["hoverOpacity"] = ConfigValue::makeNumber(0.25);
    assert(lib.patchConfig("hover-transparent", patch));

    PluginLibrary lib2;
    lib2.setDirectoryOverride(tmpDir);
    lib2.reload();
    assert(lib2.plugins.size() == 1);
    assert(lib2.isEnabled("hover-transparent"));
    assert(std::fabs(lib2.configFor("hover-transparent").at("hoverOpacity").asNumber() - 0.25) < 1e-6);

    // Runtime hover fade test
    PluginRuntime rt;
    rt.syncWithLibrary(lib2);
    assert(rt.hasActivePlugins());
    rt.onHover(1.0, true, false);
    for (int i = 0; i < 40; ++i) rt.tick(1.0 + i * 0.016, 0.016f);
    assert(rt.visual().opacity < 0.35f);
    assert(rt.overlay().showHoverPill);

    // Disable plugin -> fast-path neutral visual state
    assert(lib2.setEnabled("hover-transparent", false));
    rt.syncWithLibrary(lib2);
    rt.tick(5.0, 0.016f);
    assert(!rt.hasActivePlugins());
    assert(std::fabs(rt.visual().opacity - 1.0f) < 1e-6f);

    // Test paw-cover-privacy + pomodoro + typing-combo + caps + app-focus
    std::string pawBundle = makeValidBundle(
        "paw-cover-privacy",
        R"(["events:password-state","cat:visual-state","overlay:render"])",
        "<div>privacy</div>", "1", "",
        R"({"supported":true})",
        R"({"coverStyle":"peek","badgePosition":"top-center","badgeColor":"#1E5631","hideWhenIdle":false,"showShieldRipple":true})",
        R"([
            {"key":"coverStyle","type":"select","label":"动作","labelEn":"Pose","options":[
                {"value":"paws","label":"双爪","labelEn":"Paws"},
                {"value":"peek","label":"偷瞄","labelEn":"Peek"},
                {"value":"closedEyes","label":"闭眼","labelEn":"Closed"}
            ]},
            {"key":"badgePosition","type":"select","label":"位置","labelEn":"Pos","options":[
                {"value":"top-center","label":"上中","labelEn":"Top"},
                {"value":"bottom-center","label":"下中","labelEn":"Bottom"}
            ]},
            {"key":"badgeColor","type":"color","label":"颜色","labelEn":"Color"},
            {"key":"hideWhenIdle","type":"boolean","label":"隐藏","labelEn":"Hide"},
            {"key":"showShieldRipple","type":"boolean","label":"波纹","labelEn":"Ripple"}
        ])"
    );
    assert(lib2.importBytes(pawBundle, idOut, err, true));
    rt.syncWithLibrary(lib2);
    rt.onPasswordFocus(true);
    rt.tick(6.0, 0.016f);
    assert(rt.visual().privacyCover);
    assert(rt.visual().privacyStyle == PrivacyStyle::Peek);
    assert(rt.overlay().showPrivacyBadge && rt.overlay().privacyActive);

    // Test app category classification
    assert(PluginRuntime::classifyAppCategory("Visual Studio Code") == "code");
    assert(PluginRuntime::classifyAppCategory("Figma") == "design");
    assert(PluginRuntime::classifyAppCategory("Spotify") == "music");
    assert(PluginRuntime::classifyAppCategory("Google Chrome") == "browser");

    // Clean up imported plugins & temp dir
    assert(lib2.remove("hover-transparent"));
    assert(lib2.remove("paw-cover-privacy"));
    assert(lib2.plugins.empty());
    std::remove((tmpDir + "/plugins-state.json").c_str());
    rmdir(tmpDir.c_str());
}

static void testLocaleIndependentJsonNumbers() {
    // P0 regression: GTK3 sets process locale (e.g. ru_RU.UTF-8 where decimal separator is ',').
    // serializeConfigJson & PluginLibrary::saveState must ALWAYS emit valid RFC 8259 JSON with '.'.
    const char* commaLocales[] = { "ru_RU.UTF-8", "de_DE.UTF-8", "fr_FR.UTF-8", "es_ES.UTF-8" };
    const char* activeLocale = nullptr;
    for (const char* loc : commaLocales) {
        if (std::setlocale(LC_NUMERIC, loc) != nullptr) {
            const lconv* lc = std::localeconv();
            if (lc && lc->decimal_point && lc->decimal_point[0] == ',') {
                activeLocale = loc;
                break;
            }
        }
    }

    ConfigMap cfg;
    cfg["hoverOpacity"] = ConfigValue::makeNumber(0.3);
    cfg["fadeDurationMs"] = ConfigValue::makeNumber(240.0);
    cfg["precise"] = ConfigValue::makeNumber(1.25);
    cfg["nanVal"] = ConfigValue::makeNumber(std::numeric_limits<double>::quiet_NaN());
    cfg["infVal"] = ConfigValue::makeNumber(std::numeric_limits<double>::infinity());

    std::string json = PluginSpec::serializeConfigJson(cfg);
    assert(json.find("0.3") != std::string::npos);
    assert(json.find("0,3") == std::string::npos);
    assert(json.find("1.25") != std::string::npos);
    assert(json.find("1,25") == std::string::npos);
    assert(json.find(":240") != std::string::npos);
    assert(json.find("\"nanVal\":0") != std::string::npos);
    assert(json.find("\"infVal\":0") != std::string::npos);

    skinjson::Value parsed;
    std::string perr;
    assert(skinjson::Parser(json).parseDocument(parsed, perr) && perr.empty());
    assert(std::fabs(parsed.get("hoverOpacity")->n - 0.3) < 1e-6);
    assert(std::fabs(parsed.get("precise")->n - 1.25) < 1e-6);

    // End-to-end saveState + loadState under comma-decimal locale
    std::string tmpDir = "/tmp/kurocat_plugin_locale_test_" + std::to_string(std::rand());
    PluginLibrary lib;
    lib.setDirectoryOverride(tmpDir);
    std::string idOut, err;
    assert(lib.importBytes(makeValidBundle("hover-transparent"), idOut, err, true));
    ConfigMap patch;
    patch["hoverOpacity"] = ConfigValue::makeNumber(0.35);
    assert(lib.patchConfig("hover-transparent", patch));

    // Read raw plugins-state.json and ensure no comma decimal leaked
    std::ifstream sf(tmpDir + "/plugins-state.json");
    std::ostringstream sbuf;
    sbuf << sf.rdbuf();
    std::string stateRaw = sbuf.str();
    assert(stateRaw.find("0.35") != std::string::npos);
    assert(stateRaw.find("0,35") == std::string::npos);

    PluginLibrary libReload;
    libReload.setDirectoryOverride(tmpDir);
    libReload.reload();
    assert(libReload.plugins.size() == 1);
    assert(std::fabs(libReload.configFor("hover-transparent").at("hoverOpacity").asNumber() - 0.35) < 1e-6);

    assert(libReload.remove("hover-transparent"));
    std::remove((tmpDir + "/plugins-state.json").c_str());
    rmdir(tmpDir.c_str());

    std::setlocale(LC_NUMERIC, "C");
    if (activeLocale) {
        std::cout << "Verified P0 locale-independent float JSON under " << activeLocale << ".\n";
    }
}

static bool isValidUtf8(const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t len = 1;
        if ((c & 0x80) == 0x00) len = 1;
        else if ((c & 0xE0) == 0xC0) len = 2;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xF8) == 0xF0) len = 4;
        else return false;
        if (i + len > s.size()) return false;
        for (size_t k = 1; k < len; ++k) {
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) return false;
        }
        i += len;
    }
    return true;
}

static void testAuditP2AndP3Regressions() {
    std::string tmpDir = "/tmp/kurocat_plugin_p2_test_" + std::to_string(std::rand());
    PluginLibrary lib;
    lib.setDirectoryOverride(tmpDir);
    std::string idOut, err;

    // P2-4a: Idle static badge (caps-lock-indicator) must produce stable overlayVisualSignature
    std::string capsBundle = makeValidBundle(
        "caps-lock-indicator",
        R"(["events:capslock","overlay:render"])",
        "<div>caps</div>", "1", "",
        R"({"supported":true})",
        R"({"hideWhenOff":false,"badgePosition":"top-left","badgeStyle":"pill","accentColor":"#F59E0B"})",
        R"([
            {"key":"hideWhenOff","type":"boolean","label":"关闭时隐藏","labelEn":"Hide when off"},
            {"key":"badgePosition","type":"select","label":"位置","labelEn":"Pos","options":[
                {"value":"top-left","label":"左上","labelEn":"Top Left"},
                {"value":"top-right","label":"右上","labelEn":"Top Right"}
            ]},
            {"key":"badgeStyle","type":"select","label":"样式","labelEn":"Style","options":[
                {"value":"pill","label":"胶囊","labelEn":"Pill"},
                {"value":"keycap","label":"键帽","labelEn":"Keycap"}
            ]},
            {"key":"accentColor","type":"color","label":"颜色","labelEn":"Color"}
        ])"
    );
    assert(lib.importBytes(capsBundle, idOut, err, true));

    PluginRuntime rt;
    rt.syncWithLibrary(lib);
    rt.tick(1.0, 0.016f);
    assert(rt.overlay().showCapsBadge);
    uint64_t sig1 = rt.overlayVisualSignature();
    rt.tick(2.0, 0.016f);
    uint64_t sig2 = rt.overlayVisualSignature();
    assert(sig1 == sig2); // 0 FPS redraw when idle static badge has not changed

    rt.onCapsLock(true);
    rt.tick(2.1, 0.016f);
    uint64_t sig3 = rt.overlayVisualSignature();
    assert(sig3 != sig2); // Changes immediately when CapsLock flips

    // P2-4b: UTF-8 safe truncation for multi-byte CJK / Cyrillic app names
    std::string cjk = "代码编辑器超级长标题测试一二三四五六七八九十甲乙丙丁戊己庚辛";
    std::string cjkCut = PluginRuntime::utf8Truncate(cjk, 24);
    assert(isValidUtf8(cjkCut));
    assert(cjkCut.size() < cjk.size());
    std::string cyr = "Привет мир очень длинное название активного приложения";
    std::string cyrCut = PluginRuntime::utf8Truncate(cyr, 24);
    assert(isValidUtf8(cyrCut));
    assert(cyrCut.size() < cyr.size());

    // P2-4c: app-focus-mood clears lastAppName_ when disabled so re-enable re-fires pill
    std::string appBundle = makeValidBundle(
        "app-focus-mood",
        R"(["cat:visual-state","overlay:render"])",
        "<div>app</div>", "1", "",
        R"({"supported":false,"reason":"仅桌面端","reasonEn":"Desktop only","requiredNativeCapabilities":["os:active-window-process"]})",
        R"({"showBadge":true})",
        R"([{"key":"showBadge","type":"boolean","label":"显示","labelEn":"Show"}])"
    );
    assert(lib.importBytes(appBundle, idOut, err, true));
    rt.syncWithLibrary(lib);
    rt.onAppFocus(10.0, "Visual Studio Code", "code");
    rt.tick(10.1, 0.016f);
    assert(rt.overlay().showAppFocusPill);
    // Let toast expire (appFocusRemaining_ starts at 2.4s and decays by dt)
    for (int i = 0; i < 60; ++i) rt.tick(10.2 + i * 0.05, 0.05f);
    assert(!rt.overlay().showAppFocusPill);
    // Disable -> re-enable -> same app name must show pill again
    assert(lib.setEnabled("app-focus-mood", false));
    rt.syncWithLibrary(lib);
    assert(lib.setEnabled("app-focus-mood", true));
    rt.syncWithLibrary(lib);
    rt.onAppFocus(25.0, "Visual Studio Code", "code");
    rt.tick(25.1, 0.016f);
    assert(rt.overlay().showAppFocusPill);

    // P3-2: Manually copied file with non-matching filename is cleanly deleted by remove(id)
    assert(lib.remove("caps-lock-indicator"));
    assert(lib.remove("app-focus-mood"));
    std::string manualPath = tmpDir + "/my-custom-downloaded-name.kuroplugin";
    {
        std::ofstream mf(manualPath, std::ios::binary);
        mf << makeValidBundle("hover-transparent");
    }
    lib.reload();
    assert(lib.find("hover-transparent") != nullptr);
    assert(lib.remove("hover-transparent"));
    lib.reload();
    assert(lib.find("hover-transparent") == nullptr);
    std::ifstream checkGone(manualPath);
    assert(!checkGone.good());

    std::remove((tmpDir + "/plugins-state.json").c_str());
    rmdir(tmpDir.c_str());
}

static void testOfficialWorkshopPluginsIfPresent(const char* workshopDir) {
    if (!workshopDir || !workshopDir[0]) return;
    const char* slugs[] = {
        "app-focus-mood", "caps-lock-indicator", "hover-transparent",
        "paw-cover-privacy", "pomodoro-timer", "skin-swap-theater", "typing-combo-fx"
    };
    int validated = 0;
    for (const char* slug : slugs) {
        std::string base = std::string(workshopDir) + "/community-plugins/" + slug;
        std::ifstream mf(base + "/manifest.json");
        std::ifstream hf(base + "/plugin.html");
        if (!mf.good()) continue;
        std::ostringstream ms, hs;
        ms << mf.rdbuf();
        if (hf.good()) hs << hf.rdbuf();
        std::string bundle = std::string("{\"format\":\"kuroplugin\",\"formatVersion\":1,\"manifest\":")
            + ms.str() + ",\"pluginHtml\":" + PluginSpec::jsonEscape(hs.str()) + "}";
        PluginSpec spec;
        std::string err;
        if (!PluginSpec::parse(bundle, spec, err)) {
            std::cerr << "Official plugin failed parse [" << slug << "]: " << err << "\n";
            std::exit(1);
        }
        assert(spec.manifest.id == slug);
        assert(PluginRuntime::isNativelySupported(slug));
        ++validated;
    }
    if (validated > 0) {
        std::cout << "Validated " << validated << "/7 real official Workshop plugins.\n";
        assert(validated == 7);
    }
}

int main(int argc, char** argv) {
    testValidParseAndConfigNormalization();
    testRejectionCases();
    testLibraryPersistenceAndRuntime();
    testLocaleIndependentJsonNumbers();
    testAuditP2AndP3Regressions();
    if (argc >= 2) {
        testOfficialWorkshopPluginsIfPresent(argv[1]);
    }
    std::cout << "All plugin-format & runtime tests passed!\n";
    return 0;
}
