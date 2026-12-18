// Offscreen GDI+ render of fixed cat poses (no window, no clock) with the Windows renderer: the Windows
// counterpart of tests/linux-render/render_poses.cpp, used to look at a skin in every pose and as a test.
//   g++ -std=c++17 -O2 -static -I windows/src tests/win-render/render_skin.cpp -o render_skin.exe
//       -lgdi32 -lgdiplus -luser32 -lole32
//   render_skin.exe                      -> the test: every built-in coat and every skin of skins/ in a
//                                          sitting and a typing pose, into %TEMP%\kurocat-tests\win-render
//   render_skin.exe OUT_DIR              -> builtin-<coat>-<pose>.png for every built-in coat, all poses
//   render_skin.exe OUT_DIR skin.kurocat [eye]
//                                        -> custom-<pose>.png for one .kurocat (eye: the number of an eye
//                                           colour of the menu, as the app stores it)
// Every picture is the whole logical canvas (360 x 320) at 3x, on white.
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "CatRenderer.hpp"

static constexpr int kScale = 3;
static constexpr int kW = (int)CatPhysics::CanvasWidth * kScale, kH = (int)CatPhysics::CanvasHeight * kScale;

struct Pose { const char* name; int state; int variant; };

// The same poses as tests/linux-render/render_poses.cpp.
static void applyPose(CatPhysics& p, int state, int variant) {
    p.time = 0.7f;
    p.tailPhase = 0.9f;
    switch (state) {
    case 1: p.headYaw.value = -1; p.headPitch.value = -0.65f; p.headTilt.value = -0.13f; break;
    case 2: p.headYaw.value = 1; p.headPitch.value = 0.65f; p.headTilt.value = 0.13f; break;
    case 3:
        p.leftPaw.x.value = 78; p.leftPaw.y.value = 252; p.leftPawOnMouse = true;
        p.rightPaw.x.value = 240; p.rightPaw.y.value = 268; p.rightPawTyping = true;
        p.hindFootActive.value = 1; p.hindFoot.x.value = 164; p.hindFoot.y.value = 270;
        p.bodyTilt.value = 0.12f; p.bodySquash.value = 0.90f; p.tailPhase = 2; break;
    case 4: p.sleepiness = 1; p.earFold.value = 0.25f; break;
    case 5: p.petHeadIntensity = 0.8f; p.earFold.value = 0.6f; break;
    case 6: p.petBodyIntensity = 0.8f; break;
    case 7: p.huntIntensity.value = 1; p.pupilScale.value = 1.12f; p.eyeGaze.x.value = 0.7f; p.eyeGaze.y.value = -0.4f; break;
    case 8: case 9:
        p.headYaw.value = -0.65f; p.headPitch.value = 0.2f; p.headTilt.value = -0.08f;
        if (variant > 0) {
            p.headYaw.value = variant % 2 == 0 ? -1 : 1;
            p.headPitch.value = variant % 4 < 2 ? -1 : 1;
            p.headTilt.value = variant % 2 == 0 ? -0.18f : 0.18f;
            p.bodyTilt.value = variant % 2 == 0 ? -0.15f : 0.15f;
            p.bodySquash.value = variant % 4 < 2 ? 0.85f : 1.08f;
            p.headOffsetY.value = 14;
        }
        if (state == 8) {
            p.leftPaw.x.value = 78; p.leftPaw.y.value = 252; p.leftPawOnMouse = true;
            if (variant > 3) { p.rightPaw.x.value = 240; p.rightPaw.y.value = 262; p.rightPawTyping = true; }
        }
        break;
    case 10: // typing with both paws, ears twitched, mid-wag tail
        p.leftPaw.x.value = 150; p.leftPaw.y.value = 262; p.leftPawTyping = true;
        p.rightPaw.x.value = 226; p.rightPaw.y.value = 258; p.rightPawTyping = true;
        p.earTwitch.value = 0.8f; p.headTilt.value = 0.06f; p.bodySquash.value = 0.95f; p.tailPhase = 3.6f; break;
    default: break;
    }
}

static std::vector<Pose> poses() {
    return {
        {"idle", 0, 0}, {"turnL", 1, 0}, {"turnR", 2, 0}, {"mouseTypeFoot", 3, 0}, {"sleep", 4, 0},
        {"petHead", 5, 0}, {"petBody", 6, 0}, {"hunt", 7, 0}, {"reach", 8, 0}, {"reachIdle", 9, 0}, {"typing", 10, 0},
    };
}

static std::wstring widen(const std::string& s) {
    std::wstring w;
    for (unsigned char c : s) w += (wchar_t)c;
    return w;
}

static bool renderTo(const std::string& path, const CatPhysics& p, const CatSettings& settings, const SkinSpec& skin) {
    Gdiplus::Bitmap bmp(kW, kH, PixelFormat32bppPARGB);   // the format of the cat's own back buffer
    {
        Gdiplus::Graphics g(&bmp);
        g.Clear(Gdiplus::Color(255, 255, 255, 255));
        g.ScaleTransform((float)kScale, (float)kScale);
        CatRenderer::draw(g, p, settings, skin);
    }
    // The PNG encoder's class id is fixed; asking GDI+ for the list of encoders and keeping it in
    // std::vector<Gdiplus::ImageCodecInfo> overran the buffer here (the header's struct is smaller).
    static const CLSID pngEncoder = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    return bmp.Save(widen(path).c_str(), &pngEncoder, nullptr) == Gdiplus::Ok;
}

static bool fileIsImage(const std::string& path) {
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) return false;
    unsigned char head[8] = {};
    const size_t got = fread(head, 1, 8, f);
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fclose(f);
    static const unsigned char png[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    return got == 8 && size > 4096 && memcmp(head, png, 8) == 0;
}

static std::string join(const std::string& dir, const std::string& name) {
    return dir.empty() ? name : dir + (dir.back() == '\\' || dir.back() == '/' ? "" : "/") + name;
}

// The test: every built-in coat and every skin of skins/ is drawn sitting and typing; each picture
// must come out as a real PNG.
static int selfTest() {
    char temp[MAX_PATH] = {};
    GetEnvironmentVariableA("TEMP", temp, MAX_PATH);
    const std::string out = join(temp, "kurocat-tests/win-render");
    CreateDirectoryA(join(temp, "kurocat-tests").c_str(), nullptr);
    CreateDirectoryA(out.c_str(), nullptr);

    int frames = 0, failures = 0;
    static const char* names[] = {"black", "siamese", "shorthair", "orangeWhite", "dazed", "tabby"};
    static const EyeColorTheme eyes[] = {EyeColorTheme::NeonChartreuse, EyeColorTheme::SiameseBlue, EyeColorTheme::ReferenceHazel,
                                         EyeColorTheme::WarmAmber, EyeColorTheme::SoftAmber, EyeColorTheme::OliveGold};
    for (int coat = 0; coat < 6; ++coat) {
        CatSettings settings;
        settings.showKeyLegends = false;
        settings.coatTheme = (CatCoatTheme)coat;
        settings.eyeTheme = eyes[coat];
        for (const Pose& pose : poses()) {
            CatPhysics p;
            applyPose(p, pose.state, pose.variant);
            const std::string file = join(out, std::string("builtin-") + names[coat] + "-" + pose.name + ".png");
            if (!renderTo(file, p, settings, builtInSkin((CatCoatTheme)coat)) || !fileIsImage(file)) {
                std::printf("FAIL: could not render the built-in %s coat, pose %s\n", names[coat], pose.name);
                ++failures;
            }
            ++frames;
        }
    }
    static const char* const files[] = {"skins/black.kurocat", "skins/siamese.kurocat", "skins/shorthair.kurocat",
                                        "skins/orangeWhite.kurocat", "skins/bengal.kurocat", "skins/samples/curve-regions-demo.kurocat"};
    for (const char* f : files) {
        SkinSpec skin;
        std::string error;
        if (!SkinSpec::loadFile(f, skin, error)) {
            std::printf("FAIL: %s is rejected: %s\n", f, error.c_str());
            ++failures;
            continue;
        }
        CatSettings settings;
        settings.showKeyLegends = false;
        settings.eyeTheme = EyeColorTheme::SoftAmber;
        for (const Pose& pose : poses()) {
            CatPhysics p;
            applyPose(p, pose.state, pose.variant);
            const std::string base = std::string(f).substr(7, std::string(f).find_last_of('.') - 7);   // after "skins/"
            const std::string name = base.substr(base.find_last_of('/') + 1);                          // without its folder
            const std::string file = join(out, "skin-" + name + "-" + pose.name + ".png");
            if (!renderTo(file, p, settings, skin) || !fileIsImage(file)) {
                std::printf("FAIL: could not render %s, pose %s\n", f, pose.name);
                ++failures;
            }
            ++frames;
        }
    }
    if (failures) { std::printf("win-render: %d of %d frames failed\n", failures, frames); return 1; }
    std::printf("PASS: win-render: %d frames drawn with the Windows renderer (6 built-in coats and %zu skins, 11 poses each)\n",
                frames, sizeof(files) / sizeof(files[0]));
    return 0;
}

int main(int argc, char** argv) {
    ULONG_PTR token = 0;
    Gdiplus::GdiplusStartupInput input;
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) { std::fprintf(stderr, "GDI+ did not start\n"); return 1; }
    int result = 0;
    if (argc < 2) {
        result = selfTest();
    } else if (argc < 3) {
        static const char* names[] = {"black", "siamese", "shorthair", "orangeWhite", "dazed", "tabby"};
        static const EyeColorTheme eyes[] = {EyeColorTheme::NeonChartreuse, EyeColorTheme::SiameseBlue, EyeColorTheme::ReferenceHazel,
                                             EyeColorTheme::WarmAmber, EyeColorTheme::SoftAmber, EyeColorTheme::OliveGold};
        int frames = 0;
        for (int coat = 0; coat < 6; ++coat) {
            CatSettings settings;
            settings.showKeyLegends = false;
            settings.coatTheme = (CatCoatTheme)coat;
            settings.eyeTheme = eyes[coat];
            for (const Pose& pose : poses()) {
                CatPhysics p;
                applyPose(p, pose.state, pose.variant);
                if (!renderTo(join(argv[1], std::string("builtin-") + names[coat] + "-" + pose.name + ".png"), p, settings,
                               builtInSkin((CatCoatTheme)coat))) {
                    std::fprintf(stderr, "could not save %s %s\n", names[coat], pose.name);
                    result = 1;
                }
                ++frames;
            }
        }
        std::printf("rendered %d built-in frames\n", frames);
    } else {
        SkinSpec skin;
        std::string error;
        if (!SkinSpec::loadFile(argv[2], skin, error)) {
            std::fprintf(stderr, "skin rejected: %s\n", error.c_str());
            result = 1;
        } else {
            CatSettings settings;
            settings.showKeyLegends = false;
            if (argc >= 4) settings.eyeTheme = (EyeColorTheme)std::atoi(argv[3]);
            int frames = 0;
            for (const Pose& pose : poses()) {
                CatPhysics p;
                applyPose(p, pose.state, pose.variant);
                if (!renderTo(join(argv[1], std::string("custom-") + pose.name + ".png"), p, settings, skin)) {
                    std::fprintf(stderr, "could not save %s\n", pose.name);
                    result = 1;
                    break;
                }
                ++frames;
            }
            std::printf("rendered %d frames of \"%s\" (id %s)\n", frames, skin.name.c_str(), skin.id.c_str());
        }
    }
    CatRenderer::cleanupGdiplusCaches();   // its GDI+ objects must go before GDI+ itself
    Gdiplus::GdiplusShutdown(token);
    return result;
}
