// Strict `.kurocat` parser checks (shared/SkinSpec.hpp). No GUI; run from the repo root:
//   g++ -std=c++17 tests/skin-format/parse_test.cpp -o /tmp/parse_test && /tmp/parse_test
#include <cstdio>
#include <cstdlib>
#include <string>
#include "../../shared/SkinSpec.hpp"
#include "../../shared/PartTextureWarp.hpp"

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { std::printf("FAIL: %s\n", msg); ++failures; } } while (0)

static void rejects(const std::string& json, const char* fragment) {
    SkinSpec s; std::string err;
    bool ok = SkinSpec::parse(json, s, err);
    if (ok) { std::printf("FAIL: accepted invalid skin: %s\n", json.substr(0, 80).c_str()); ++failures; return; }
    if (err.find(fragment) == std::string::npos) { std::printf("FAIL: error for %s\n      was \"%s\", expected to mention \"%s\"\n", json.substr(0, 60).c_str(), err.c_str(), fragment); ++failures; }
}

static SkinSpec accepts(const std::string& json) {
    SkinSpec s; std::string err;
    if (!SkinSpec::parse(json, s, err)) { std::printf("FAIL: rejected valid skin (%s): %s\n", err.c_str(), json.substr(0, 80).c_str()); ++failures; }
    return s;
}

int main() {
    // Templates + sample from the repo
    for (const char* f : {"skins/black.kurocat", "skins/siamese.kurocat", "skins/shorthair.kurocat", "skins/orangeWhite.kurocat",
                          "skins/samples/curve-regions-demo.kurocat"}) {
        SkinSpec s; std::string err;
        bool ok = SkinSpec::loadFile(f, s, err);
        CHECK(ok, f);
        if (!ok) std::printf("      %s\n", err.c_str());
    }
    SkinSpec demo; std::string err;
    SkinSpec::loadFile("skins/samples/curve-regions-demo.kurocat", demo, err);
    CHECK(demo.regions.size() == 6 && demo.regions[0].flat.size() == 7 * 16, "sample regions flattened (16 segments per cubic)");
    CHECK(demo.shape.bodyWidth == 1.25f && demo.palette.earInner.set && !demo.palette.iris.set, "sample shape/palette");
    SkinSpec sh; SkinSpec::loadFile("skins/shorthair.kurocat", sh, err);
    CHECK(sh.headSurface == SkinHeadSurface::Plane && sh.shape.pawStagger == 0 && sh.marks.size() == 17, "shorthair template");
    CHECK(sh.marks.back().space == SkinSpace::Tail && sh.marks.back().stroke, "shorthair tail rings");
    CHECK(!sh.idleLegsTinted && demo.idleLegsTinted, "idleLegs: templates keep chest-coloured legs, other skins default to tinted");

    // Malformed input is rejected with a Russian reason (the interface is always Russian)
    rejects("", "пустой");
    rejects("{", "JSON");
    rejects("[1,2]", "JSON-объектом");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},})", "JSON");
    rejects(R"({"name":"x","palette":{"body":"#000000"}})", "formatVersion");
    rejects(R"({"formatVersion":3,"name":"x","palette":{"body":"#000000"}})", "обновите KuroCat");
    rejects(R"({"formatVersion":1.5,"name":"x","palette":{"body":"#000000"}})", "должно быть целым числом");
    rejects(R"({"formatVersion":1,"palette":{"body":"#000000"}})", "name");
    rejects(R"({"formatVersion":1,"name":"   ","palette":{"body":"#000000"}})", "не может быть пустым");
    rejects(R"({"formatVersion":1,"name":"x","palette":{}})", "palette.body");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"pink"}})", "palette.body");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#00000G"}})", "не шестнадцатеричные символы");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000","nose":12}})", "palette.nose");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},"shape":{"bodyWidth":"fat"}})", "shape.bodyWidth");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},"shape":{"build":"round"}})", "shape.build");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},"regions":[{"space":123,"fill":"#FFFFFF","anchors":[]}]})", "regions[0].space");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},"regions":[{"space":"body","anchors":[{"x":0,"y":0},{"x":1,"y":1}]}]})", "regions[0].fill");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},"regions":[{"space":"body","fill":"#FFFFFF","anchors":[{"x":0,"y":0}]}]})", "2 до 128");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},"regions":[{"space":"body","fill":"#FFFFFF","anchors":[{"x":0},{"x":1,"y":1}]}]})", "anchors[0]");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},"marks":[{"space":"head","kind":"stroke","points":[[0,0],[1,1]]}]})", "stripes");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},"marks":[{"space":"head","kind":"polygon","color":"#FFFFFF","points":[[0,0],[1,1]]}]})", "3 до 512");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},"marks":[{"space":"head","kind":"blob","color":"#FFFFFF","points":[[0,0],[1,1]]}]})", "kind");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},"marks":[{"space":"head","kind":"stroke","color":"#FFFFFF","points":[[0,0],[1]]}]})", "points[1]");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},"idleLegs":"stripes"})", "idleLegs");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},"decorations":[{"png":"aGVsbG8=","anchor":"headTop"}]})", "PNG");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},"decorations":[{"png":"@@@","anchor":"headTop"}]})", "base64");
    rejects(std::string(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},"pad":")") + std::string(SkinSpec::MaxFileBytes, 'a') + "\"}", "2 МБ");
    rejects(std::string("{\"formatVersion\":1,\"name\":\"\xC3\x28\",\"palette\":{\"body\":\"#000000\"}}"), "UTF-8");

    // Clamping, defaults, unknown fields, trimming, escapes, BOM, last-duplicate-wins
    SkinSpec c = accepts("\xEF\xBB\xBF" R"({"formatVersion":1,"name":"  胖\n橘 猫  ","palette":{"body":"#E39248","body":"#112233"},
        "shape":{"bodyWidth":9,"headScale":-3,"tailLength":1.1},"unknownField":{"deep":[1,2,3]},"marks":[]})");
    CHECK(c.shape.bodyWidth == 1.35f && c.shape.headScale == 0.90f && c.shape.tailLength == 1.1f, "shape clamping");
    CHECK(c.name == "胖橘 猫", "name trimmed, control chars dropped, \\u escapes decoded");
    CHECK(c.palette.body.sameAs(SkinColor::rgba(0x11 / 255.0, 0x22 / 255.0, 0x33 / 255.0)), "duplicate key: last wins");
    CHECK(c.palette.legs.sameAs(c.palette.body) && c.palette.tail.sameAs(c.palette.body), "legs/tail default to body");
    CHECK(c.palette.whiskers.a > 0.6 && c.palette.whiskers.r > 0.8, "dark body gets light whiskers");
    SkinSpec light = accepts(R"({"formatVersion":1,"name":"x","palette":{"body":"#F2EEE4","points":"#35261F","stripes":"#A57543","hindLeg":"#443322","hindPaw":"#554433"},
        "marks":[{"space":"tail","kind":"stroke","alpha":0.5,"points":[[50,8],[50,-8]]},{"space":"hindLeg","kind":"polygon","color":"#FFFFFF","points":[[10,0],[50,5],[80,-5]]},{"space":"wing","kind":"polygon","color":"#FFFFFF","points":[[10,0],[50,5],[80,-5]]}]})");
    CHECK(light.colorpoint() && light.palette.paws.sameAs(light.palette.points) && light.palette.pointsMid.set, "colour-point defaults");
    CHECK(light.palette.hindLeg.set && light.palette.hindPaw.set, "hindLeg / hindPaw palette colours");
    CHECK(light.marks.size() == 2 && light.marks[1].space == SkinSpace::HindLeg, "hindLeg mark parsed and unknown future space skipped");
    CHECK(light.marks[0].color.r == 0xA5 / 255.0 && light.marks[0].color.a == 0.5, "mark colour defaults to stripes, alpha multiplied");
    SkinSpec alpha = accepts(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},
        "regions":[{"space":"leftEar","fill":"#FFFFFF80","alpha":0.5,"anchors":[{"x":-60,"y":0},{"x":60,"y":0},{"x":0,"y":-120,"inX":40,"inY":-120}]}]})");
    CHECK(std::fabs(alpha.regions[0].fill.a - (128 / 255.0) * 0.5) < 1e-6 && alpha.regions[0].anchors[2].outX == 0, "region alpha + missing handles = corner");
    // 1x1 transparent PNG sticker
    SkinSpec deco = accepts(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},"decorations":[{"png":"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg==","anchor":"tailTip","scale":99,"rotation":-500}]})");
    CHECK(deco.decorations.size() == 1 && deco.decorations[0].pixelWidth == 1 && deco.decorations[0].scale == 4 && deco.decorations[0].rotation == -180, "sticker decode + clamp");

    // Content id is stable and file-name safe
    CHECK(SkinSpec::contentId("abc") == SkinSpec::contentId("abc") && SkinSpec::contentId("abc").size() == 16, "content id");
    // Jaw split polygon is closed around the chin
    auto jaw = skinJawSide(true, 1.0f);
    CHECK(jaw.size() == 3 + 1 + 32 + 1, "jaw polygon size");

    // 1.4.5+ heterochromia, pupil, headBody, transparent mouth, extended shape & partGradients
    SkinSpec ext = accepts(R"({"formatVersion":1,"name":"异瞳猫","palette":{"body":"#FAF5EC","headBody":"#222226","mouth":"#00000000","iris":"#E5A63B","irisLeft":"#4DA6FF","irisRight":"#F5C542","pupil":"#111111","pupilLeft":"#220033","pupilRight":"#002211"},
        "shape":{"earSpacing":1.2,"tailRootY":-8,"armSpacing":1.15,"armLength":0.9,"armRootY":5,"hindLegRootX":-6,"hindLegRootY":4,"hindLegWidth":1.25,"hindLegReach":1.15},
        "partGradients":{"body":{"from":"#FAF5EC","to":"#E0D4C0","angle":90,"stop":0.35},"head":{"from":"#1A1A1E","to":"#FFFFFF","stop":0.01}}})");
    CHECK(ext.palette.headBody.set && ext.palette.irisLeft.set && ext.palette.irisRight.set, "headBody + heterochromia iris");
    CHECK(ext.palette.pupil.set && ext.palette.pupilLeft.set && ext.palette.pupilRight.set, "pupil + heterochromia pupil");
    CHECK(ext.palette.mouth.set && ext.palette.mouth.a < 0.01, "transparent mouth parsed for hiding");
    CHECK(std::fabs(ext.shape.earSpacing - 1.2f) < 1e-4f && std::fabs(ext.shape.tailRootY - (-8.0f)) < 1e-4f, "earSpacing + tailRootY");
    CHECK(std::fabs(ext.shape.armSpacing - 1.15f) < 1e-4f && std::fabs(ext.shape.armLength - 0.9f) < 1e-4f && std::fabs(ext.shape.armRootY - 5.0f) < 1e-4f, "arm shape params");
    CHECK(std::fabs(ext.shape.hindLegRootX - (-6.0f)) < 1e-4f && std::fabs(ext.shape.hindLegRootY - 4.0f) < 1e-4f && std::fabs(ext.shape.hindLegWidth - 1.25f) < 1e-4f && std::fabs(ext.shape.hindLegReach - 1.15f) < 1e-4f, "hindLeg shape params");
    CHECK(ext.partGradients.count("body") == 1 && ext.partGradients["body"].set && std::fabs(ext.partGradients["body"].stop - 0.35f) < 1e-4f, "partGradients.stop parsed");
    CHECK(ext.partGradients.count("head") == 1 && std::fabs(ext.partGradients["head"].stop - 0.1f) < 1e-4f, "partGradients.stop clamped");

    // formatVersion 2 + minAppVersion (workshop writes 2 when a skin needs an app newer than 1.5.2)
    accepts(R"({"formatVersion":2,"name":"x","palette":{"body":"#000000"}})");
    accepts(R"({"formatVersion":1,"name":"x","minAppVersion":"9.9.9","palette":{"body":"#000000"}})"); // no app version set: not checked
    rejects(R"({"formatVersion":2,"name":"x","minAppVersion":153,"palette":{"body":"#000000"}})", "minAppVersion");
    rejects(R"({"formatVersion":2,"name":"x","minAppVersion":"1..5","palette":{"body":"#000000"}})", "minAppVersion");
    SkinSpec::appVersion = "1.5.3";
    accepts(R"({"formatVersion":2,"name":"x","minAppVersion":"1.5.3","palette":{"body":"#000000"}})");
    accepts(R"({"formatVersion":2,"name":"x","minAppVersion":"1.4.10","palette":{"body":"#000000"}})");
    rejects(R"({"formatVersion":2,"name":"x","minAppVersion":"1.5.10","palette":{"body":"#000000"}})", "1.5.10");
    rejects(R"({"formatVersion":2,"name":"x","minAppVersion":"2.0","palette":{"body":"#000000"}})", "обновите KuroCat");
    SkinSpec::appVersion.clear();
    CHECK(SkinSpec::compareVersions("1.4.10", "1.4.9") == 1 && SkinSpec::compareVersions("1.5", "1.5.0") == 0 && SkinSpec::compareVersions("1.5.2", "1.5.3") == -1, "compareVersions");
    { // marks limit: 1024 since 1.5.3 (256 before)
        auto withMarks = [](int n) {
            std::string j = R"({"formatVersion":2,"name":"x","palette":{"body":"#000000"},"marks":[)";
            for (int i = 0; i < n; ++i) j += std::string(i ? "," : "") + R"({"space":"head","kind":"stroke","color":"#FFFFFF","points":[[0,0],[1,1]]})";
            return j + "]}";
        };
        SkinSpec many = accepts(withMarks(1024));
        CHECK(many.marks.size() == 1024, "1024 marks accepted");
        rejects(withMarks(1025), "1024");
    }

    // 1.6.0 partTextures + partTextureOptions round-trip & validation
    {
        const char* tinyPng = "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg==";
        std::string ptJson = std::string(R"({"formatVersion":2,"name":"图层测试","minAppVersion":"1.6.0","palette":{"body":"#111111"},"partTextures":{"head":")") +
            tinyPng + R"(","leftIris":")" + tinyPng + R"(","leftHindPaw":")" + tinyPng +
            R"("},"partTextureOptions":{"hideDefaultPupil":true,"hideDefaultNose":true,"hideDefaultMouth":false}})";
        SkinSpec::appVersion = "1.6.0";
        SkinSpec pt = accepts(ptJson);
        SkinSpec::appVersion.clear();
        CHECK(pt.hasPartTexture("head") && pt.hasPartTexture("leftIris") && pt.hasPartTexture("leftHindPaw"), "partTextures keys parsed");
        CHECK(!pt.hasPartTexture("body"), "unprovided partTexture absent");
        CHECK(pt.partTexture("leftIris") && pt.partTexture("leftIris")->pixelWidth == 1 && pt.partTexture("leftIris")->pixelHeight == 1, "partTexture dimensions parsed");
        CHECK(pt.partTexture("head") && pt.partTexture("head")->key == "head", "partTexture key stored");
        CHECK(pt.hasPartArt(SkinSpace::Head) && !pt.hasPartArt(SkinSpace::Body), "hasPartArt reflects partTextures");
        CHECK(pt.partTextureOptions.hideDefaultPupil && pt.partTextureOptions.hideDefaultNose && !pt.partTextureOptions.hideDefaultMouth, "partTextureOptions parsed");

        // Issue #125: neutral-jaw body neck bleed & full-head rim bleed (plus sparse-overlay guards)
        {
            const int bw = 144, bh = 156;
            std::vector<uint8_t> bodyBuf((size_t)bw * (size_t)bh * 4, 0);
            for (int py = 0; py < bh; ++py) {
                float bodyY = partwarp::BODY_UV.y0 + ((float)py + 0.5f) / (float)bh * (partwarp::BODY_UV.y1 - partwarp::BODY_UV.y0);
                for (int px = 0; px < bw; ++px) {
                    float bodyX = partwarp::BODY_UV.x0 + ((float)px + 0.5f) / (float)bw * (partwarp::BODY_UV.x1 - partwarp::BODY_UV.x0);
                    if (bodyY >= partwarp::neutralJawY(std::fabs(bodyX))) {
                        size_t o = ((size_t)py * (size_t)bw + (size_t)px) * 4;
                        bodyBuf[o + 0] = 22; bodyBuf[o + 1] = 22; bodyBuf[o + 2] = 24; bodyBuf[o + 3] = 255;
                    }
                }
            }
            bool bodyBled = partwarp::bleedBodyNeckPixels(
                bodyBuf.data(), bw, bh, bw * 4,
                partwarp::BODY_UV.x0, partwarp::BODY_UV.y0, partwarp::BODY_UV.x1, partwarp::BODY_UV.y1, false
            );
            CHECK(bodyBled, "bleedBodyNeckPixels bleeds neutral-jawline body coat upward");
            // Center x = 0 (px = 72), bodyY = -80 (14 units above neutral chin -66 -> py = 52) must now be opaque black
            size_t neckOff = (52u * (size_t)bw + 72u) * 4u;
            CHECK(bodyBuf[neckOff + 3] == 255 && bodyBuf[neckOff + 0] == 22 && bodyBuf[neckOff + 2] == 24,
                  "bleedBodyNeckPixels fills look-up exposed neck strip with coat color");

            // Low chest decal well below neutral jawline must NOT bleed upward
            std::vector<uint8_t> decalBuf((size_t)bw * (size_t)bh * 4, 0);
            for (int py = 92; py < 110; ++py) { // bodyY in [-40, -22]
                for (int px = 60; px < 84; ++px) {
                    size_t o = ((size_t)py * (size_t)bw + (size_t)px) * 4;
                    decalBuf[o + 0] = 220; decalBuf[o + 1] = 40; decalBuf[o + 2] = 40; decalBuf[o + 3] = 255;
                }
            }
            CHECK(!partwarp::bleedBodyNeckPixels(
                decalBuf.data(), bw, bh, bw * 4,
                partwarp::BODY_UV.x0, partwarp::BODY_UV.y0, partwarp::BODY_UV.x1, partwarp::BODY_UV.y1, false
            ), "bleedBodyNeckPixels leaves low chest decals untouched");

            // Full-head painted texture bleeds outward past neutral rim; sparse blush overlay is untouched
            const int hw = 152, hh = 132;
            std::vector<uint8_t> headBuf((size_t)hw * (size_t)hh * 4, 0);
            for (int py = 0; py < hh; ++py) {
                float hy = partwarp::HEAD_UV.y0 + ((float)py + 0.5f) / (float)hh * (partwarp::HEAD_UV.y1 - partwarp::HEAD_UV.y0);
                for (int px = 0; px < hw; ++px) {
                    float hx = partwarp::HEAD_UV.x0 + ((float)px + 0.5f) / (float)hw * (partwarp::HEAD_UV.x1 - partwarp::HEAD_UV.x0);
                    float ry = (hy < 5.0f) ? 35.0f : 29.0f;
                    if ((hx / 42.5f) * (hx / 42.5f) + ((hy - 5.0f) / ry) * ((hy - 5.0f) / ry) <= 1.0f) {
                        size_t o = ((size_t)py * (size_t)hw + (size_t)px) * 4;
                        headBuf[o + 0] = 22; headBuf[o + 1] = 22; headBuf[o + 2] = 24; headBuf[o + 3] = 255;
                    }
                }
            }
            CHECK(partwarp::bleedHeadRimPixels(headBuf.data(), hw, hh, hw * 4, false),
                  "bleedHeadRimPixels bleeds full-head coat past neutral contour");
            // Crown at (hx = 0, hy = -36 -> px = 76, py = 30) should now be opaque black
            size_t crownOff = (30u * (size_t)hw + 76u) * 4u;
            CHECK(headBuf[crownOff + 3] == 255 && headBuf[crownOff + 0] == 22,
                  "bleedHeadRimPixels covers look-down exposed crown");

            std::vector<uint8_t> blushBuf((size_t)hw * (size_t)hh * 4, 0);
            for (int py = 70; py < 80; ++py) {
                for (int px = 48; px < 58; ++px) {
                    size_t o = ((size_t)py * (size_t)hw + (size_t)px) * 4;
                    blushBuf[o + 0] = 240; blushBuf[o + 1] = 150; blushBuf[o + 2] = 160; blushBuf[o + 3] = 255;
                }
            }
            CHECK(!partwarp::bleedHeadRimPixels(blushBuf.data(), hw, hh, hw * 4, false),
                  "bleedHeadRimPixels skips sparse blush/freckles overlays");
        }

        SkinSpec futurePt = accepts(std::string(R"({"formatVersion":2,"name":"x","palette":{"body":"#000000"},"partTextures":{"wing":")") + tinyPng + "\"}}");
        CHECK(!futurePt.hasPartTexture("wing"), "unknown future partTexture key skipped");
        rejects(R"({"formatVersion":2,"name":"x","palette":{"body":"#000000"},"partTextures":123})", "partTextures");
        rejects(R"({"formatVersion":2,"name":"x","palette":{"body":"#000000"},"partTextures":{"head":"aGVsbG8="}})", "PNG");
        rejects(R"({"formatVersion":2,"name":"x","palette":{"body":"#000000"},"partTextureOptions":{"hideDefaultPupil":"yes"}})", "hideDefaultPupil");
    }

    // The interface is always Russian (shared/UiLanguage.hpp): whichever language is stored or
    // requested, the pickers and the shared parser messages stay Russian.
    CHECK(std::string(kuro_i18n::pick(kuro_i18n::LANG_ZH, "zh", "en", "ru")) == "ru" && std::string(kuro_i18n::tr("zh", "en", "ru")) == "ru"
          && kuro_i18n::clampLanguage(kuro_i18n::LANG_ZH) == kuro_i18n::LANG_RU && kuro_i18n::clampLanguage(99) == kuro_i18n::LANG_RU, "language is always Russian");
    kuro_i18n::currentLanguage() = kuro_i18n::LANG_EN;
    rejects("", "пустой");
    rejects(R"({"formatVersion":3,"name":"x","palette":{"body":"#000000"}})", "обновите KuroCat");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#00000G"}})", "не шестнадцатеричные символы");
    rejects(R"({"formatVersion":1,"name":"x","palette":{"body":"#000000"},"marks":[{"space":"head","kind":"polygon","color":"#FFFFFF","points":[[0,0],[1,1]]}]})", "marks[0].points: нужно от 3 до 512 точек");
    rejects("{", "JSON");
    kuro_i18n::currentLanguage() = kuro_i18n::LANG_ZH;
    rejects("", "пустой");
    rejects(R"({"formatVersion":3,"name":"x","palette":{"body":"#000000"}})", "обновите KuroCat");
    kuro_i18n::currentLanguage() = kuro_i18n::LANG_RU;

    if (failures) { std::printf("%d check(s) failed\n", failures); return 1; }
    std::printf("PASS: .kurocat parser — templates/sample load, malformed inputs rejected in Russian (the interface is always Russian), clamping/defaults/escapes/stickers OK\n");
    return 0;
}
