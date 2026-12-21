#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#ifndef WINVER
#define WINVER 0x0601
#endif
#define NOMINMAX
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <mmsystem.h>
#include <xinput.h>
#include <shellapi.h>
#include <winhttp.h>
// MSVC's GDI+ headers call unqualified min()/max() inside inline helpers; NOMINMAX
// removes the macros, so the std overloads must be visible before <gdiplus.h>.
#include <algorithm>
using std::min;
using std::max;
#include <objidl.h>
#include <gdiplus.h>
#include <wtsapi32.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
// Some MinGW SDKs only forward-declare this Vista COM interface.
#if defined(__MINGW32__) && !defined(__IAudioMeterInformation_INTERFACE_DEFINED__)
#define __IAudioMeterInformation_INTERFACE_DEFINED__
MIDL_INTERFACE("C02216F6-8C67-4B5B-9D00-D008E73E0064")
IAudioMeterInformation : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetMeteringChannelCount(UINT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetChannelsPeakValues(UINT, float*) = 0;
    virtual HRESULT STDMETHODCALLTYPE QueryHardwareSupport(DWORD*) = 0;
};
__CRT_UUID_DECL(IAudioMeterInformation, 0xc02216f6, 0x8c67, 0x4b5b,
    0x9d, 0x00, 0xd0, 0x08, 0xe7, 0x3e, 0x00, 0x64)
#endif
#include <string>
#include <vector>
#include <initializer_list>
#include <unordered_set>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include "KeyMap.hpp"
#include "../../shared/UpdateVerify.hpp"
#include "UpdateDownload.hpp"
#include "../../shared/ObsGaze.hpp"
#include "InputEngine.hpp"
#include "CatPhysics.hpp"
#include "GamepadInput.hpp"
#include "CatRenderer.hpp"
#include "SkinLibrary.hpp"
#include "KeySoundPlayer.hpp"
#include "PasswordFocus.hpp"
#include "../../shared/MusicPlayers.hpp"
#include "../../shared/PluginRuntime.hpp"
#include "PluginOverlay.hpp"
#include "Smtc.hpp"
#include "StatsTracker.hpp"
#include "StatsWindow.hpp"

#ifndef AUDCLNT_S_NO_SINGLE_PROCESS
#define AUDCLNT_S_NO_SINGLE_PROCESS static_cast<HRESULT>(0x0889000DL)
#endif

#ifndef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
#define WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY 4
#endif
#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_1
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_1 0x00000200
#endif
#ifndef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2
#define WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 0x00000800
#endif
#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "hid.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "wtsapi32.lib")
#pragma comment(lib, "winmm.lib")

namespace {

constexpr const wchar_t* APP_VERSION = L"1.8.9";
constexpr const wchar_t* VERSION_PROP = L"KuroCatVersion"; // set on the tray owner window so newer builds can take over older ones
constexpr const wchar_t* TRAY_OWNER_CLASS = L"KuroCatTrayOwnerClass";
constexpr const wchar_t* OVERLAY_CLASS = L"KuroCatOverlayWindowClass";
constexpr double FRAME_INTERVAL = 1.0 / 60.0;
// Looking for a newer version: this build asks the releases of its own repository on GitHub (see
// the update check further down). The page of the latest release, opened in the browser when the
// user asks for it.
constexpr const wchar_t* UPDATE_PAGE_URL = L"https://github.com/b0numn0cte/KuroCat/releases/latest";
constexpr UINT WM_TRAYICON = WM_APP + 1;
constexpr UINT WM_WAKE_EXISTING = WM_APP + 2;
constexpr UINT WM_UPDATE_CHECK_DONE = WM_APP + 3;
constexpr UINT WM_REQUEST_QUIT = WM_APP + 4; // posted by a newer / elevated instance that is taking over
constexpr UINT WM_UPDATE_DOWNLOAD_DONE = WM_APP + 6;       // the file of the newer release arrived, or did not
constexpr UINT WM_UPDATE_DOWNLOAD_PROGRESS = WM_APP + 7;   // part of it arrived
constexpr UINT WM_RECOVER_DRAG_CAPTURE = WM_APP + 5; // deferred capture recovery during cross-monitor drag
constexpr UINT_PTR TIMER_RENDER = 1;
constexpr UINT_PTR TIMER_CHANGELOG = 2;
constexpr UINT_PTR TIMER_STATS_SAVE = 3; // writes the statistics file when the counters changed
constexpr int HOTKEY_CLICKTHROUGH_ID = 101;
UINT g_msgTaskbarCreated = 0;

enum MenuCmd : UINT {
    // The tray menu and the plugin menu of the Settings window. Stream capture, the level
    // keyboard and the list of changes are reached from the Settings window only.
    CMD_TOGGLE_VISIBLE = 1001,
    CMD_COAT_BLACK,
    CMD_COAT_SIAMESE,
    CMD_COAT_SHORTHAIR,
    CMD_COAT_ORANGE_WHITE,
    CMD_COAT_DAZED,
    CMD_COAT_TABBY,
    CMD_OPEN_UPDATE,
    CMD_RELAUNCH_ADMIN,
    CMD_QUIT,
    CMD_IMPORT_SKIN,
    CMD_OPEN_WORKSHOP,
    CMD_OPEN_SETTINGS,
    CMD_BATCH_DELETE_SKINS,
    CMD_OPEN_STATS,
    CMD_PLUGIN_IMPORT,
    CMD_PLUGIN_OPEN_FOLDER,
    CMD_PLUGIN_OPEN_MARKET,
    CMD_TOGGLE_AUTOSTART,
    CMD_SKIN_SELECT_BASE = 4000,  // + index into AppState::skins.skins
    CMD_SKIN_DELETE_BASE = 5000,
    CMD_PLUGIN_TOGGLE_BASE = 6000,
    CMD_PLUGIN_DELETE_BASE = 7000,
    CMD_SKIN_RENAME_BASE = 8000,
    CMD_SKIN_RANGE = 900
};
constexpr const wchar_t* DRESSING_ROOM_CLASS = L"KuroCatDressingRoomClass";
constexpr const wchar_t* SETTINGS_WINDOW_CLASS = L"KuroCatSettingsWindowClass";
constexpr const wchar_t* UPDATE_WINDOW_CLASS = L"KuroCatUpdateWindowClass";
constexpr int IDC_DRESSING_CHOOSE = 11;

struct UpdateCheckResult {
    bool ok = false;         // GitHub answered, and its answer could be read
    bool manual = false;    // asked for from the Settings window rather than by the start of the program
    bool hasUpdate = false;
    std::wstring latestTag;
    std::wstring releaseUrl;
    std::wstring notes;     // what the release page says about the version, shown as plain text
    // What GitHub published for the file of the program in that release. The file is installed only
    // when a downloaded copy has exactly this SHA-256; without one (an old release) the newer
    // version is only told about, and its page opens as before.
    std::string programSha256;
    unsigned long long programBytes = 0;   // 0 = GitHub stated no size
};

/// The file of the newer release arrived, or did not. Posted as WM_UPDATE_DOWNLOAD_DONE.
struct UpdateDownloadResult {
    bool ok = false;
    kuro_update::UpdateSource source = kuro_update::UpdateSource::Cloud;
    kuro_update::UpdateDownloadError error = kuro_update::UpdateDownloadError::None;
    DWORD httpStatus = 0;
    std::wstring newExePath;     // where the checked file was written (ok)
};

enum class UpdateDialogKind {
    None,
    UpdateAvailable,
    Downloading,
    DownloadFailed,
    UpToDate,
    CheckFailed
};

struct RenderedPoseSnapshot {
    int w = 0, h = 0;
    std::string skinId;
    std::string kbSkinId;
    int coatTheme = 0;
    int eyeTheme = 0;
    int tabletMode = 0;
    int obsCaptureMode = 0;
    bool flipHorizontal = false;
    bool whiteOutline = true;
    uint32_t outlineColorRgb = 0xFFFFFFu;
    int rotationDeg10 = 0;
    bool isEditMode = false;
    bool showKeyOverlay = false;
    bool showStats = false;
    int language = 0;
    bool isMusicPlaying = false;
    int gamepadFrame = -1;
    bool passwordFieldFocused = false;
    bool foregroundBlocksKeys = false;
    bool leftMouseDown = false;
    bool rightMouseDown = false;
    size_t activeKeyCount = 0;
    uint64_t activeKeyHash = 0;
    int totalKeystrokesToday = 0;
    int totalPetSessions = 0;
    int headX10 = 0, headY10 = 0;
    int leftPawY10 = 0, rightPawY10 = 0, thirdPawY10 = 0;
    int breath100 = 0, blink100 = 0, sleep100 = 0;
    int tail10 = 0, purr100 = 0, happy100 = 0;
    int sparkleCount = 0, zzzCount = 0, noteCount = 0;
    int music100 = 0, musicPhase20 = 0, marquee20 = 0;
    int skinSwapMs = -1;
    int companionFrame = -1;   // advances while the laser dot, a startle or an idle fidget animates
    int pluginOpacity100 = 100;
    int pluginCover100 = 0;
    int pluginMood = 0;
    uint64_t pluginOverlaySig = 0;

    bool operator==(const RenderedPoseSnapshot& o) const {
        return w == o.w && h == o.h &&
               skinId == o.skinId && kbSkinId == o.kbSkinId &&
               coatTheme == o.coatTheme && eyeTheme == o.eyeTheme &&
               tabletMode == o.tabletMode && obsCaptureMode == o.obsCaptureMode &&
               flipHorizontal == o.flipHorizontal && whiteOutline == o.whiteOutline &&
               outlineColorRgb == o.outlineColorRgb && rotationDeg10 == o.rotationDeg10 &&
               isEditMode == o.isEditMode && showKeyOverlay == o.showKeyOverlay &&
               showStats == o.showStats && language == o.language &&
               passwordFieldFocused == o.passwordFieldFocused &&
               isMusicPlaying == o.isMusicPlaying && gamepadFrame == o.gamepadFrame && foregroundBlocksKeys == o.foregroundBlocksKeys &&
               leftMouseDown == o.leftMouseDown && rightMouseDown == o.rightMouseDown &&
               activeKeyCount == o.activeKeyCount && activeKeyHash == o.activeKeyHash &&
               totalKeystrokesToday == o.totalKeystrokesToday && totalPetSessions == o.totalPetSessions &&
               headX10 == o.headX10 && headY10 == o.headY10 &&
               leftPawY10 == o.leftPawY10 && rightPawY10 == o.rightPawY10 && thirdPawY10 == o.thirdPawY10 &&
               breath100 == o.breath100 && blink100 == o.blink100 && sleep100 == o.sleep100 &&
               tail10 == o.tail10 && purr100 == o.purr100 && happy100 == o.happy100 &&
               sparkleCount == o.sparkleCount && zzzCount == o.zzzCount && noteCount == o.noteCount &&
               music100 == o.music100 && musicPhase20 == o.musicPhase20 && marquee20 == o.marquee20 &&
               skinSwapMs == o.skinSwapMs && companionFrame == o.companionFrame &&
               pluginOpacity100 == o.pluginOpacity100 && pluginCover100 == o.pluginCover100 &&
               pluginMood == o.pluginMood && pluginOverlaySig == o.pluginOverlaySig;
    }
};

struct AppState {
    HWND hwnd = nullptr;
    bool isRecreatingHwnd = false;
    bool changelogPending = false;
    HWND menuOwnerHwnd = nullptr; // Non-NOACTIVATE helper window so TrackPopupMenu from tray NEVER fails!
    HICON trayIcon = nullptr;
    NOTIFYICONDATAW nid = {};

    CatSettings settings;
    KeySoundPlayer keySound;
    PasswordFocus passwordFocus;
    InputEngine input;
    CatPhysics physics;
    WindowsGamepadInput gamepadInput;
    HWND gamepadPrompt = nullptr;
    std::string gamepadID;
    bool gamepadDeferred = false;
    SkinLibrary skins;
    KeyboardSkinLibrary kbLibrary;
    kuro_plugin::PluginLibrary plugins;
    kuro_plugin::PluginRuntime pluginRuntime;
    double lastPluginAppCheck = 0.0;
    std::string lastPluginSkinId;
    std::string lastPluginSkinName;
    HWND dressingRoom = nullptr;    // 「换装间」 import window (nullptr when closed)
    std::wstring dressingStatusText;  // status line of 换装间; kind 0 neutral, 1 success, 2 error
    int dressingStatusKind = 0;
    float dressingScale = 1.0f;       // DPI scale of the 换装间 layout (design units are 96-dpi pixels)
    HWND settingsWnd = nullptr;     // unified native Settings window (nullptr when closed)
    HFONT settingsFont = nullptr;
    HFONT settingsBoldFont = nullptr;
    HFONT settingsTitleFont = nullptr;
    HFONT settingsSubFont = nullptr;
    HBRUSH settingsBgBrush = nullptr;
    bool settingsDark = false;
    bool settingsUpdating = false;
    int settingsTab = 0;            // 0 = Appearance, 1 = Interaction, 2 = System
    float settingsScale = 1.0f;
    std::vector<HWND> settingsTabCtrls[3];
    std::wstring fidgetStatusText;  // what the fidget line of the settings window shows now

    kuro_stats::Tracker stats;          // key / click / scroll counters behind the Statistics window
    kuro_stats_window::View statsView;   // the Statistics window (statsView.hwnd is nullptr while it is closed)
    std::wstring statsPath;              // <app data dir>\stats.json

    bool isVisible = true;
    bool hiddenByFullscreen = false;
    bool isDragging = false;
    bool pendingDragMove = false;
    int pendingDragX = 0;
    int pendingDragY = 0;
    bool highResTimerActive = false;
    double dragRefreshHz = 60.0;
    double dragRefreshCheckTime = 0.0;
    double dragDrawSec = 0.004;
    bool inNativeSizeMove = false;
    bool applyingBounds = false;
    int dragMouseButton = 0; // 1 = primary (WM_LBUTTONDOWN), 2 = secondary (WM_RBUTTONDOWN when SM_SWAPBUTTON)
    bool pendingDragRecapture = false;
    bool handlingDpiChange = false;
    HWND dragStartForeground = nullptr;
    int dragRecaptureAttempts = 0;
    double dragRecaptureWindowStart = 0.0;
    int activeResizeCorner = -1; // -1 = none, 0=TL, 1=TR, 2=BL, 3=BR
    POINT resizeAnchorScreenPt = {};
    bool isRotating = false;
    bool rotateMoved = false;
    float rotateStartAngle = 0.0f;
    float rotateStartDeg = 0.0f;
    bool rButtonDown = false;
    POINT rButtonDownCursor = {};
    bool pendingMenuAfterAlt = false;
    double pendingMenuAltUpTime = 0.0;
    POINT pendingMenuPt = {};
    bool inContextMenu = false;
    POINT dragStartCursor = {};
    POINT dragStartWinOrigin = {};
    POINT dragLastWinOrigin = {};
    bool hasLastHover = false;
    Pt lastHoverCanvas = {};
    std::string statsDay;
    int lastSavedPetSessions = 0;

    // Reusable 32-bit premultiplied DIB backing buffer
    HDC memDC = nullptr;
    HBITMAP dibBmp = nullptr;
    HBITMAP oldBmp = nullptr;
    void* dibBits = nullptr;
    int bufW = 0;
    int bufH = 0;

    double lastTickTime = 0.0;

    std::wstring availableUpdateVersion;   // tag of the newer release that was found; empty = none
    std::wstring availableUpdateUrl;       // its page on GitHub
    // The SHA-256 GitHub published for the file of that release, and its size. The file is
    // downloaded and installed only when GitHub published its SHA-256; "" = it did not.
    std::string availableUpdateSha256;
    unsigned long long availableUpdateBytes = 0;
    bool isUpdating = false;                // a download asked for from the update window is running
    HANDLE updateCancelEvent = nullptr;     // set when the update window is closed while the download runs
    int updateProgressPermille = 0;         // how much of the file arrived, 0..1000
    RECT updateProgressRect = {};           // where the bar is drawn in the update window (empty = none)
    kuro_update::UpdateSource updateDownloadSource = kuro_update::UpdateSource::Cloud;   // the place chosen for the current download
    unsigned long long updateDownloadTotal = 0;   // the size GitHub stated for it; 0 = not stated
    int updateDownloadGeneration = 0;       // counts the downloads; reports of an earlier one are ignored
    std::wstring updateNotes;                // what the release page says about the newer version
    bool isManualUpdateCheck = false;      // a check asked for from the Settings window is running
    HWND updateWnd = nullptr;
    HFONT updateFont = nullptr;
    HFONT updateBoldFont = nullptr;
    HFONT updateHeadingFont = nullptr;
    HBRUSH updateBgBrush = nullptr;
    bool updateDark = false;
    bool updateIsWarning = false;
    int updateDefaultBtnId = IDOK;
    bool replacingUpdateWnd = false;
    UpdateDialogKind updateDialogKind = UpdateDialogKind::None;
    std::wstring updateDialogUrl;
    UpdateCheckResult* pendingUpdateCheck = nullptr;
    UpdateDownloadResult* pendingUpdateDownload = nullptr;   // the end of a download, held while the menu is open

    // Robustness against games, Win+L, sleep and display changes
    double nextFrameTime = 0.0;
    double lastRenderTime = 0.0;
    double nextHousekeepingTime = 0.0;
    double pendingTopmostTime = 0.0;
    bool obsParkedOffscreen = false;   // OBS "hide desktop": the window is parked past the screen edge
    int ulwFailures = 0;
    bool isElevated = false;
    bool foregroundBlocksKeys = false;   // foreground app runs as admin -> Windows (UIPI) hides its keys from us
    double lastBlockedForegroundTime = 0.0;
    double blockedForegroundSince = 0.0;
    bool warnedElevatedForeground = false;
    HWINEVENTHOOK foregroundHook = nullptr;

    // Idle/dirty rendering & background WASAPI polling
    bool forceRedraw = true;
    RenderedPoseSnapshot lastRenderedPose;
    std::atomic<bool> audioPollingEnabled{false};
    std::atomic<bool> audioSustainedPlaying{false};
    std::atomic<bool> audioThreadStop{false};
    std::mutex audioThreadMu;
    std::condition_variable audioThreadCv;
    std::thread audioThread;
    bool sessionNotifyRegistered = false;

    void destroyBuffer() {
        if (memDC && oldBmp) SelectObject(memDC, oldBmp);
        if (dibBmp) DeleteObject(dibBmp);
        if (memDC) DeleteDC(memDC);
        memDC = nullptr; dibBmp = nullptr; oldBmp = nullptr; dibBits = nullptr;
        bufW = 0; bufH = 0;
    }

    void ensureBuffer(int w, int h) {
        if (w == bufW && h == bufH && memDC && dibBits) return;
        destroyBuffer();

        HDC screenDC = GetDC(nullptr);
        memDC = CreateCompatibleDC(screenDC);
        ReleaseDC(nullptr, screenDC);

        BITMAPINFO bmi = {};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = -h; // top-down 32bpp DIB
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        dibBmp = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &dibBits, nullptr, 0);
        if (dibBmp) {
            oldBmp = (HBITMAP)SelectObject(memDC, dibBmp);
            bufW = w;
            bufH = h;
        }
    }
};

AppState* g_app = nullptr;

HICON createCatTrayIcon();

// MARK: - Windows Auto-Start (HKCU\Software\Microsoft\Windows\CurrentVersion\Run)

std::wstring getCurrentExeQuotedPath() {
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD len = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0]) - 1));
    if (len == 0) return L"";
    return L"\"" + std::wstring(buf, len) + L"\"";
}

bool isAutoStartEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0, size = 0;
    bool exists = (RegQueryValueExW(hKey, L"KuroCat", nullptr, &type, nullptr, &size) == ERROR_SUCCESS && size > 0);
    RegCloseKey(hKey);
    return exists;
}

bool setAutoStartEnabled(bool enable) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, nullptr, 0, KEY_WRITE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    bool ok = false;
    if (enable) {
        std::wstring cmd = getCurrentExeQuotedPath();
        if (!cmd.empty()) {
            cmd += L" --no-elevate";
            ok = (RegSetValueExW(hKey, L"KuroCat", 0, REG_SZ, (const BYTE*)cmd.c_str(), (DWORD)((cmd.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS);
        }
    } else {
        LSTATUS st = RegDeleteValueW(hKey, L"KuroCat");
        ok = (st == ERROR_SUCCESS || st == ERROR_FILE_NOT_FOUND);
    }
    RegCloseKey(hKey);
    return ok;
}

void showTrayBalloon(AppState& app, const wchar_t* title, const wchar_t* body) {
    NOTIFYICONDATAW b = app.nid;
    b.uFlags = NIF_INFO;
    b.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
    wcsncpy_s(b.szInfoTitle, title, _TRUNCATE);
    wcsncpy_s(b.szInfo, body, _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &b);
}

// MARK: - Elevation (UIPI) helpers
//
// Many games (and launchers such as WeGame / anti-cheat clients) run as administrator. Windows'
// User Interface Privilege Isolation then refuses to deliver that window's keystrokes to normal
// programs — Raw Input, GetAsyncKeyState and low-level hooks all go silent — while mouse movement
// is still visible. That is exactly the "cat only sees the mouse in games" report. The only fix
// is for KuroCat to run at the same level, so we detect it and offer an admin relaunch.

bool isCurrentProcessElevated() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    TOKEN_ELEVATION te = {};
    DWORD sz = 0;
    bool elevated = GetTokenInformation(tok, TokenElevation, &te, sizeof(te), &sz) && te.TokenIsElevated != 0;
    CloseHandle(tok);
    return elevated;
}

bool isProcessElevatedOrProtected(DWORD pid) {
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return GetLastError() == ERROR_ACCESS_DENIED; // protected / anti-cheat processes
    bool elevated = false;
    HANDLE tok = nullptr;
    if (OpenProcessToken(h, TOKEN_QUERY, &tok)) {
        TOKEN_ELEVATION te = {};
        DWORD sz = 0;
        if (GetTokenInformation(tok, TokenElevation, &te, sizeof(te), &sz)) elevated = te.TokenIsElevated != 0;
        CloseHandle(tok);
    } else {
        elevated = (GetLastError() == ERROR_ACCESS_DENIED);
    }
    CloseHandle(h);
    return elevated;
}

bool commandLineHasFlag(const wchar_t* flag) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return false;
    bool found = false;
    for (int i = 1; i < argc; ++i) {
        if (_wcsicmp(argv[i], flag) == 0) { found = true; break; }
    }
    LocalFree(argv);
    return found;
}

/// Starts a new elevated copy of this exe (UAC prompt). Returns false if the user declined.
bool relaunchSelfElevated(const wchar_t* params) {
    wchar_t exe[MAX_PATH * 2] = {};
    if (GetModuleFileNameW(nullptr, exe, (DWORD)(sizeof(exe) / sizeof(exe[0]) - 1)) == 0) return false;
    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOASYNC;
    sei.lpVerb = L"runas";
    sei.lpFile = exe;
    sei.lpParameters = params;
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) != FALSE;
}

/// True when the foreground window covers its whole monitor (WPS PPT slideshow, fullscreen video, games).
/// When `coversSelfMonitor` is non-null, sets it to true only if that fullscreen window covers the
/// monitor the pet currently sits on.
bool isForegroundFullscreen(HWND selfHwnd, bool* coversSelfMonitor = nullptr) {
    if (coversSelfMonitor) *coversSelfMonitor = false;
    HWND fg = GetForegroundWindow();
    if (!fg || fg == selfHwnd || fg == GetDesktopWindow() || fg == GetShellWindow()) return false;
    wchar_t cls[64] = {};
    GetClassNameW(fg, cls, 63);
    if (wcscmp(cls, L"WorkerW") == 0 || wcscmp(cls, L"Progman") == 0 ||
        wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0) return false;
    RECT wr = {};
    if (!GetWindowRect(fg, &wr)) return false;
    HMONITOR fgMon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(fgMon, &mi)) return false;
    bool isFs = wr.left <= mi.rcMonitor.left + 2 && wr.top <= mi.rcMonitor.top + 2 &&
                wr.right >= mi.rcMonitor.right - 2 && wr.bottom >= mi.rcMonitor.bottom - 2;
    if (isFs && coversSelfMonitor) {
        HMONITOR selfMon = selfHwnd ? MonitorFromWindow(selfHwnd, MONITOR_DEFAULTTONEAREST) : nullptr;
        if (!selfMon || selfMon == fgMon) {
            *coversSelfMonitor = true;
        } else {
            MONITORINFO selfMi = {};
            selfMi.cbSize = sizeof(selfMi);
            if (GetMonitorInfoW(selfMon, &selfMi)) {
                *coversSelfMonitor = wr.left <= selfMi.rcMonitor.left + 2 && wr.top <= selfMi.rcMonitor.top + 2 &&
                                     wr.right >= selfMi.rcMonitor.right - 2 && wr.bottom >= selfMi.rcMonitor.bottom - 2;
            }
        }
    }
    return isFs;
}

bool hasVisibleWindowAbove(HWND hwnd) {
    if (!hwnd) return false;
    HWND prev = GetWindow(hwnd, GW_HWNDPREV);
    int steps = 0;
    while (prev && steps++ < 16) {
        if (IsWindowVisible(prev)) {
            RECT r = {};
            if (GetWindowRect(prev, &r) && (r.right - r.left) > 4 && (r.bottom - r.top) > 4) {
                return true;
            }
        }
        prev = GetWindow(prev, GW_HWNDPREV);
    }
    return false;
}

/// Name shown in the UI. Built-in coats are translated; imported skins keep their author-given name.
std::wstring localizedSkinName(int lang, const SkinSpec& skin) {
    if (skin.builtIn) {
        if (skin.id == "builtin:0") return pickLang(lang, L"\u7ECF\u5178\u5C0F\u9ED1\u732B", L"Classic Black Cat", L"Классический чёрный кот");
        if (skin.id == "builtin:1") return pickLang(lang, L"\u6316\u7164\u66B9\u7F57\u732B", L"Siamese Cat", L"Сиамский кот");
        if (skin.id == "builtin:2") return pickLang(lang, L"\u7F8E\u77ED\uFF08\u94F6\u864E\u6591\u52A0\u767D\uFF09", L"Silver Tabby Shorthair", L"Серебристый табби с белым");
        if (skin.id == "builtin:3") return pickLang(lang, L"\u6A58\u767D\u732B", L"Orange & White Cat", L"Рыже-белый кот");
        if (skin.id == "builtin:4") return pickLang(lang, L"\u5446\u732B", L"Dazed Cat", L"Растерянный кот");
        if (skin.id == "builtin:5") return pickLang(lang, L"\u72F8\u82B1\u732B", L"Tabby Cat", L"Полосатый кот");
    }
    return utf8ToWide(skin.name);
}
/// "1.3.3" -> 10303. Stored as a window property so a newly launched (newer) build can tell
/// which version is already running. Builds up to 1.3.2 never set it, which reads back as 0.
int versionToNumber(const std::wstring& v) {
    int parts[3] = { 0, 0, 0 };
    int idx = 0;
    for (wchar_t c : v) {
        if (c >= L'0' && c <= L'9') parts[idx] = parts[idx] * 10 + (c - L'0');
        else if (c == L'.') { if (++idx >= 3) break; }
    }
    return parts[0] * 10000 + parts[1] * 100 + parts[2];
}

// MARK: - Looking for a newer version
//
// Some seconds after the program starts, and whenever the user asks for it in the Settings, it
// asks GitHub for the latest release of its own repository. The request carries the name and the
// version of the program and nothing else: no statistics, no name of the computer, no list of the
// skins. The answer is read and shown. The «Проверять обновления» setting switches all of it off.
//
// The request is one HTTPS GET to api.github.com (TLS 1.2 or newer; redirects are not followed, so
// there is no second request), at most 1 MB is read back, and nothing is written to disk. It goes through the proxy from the Settings when one is given
// («Прокси для обновлений»), otherwise the way Windows itself reaches the network.
//
// When a newer release is found, the window about it lets the user choose where the new version
// is taken from: GitHub (the release itself) or the folder of the owner on the cloud disk, which
// is nearer to hand where GitHub is far. In both cases the file is fetched by the program itself
// (UpdateDownload.hpp), and it is installed only when its SHA-256 is the one GitHub published for
// the file of the release — nothing read from the cloud folder is trusted, because the link of
// the folder is open. A file that passes is written next to the program, started with
// --apply-update, and replaces the program's file as soon as this copy has quit (see
// handleNativeSelfUpdateIfRequested). When GitHub published no SHA-256 for the file, the newer
// version is only told about and its page opens in the browser, as before.
//
// The cloud disk is reached directly at first and then through the proxy of the Settings; GitHub
// is asked the way the check is asked, and directly as a last resort.

constexpr const char* kUpdateOwnerRepo = "b0numn0cte/KuroCat";
constexpr const char* kUpdateApiHost = "api.github.com";
constexpr size_t kUpdateResponseLimit = 1u << 20;   // the description of a release is a few kilobytes

/// GET over HTTPS on an existing connection. Returns "" on any status other than success or when
/// the answer is larger than kUpdateResponseLimit. Redirects are not followed: there is this one
/// request, to this one host, and an answer that is not a success counts as no answer.
std::string fetchHttpsPath(HINTERNET hConnect, const wchar_t* path) {
    std::string body;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (hRequest) {
        DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy));
        const wchar_t* headers = L"Accept: application/vnd.github+json\r\n";
        if (WinHttpSendRequest(hRequest, headers, (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(hRequest, nullptr)) {
            DWORD statusCode = 0, statusSize = sizeof(statusCode);
            WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
            if (statusCode >= 200 && statusCode < 300) {
                DWORD avail = 0;
                while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
                    // The size of what is read at a time is decided here, not by the one who answers.
                    char buf[65536];
                    const DWORD want = (std::min)(avail, (DWORD)sizeof(buf));
                    DWORD readBytes = 0;
                    if (WinHttpReadData(hRequest, buf, want, &readBytes) && readBytes > 0) {
                        if (body.size() + readBytes > kUpdateResponseLimit) { body.clear(); break; }
                        body.append(buf, readBytes);
                    } else {
                        break;
                    }
                }
            }
        }
        WinHttpCloseHandle(hRequest);
    }
    return body;
}

/// A session for the request. With a proxy given in the Settings the request goes through that
/// one; otherwise through what Windows itself uses (its proxy settings, or a direct connection).
HINTERNET openWinHttpSession(const std::wstring& ua, const std::wstring& proxy) {
    HINTERNET hSession = proxy.empty()
        ? WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)
        : WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_NAMED_PROXY, proxy.c_str(), WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession && proxy.empty()) {
        // Windows 8.1+ knows AUTOMATIC_PROXY; Windows 7 needs DEFAULT_PROXY.
        hSession = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (hSession) {
        // TLS 1.2, and 1.3 where the Windows has it; set here because Windows 7 leaves 1.2 switched
        // off by default. TLS 1.0 and 1.1 stay off. (A Windows that does not know one of the flags
        // keeps its own defaults, which include 1.2 from Windows 8.1 on.)
        DWORD protos = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
#ifdef WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3
        protos |= WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3;
#endif
        WinHttpSetOption(hSession, WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof(protos));
    }
    return hSession;
}

void enableBestDpiAwareness() {
    // 1. Windows 10 1703+: Per-Monitor V2 DPI Awareness (dynamically loaded so Win7/8 won't fail to launch)
    if (HMODULE hUser32 = GetModuleHandleW(L"user32.dll")) {
        using SetDpiCtxFn = BOOL(WINAPI*)(HANDLE);
        auto fn = reinterpret_cast<SetDpiCtxFn>(GetProcAddress(hUser32, "SetProcessDpiAwarenessContext"));
        if (fn && fn(reinterpret_cast<HANDLE>(static_cast<INT_PTR>(-4)))) {
            return;
        }
    }
    // 2. Windows 8.1+: Per-Monitor DPI Awareness via shcore.dll
    if (HMODULE hShcore = LoadLibraryW(L"shcore.dll")) {
        using SetDpiAwareFn = HRESULT(WINAPI*)(int);
        auto fn = reinterpret_cast<SetDpiAwareFn>(GetProcAddress(hShcore, "SetProcessDpiAwareness"));
        bool ok = (fn && SUCCEEDED(fn(2)));
        FreeLibrary(hShcore);
        if (ok) return;
    }
    // 3. Windows Vista / 7: System DPI Awareness
    if (HMODULE hUser32 = GetModuleHandleW(L"user32.dll")) {
        using SetSysDpiFn = BOOL(WINAPI*)();
        auto fn = reinterpret_cast<SetSysDpiFn>(GetProcAddress(hUser32, "SetProcessDPIAware"));
        if (fn) fn();
    }
}

struct UpdateCheckThreadParams {
    HWND notifyHwnd;
    bool manual;
    int delayMs;
    std::wstring proxy;
};

DWORD WINAPI updateCheckThreadProc(LPVOID param) {
    auto* p = static_cast<UpdateCheckThreadParams*>(param);
    HWND notifyHwnd = p->notifyHwnd;
    bool manual = p->manual;
    int delayMs = p->delayMs;
    std::wstring proxy = p->proxy;
    delete p;

    if (delayMs > 0) Sleep((DWORD)delayMs);
    auto* res = new UpdateCheckResult();
    res->manual = manual;

    std::string currentVersion;
    for (wchar_t ch : std::wstring(APP_VERSION)) currentVersion.push_back((char)ch);
    HINTERNET hSession = openWinHttpSession(std::wstring(L"KuroCat/") + APP_VERSION, proxy);
    if (hSession) {
        WinHttpSetTimeouts(hSession, 6000, 6000, 6000, 6000);   // resolving, connecting, sending, receiving
        if (HINTERNET hConnect = WinHttpConnect(hSession, utf8ToWide(kUpdateApiHost).c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0)) {
            kuro_update::LatestRelease rel;
            // With the name of the program's file: the SHA-256 GitHub computed for it is the measure
            // of any downloaded copy, whichever place it came from.
            if (kuro_update::parseLatestRelease(
                    fetchHttpsPath(hConnect, utf8ToWide(std::string("/repos/") + kUpdateOwnerRepo + "/releases/latest").c_str()),
                    kUpdateOwnerRepo, rel, kuro_update::kWindowsProgramAsset)) {
                res->ok = true;
                res->latestTag = utf8ToWide(rel.tag);
                res->releaseUrl = utf8ToWide(rel.page);
                res->notes = utf8ToWide(kuro_update::releaseNotesText(rel.notes, 16, 1100));
                res->programSha256 = rel.sha256;
                res->programBytes = rel.fileBytes;
            }
            WinHttpCloseHandle(hConnect);
        }
        WinHttpCloseHandle(hSession);
    }
    res->hasUpdate = res->ok && kuro_update::isNewerVersion(
        std::string(res->latestTag.begin(), res->latestTag.end()), currentVersion);

    if (!PostMessageW(notifyHwnd, WM_UPDATE_CHECK_DONE, 0, reinterpret_cast<LPARAM>(res))) {
        delete res;
    }
    return 0;
}

/// Starts the check on a thread of its own; the answer arrives as WM_UPDATE_CHECK_DONE on
/// notifyHwnd. False when no thread could be started.
bool startAsyncUpdateCheck(HWND notifyHwnd, bool manual, int delayMs, const std::wstring& proxy) {
    auto* params = new UpdateCheckThreadParams{ notifyHwnd, manual, delayMs, proxy };
    HANDLE hThread = CreateThread(nullptr, 0, updateCheckThreadProc, params, 0, nullptr);
    if (hThread) {
        CloseHandle(hThread);
        return true;
    }
    delete params;
    return false;
}

/// The proxy from the Settings the way the request takes it ("" = none given or not usable).
std::wstring updateProxyForRequest(const AppState& app) {
    return utf8ToWide(kuro_update::cleanProxyAddress(app.settings.updateProxy));
}

/// Starts a program with the given arguments and does not wait for it.
bool launchProcessArgs(const std::wstring& exePath, const std::wstring& args) {
    std::wstring cmdLine = L"\"" + exePath + L"\"";
    if (!args.empty()) cmdLine += L" " + args;
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi = {};
    const BOOL ok = CreateProcessW(exePath.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi);
    if (ok) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return true;
    }
    return false;
}

// MARK: - Downloading the newer version

struct UpdateDownloadThreadParams {
    HWND menuOwner;                 // gets WM_UPDATE_DOWNLOAD_DONE
    HWND updateWnd;                 // gets WM_UPDATE_DOWNLOAD_PROGRESS while the file arrives
    int generation = 0;             // tells the window which download the reports belong to
    HANDLE cancelEvent = nullptr;   // set when the window is closed: the download ends
    kuro_update::UpdateSource source = kuro_update::UpdateSource::Cloud;
    std::string tag;
    std::string expectedSha256;     // the SHA-256 GitHub published for the file of that release
    unsigned long long expectedBytes = 0;
    std::wstring proxy;
};

struct UpdateProgressPosting {
    HWND updateWnd;
    int generation;   // of this download: the window keeps to the newest one
    ULONGLONG lastPostMs = 0;
};

/// Tells the update window how much of the file arrived, about every 120 ms and at the end.
/// The word posted holds the generation of the download (bits 16..30), whether the size is known
/// (bit 15) and how much arrived in thousandths (bits 0..14); the parameter is the count of bytes.
bool onDownloadProgress(void* context, unsigned long long received, unsigned long long total) {
    auto* posting = static_cast<UpdateProgressPosting*>(context);
    const ULONGLONG now = GetTickCount64();
    if (posting->updateWnd && (now - posting->lastPostMs >= 120 || (total && received >= total))) {
        posting->lastPostMs = now;
        const int permille = total ? (int)(std::min)(1000ULL, received * 1000 / total) : 0;
        PostMessageW(posting->updateWnd, WM_UPDATE_DOWNLOAD_PROGRESS,
                     (WPARAM)(((posting->generation & 0x7FFF) << 16) | (total ? 0x8000u : 0u) | (unsigned)permille),
                     (LPARAM)received);
    }
    return true;
}

/// Writes the checked bytes as «<program>.update.exe» next to the program; into the temporary
/// folder when the program's own folder cannot be written to. The file is read back and measured
/// once more before its path is handed out, and "" when that failed.
std::wstring writeCheckedUpdateFile(const std::string& bytes, const std::string& expectedSha256) {
    wchar_t programPath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, programPath, MAX_PATH);
    std::wstring candidate = std::wstring(programPath) + L".update.exe";
    HANDLE file = CreateFileW(candidate.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        wchar_t tempDir[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tempDir);
        candidate = std::wstring(tempDir) + L"KuroCat_update.exe";
        file = CreateFileW(candidate.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    if (file == INVALID_HANDLE_VALUE) return std::wstring();

    DWORD written = 0;
    const BOOL wrote = WriteFile(file, bytes.data(), (DWORD)bytes.size(), &written, nullptr) && written == (DWORD)bytes.size();
    if (wrote) FlushFileBuffers(file);
    CloseHandle(file);
    // The file as it lies on the disk is measured once more before anything is started from it.
    if (!wrote || kuro_update::fileSha256(candidate) != expectedSha256) {
        DeleteFileW(candidate.c_str());
        return std::wstring();
    }
    return candidate;
}

DWORD WINAPI updateDownloadThreadProc(LPVOID param) {
    auto* p = static_cast<UpdateDownloadThreadParams*>(param);
    const HWND menuOwner = p->menuOwner;
    const HANDLE cancelEvent = p->cancelEvent;
    kuro_update::UpdateDownloadRequest request;
    request.source = p->source;
    request.ownerRepo = kUpdateOwnerRepo;
    request.tag = p->tag;
    request.assetName = kuro_update::kWindowsProgramAsset;
    request.expectedSha256 = p->expectedSha256;
    request.expectedBytes = p->expectedBytes;
    request.userAgent = std::wstring(L"KuroCat/") + APP_VERSION;
    request.proxy = p->proxy;
    UpdateProgressPosting posting{ p->updateWnd, p->generation };
    delete p;

    auto* res = new UpdateDownloadResult();
    res->source = request.source;
    std::string bytes;
    // The file is handed back only when it is whole and its SHA-256 is the one GitHub published.
    const kuro_update::UpdateDownloadResult download = kuro_update::downloadUpdateFile(
        request, bytes, onDownloadProgress, &posting, cancelEvent);
    res->error = download.error;
    res->httpStatus = download.httpStatus;
    if (download.ok) {
        res->newExePath = writeCheckedUpdateFile(bytes, request.expectedSha256);
        res->ok = !res->newExePath.empty();
        if (!res->ok) res->error = kuro_update::UpdateDownloadError::CannotStart;   // could not be written as read
    }
    if (!res->ok || !PostMessageW(menuOwner, WM_UPDATE_DOWNLOAD_DONE, 0, reinterpret_cast<LPARAM>(res))) {
        if (res->ok) DeleteFileW(res->newExePath.c_str());
        delete res;
    }
    return 0;
}

/// Runs a copy of the program that is started only to replace the file of the running one.
/// The copy waits for the process oldPid to end, then replaces targetPath with its own file and
/// starts the new version from there. The copy measures its own file against expectedSha256
/// before it replaces anything (see handleNativeSelfUpdateIfRequested).
bool launchUpdateHelper(DWORD oldPid, const std::wstring& helperPath, const std::wstring& targetPath,
                       const std::string& expectedSha256) {
    return launchProcessArgs(helperPath, L"--apply-update " + std::to_wstring(oldPid) + L" \"" + targetPath + L"\" "
                                        + utf8ToWide(expectedSha256));
}

/// Called first in wWinMain. True when this process was started only to apply an update
/// (--apply-update) or has finished a download it was asked to clean up (--cleanup-update) and
/// should end now. The copy measures its own file against the SHA-256 the old version handed
/// over — the one GitHub published — before it replaces the file of the program; a file that was
/// swapped for another one between the check and this start is not installed.
bool handleNativeSelfUpdateIfRequested() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return false;
    DWORD oldPid = 0;
    std::wstring targetPath;
    std::wstring cleanupPath;
    std::string expectedSha256;
    for (int i = 1; i < argc; ++i) {
        if (_wcsicmp(argv[i], L"--apply-update") == 0 && i + 2 < argc) {
            oldPid = (DWORD)wcstoul(argv[i + 1], nullptr, 10);
            targetPath = argv[i + 2];
            i += 2;
            if (i + 1 < argc) {
                ++i;
                // The SHA-256 is 64 hex digits: plain ASCII, whatever the system code page is.
                for (wchar_t c : std::wstring(argv[i])) if (c < 128) expectedSha256.push_back((char)c);
            }
        } else if (_wcsicmp(argv[i], L"--cleanup-update") == 0 && i + 1 < argc) {
            cleanupPath = argv[++i];
        }
    }
    LocalFree(argv);

    if (!cleanupPath.empty()) {
        // What is left of the copy that applied the update.
        for (int attempt = 0; attempt < 10; ++attempt) {
            if (DeleteFileW(cleanupPath.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND) break;
            Sleep(150);
        }
    }
    if (targetPath.empty()) return false;

    wchar_t myPath[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, myPath, MAX_PATH);
    const std::wstring myPathStr(myPath);

    if (oldPid != 0 && oldPid != GetCurrentProcessId()) {
        if (HANDLE old = OpenProcess(SYNCHRONIZE, FALSE, oldPid)) {
            WaitForSingleObject(old, 12000);   // the old version is quitting
            CloseHandle(old);
        }
    }

    // When the folder of the program cannot be written to, the new version is put among the
    // user's own programs and started from there.
    std::wstring fallbackFile;
    wchar_t localAppData[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH)) {
        fallbackFile = std::wstring(localAppData) + L"\\Programs\\KuroCat\\KuroCat.exe";
    }
    std::wstring launchPath;
    if (kuro_update::placeUpdateFile(myPathStr, targetPath, expectedSha256, fallbackFile, launchPath)
        != kuro_update::UpdateApplyResult::Installed) {
        // The file is not the checked one, or nothing could be written: the program in place
        // stays, and is started again.
        launchProcessArgs(targetPath, L"--takeover");
        return true;
    }
    launchProcessArgs(launchPath, L"--takeover --cleanup-update \"" + myPathStr + L"\"");
    return true;
}

void fillTrayTipText(const AppState& app, wchar_t* buf, size_t cap) {
    const wchar_t* tip = nullptr;
    if (app.settings.language == UI_LANG_EN) {
        tip = app.isVisible
            ? L"KuroCat Desktop Pet (Click to open menu)"
            : L"KuroCat (Hidden - Click tray icon to show)";
    } else if (app.settings.language == UI_LANG_RU) {
        tip = app.isVisible
            ? L"KuroCat — питомец-котик (нажмите, чтобы открыть меню)"
            : L"KuroCat (скрыт — нажмите на значок в трее)";
    } else {
        tip = app.isVisible
            ? L"KuroCat \u9ED1\u732B\u952E\u76D8\u684C\u5BA0 (\u53F3\u952E/\u5DE6\u952E\u6253\u5F00\u83DC\u5355)"
            : L"KuroCat \u9ED1\u732B\u684C\u5BA0 (\u5DF2\u9690\u85CF \u00B7 \u70B9\u51FB\u6258\u76D8\u56FE\u6807\u6062\u590D\u663E\u793A)";
    }
    wcsncpy_s(buf, cap, tip, _TRUNCATE);
}

void registerTrayIcon(AppState& app) {
    if (!app.trayIcon) app.trayIcon = createCatTrayIcon();
    app.nid = {};
    app.nid.cbSize = sizeof(app.nid);
    app.nid.hWnd = app.menuOwnerHwnd ? app.menuOwnerHwnd : app.hwnd;
    app.nid.uID = 1;
    app.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    app.nid.uCallbackMessage = WM_TRAYICON;
    app.nid.hIcon = app.trayIcon;
    fillTrayTipText(app, app.nid.szTip, sizeof(app.nid.szTip) / sizeof(app.nid.szTip[0]));
    if (!Shell_NotifyIconW(NIM_ADD, &app.nid)) {
        Shell_NotifyIconW(NIM_MODIFY, &app.nid);
    }
}

void updateTrayTip(AppState& app) {
    if (!app.nid.hWnd || !IsWindow(app.nid.hWnd)) return;
    NOTIFYICONDATAW tipNid = app.nid;
    tipNid.uFlags = NIF_TIP;
    fillTrayTipText(app, tipNid.szTip, sizeof(tipNid.szTip) / sizeof(tipNid.szTip[0]));
    if (!Shell_NotifyIconW(NIM_MODIFY, &tipNid)) {
        registerTrayIcon(app);
    } else {
        wcscpy_s(app.nid.szTip, tipNid.szTip);
    }
}

void ensureTrayIcon(AppState& app) {
    if (!app.nid.hWnd || !IsWindow(app.nid.hWnd)) {
        registerTrayIcon(app);
        return;
    }
    NOTIFYICONDATAW mod = app.nid;
    mod.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    fillTrayTipText(app, mod.szTip, sizeof(mod.szTip) / sizeof(mod.szTip[0]));
    if (!Shell_NotifyIconW(NIM_MODIFY, &mod)) {
        registerTrayIcon(app);
    } else {
        wcscpy_s(app.nid.szTip, mod.szTip);
    }
}

// The cat's head as an icon of the given size. It is drawn in a 32 x 32 frame and scaled, so that every
// size a window asks for (the title bar's small icon varies with the display scale) stays sharp.
HICON createCatIcon(int size) {
    using namespace Gdiplus;
    Bitmap bmp(size, size, PixelFormat32bppPARGB);
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.Clear(Color(0, 0, 0, 0));
    g.ScaleTransform(size / 32.0f, size / 32.0f);

    SolidBrush black(Color(255, 22, 22, 26));
    PointF lEar[3] = { {4, 15}, {6, 3}, {14, 11} };
    PointF rEar[3] = { {28, 15}, {26, 3}, {18, 11} };
    g.FillPolygon(&black, lEar, 3);
    g.FillPolygon(&black, rEar, 3);
    g.FillEllipse(&black, 4.0f, 8.0f, 24.0f, 21.0f);

    SolidBrush lime(Color(255, 201, 242, 64));
    g.FillEllipse(&lime, 8.5f, 14.5f, 6.0f, 5.2f);
    g.FillEllipse(&lime, 17.5f, 14.5f, 6.0f, 5.2f);
    g.FillEllipse(&black, 10.7f, 15.2f, 1.8f, 3.8f);
    g.FillEllipse(&black, 19.7f, 15.2f, 1.8f, 3.8f);

    HICON hIcon = nullptr;
    bmp.GetHICON(&hIcon);
    return hIcon;
}

HICON createCatTrayIcon() {
    return createCatIcon(32);
}

void computeDefaultOrigin(int w, int h, int& outX, int& outY) {
    RECT work = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    outX = work.right - w - 24;
    outY = work.bottom - h - 12;
}

// Canvas geometry is always the client area, expressed in screen pixels.
RECT catCanvasRect(HWND hwnd) {
    RECT rect = {};
    GetClientRect(hwnd, &rect);
    POINT origin = {0, 0};
    ClientToScreen(hwnd, &origin);
    OffsetRect(&rect, origin.x, origin.y);
    return rect;
}

DWORD catWindowStyle(int mode) {
    // Fixed native frame: the built-in scale controls keep the canvas aspect ratio.
    return mode == 2 ? (WS_OVERLAPPEDWINDOW & ~(WS_MAXIMIZEBOX | WS_THICKFRAME)) : WS_POPUP;
}

DWORD catWindowExStyle(const AppState& app) {
    DWORD ex = app.settings.obsCaptureMode == 2 ? WS_EX_APPWINDOW
        : WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT
          | (app.settings.obsCaptureMode == 0 ? WS_EX_TOOLWINDOW : 0);
    return ex | (app.settings.alwaysOnTop ? WS_EX_TOPMOST : 0);
}

RECT catOuterRect(HWND hwnd, int mode, DWORD ex, int w, int h, UINT dpiOverride = 0) {
    RECT rect = {0, 0, w, h};
    if (mode == 2) {
        using GetDpiFn = UINT (WINAPI*)(HWND);
        using AdjustFn = BOOL (WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
        HMODULE user = GetModuleHandleW(L"user32.dll");
        auto getDpi = reinterpret_cast<GetDpiFn>(GetProcAddress(user, "GetDpiForWindow"));
        auto adjust = reinterpret_cast<AdjustFn>(GetProcAddress(user, "AdjustWindowRectExForDpi"));
        UINT dpi = dpiOverride ? dpiOverride : (hwnd && getDpi ? getDpi(hwnd) : 96);
        if (!adjust || !adjust(&rect, catWindowStyle(mode), FALSE, ex, dpi))
            AdjustWindowRectEx(&rect, catWindowStyle(mode), FALSE, ex);
    }
    return rect;
}

void setCatClientBounds(AppState& app, int x, int y, int w, int h, HWND after, UINT flags, UINT dpiOverride = 0) {
    RECT outer = catOuterRect(app.hwnd, app.settings.obsCaptureMode,
        static_cast<DWORD>(GetWindowLongPtrW(app.hwnd, GWL_EXSTYLE)), w, h, dpiOverride);
    SetWindowPos(app.hwnd, after, x + outer.left, y + outer.top,
        outer.right - outer.left, outer.bottom - outer.top, flags);
}

void flushPendingDragMove(AppState& app) {
    if (!app.pendingDragMove || !app.hwnd) return;
    int nx = app.pendingDragX;
    int ny = app.pendingDragY;
    app.pendingDragMove = false;
    setCatClientBounds(app, nx, ny, 0, 0, nullptr, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void setHighResTimer(AppState& app, bool enable) {
    if (app.highResTimerActive == enable) return;
    if (enable) {
        if (timeBeginPeriod(1) == TIMERR_NOERROR) app.highResTimerActive = true;
    } else {
        timeEndPeriod(1);
        app.highResTimerActive = false;
    }
}

double monitorRefreshHz(HWND hwnd) {
    HMONITOR hm = hwnd ? MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST) : nullptr;
    if (hm) {
        MONITORINFOEXW mi = {};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(hm, &mi)) {
            DEVMODEW dm = {};
            dm.dmSize = sizeof(dm);
            if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) &&
                dm.dmDisplayFrequency >= 30 && dm.dmDisplayFrequency <= 360) {
                return (double)dm.dmDisplayFrequency;
            }
        }
    }
    return 60.0;
}

double activeDragFrameInterval(AppState& app, double now) {
    if (now - app.dragRefreshCheckTime >= 0.25) {
        app.dragRefreshCheckTime = now;
        app.dragRefreshHz = monitorRefreshHz(app.hwnd);
    }
    double hz = std::clamp(app.dragRefreshHz, 60.0, 240.0);
    int divisor = 1;
    // Choose the fastest integer divisor of the active monitor's refresh rate that fits
    // the measured GDI+ draw time, eliminating beat-frequency judder (e.g. 60 Hz on 75/165 Hz).
    while (hz / (double)(divisor + 1) >= 50.0 && (app.dragDrawSec * 1.25) > ((double)divisor / hz)) {
        ++divisor;
    }
    return (double)divisor / hz;
}

/// Wakes an idle/sleeping frame loop promptly on input without breaking the active frame cap
/// (preventing 125-8000 Hz mouse WM_INPUT floods from starving the UI thread during dragging).
void wakeFrameLoop(AppState& app) {
    double now = nowSeconds();
    double minInterval = (app.isDragging && app.settings.obsCaptureMode != 2)
        ? activeDragFrameInterval(app, now)
        : FRAME_INTERVAL;
    double earliest = (app.lastRenderTime > 0.0) ? std::max(now, app.lastRenderTime + minInterval) : now;
    app.nextFrameTime = std::min(app.nextFrameTime, earliest);
}

/// Collects all connected display monitor rects in physical screen pixels.
std::vector<obsgaze::Rect> collectMonitorRects() {
    std::vector<obsgaze::Rect> monitors;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR, HDC, LPRECT monRect, LPARAM lParam) -> BOOL {
        auto* list = reinterpret_cast<std::vector<obsgaze::Rect>*>(lParam);
        list->push_back({ (int)monRect->left, (int)monRect->top, (int)monRect->right, (int)monRect->bottom });
        return TRUE;
    }, reinterpret_cast<LPARAM>(&monitors));
    return monitors;
}

/// True when `r` overlaps at least one connected monitor by `minOverlap` pixels on both axes.
/// Handles arbitrary multi-monitor arrangements (negative coordinates, mixed sizes, L-shaped layouts).
bool isRectVisibleOnAnyMonitor(const RECT& r, int minOverlap = 40) {
    const auto monitors = collectMonitorRects();
    if (monitors.empty()) {
        int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
        int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        return !(r.right < vx + minOverlap || r.left > vx + vw - minOverlap ||
                 r.bottom < vy + minOverlap || r.top > vy + vh - minOverlap);
    }
    return obsgaze::rectVisibleOnAnyMonitor({ (int)r.left, (int)r.top, (int)r.right, (int)r.bottom }, monitors, minOverlap);
}

/// Resolves the logical desktop canvas rectangle (in physical screen pixels) for `w x h`.
/// Used identically by window placement and OBS Hide-Desktop gaze calculation so visible and hidden
/// modes never disagree on the cat's anchor position (shared/ObsGaze.hpp).
RECT resolveLogicalDesktopRect(const AppState& app, int w, int h) {
    int defX = 0, defY = 0;
    computeDefaultOrigin(w, h, defX, defY);
    const auto monitors = collectMonitorRects();
    obsgaze::Rect resolved = obsgaze::resolveLogicalDesktopRect(
        app.settings.posX, app.settings.posY, w, h, monitors,
        { defX, defY, defX + w, defY + h }, 40);
    if (monitors.empty()) {
        RECT cand = { resolved.left, resolved.top, resolved.right, resolved.bottom };
        if (!isRectVisibleOnAnyMonitor(cand, 40)) {
            resolved = { defX, defY, defX + w, defY + h };
        }
    }
    return RECT{ resolved.left, resolved.top, resolved.right, resolved.bottom };
}

void setClickThrough(HWND hwnd, bool transparent);

void applyWindowScaleAndPosition(AppState& app, bool anchorBottomCenter, bool persist = true) {
    int newW = (int)std::round(CatPhysics::CanvasWidth * app.settings.scale);
    int newH = (int)std::round(CatPhysics::CanvasHeight * app.settings.scale);
    const bool obsHidden = (app.settings.obsCaptureMode == 1 && app.settings.obsHideDesktop);

    int x = app.settings.posX;
    int y = app.settings.posY;
    if (anchorBottomCenter && app.hwnd) {
        RECT r = catCanvasRect(app.hwnd);
        if (obsHidden || app.obsParkedOffscreen) {
            // The real window sits past the screen edge: anchor on where the cat logically is.
            int oldW = std::max(1, (int)(r.right - r.left));
            int oldH = std::max(1, (int)(r.bottom - r.top));
            r = resolveLogicalDesktopRect(app, oldW, oldH);
        }
        obsgaze::Rect anchored = obsgaze::anchorBottomCenterRect(
            { (int)r.left, (int)r.top, (int)r.right, (int)r.bottom }, newW, newH);
        x = anchored.left;
        y = anchored.top;
    } else if (x == -99999 || y == -99999) {
        computeDefaultOrigin(newW, newH, x, y);
    }

    // Clamp onto an actual connected display so saved off-monitor coords never get lost
    RECT targetRect = { x, y, x + newW, y + newH };
    if (!isRectVisibleOnAnyMonitor(targetRect, 40)) {
        computeDefaultOrigin(newW, newH, x, y);
    }

    // One-time rescue for users upgrading from v1.7.2 whose cat was parked past a screen edge.
    bool rescuedFrom172Edge = false;
    if (app.settings.lastSeenChangelogVersion == "1.7.2") {
        MONITORINFO mi = {};
        mi.cbSize = sizeof(mi);
        HMONITOR mon = MonitorFromPoint(POINT{ x + newW / 2, y + newH / 2 }, MONITOR_DEFAULTTONEAREST);
        if (mon && GetMonitorInfoW(mon, &mi)) {
            int cx = std::clamp(x, (int)mi.rcWork.left, std::max((int)mi.rcWork.left, (int)mi.rcWork.right - newW));
            int cy = std::clamp(y, (int)mi.rcWork.top, std::max((int)mi.rcWork.top, (int)mi.rcWork.bottom - newH));
            if (cx != x || cy != y) {
                x = cx;
                y = cy;
                rescuedFrom172Edge = true;
            }
        }
    }

    if (obsHidden) {
        int offX = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) - 1;
        int offY = GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN) - 1;
        app.applyingBounds = true;
        setCatClientBounds(app, offX, offY, newW, newH, HWND_BOTTOM, SWP_NOACTIVATE);
        app.applyingBounds = false;
        setClickThrough(app.hwnd, true);
        app.obsParkedOffscreen = true;
    } else {
        bool updateBlockingTopmost = (app.updateWnd && IsWindow(app.updateWnd) && IsWindowVisible(app.updateWnd) && !IsIconic(app.updateWnd));
        bool wantTopmost = app.settings.alwaysOnTop
            && !(app.settings.obsCaptureMode == 1 && app.settings.obsHideDesktop)
            && !(app.dressingRoom && IsWindowVisible(app.dressingRoom) && !IsIconic(app.dressingRoom))
            && !updateBlockingTopmost;
        HWND insertAfter = wantTopmost ? HWND_TOPMOST : (updateBlockingTopmost ? app.updateWnd : HWND_NOTOPMOST);
        if (updateBlockingTopmost && (GetWindowLongPtrW(app.hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST)) {
            SetWindowPos(app.hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
        app.applyingBounds = true;
        setCatClientBounds(app, x, y, newW, newH, insertAfter, SWP_NOACTIVATE);
        app.applyingBounds = false;
        app.obsParkedOffscreen = false;
    }
    app.forceRedraw = true;
    if (persist || rescuedFrom172Edge) {
        app.settings.posX = x;
        app.settings.posY = y;
        app.settings.saveToRegistry();
    }
}

bool shouldCatBeTopmost(const AppState& app) {
    if (!app.settings.alwaysOnTop) return false;
    if (app.settings.obsCaptureMode == 1 && app.settings.obsHideDesktop) return false;
    if (app.dressingRoom && IsWindowVisible(app.dressingRoom) && !IsIconic(app.dressingRoom)) return false;
    if (app.updateWnd && IsWindow(app.updateWnd) && IsWindowVisible(app.updateWnd) && !IsIconic(app.updateWnd)) return false;
    return true;
}

/// Puts the cat back on top of other topmost windows (borderless/fullscreen games that make
/// themselves topmost after launching used to bury the cat, which looked like it "vanished").
void assertTopmost(AppState& app) {
    if (!app.hwnd || !app.isVisible || app.hiddenByFullscreen) return;
    if (!shouldCatBeTopmost(app)) return;
    SetWindowPos(app.hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSENDCHANGING);
}

void setPetVisible(AppState& app, bool visible, bool showHintBalloon = false) {
    app.isVisible = visible;
    if (!visible) app.keySound.silencePurr();
    app.hiddenByFullscreen = false;
    if (app.hwnd && IsWindow(app.hwnd)) {
        ShowWindow(app.hwnd, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
        if (visible) {
            double now = nowSeconds();
            app.lastTickTime = now;
            app.lastRenderTime = now;
            app.nextFrameTime = now;
            app.forceRedraw = true;
            assertTopmost(app);
        }
    }
    ensureTrayIcon(app);
    if (!visible && showHintBalloon) {
        const int lang = app.settings.language;
        showTrayBalloon(app,
            pickLang(lang, L"KuroCat \u5DF2\u9690\u85CF\u5230\u7CFB\u7EDF\u6258\u76D8", L"KuroCat is hidden in the system tray", L"KuroCat скрыт в системном трее"),
            pickLang(lang, L"\u70B9\u51FB\u53F3\u4E0B\u89D2\u6258\u76D8\uFF08\u6216 ^ \u6298\u53E0\u533A\u57DF\uFF09\u4E2D\u7684\u5C0F\u732B\u56FE\u6807\u5373\u53EF\u91CD\u65B0\u663E\u793A\u684C\u5BA0\u3002",
                L"Click the KuroCat tray icon (check ^ hidden icons) to show the pet again.", L"Нажмите на значок KuroCat в трее (загляните в скрытые значки ^), чтобы снова показать питомца."));
    }
}

void demoteTopmostForUpdateDialog(AppState& app) {
    if (app.hwnd && IsWindow(app.hwnd) && (GetWindowLongPtrW(app.hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST)) {
        SetWindowPos(app.hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }
    if (app.dressingRoom && IsWindow(app.dressingRoom) && (GetWindowLongPtrW(app.dressingRoom, GWL_EXSTYLE) & WS_EX_TOPMOST)) {
        SetWindowPos(app.dressingRoom, HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }
}

void restoreTopmostAfterUpdateDialog(AppState& app) {
    if (app.hwnd && IsWindow(app.hwnd) && app.isVisible && !app.hiddenByFullscreen && shouldCatBeTopmost(app)) {
        assertTopmost(app);
    }
    if (app.dressingRoom && IsWindow(app.dressingRoom) && IsWindowVisible(app.dressingRoom)) {
        SetWindowPos(app.dressingRoom, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }
}

/// Full self-repair after Win+L unlock, sleep/resume, display-mode changes (games switching
/// resolution) or a rendering stall: clears stuck keys, re-registers Raw Input, rebuilds the
/// layered-window buffer, restarts the frame timer and re-places the window on a visible monitor
/// WITHOUT overwriting the user's saved position.
void applyOBSMode(AppState& app);
void refreshSettingsWindow(AppState& app);

bool isDragButtonPhysicallyDown(int dragMouseButton) {
    if (dragMouseButton != 1 && dragMouseButton != 2) return false;
    // GetAsyncKeyState queries physical mouse buttons; remap logical button when swapped.
    const bool swapped = GetSystemMetrics(SM_SWAPBUTTON) != 0;
    const int vk = (dragMouseButton == 2)
        ? (swapped ? VK_LBUTTON : VK_RBUTTON)
        : (swapped ? VK_RBUTTON : VK_LBUTTON);
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

bool canKeepDragCapture(const AppState& app, HWND hwnd) {
    if (!app.isDragging || hwnd != app.hwnd) return false;
    if (app.isRecreatingHwnd || app.inContextMenu || !app.isVisible || app.hiddenByFullscreen) return false;
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return false;
    if (!isDragButtonPhysicallyDown(app.dragMouseButton)) return false;
    const HWND fg = GetForegroundWindow();
    if (app.settings.obsCaptureMode == 2) {
        if (fg != hwnd) return false;
    } else if (fg != app.dragStartForeground) {
        return false;
    }
    return true;
}

void applyDragCursorPosition(AppState& app, HWND hwnd) {
    POINT cur = {};
    if (!GetCursorPos(&cur)) return;
    int nx = app.dragStartWinOrigin.x + (cur.x - app.dragStartCursor.x);
    int ny = app.dragStartWinOrigin.y + (cur.y - app.dragStartCursor.y);
    if (nx != app.dragLastWinOrigin.x || ny != app.dragLastWinOrigin.y) {
        float stepDx = (float)(nx - app.dragLastWinOrigin.x);
        float stepDy = (float)(ny - app.dragLastWinOrigin.y);
        app.dragLastWinOrigin = { nx, ny };
        float rad = -app.settings.rotationDeg * (3.14159265f / 180.0f);
        float c = std::cos(rad), s = std::sin(rad);
        float localDx = stepDx * c - stepDy * s;
        float localDy = stepDx * s + stepDy * c;
        app.physics.setDragging(app.settings.enableDragAnimation, app.settings.flipHorizontal ? -localDx : localDx, localDy);
        if (app.settings.obsCaptureMode == 2) {
            setCatClientBounds(app, nx, ny, 0, 0, nullptr, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        } else {
            app.pendingDragMove = true;
            app.pendingDragX = nx;
            app.pendingDragY = ny;
            wakeFrameLoop(app);
        }
    }
}

void finishCatPointerInteraction(AppState& app, HWND hwnd, bool persistPosition, bool releaseCaptureIfHeld) {
    const bool wasDragging = app.isDragging;
    const bool wasResizing = app.activeResizeCorner >= 0;
    const bool wasRotating = app.isRotating;
    const bool didRotateMove = app.rotateMoved;

    if (wasDragging) {
        flushPendingDragMove(app);
    } else {
        app.pendingDragMove = false;
    }
    app.isDragging = false;
    app.dragMouseButton = 0;
    app.pendingDragRecapture = false;
    app.dragStartForeground = nullptr;
    app.dragRecaptureAttempts = 0;
    app.dragRecaptureWindowStart = 0.0;
    app.rButtonDown = false;
    app.activeResizeCorner = -1;
    app.isRotating = false;
    app.rotateMoved = false;
    if (wasDragging) {
        app.physics.setDragging(false);
    }
    if (releaseCaptureIfHeld && hwnd && GetCapture() == hwnd) {
        ReleaseCapture();
    }
    if (persistPosition && hwnd && IsWindow(hwnd) && !IsIconic(hwnd) && !app.obsParkedOffscreen) {
        if (wasDragging || wasResizing) {
            RECT wr = catCanvasRect(hwnd);
            app.settings.posX = wr.left;
            app.settings.posY = wr.top;
            app.settings.saveToRegistry();
            refreshSettingsWindow(app);
        } else if (wasRotating && didRotateMove) {
            app.settings.saveToRegistry();
            refreshSettingsWindow(app);
        }
    }
}

void recoverAfterSystemEvent(AppState& app) {
    if (!app.hwnd || app.isRecreatingHwnd) return;
    double now = nowSeconds();
    app.input.resetAllState();
    app.input.registerRawInput(app.hwnd);
    app.gamepadInput.start(app.hwnd);
    app.input.installKeyboardHook(app.hwnd, true);
    app.input.lastMouseMoveTime = now; // wake the cat up so it visibly greets the user again
    app.destroyBuffer();
    app.ulwFailures = 0;
    app.pendingDragMove = false;
    app.inNativeSizeMove = false;
    finishCatPointerInteraction(app, app.hwnd, false, true);
    app.lastTickTime = now;
    app.nextFrameTime = 0.0;
    app.lastRenderTime = now;
    KillTimer(app.hwnd, TIMER_RENDER);
    SetTimer(app.hwnd, TIMER_RENDER, 16, nullptr);
    if (app.isVisible && !app.hiddenByFullscreen) ShowWindow(app.hwnd, SW_SHOWNOACTIVATE);
    if (app.settings.obsCaptureMode == 1 && app.settings.obsHideDesktop) applyOBSMode(app);
    else applyWindowScaleAndPosition(app, false, false);
    app.forceRedraw = true;
    app.pendingTopmostTime = now + 1.5; // some games re-assert topmost shortly after a mode switch
}

/// Resolve the lowercase-ready UTF-8 executable basename for `pid` (e.g. "cloudmusic.exe").
/// Returns empty string if the process cannot be queried or has exited.
static std::string queryProcessExeBasenameUtf8(DWORD pid) {
    if (pid == 0) return {};
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return {};
    wchar_t pathBuf[MAX_PATH * 2] = {};
    DWORD pathLen = static_cast<DWORD>(sizeof(pathBuf) / sizeof(pathBuf[0]));
    const BOOL ok = QueryFullProcessImageNameW(hProc, 0, pathBuf, &pathLen);
    CloseHandle(hProc);
    if (!ok || pathLen == 0) return {};
    std::wstring full(pathBuf, pathLen);
    const size_t sep = full.find_last_of(L"\\/");
    const std::wstring base = (sep == std::wstring::npos) ? full : full.substr(sep + 1);
    if (base.empty()) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, base.data(), static_cast<int>(base.size()),
                                           nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string utf8(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, base.data(), static_cast<int>(base.size()),
                        utf8.data(), needed, nullptr, nullptr);
    return utf8;
}

/// Headphones signal: an audio session on an unmuted render endpoint has a non-zero peak AND
/// either (a) some app reports Playing to the system media controls (SMTC: music players,
/// browsers), or (b) the session belongs to a listed music player that may not use SMTC
/// (shared/music-players.json). SMTC is not matched to a specific session: while anything
/// reports Playing, any audible session counts. Always excludes KuroCat and system sounds.
static bool isMediaAudiblyPlaying() {
    const bool smtcPlaying = smtcState() == SmtcState::Playing;
    IMMDeviceEnumerator* enumerator = nullptr;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator), (void**)&enumerator);
    bool tempComInit = false;
    if (hr == CO_E_NOTINITIALIZED) {
        HRESULT initHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        if (SUCCEEDED(initHr)) {
            tempComInit = true;
            hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                  __uuidof(IMMDeviceEnumerator), (void**)&enumerator);
        }
    }
    if (FAILED(hr) || !enumerator) {
        if (tempComInit) CoUninitialize();
        return false;
    }

    IMMDeviceCollection* collection = nullptr;
    hr = enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &collection);
    enumerator->Release();
    if (FAILED(hr) || !collection) {
        if (tempComInit) CoUninitialize();
        return false;
    }

    const DWORD ownPid = GetCurrentProcessId();
    UINT devCount = 0;
    collection->GetCount(&devCount);
    bool found = false;

    for (UINT d = 0; d < devCount && !found; ++d) {
        IMMDevice* device = nullptr;
        if (FAILED(collection->Item(d, &device)) || !device) continue;

        // Skip muted or zero-volume output endpoints
        bool epMuted = false;
        float epVolume = 1.0f;
        IAudioEndpointVolume* epVol = nullptr;
        if (SUCCEEDED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&epVol)) && epVol) {
            BOOL muted = FALSE;
            if (SUCCEEDED(epVol->GetMute(&muted)) && muted) epMuted = true;
            float vol = 1.0f;
            if (SUCCEEDED(epVol->GetMasterVolumeLevelScalar(&vol))) epVolume = vol;
            epVol->Release();
        }
        if (epMuted || epVolume <= 0.001f) {
            device->Release();
            continue;
        }

        IAudioSessionManager2* mgr = nullptr;
        if (SUCCEEDED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&mgr)) && mgr) {
            IAudioSessionEnumerator* sessionEnum = nullptr;
            if (SUCCEEDED(mgr->GetSessionEnumerator(&sessionEnum)) && sessionEnum) {
                int count = 0;
                sessionEnum->GetCount(&count);
                for (int i = 0; i < count && !found; ++i) {
                    IAudioSessionControl* ctrl = nullptr;
                    if (FAILED(sessionEnum->GetSession(i, &ctrl)) || !ctrl) continue;
                    AudioSessionState st = AudioSessionStateInactive;
                    if (SUCCEEDED(ctrl->GetState(&st)) && st == AudioSessionStateActive) {
                        bool isMusicSession = false;
                        IAudioSessionControl2* ctrl2 = nullptr;
                        if (SUCCEEDED(ctrl->QueryInterface(__uuidof(IAudioSessionControl2), (void**)&ctrl2)) && ctrl2) {
                            const bool isSys = (ctrl2->IsSystemSoundsSession() == S_OK);
                            DWORD pid = 0;
                            const HRESULT pidHr = ctrl2->GetProcessId(&pid);
                            if (!isSys && SUCCEEDED(pidHr) && pidHr != AUDCLNT_S_NO_SINGLE_PROCESS &&
                                pid != 0 && pid != ownPid) {
                                isMusicSession = smtcPlaying ||
                                                 kuro_music::isFallbackMusicExe(queryProcessExeBasenameUtf8(pid));
                            }
                            ctrl2->Release();
                        }
                        if (isMusicSession) {
                            bool sessionMuted = false;
                            float sessionVolume = 1.0f;
                            ISimpleAudioVolume* sVol = nullptr;
                            if (SUCCEEDED(ctrl->QueryInterface(__uuidof(ISimpleAudioVolume), (void**)&sVol)) && sVol) {
                                BOOL sm = FALSE;
                                if (SUCCEEDED(sVol->GetMute(&sm)) && sm) sessionMuted = true;
                                float sv = 1.0f;
                                if (SUCCEEDED(sVol->GetMasterVolume(&sv))) sessionVolume = sv;
                                sVol->Release();
                            }
                            if (!sessionMuted && sessionVolume > 0.001f) {
                                float sessionPeak = 0.0f;
                                IAudioMeterInformation* sMeter = nullptr;
                                if (SUCCEEDED(ctrl->QueryInterface(__uuidof(IAudioMeterInformation), (void**)&sMeter)) && sMeter) {
                                    if (SUCCEEDED(sMeter->GetPeakValue(&sessionPeak)) && sessionPeak > 0.0001f) {
                                        found = true;
                                    }
                                    sMeter->Release();
                                }
                            }
                        }
                    }
                    ctrl->Release();
                }
                sessionEnum->Release();
            }
            mgr->Release();
        }
        device->Release();
    }
    collection->Release();
    if (tempComInit) CoUninitialize();
    return found;
}

/// The break reminder: a note by the tray icon while the cat lies down for a moment.
void showRestReminder(AppState& app) {
    const int lang = app.settings.language;
    const std::wstring minutes = std::to_wstring((int)app.physics.rest.typingMinutes());
    showTrayBalloon(app,
        pickLang(lang, L"KuroCat：该休息一下啦", L"KuroCat: time for a short break", L"KuroCat: пора немного отдохнуть"),
        pickLang(lang,
            (L"你已经连续打字 " + minutes + L" 分钟，小猫先趴一会儿。起来活动一下吧！").c_str(),
            (L"You have typed for " + minutes + L" minutes without a break. The cat is lying down for a moment - stand up and stretch!").c_str(),
            (L"Вы печатаете уже " + minutes + L" мин подряд. Котик на минутку улёгся — встаньте и разомнитесь!").c_str()));
}

/// Twice per second: watchdog, fullscreen auto-hide, topmost re-assert, and UIPI detection.
void housekeeping(AppState& app) {
    double now = nowSeconds();
    if (now < app.nextHousekeepingTime) return;
    app.nextHousekeepingTime = now + 0.5;
    if (!app.hwnd) return;

    // Read background WASAPI polling result without blocking the UI thread
    bool prevMusic = app.physics.isMusicPlaying;
    app.audioPollingEnabled.store(app.settings.autoHeadphonesOnMusic, std::memory_order_relaxed);
    app.physics.isMusicPlaying = app.settings.autoHeadphonesOnMusic
        ? app.audioSustainedPlaying.load(std::memory_order_relaxed)
        : false;
    if (app.physics.isMusicPlaying != prevMusic) {
        app.forceRedraw = true;
        app.nextFrameTime = std::min(app.nextFrameTime, now);
    }

    // Music workstation in front: headphones and paws tapping along (shared/music-players.json).
    {
        HWND fg = GetForegroundWindow();
        DWORD pid = 0;
        if (fg) GetWindowThreadProcessId(fg, &pid);
        const bool composing = pid != 0 && pid != GetCurrentProcessId()
            && kuro_music::isDawProcess(queryProcessExeBasenameUtf8(pid));
        if (composing != app.physics.isComposing) {
            app.physics.isComposing = composing;
            app.forceRedraw = true;
            app.nextFrameTime = std::min(app.nextFrameTime, now);
        }
    }
    // Fullscreen counts only when the fullscreen window covers the monitor the cat sits on:
    // a game on the other monitor must not put the cat to sleep.
    bool fullscreenCoversSelf = false;
    bool fullscreenFg = isForegroundFullscreen(app.hwnd, &fullscreenCoversSelf);

    bool obsBg = (app.settings.obsCaptureMode == 1 && app.settings.obsHideDesktop);

    // Fullscreen auto-hide (PPT slideshow, fullscreen video, games)
    if (app.isVisible && app.settings.autoHideFullscreen && app.settings.obsCaptureMode == 0) {
        if (fullscreenCoversSelf) {
            if (!app.hiddenByFullscreen) {
                app.hiddenByFullscreen = true;
                app.keySound.silencePurr();
                ShowWindow(app.hwnd, SW_HIDE);
            }
        } else if (app.hiddenByFullscreen) {
            app.hiddenByFullscreen = false;
            ShowWindow(app.hwnd, SW_SHOWNOACTIVATE);
            app.lastTickTime = now;
            app.lastRenderTime = now;
            assertTopmost(app);
        }
    } else if (app.hiddenByFullscreen) {
        app.hiddenByFullscreen = false;
        if (app.isVisible) {
            ShowWindow(app.hwnd, SW_SHOWNOACTIVATE);
            app.lastTickTime = now;
            app.lastRenderTime = now;
            assertTopmost(app);
        }
    }

    const bool effectivelyVisible = app.isVisible && !app.hiddenByFullscreen && !IsIconic(app.hwnd);

    // Rendering stalled for >2s while visible (e.g. the layered window lost its surface): self-heal.
    if (effectivelyVisible && app.lastRenderTime > 0.0 && now - app.lastRenderTime > 2.0) {
        recoverAfterSystemEvent(app);
        return;
    }
    if (effectivelyVisible && !IsWindowVisible(app.hwnd)) ShowWindow(app.hwnd, SW_SHOWNOACTIVATE);

    if (effectivelyVisible && !obsBg && app.settings.alwaysOnTop) {
        if (app.pendingTopmostTime > 0.0 && now >= app.pendingTopmostTime) {
            app.pendingTopmostTime = 0.0;
            assertTopmost(app);
        } else if (fullscreenCoversSelf || hasVisibleWindowAbove(app.hwnd)) {
            assertTopmost(app);
        }
    }

    app.input.recoverKeyboardDelivery(app.hwnd, now, fullscreenFg);

    // Detect admin-level apps (WPS Office/PPT, games, admin terminals) whose keystrokes Windows withholds (UIPI).
    app.foregroundBlocksKeys = false;
    if (!app.isElevated) {
        HWND fg = GetForegroundWindow();
        DWORD pid = 0;
        if (fg) GetWindowThreadProcessId(fg, &pid);
        if (pid && pid != GetCurrentProcessId() && isProcessElevatedOrProtected(pid)) {
            app.foregroundBlocksKeys = true;
            app.lastBlockedForegroundTime = now;
            if (app.blockedForegroundSince <= 0.0) app.blockedForegroundSince = now;
            if (!app.warnedElevatedForeground && (fullscreenFg || (now - app.blockedForegroundSince >= 1.0))) {
                app.warnedElevatedForeground = true;
                showTrayBalloon(app,
                    pickLang(app.settings.language, L"KuroCat 听不到当前窗口的键盘", L"KuroCat can't hear the keyboard in this window", L"KuroCat не слышит клавиатуру в этом окне"),
                    pickLang(app.settings.language,
                        L"当前软件（如 WPS / 游戏）以管理员权限运行，Windows 会拦截它的键盘输入。右键小猫或托盘图标 →「以管理员身份重新启动」即可恢复。",
                        L"This app (e.g. WPS or a game) runs as administrator, so Windows blocks its keyboard input. Right-click the cat or the tray icon → \"Restart as Admin\" to fix it.",
                        L"Это приложение (например, WPS или игра) запущено от имени администратора, и Windows блокирует его ввод. Нажмите ПКМ по коту или значку в трее → «Перезапустить от имени администратора»."));
            }
        } else {
            app.blockedForegroundSince = 0.0;
        }
    }
}

// ---- Statistics window (CMD_OPEN_STATS) ----

static double statsNow() { return static_cast<double>(std::time(nullptr)); }

/// Key presses that produce a character. Modifiers, arrows and function keys are key presses too,
/// but not characters.
static bool keyMakesCharacter(PhysicalKey k) {
    switch (k) {
        case PhysicalKey::K1: case PhysicalKey::K2: case PhysicalKey::K3: case PhysicalKey::K4:
        case PhysicalKey::K5: case PhysicalKey::K6: case PhysicalKey::K7: case PhysicalKey::K8:
        case PhysicalKey::K9: case PhysicalKey::K0: case PhysicalKey::Minus: case PhysicalKey::Equal:
        case PhysicalKey::Q: case PhysicalKey::W: case PhysicalKey::E: case PhysicalKey::R:
        case PhysicalKey::T: case PhysicalKey::Y: case PhysicalKey::U: case PhysicalKey::I:
        case PhysicalKey::O: case PhysicalKey::P: case PhysicalKey::LeftBracket: case PhysicalKey::RightBracket:
        case PhysicalKey::Backslash: case PhysicalKey::A: case PhysicalKey::S: case PhysicalKey::D:
        case PhysicalKey::F: case PhysicalKey::G: case PhysicalKey::H: case PhysicalKey::J:
        case PhysicalKey::K: case PhysicalKey::L: case PhysicalKey::Semicolon: case PhysicalKey::Quote:
        case PhysicalKey::Enter: case PhysicalKey::Z: case PhysicalKey::X: case PhysicalKey::C:
        case PhysicalKey::V: case PhysicalKey::B: case PhysicalKey::N: case PhysicalKey::M:
        case PhysicalKey::Comma: case PhysicalKey::Period: case PhysicalKey::Slash: case PhysicalKey::Space:
        case PhysicalKey::Grave:
            return true;
        default:
            return false;
    }
}

/// Writes the statistics file through a temporary file that then replaces the old one, so a
/// crash or a power cut never leaves a half-written file behind. Does nothing when nothing changed.
static void saveStats(AppState& app) {
    if (!app.stats.dirty() || app.statsPath.empty()) return;
    CreateDirectoryW(SkinLibrary::baseDir().c_str(), nullptr); // already there on every launch but the first
    const std::string json = app.stats.toJson();
    const std::wstring temp = app.statsPath + L".tmp";
    bool ok = false;
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        ok = WriteFile(file, json.data(), static_cast<DWORD>(json.size()), &written, nullptr) && written == json.size();
        CloseHandle(file);
    }
    ok = ok && MoveFileExW(temp.c_str(), app.statsPath.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) DeleteFileW(temp.c_str());
    if (ok) app.stats.setClean();
}

/// Reads the statistics file. A missing or damaged file just starts the counters from zero.
static void loadStats(AppState& app) {
    app.statsPath = SkinLibrary::baseDir() + L"\\stats.json";
    std::string json;
    HANDLE file = CreateFileW(app.statsPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        char buffer[65536];
        for (;;) {
            DWORD got = 0;
            if (!ReadFile(file, buffer, sizeof(buffer), &got, nullptr) || !got) break;
            if (json.size() + got > 16u * 1024u * 1024u) { json.clear(); break; } // far too large: not our file
            json.append(buffer, got);
        }
        CloseHandle(file);
    }
    if (!json.empty()) app.stats.load(json);
}

void quitApp(AppState& app) {
    kuro_stats_window::close(app.statsView);
    saveStats(app);
    app.input.uninstallKeyboardHook();
    // Destroying the overlay runs the normal WM_DESTROY cleanup (tray icon, hotkey...) and quits.
    if (app.hwnd && IsWindow(app.hwnd)) DestroyWindow(app.hwnd);
    else PostQuitMessage(0);
}

void setClickThrough(HWND hwnd, bool transparent) {
    if (g_app && hwnd == g_app->hwnd && g_app->settings.obsCaptureMode == 2) transparent = false;
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    bool isTrans = (ex & WS_EX_TRANSPARENT) != 0;
    if (isTrans != transparent) {
        if (transparent) ex |= WS_EX_TRANSPARENT;
        else ex &= ~WS_EX_TRANSPARENT;
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex);
    }
}

void tickAndRender(AppState& app);
void allowDropsWhenElevated(HWND hwnd);
void refreshSettingsWindow(AppState& app);

HWND createCatWindow(AppState& app, int x, int y) {
    if (app.settings.obsCaptureMode != 1) app.settings.obsHideDesktop = false;
    int w = (int)std::round(CatPhysics::CanvasWidth * app.settings.scale);
    int h = (int)std::round(CatPhysics::CanvasHeight * app.settings.scale);
    DWORD ex = catWindowExStyle(app);
    RECT outer = catOuterRect(nullptr, app.settings.obsCaptureMode, ex, w, h);
    return CreateWindowExW(ex, OVERLAY_CLASS, L"KuroCat", catWindowStyle(app.settings.obsCaptureMode),
        x + outer.left, y + outer.top, outer.right - outer.left, outer.bottom - outer.top,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
}

bool recreateCatWindow(AppState& app) {
    HWND old = app.hwnd;
    const int oldMode = (GetWindowLongPtrW(old, GWL_STYLE) & WS_CAPTION) ? 2
        : ((GetWindowLongPtrW(old, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) ? 0 : 1);
    RECT bounds = catCanvasRect(old);
    int x = bounds.left, y = bounds.top;
    // Hidden transparent capture geometry must never become the live window's position.
    if (app.settings.obsCaptureMode == 2) {
        x = app.settings.posX; y = app.settings.posY;
        if (x == -99999 || y == -99999)
            computeDefaultOrigin(app.bufW, app.bufH, x, y);
    }
    // Persist the actual client origin when leaving a native caption drag.
    if (oldMode == 2) {
        app.settings.posX = bounds.left;
        app.settings.posY = bounds.top;
    }
    app.isRecreatingHwnd = true;
    HWND replacement = createCatWindow(app, x, y);
    if (!replacement) {
        app.isRecreatingHwnd = false;
        app.settings.obsCaptureMode = oldMode;
        app.settings.saveToRegistry();
        return false; // Keep the old, still live HWND if allocation fails.
    }
    KillTimer(old, TIMER_RENDER);
    KillTimer(old, TIMER_CHANGELOG);
    if (app.sessionNotifyRegistered) WTSUnRegisterSessionNotification(old);
    app.sessionNotifyRegistered = false;
    app.input.resetAllState();
    app.isDragging = false;
    app.pendingDragMove = false;
    app.inNativeSizeMove = false;
    app.applyingBounds = false;
    app.dragMouseButton = 0;
    app.pendingDragRecapture = false;
    app.handlingDpiChange = false;
    app.dragStartForeground = nullptr;
    app.dragRecaptureAttempts = 0;
    app.dragRecaptureWindowStart = 0.0;
    app.dragLastWinOrigin = {};
    app.activeResizeCorner = -1;
    app.isRotating = app.rotateMoved = app.rButtonDown = false;
    if (GetCapture() == old) ReleaseCapture();
    app.pendingMenuAfterAlt = false;
    app.pendingMenuAltUpTime = 0;
    app.pendingMenuPt = {};
    app.resizeAnchorScreenPt = {};
    app.rButtonDownCursor = {};
    app.dragStartCursor = {};
    app.dragStartWinOrigin = {};
    app.inContextMenu = false;
    app.hasLastHover = false;
    app.physics.setDragging(false);
    app.hiddenByFullscreen = false;
    DragAcceptFiles(old, FALSE);
    DestroyWindow(old); // WM_DESTROY must not tear down process-wide resources.
    app.hwnd = replacement;
    app.isRecreatingHwnd = false;
    app.obsParkedOffscreen = false;
    DragAcceptFiles(replacement, TRUE);
    allowDropsWhenElevated(replacement);
    app.input.registerRawInput(replacement);
    app.gamepadInput.start(replacement);
    app.input.installKeyboardHook(replacement, true);
    app.sessionNotifyRegistered = WTSRegisterSessionNotification(replacement, NOTIFY_FOR_THIS_SESSION) != FALSE;
    applyWindowScaleAndPosition(app, false, false);
    app.destroyBuffer();
    app.forceRedraw = true;
    app.nextFrameTime = 0;
    app.lastTickTime = nowSeconds();
    const bool wasVisible = app.isVisible;
    app.isVisible = true;
    tickAndRender(app); // Populate the opaque DIB before exposing the fresh HWND.
    app.isVisible = wasVisible;
    if (app.isVisible)
        ShowWindow(replacement, app.settings.obsCaptureMode == 2 ? SW_SHOW : SW_SHOWNOACTIVATE);
    SetTimer(replacement, TIMER_RENDER, 16, nullptr);
    SetTimer(replacement, TIMER_STATS_SAVE, 20000, nullptr);
    if (app.changelogPending) SetTimer(replacement, TIMER_CHANGELOG, 1200, nullptr);
    return true;
}

void applyOBSMode(AppState& app) {
    if (!app.hwnd || app.isRecreatingHwnd) return;
    bool isWindowMode = (GetWindowLongPtrW(app.hwnd, GWL_STYLE) & WS_CAPTION) != 0;
    if (isWindowMode != (app.settings.obsCaptureMode == 2)) {
        if (!recreateCatWindow(app)) return;
    } else if (app.settings.obsCaptureMode != 2) {
        LONG_PTR ex = GetWindowLongPtrW(app.hwnd, GWL_EXSTYLE);
        if (app.settings.obsCaptureMode == 0) ex |= WS_EX_TOOLWINDOW;
        else ex &= ~WS_EX_TOOLWINDOW;
        SetWindowLongPtrW(app.hwnd, GWL_EXSTYLE, ex);
        SetWindowPos(app.hwnd, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    if (app.settings.obsCaptureMode != 1) app.settings.obsHideDesktop = false;
    if (app.settings.obsCaptureMode > 0 && app.hiddenByFullscreen) {
        app.hiddenByFullscreen = false;
        if (app.isVisible) ShowWindow(app.hwnd, app.settings.obsCaptureMode == 2 ? SW_SHOW : SW_SHOWNOACTIVATE);
    }
    if (app.settings.obsCaptureMode == 1 && app.settings.obsHideDesktop) {
        app.settings.isEditMode = false;
        finishCatPointerInteraction(app, app.hwnd, true, true);
        // Remember where the cat was on screen before parking the window past the edge.
        if (!app.obsParkedOffscreen) {
            RECT cur = catCanvasRect(app.hwnd);
            if (isRectVisibleOnAnyMonitor(cur, 40)) {
                app.settings.posX = cur.left;
                app.settings.posY = cur.top;
            }
        }
        int offX = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN) - 1;
        int offY = GetSystemMetrics(SM_YVIRTUALSCREEN) + GetSystemMetrics(SM_CYVIRTUALSCREEN) - 1;
        SetWindowPos(app.hwnd, HWND_BOTTOM, offX, offY, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
        setClickThrough(app.hwnd, true);
        app.obsParkedOffscreen = true;
    } else {
        applyWindowScaleAndPosition(app, false);
        app.obsParkedOffscreen = false;
    }
    app.forceRedraw = true;
    app.settings.saveToRegistry();
}

// MARK: - Skins (built-in coats + imported .kurocat files)

const SkinSpec& activeSkin(const AppState& app) {
    if (!app.settings.customSkin.empty())
        if (const SkinSpec* s = app.skins.find(app.settings.customSkin)) return *s;
    return builtInSkin(app.settings.coatTheme);
}

/// Starts the skin-swap animation right after the skin or eye colour changed outside the frame
/// loop (menu, settings, dressing room) and wakes the loop so a sleeping cat shows the swap.
void syncSkinSwapNow(AppState& app) {
    double now = nowSeconds();
    if (app.physics.skinSwap.update(activeSkin(app), 0.0f, app.settings.skinSwapAnimation,
                                    static_cast<int>(app.settings.eyeTheme), app.settings.overrideSkinIris)) {
        app.physics.wakeForSkinSwap(now);
        app.lastTickTime = now;
    }
    app.forceRedraw = true;
    wakeFrameLoop(app);
}

const KeyboardSkinSpec& builtInKeyboardSkin(KeyboardTheme theme) {
    static const KeyboardSkinSpec themes[3] = {
        KeyboardSkinSpec::builtInTheme(0),
        KeyboardSkinSpec::builtInTheme(1),
        KeyboardSkinSpec::builtInTheme(2)
    };
    int i = std::clamp((int)theme, 0, 2);
    return themes[i];
}

const KeyboardSkinSpec& activeKeyboardSkin(const AppState& app) {
    if (!app.settings.customKeyboard.empty())
        if (const KeyboardSkinSpec* k = app.kbLibrary.find(app.settings.customKeyboard)) return *k;
    return builtInKeyboardSkin(app.settings.keyboardTheme);
}

void allowDropsWhenElevated(HWND hwnd) {
    // An elevated KuroCat would otherwise never see files dragged from the (non-elevated) Explorer.
    ChangeWindowMessageFilterEx(hwnd, WM_DROPFILES, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(hwnd, WM_COPYDATA, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(hwnd, 0x0049 /* WM_COPYGLOBALDATA */, MSGFLT_ALLOW, nullptr);
}

void setDressingStatus(AppState& app, const std::wstring& text, int kind) {
    app.dressingStatusText = text;
    app.dressingStatusKind = kind;
    if (app.dressingRoom) InvalidateRect(app.dressingRoom, nullptr, FALSE);
}

void refreshSettingsWindow(AppState& app);

void refreshDressingRoom(AppState& app) {
    if (app.dressingRoom) InvalidateRect(app.dressingRoom, nullptr, FALSE);
    refreshSettingsWindow(app);
}

// Imports one file; on success switches to it. Errors are shown in the UI language.
bool importSkinFile(AppState& app, const std::wstring& path) {
    std::string id, error;
    std::wstring base = path.substr(path.find_last_of(L"\\/") == std::wstring::npos ? 0 : path.find_last_of(L"\\/") + 1);
    if (!app.skins.importFile(path, id, error)) {
        // With 换装间 open the red status line explains it in place; a dialog is only for drops onto the cat.
        if (app.dressingRoom) {
            const std::wstring err = utf8ToWide(error);
            setDressingStatus(app, pickLang(app.settings.language,
                L"没能导入「" + base + L"」：" + err,
                L"Couldn't import \"" + base + L"\": " + err,
                L"Не удалось импортировать «" + base + L"»: " + err), 2);
        } else {
            const std::wstring err = utf8ToWide(error);
            std::wstring msg = pickLang(app.settings.language, L"「" + base + L"」：" + err, L"\"" + base + L"\": " + err, L"«" + base + L"»: " + err);
            MessageBoxW(app.menuOwnerHwnd, msg.c_str(), pickLang(app.settings.language, L"无法导入这个皮肤", L"Couldn't Import This Skin", L"Не удалось импортировать скин"), MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
        }
        return false;
    }
    app.settings.overrideSkinIris = false;
    app.settings.customSkin = id;
    app.settings.saveToRegistry();
    syncSkinSwapNow(app);
    const SkinSpec* s = app.skins.find(id);
    const int lang = app.settings.language;
    const std::wstring skinName = s ? utf8ToWide(s->name) : std::wstring(pickLang(lang, L"新皮肤", L"new skin", L"новый скин"));
    std::wstring msg = pickLang(lang, L"✓ 已换上「" + skinName + L"」", L"✓ Now wearing \"" + skinName + L"\"", L"✓ Надет скин «" + skinName + L"»");
    if (s && !s->author.empty()) {
        const std::wstring author = utf8ToWide(s->author);
        msg += pickLang(lang, L"（作者：" + author + L"）", L" (by " + author + L")", L" (автор: " + author + L")");
    }
    if (s) {
        int dup = 0;
        for (const auto& item : app.skins.skins) if (item.name == s->name) ++dup;
        if (dup > 1) msg += pickLang(lang, L" · 存在同名皮肤，已附加短编号区分", L" · A skin with the same name exists, so a short ID was added", L" · Скин с таким именем уже есть, добавлен короткий номер");
    }
    setDressingStatus(app, msg, 1);
    if (!app.dressingRoom) showTrayBalloon(app, pickLang(lang, L"KuroCat 换装间", L"KuroCat Dressing Room", L"Гардероб KuroCat"), msg.c_str());
    return true;
}

bool importKeyboardSkinFile(AppState& app, const std::wstring& path) {
    std::string id, error;
    size_t slash = path.find_last_of(L"\\/");
    std::wstring base = path.substr(slash == std::wstring::npos ? 0 : slash + 1);
    if (!app.kbLibrary.importFile(path, id, error)) {
        if (app.dressingRoom) {
            const std::wstring err = utf8ToWide(error);
            setDressingStatus(app, pickLang(app.settings.language,
                L"没能导入键盘皮肤「" + base + L"」：" + err,
                L"Couldn't import keyboard skin \"" + base + L"\": " + err,
                L"Не удалось импортировать скин клавиатуры «" + base + L"»: " + err), 2);
        } else {
            const std::wstring err = utf8ToWide(error);
            std::wstring msg = pickLang(app.settings.language, L"「" + base + L"」：" + err, L"\"" + base + L"\": " + err, L"«" + base + L"»: " + err);
            MessageBoxW(app.menuOwnerHwnd, msg.c_str(),
                        pickLang(app.settings.language, L"无法导入这个键盘皮肤", L"Failed to Import Keyboard Skin", L"Не удалось импортировать скин клавиатуры"),
                        MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
        }
        return false;
    }
    app.settings.customKeyboard = id;
    app.settings.saveToRegistry();
    const KeyboardSkinSpec* kb = app.kbLibrary.find(id);
    const int lang = app.settings.language;
    const std::wstring kbName = kb ? utf8ToWide(kb->name) : std::wstring(pickLang(lang, L"新键盘", L"new keyboard", L"новая клавиатура"));
    std::wstring msg = pickLang(lang, L"✓ 已换上键盘皮肤「" + kbName + L"」", L"✓ Now using keyboard skin \"" + kbName + L"\"", L"✓ Установлен скин клавиатуры «" + kbName + L"»");
    if (kb && !kb->author.empty()) {
        const std::wstring author = utf8ToWide(kb->author);
        msg += pickLang(lang, L"（作者：" + author + L"）", L" (by " + author + L")", L" (автор: " + author + L")");
    }
    setDressingStatus(app, msg, 1);
    if (!app.dressingRoom) showTrayBalloon(app, pickLang(lang, L"KuroCat 键盘皮肤", L"KuroCat Keyboard Skin", L"Скин клавиатуры KuroCat"), msg.c_str());
    return true;
}

bool hasExtensionIgnoreCase(const std::wstring& path, const wchar_t* targetExt) {
    size_t slash = path.find_last_of(L"\\/");
    size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash)) return false;
    return _wcsicmp(path.c_str() + dot + 1, targetExt) == 0;
}

void importPluginFile(AppState& app, const std::wstring& path) {
    std::string idOut, err;
    if (!app.plugins.importFileWide(path, idOut, err, true)) {
        MessageBoxW(app.hwnd, utf8ToWide(err).c_str(),
                    pickLang(app.settings.language, L"导入插件失败", L"Plugin Import Failed", L"Ошибка импорта плагина"),
                    MB_OK | MB_ICONWARNING);
        return;
    }
    app.pluginRuntime.syncWithLibrary(app.plugins);
    app.forceRedraw = true;
    const auto* inst = app.plugins.find(idOut);
    std::wstring pname = inst ? utf8ToWide(inst->spec.manifest.localizedName(app.settings.language)) : utf8ToWide(idOut);
    if (!kuro_plugin::PluginRuntime::isNativelySupported(idOut)) {
        std::wstring note = pname + L"\n\n" + pickLang(app.settings.language,
            L"已保存至本地插件库。Windows 端原生加速官方插件；自定义 HTML 浮层目前在 macOS 上完整运行。",
            L"Saved to your local plugins folder. Windows natively runs official plugins; custom HTML overlays currently run on macOS.",
            L"Сохранено в локальной папке плагинов. Windows нативно запускает официальные плагины; пользовательские HTML-оверлеи сейчас доступны на macOS.");
        MessageBoxW(app.hwnd, note.c_str(),
                    pickLang(app.settings.language, L"KuroCat 插件", L"KuroCat Plugins", L"Плагины KuroCat"),
                    MB_OK | MB_ICONINFORMATION);
    }
}

void choosePluginFile(AppState& app) {
    typedef BOOL (WINAPI *GetOpenFileNameFn)(LPOPENFILENAMEW);
    HMODULE dlg = LoadLibraryW(L"comdlg32.dll");
    auto getOpen = dlg ? (GetOpenFileNameFn)(void*)GetProcAddress(dlg, "GetOpenFileNameW") : nullptr;
    if (!getOpen) {
        if (dlg) FreeLibrary(dlg);
        return;
    }
    wchar_t file[MAX_PATH * 4] = {0};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = app.hwnd;
    ofn.lpstrFilter = pickLang(app.settings.language,
        L"KuroCat 插件 (*.kuroplugin)\0*.kuroplugin\0所有文件 (*.*)\0*.*\0",
        L"KuroCat Plugin (*.kuroplugin)\0*.kuroplugin\0All Files (*.*)\0*.*\0",
        L"Плагин KuroCat (*.kuroplugin)\0*.kuroplugin\0Все файлы (*.*)\0*.*\0");
    ofn.lpstrFile = file;
    ofn.nMaxFile = (DWORD)(sizeof(file) / sizeof(file[0]));
    ofn.lpstrTitle = pickLang(app.settings.language, L"选择 .kuroplugin 插件文件", L"Choose a .kuroplugin File", L"Выберите файл плагина .kuroplugin");
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;
    BOOL ok = getOpen(&ofn);
    FreeLibrary(dlg);
    if (ok) importPluginFile(app, file);
}

std::string queryForegroundProcessNameWin() {
    HWND fg = GetForegroundWindow();
    if (!fg) return {};
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (!pid || pid == GetCurrentProcessId()) return {};
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return {};
    wchar_t path[MAX_PATH] = {0};
    DWORD len = MAX_PATH;
    std::string out;
    if (QueryFullProcessImageNameW(hProc, 0, path, &len) && len > 0) {
        std::wstring ws(path, len);
        size_t sep = ws.find_last_of(L"\\/");
        if (sep != std::wstring::npos) ws = ws.substr(sep + 1);
        if (ws.size() > 4 && _wcsicmp(ws.c_str() + ws.size() - 4, L".exe") == 0) ws.resize(ws.size() - 4);
        out = wideToUtf8(ws);
    }
    CloseHandle(hProc);
    return out;
}

void importDroppedFiles(AppState& app, HDROP drop) {
    UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
    std::vector<std::wstring> files;
    for (UINT i = 0; i < count && i < 16; ++i) {
        UINT len = DragQueryFileW(drop, i, nullptr, 0);
        std::wstring f(len + 1, L'\0');
        DragQueryFileW(drop, i, &f[0], len + 1);
        f.resize(len);
        files.push_back(f);
    }
    DragFinish(drop);
    for (const auto& f : files) {
        if (hasExtensionIgnoreCase(f, L"kuroplugin")) {
            importPluginFile(app, f);
        } else if (KeyboardSkinLibrary::looksLikeKeyboardFile(f)) {
            importKeyboardSkinFile(app, f);
        } else if (hasExtensionIgnoreCase(f, L"kurocat")) {
            importSkinFile(app, f);
        }
    }
}

void chooseSkinFile(AppState& app) {
    // comdlg32 is loaded on demand so the build keeps its existing link libraries.
    typedef BOOL (WINAPI *GetOpenFileNameFn)(LPOPENFILENAMEW);
    HMODULE dlg = LoadLibraryW(L"comdlg32.dll");
    auto getOpen = dlg ? (GetOpenFileNameFn)(void*)GetProcAddress(dlg, "GetOpenFileNameW") : nullptr;
    if (!getOpen) {
        if (dlg) FreeLibrary(dlg);
        MessageBoxW(app.dressingRoom,
                    pickLang(app.settings.language, L"无法打开文件选择框，请直接把 .kurocat 文件拖进来。", L"Unable to open the file dialog. Please drag a .kurocat file in here.", L"Не удалось открыть окно выбора файла. Перетащите файл .kurocat сюда."),
                    pickLang(app.settings.language, L"KuroCat 换装间", L"KuroCat Dressing Room", L"Гардероб KuroCat"), MB_OK | MB_ICONWARNING);
        return;
    }
    wchar_t file[MAX_PATH * 4] = {0};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = app.dressingRoom;
    ofn.lpstrFilter = pickLang(app.settings.language,
        L"KuroCat 皮肤 (*.kurocat)\0*.kurocat\0所有文件 (*.*)\0*.*\0",
        L"KuroCat Skin (*.kurocat)\0*.kurocat\0All Files (*.*)\0*.*\0",
        L"Скин KuroCat (*.kurocat)\0*.kurocat\0Все файлы (*.*)\0*.*\0");
    ofn.lpstrFile = file;
    ofn.nMaxFile = (DWORD)(sizeof(file) / sizeof(file[0]));
    ofn.lpstrTitle = pickLang(app.settings.language, L"选择 .kurocat 皮肤文件", L"Choose a .kurocat Skin File", L"Выберите файл скина .kurocat");
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;
    BOOL ok = getOpen(&ofn);
    FreeLibrary(dlg);
    if (ok) {
        if (KeyboardSkinLibrary::looksLikeKeyboardFile(file)) importKeyboardSkinFile(app, file);
        else importSkinFile(app, file);
    }
}

void chooseKeyboardSkinFile(AppState& app) {
    typedef BOOL (WINAPI *GetOpenFileNameFn)(LPOPENFILENAMEW);
    HMODULE dlg = LoadLibraryW(L"comdlg32.dll");
    auto getOpen = dlg ? (GetOpenFileNameFn)(void*)GetProcAddress(dlg, "GetOpenFileNameW") : nullptr;
    if (!getOpen) {
        if (dlg) FreeLibrary(dlg);
        MessageBoxW(app.menuOwnerHwnd,
                    pickLang(app.settings.language, L"无法打开文件选择框，请直接把 .kurokb / .json 文件拖到小猫身上。",
                                            L"Unable to open file dialog. Please drag a .kurokb or .json file onto the cat.", L"Не удалось открыть окно выбора файла. Перетащите файл .kurokb или .json прямо на кота."),
                    L"KuroCat", MB_OK | MB_ICONWARNING | MB_TOPMOST);
        return;
    }
    wchar_t file[MAX_PATH * 4] = {0};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = app.menuOwnerHwnd;
    ofn.lpstrFilter = pickLang(app.settings.language,
        L"KuroCat \u952E\u76D8\u76AE\u80A4 (*.kurokb;*.json)\0*.kurokb;*.json\0\u6240\u6709\u6587\u4EF6 (*.*)\0*.*\0",
        L"KuroCat Keyboard Skin (*.kurokb;*.json)\0*.kurokb;*.json\0All Files (*.*)\0*.*\0",
        L"Скин клавиатуры KuroCat (*.kurokb;*.json)\0*.kurokb;*.json\0Все файлы (*.*)\0*.*\0");
    ofn.lpstrFile = file;
    ofn.nMaxFile = (DWORD)(sizeof(file) / sizeof(file[0]));
    ofn.lpstrTitle = pickLang(app.settings.language, L"\u9009\u62E9\u952E\u76D8\u76AE\u80A4\u6587\u4EF6 (.kurokb / .json)", L"Choose Keyboard Skin (.kurokb / .json)", L"Выберите скин клавиатуры (.kurokb / .json)");
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_EXPLORER;
    BOOL ok = getOpen(&ofn);
    FreeLibrary(dlg);
    if (ok) importKeyboardSkinFile(app, file);
}

// MARK: 「换装间」 window — GDI+ painted: live preview of the worn skin, dashed drop zone, pill button.
// Layout in 96-dpi design units, scaled by AppState::dressingScale.
namespace dressing {
constexpr float W = 444, H = 472;
const Gdiplus::RectF previewRect(22, 22, 150, 134);
const Gdiplus::RectF dropRect(22, 172, 400, 150);
const Gdiplus::RectF buttonRect(147, 338, 150, 40);

Gdiplus::FontFamily* family() {
    static Gdiplus::FontFamily* fam = nullptr;
    if (!fam) {
        for (const wchar_t* name : {L"Microsoft YaHei UI", L"Microsoft YaHei", L"Segoe UI"}) {
            auto* f = new Gdiplus::FontFamily(name);
            if (f->GetLastStatus() == Gdiplus::Ok) { fam = f; break; }
            delete f;
        }
        if (!fam) fam = Gdiplus::FontFamily::GenericSansSerif()->Clone();
    }
    return fam;
}
void roundRect(Gdiplus::GraphicsPath& p, const Gdiplus::RectF& r, float rad) {
    float d = rad * 2;
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.X + r.Width - d, r.Y, d, d, 270, 90);
    p.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0, 90);
    p.AddArc(r.X, r.Y + r.Height - d, d, d, 90, 90);
    p.CloseFigure();
}
void text(Gdiplus::Graphics& g, const std::wstring& s, float size, int style, Gdiplus::Color c, const Gdiplus::RectF& box,
          Gdiplus::StringAlignment align = Gdiplus::StringAlignmentNear, bool ellipsis = false) {
    Gdiplus::Font font(family(), size, style, Gdiplus::UnitPixel);
    Gdiplus::SolidBrush brush(c);
    Gdiplus::StringFormat fmt;
    fmt.SetAlignment(align);
    if (ellipsis) { fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter); fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap); }
    g.DrawString(s.c_str(), (INT)s.size(), &font, box, &fmt, &brush);
}
void paw(Gdiplus::Graphics& g, float cx, float cy, Gdiplus::Color c) {
    Gdiplus::SolidBrush b(c);
    g.FillEllipse(&b, cx - 9.5f, cy + 6 - 7.8f, 19.0f, 15.6f);
    const float toes[4][2] = {{-10.5f, -5.5f}, {-3.8f, -11.5f}, {3.8f, -11.5f}, {10.5f, -5.5f}};
    for (const auto& t : toes) g.FillEllipse(&b, cx + t[0] - 3.7f, cy + t[1] - 4.4f, 7.4f, 8.8f);
}

void paint(AppState& app, HWND hwnd, HDC hdc) {
    using namespace Gdiplus;
    RECT rc; GetClientRect(hwnd, &rc);
    int cw = std::max(1, (int)rc.right), ch = std::max(1, (int)rc.bottom);
    Bitmap back(cw, ch, PixelFormat32bppPARGB);
    Graphics g(&back);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.Clear(Color(255, 251, 247, 240));
    g.ScaleTransform(app.dressingScale, app.dressingScale);

    // Live preview of the skin being worn
    GraphicsPath card; roundRect(card, previewRect, 18);
    SolidBrush cardBrush(Color(255, 243, 233, 220));
    g.FillPath(&cardBrush, &card);
    {
        GraphicsState st = g.Save();
        g.SetClip(&card, CombineModeIntersect);
        g.TranslateTransform(previewRect.X, previewRect.Y);
        g.ScaleTransform(previewRect.Width / 290.0f, previewRect.Height / 260.0f);
        g.TranslateTransform(-40.0f, -36.0f);
        static CatPhysics pose;   // a calm sitting pose
        pose.time = 0.7f;
        CatSettings settings = app.settings;
        settings.showKeyLegends = false;
        settings.isEditMode = false;
        settings.flipHorizontal = false;
        settings.rotationDeg = 0.0f;
        CatRenderer::draw(g, pose, settings, activeSkin(app), activeKeyboardSkin(app));
        g.Restore(st);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    }

    const SkinSpec& skin = activeSkin(app);
    const Color ink(255, 59, 47, 42), brown(255, 90, 74, 64), muted(255, 168, 153, 141), orange(255, 232, 150, 78);
    const int lang = app.settings.language;
    text(g, pickLang(lang, L"换装间", L"Dressing Room", L"Гардероб"), 21, FontStyleBold, ink, RectF(190, 22, 240, 30));
    text(g, pickLang(lang, L"正在穿", L"Now wearing", L"Сейчас надет"), 11.5f, FontStyleRegular, muted, RectF(191, 58, 230, 18));
    text(g, localizedSkinName(lang, skin), 15, FontStyleBold, brown, RectF(190, 74, 236, 22), StringAlignmentNear, true);
    if (!skin.author.empty()) {
        const std::wstring author = utf8ToWide(skin.author);
        text(g, pickLang(lang, L"作者 " + author, L"by " + author, L"автор: " + author), 11.5f, FontStyleRegular, muted, RectF(191, 97, 232, 18), StringAlignmentNear, true);
    }
    text(g, pickLang(lang, L"导入皮肤工坊做好的 .kurocat 文件，\n小猫会立刻换上新毛色。",
                     L"Import a .kurocat file made in the Skin Workshop\nand the cat will wear its new coat right away.",
                     L"Импортируйте файл .kurocat из мастерской скинов —\nкот сразу сменит окрас."), 11.5f, FontStyleRegular, muted, RectF(191, 120, 236, 40));

    // Drop zone
    GraphicsPath zone; roundRect(zone, dropRect, 16);
    SolidBrush zoneBrush(Color(255, 255, 253, 249));
    g.FillPath(&zoneBrush, &zone);
    Pen dash(Color(255, 227, 195, 160), 2.0f);
    REAL pattern[2] = {3.5f, 2.5f};
    dash.SetDashPattern(pattern, 2);
    g.DrawPath(&dash, &zone);
    float cx = dropRect.X + dropRect.Width / 2, cy = dropRect.Y + dropRect.Height / 2;
    paw(g, cx, cy - 26, Color(230, 232, 150, 78));
    text(g, pickLang(lang, L"把 .kurocat 皮肤拖到这里", L"Drop a .kurocat skin here", L"Перетащите сюда скин .kurocat"), 15, FontStyleBold, brown, RectF(dropRect.X, cy + 2, dropRect.Width, 24), StringAlignmentCenter);
    text(g, pickLang(lang, L"也可以直接拖到桌面上的小猫身上 · 点这里选择文件", L"You can also drop it right on the cat · Click here to choose a file", L"Можно бросить прямо на кота · Нажмите, чтобы выбрать файл"), 11.5f, FontStyleRegular, Color(255, 160, 143, 130),
         RectF(dropRect.X, cy + 28, dropRect.Width, 20), StringAlignmentCenter);

    // Status + footer
    Color statusColor = app.dressingStatusKind == 1 ? Color(255, 62, 142, 90)
                      : app.dressingStatusKind == 2 ? Color(255, 194, 73, 59) : Color(255, 138, 123, 112);
    text(g, app.dressingStatusText, 12.5f, app.dressingStatusKind ? FontStyleBold : FontStyleRegular, statusColor,
         RectF(22, 390, 400, 42), StringAlignmentCenter);
    text(g, pickLang(lang,
             std::wstring(L"皮肤独立保存在 ") + SkinLibrary::dir() + L"（软件更新会自动保留）  ·  右键小猫 → 猫咪皮肤 可切换或备份",
             std::wstring(L"Skins are stored separately in ") + SkinLibrary::dir() + L" (kept across app updates)  ·  Right-click the cat → Cat Skin to switch or back up",
             std::wstring(L"Скины хранятся отдельно в ") + SkinLibrary::dir() + L" (сохраняются при обновлении)  ·  ПКМ по коту → «Скин кота», чтобы сменить или сделать копию").c_str(),
         10.0f, FontStyleRegular, Color(255, 179, 166, 155), RectF(18, 434, 408, 34), StringAlignmentCenter);
    (void)orange;

    Graphics screen(hdc);
    screen.DrawImage(&back, 0, 0, cw, ch);
}

void paintButton(AppState& app, const DRAWITEMSTRUCT* di) {
    using namespace Gdiplus;
    int w = di->rcItem.right - di->rcItem.left, h = di->rcItem.bottom - di->rcItem.top;
    Bitmap back(std::max(1, w), std::max(1, h), PixelFormat32bppPARGB);
    Graphics g(&back);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.Clear(Color(255, 251, 247, 240));
    float k = app.dressingScale;
    bool pressed = (di->itemState & ODS_SELECTED) != 0;
    GraphicsPath pill; roundRect(pill, RectF(1, 1, w - 2.0f, h - 2.0f), (h - 2.0f) / 2);
    SolidBrush fill(pressed ? Color(255, 215, 132, 62) : Color(255, 232, 150, 78));
    g.FillPath(&fill, &pill);
    Font font(family(), 14.5f * k, FontStyleBold, UnitPixel);
    SolidBrush white(Color(255, 255, 255, 255));
    StringFormat fmt; fmt.SetAlignment(StringAlignmentCenter); fmt.SetLineAlignment(StringAlignmentCenter);
    g.DrawString(pickLang(app.settings.language, L"选择文件…", L"Choose File…", L"Выбрать файл…"), -1, &font, RectF(0, 0, (REAL)w, (REAL)h), &fmt, &white);
    if (di->itemState & ODS_FOCUS) {
        Pen ring(Color(120, 232, 150, 78), 2.0f);
        g.DrawPath(&ring, &pill);
    }
    Graphics screen(di->hDC);
    screen.DrawImage(&back, di->rcItem.left, di->rcItem.top, w, h);
}

bool inDrop(AppState& app, LPARAM lParam) {
    float x = (short)LOWORD(lParam) / app.dressingScale, y = (short)HIWORD(lParam) / app.dressingScale;
    return x >= dropRect.X && x <= dropRect.X + dropRect.Width && y >= dropRect.Y && y <= dropRect.Y + dropRect.Height;
}
} // namespace dressing

LRESULT CALLBACK dressingRoomProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AppState* app = g_app;
    switch (msg) {
        case WM_DROPFILES:
            if (app) importDroppedFiles(*app, (HDROP)wParam);
            else DragFinish((HDROP)wParam);
            return 0;
        case WM_COMMAND:
            if (LOWORD(wParam) == IDC_DRESSING_CHOOSE && app) chooseSkinFile(*app);
            return 0;
        case WM_DRAWITEM:
            if (app && wParam == IDC_DRESSING_CHOOSE) { dressing::paintButton(*app, (const DRAWITEMSTRUCT*)lParam); return TRUE; }
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            if (app) dressing::paint(*app, hwnd, hdc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_SETCURSOR:
            if (app && LOWORD(lParam) == HTCLIENT) {
                POINT pt; GetCursorPos(&pt); ScreenToClient(hwnd, &pt);
                if (dressing::inDrop(*app, MAKELPARAM(pt.x, pt.y))) { SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE; }
            }
            break;
        case WM_LBUTTONUP:
            if (app && dressing::inDrop(*app, lParam)) chooseSkinFile(*app);
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            if (app && app->dressingRoom == hwnd) app->dressingRoom = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void showDressingRoom(AppState& app) {
    if (app.dressingRoom) { refreshDressingRoom(app); ShowWindow(app.dressingRoom, SW_SHOWNORMAL); SetForegroundWindow(app.dressingRoom); return; }
    HINSTANCE inst = GetModuleHandleW(nullptr);
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = dressingRoomProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;   // fully painted in WM_PAINT
        wc.lpszClassName = DRESSING_ROOM_CLASS;
        registered = RegisterClassExW(&wc) != 0;
    }
    HDC screen = GetDC(nullptr);
    float dpiScale = GetDeviceCaps(screen, LOGPIXELSY) / 96.0f;
    ReleaseDC(nullptr, screen);
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, exStyle = WS_EX_TOPMOST | WS_EX_ACCEPTFILES;
    RECT frameRc = { 0, 0, 0, 0 };
    AdjustWindowRectEx(&frameRc, style, FALSE, exStyle);
    int frameW = frameRc.right - frameRc.left, frameH = frameRc.bottom - frameRc.top;
    RECT work = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int maxClientW = std::max(280, (int)(work.right - work.left) - frameW - 24);
    int maxClientH = std::max(240, (int)(work.bottom - work.top) - frameH - 24);
    float k = std::min({ dpiScale, (float)maxClientW / dressing::W, (float)maxClientH / dressing::H });
    if (k < 0.65f) k = 0.65f;
    app.dressingScale = k;
    auto px = [&](float v) { return (int)std::lround(v * k); };
    RECT rc = {0, 0, px(dressing::W), px(dressing::H)};
    AdjustWindowRectEx(&rc, style, FALSE, exStyle);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    int posX = std::max((int)work.left, (int)(work.left + work.right - w) / 2);
    int posY = std::max((int)work.top, (int)(work.top + work.bottom - h) / 2);
    HWND win = CreateWindowExW(exStyle, DRESSING_ROOM_CLASS, pickLang(app.settings.language, L"换装间", L"Dressing Room", L"Гардероб"), style,
        posX, posY, w, h, nullptr, nullptr, inst, nullptr);
    if (!win) return;
    app.dressingRoom = win;
    allowDropsWhenElevated(win);
    DragAcceptFiles(win, TRUE);
    const Gdiplus::RectF& b = dressing::buttonRect;
    CreateWindowExW(0, L"BUTTON", pickLang(app.settings.language, L"选择文件…", L"Choose File…", L"Выбрать файл…"), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                    px(b.X), px(b.Y), px(b.Width), px(b.Height), win, (HMENU)(INT_PTR)IDC_DRESSING_CHOOSE, inst, nullptr);
    setDressingStatus(app, pickLang(app.settings.language, L"支持拖入多个文件；坏掉的文件会告诉你哪里不对。", L"You can drop several files at once; broken files will tell you what's wrong.", L"Можно перетащить сразу несколько файлов; для повреждённых будет показано, что не так."), 0);
    ShowWindow(win, SW_SHOWNORMAL);
    SetForegroundWindow(win);
}

void refreshSettingsWindow(AppState& app);

struct RenameDialogState {
    std::wstring value;
    bool accepted = false;
    bool done = false;
    HWND editHwnd = nullptr;
};

static LRESULT CALLBACK RenameSkinDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = (RenameDialogState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = (CREATESTRUCTW*)lParam;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
            return TRUE;
        }
        case WM_COMMAND: {
            int id = LOWORD(wParam);
            if (id == IDOK && st) {
                wchar_t buf[128] = {};
                GetWindowTextW(st->editHwnd, buf, 127);
                st->value = buf;
                st->accepted = true;
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            if (id == IDCANCEL && st) {
                st->accepted = false;
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            if (st) { st->accepted = false; st->done = true; }
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool promptRenameSkin(AppState& app, const std::string& id) {
    const SkinSpec* s = app.skins.find(id);
    if (!s) return false;
    static bool reg = false;
    const wchar_t* clsName = L"KuroCatRenameSkinDlg";
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!reg) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = RenameSkinDlgProc;
        wc.hInstance = inst;
        wc.lpszClassName = clsName;
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        reg = true;
    }
    const int lang = app.settings.language;
    RenameDialogState st;
    st.value = utf8ToWide(s->name);

    // Layout is authored in 96-dpi design units and scaled by the system DPI. A fixed 360x150 window
    // left less client height than the caption + button row need at 125/150/200 % scaling, so the
    // Save/Cancel row was clipped by the bottom edge (app.manifest is PerMonitorV2).
    HDC screenDc = GetDC(nullptr);
    float scale = GetDeviceCaps(screenDc, LOGPIXELSY) / 96.0f;
    ReleaseDC(nullptr, screenDc);
    auto px = [scale](int v) { return (int)std::lround(v * scale); };
    const int clientW = px(360), clientH = px(124);   // label + edit + button row + bottom margin
    const DWORD dlgStyle = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    const DWORD dlgExStyle = WS_EX_TOPMOST | WS_EX_DLGMODALFRAME;
    RECT frame = {0, 0, clientW, clientH};
    AdjustWindowRectEx(&frame, dlgStyle, FALSE, dlgExStyle);   // rough size; corrected below
    int w = frame.right - frame.left, h = frame.bottom - frame.top;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;
    HWND dlg = CreateWindowExW(
        dlgExStyle,
        clsName,
        pickLang(lang, L"重命名皮肤", L"Rename Skin", L"Переименовать скин"),
        dlgStyle,
        sx, sy, w, h,
        app.settingsWnd ? app.settingsWnd : app.menuOwnerHwnd,
        nullptr, inst, &st
    );
    if (!dlg) return false;
    {
        // AdjustWindowRectEx ignores the monitor DPI, so the caption + frame can be taller than it
        // assumed and eat the client area. Measure what we actually got and grow to fit.
        RECT cr = {}, wr = {};
        GetClientRect(dlg, &cr);
        GetWindowRect(dlg, &wr);
        int addW = std::max(0, clientW - (int)cr.right), addH = std::max(0, clientH - (int)cr.bottom);
        int ww = (wr.right - wr.left) + addW, wh = (wr.bottom - wr.top) + addH;
        SetWindowPos(dlg, nullptr, (GetSystemMetrics(SM_CXSCREEN) - ww) / 2, (GetSystemMetrics(SM_CYSCREEN) - wh) / 2,
                     ww, wh, SWP_NOZORDER | SWP_NOACTIVATE);
        ShowWindow(dlg, SW_SHOWNORMAL);
    }

    HFONT font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    HWND lbl = CreateWindowExW(0, L"STATIC",
        pickLang(lang, L"请输入新的皮肤名称（最多 40 字）：", L"Enter a new skin name (max 40 chars):", L"Новое название скина (не больше 40 символов):"),
        WS_CHILD | WS_VISIBLE, px(18), px(16), px(316), px(20), dlg, nullptr, inst, nullptr);
    st.editHwnd = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", st.value.c_str(),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, px(18), px(42), px(316), px(26), dlg, (HMENU)1001, inst, nullptr);
    HWND okBtn = CreateWindowExW(0, L"BUTTON", pickLang(lang, L"保存", L"Save", L"Сохранить"),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, px(174), px(80), px(76), px(26), dlg, (HMENU)IDOK, inst, nullptr);
    HWND cancelBtn = CreateWindowExW(0, L"BUTTON", pickLang(lang, L"取消", L"Cancel", L"Отмена"),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, px(258), px(80), px(76), px(26), dlg, (HMENU)IDCANCEL, inst, nullptr);
    for (HWND c : {lbl, st.editHwnd, okBtn, cancelBtn}) SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessageW(st.editHwnd, EM_SETLIMITTEXT, 40, 0);
    SendMessageW(st.editHwnd, EM_SETSEL, 0, -1);
    SetForegroundWindow(dlg);
    SetFocus(st.editHwnd);

    MSG m;
    while (!st.done && GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (m.message == WM_KEYDOWN && m.wParam == VK_RETURN) {
            PostMessageW(dlg, WM_COMMAND, IDOK, 0);
            continue;
        }
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) {
            PostMessageW(dlg, WM_COMMAND, IDCANCEL, 0);
            continue;
        }
        if (!IsDialogMessageW(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    if (!st.accepted) return false;

    std::string newNameUtf8 = wideToUtf8(st.value);
    std::string newId, err;
    if (!app.skins.rename(id, newNameUtf8, newId, err)) {
        MessageBoxW(app.menuOwnerHwnd, utf8ToWide(err).c_str(),
                    pickLang(lang, L"重命名失败", L"Rename Failed", L"Не удалось переименовать"), MB_OK | MB_ICONWARNING | MB_TOPMOST);
        return false;
    }
    if (app.settings.customSkin == id) {
        app.settings.customSkin = newId;
        app.settings.saveToRegistry();
    }
    refreshDressingRoom(app);
    refreshSettingsWindow(app);
    return true;
}

void confirmDeleteSkin(AppState& app, const std::string& id) {
    const SkinSpec* s = app.skins.find(id);
    if (!s) return;
    const int lang = app.settings.language;
    const std::wstring name = utf8ToWide(s->name);
    std::wstring q = pickLang(lang,
        L"删除皮肤「" + name + L"」？\n\n会从皮肤文件夹里删除这个文件，删除后需要重新导入。",
        L"Delete skin \"" + name + L"\"?\n\nThe file will be removed from your skins folder. You'll need to import it again to use it.",
        L"Удалить скин «" + name + L"»?\n\nФайл будет удалён из папки скинов. Чтобы снова его использовать, придётся импортировать заново.");
    if (MessageBoxW(app.menuOwnerHwnd, q.c_str(), L"KuroCat", MB_YESNO | MB_ICONQUESTION | MB_TOPMOST | MB_SETFOREGROUND | MB_DEFBUTTON2) != IDYES) return;
    std::string removing = id;
    if (!app.skins.remove(removing)) {
        const std::wstring path = SkinLibrary::dir() + L"\\" + utf8ToWide(removing) + L".kurocat";
        MessageBoxW(app.menuOwnerHwnd, pickLang(lang, L"无法删除 " + path, L"Couldn't delete " + path, L"Не удалось удалить " + path).c_str(),
                    pickLang(lang, L"删除失败", L"Delete Failed", L"Не удалось удалить"), MB_OK | MB_ICONWARNING | MB_TOPMOST);
        return;
    }
    if (app.settings.customSkin == removing) { app.settings.customSkin.clear(); app.settings.saveToRegistry(); }
    syncSkinSwapNow(app);
    refreshDressingRoom(app);
    refreshSettingsWindow(app);
}

struct BatchDeleteSkinDlgState {
    HWND listHwnd = nullptr;
    HWND countLbl = nullptr;
    HWND delBtn = nullptr;
    std::vector<std::string> ids;
    std::vector<std::string> selectedIds;
    int lang = UI_LANG_ZH;
    bool accepted = false;
    bool done = false;
};

static void updateBatchDeleteUiCount(BatchDeleteSkinDlgState& st) {
    if (!st.listHwnd) return;
    int selCount = (int)SendMessageW(st.listHwnd, LB_GETSELCOUNT, 0, 0);
    if (selCount < 0) selCount = 0;
    if (st.countLbl) {
        wchar_t buf[64] = {};
        if (st.lang == UI_LANG_EN) swprintf_s(buf, L"Selected: %d / %zu", selCount, st.ids.size());
        else if (st.lang == UI_LANG_RU) swprintf_s(buf, L"Выбрано: %d / %zu", selCount, st.ids.size());
        else swprintf_s(buf, L"\u5DF2\u9009\uFF1A%d / %zu \u6B3E", selCount, st.ids.size());
        SetWindowTextW(st.countLbl, buf);
    }
    if (st.delBtn) {
        wchar_t buf[64] = {};
        if (st.lang == UI_LANG_EN) swprintf_s(buf, L"Delete (%d)", selCount);
        else if (st.lang == UI_LANG_RU) swprintf_s(buf, L"Удалить (%d)", selCount);
        else swprintf_s(buf, L"\u5220\u9664\u6240\u9009 (%d)", selCount);
        SetWindowTextW(st.delBtn, buf);
        EnableWindow(st.delBtn, selCount > 0 ? TRUE : FALSE);
    }
}

static LRESULT CALLBACK BatchDeleteSkinDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = (BatchDeleteSkinDlgState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
        case WM_NCCREATE: {
            auto* cs = (CREATESTRUCTW*)lParam;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
            return TRUE;
        }
        case WM_COMMAND: {
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            if (!st) break;
            if (id == 1001 && code == LBN_SELCHANGE) {
                updateBatchDeleteUiCount(*st);
                return 0;
            }
            if (id == 1002) { // Select All
                SendMessageW(st->listHwnd, LB_SETSEL, TRUE, -1);
                updateBatchDeleteUiCount(*st);
                return 0;
            }
            if (id == 1003) { // Clear
                SendMessageW(st->listHwnd, LB_SETSEL, FALSE, -1);
                updateBatchDeleteUiCount(*st);
                return 0;
            }
            if (id == IDOK) {
                int selCount = (int)SendMessageW(st->listHwnd, LB_GETSELCOUNT, 0, 0);
                if (selCount <= 0) return 0;
                std::vector<int> indices((size_t)selCount);
                SendMessageW(st->listHwnd, LB_GETSELITEMS, (WPARAM)selCount, (LPARAM)indices.data());
                st->selectedIds.clear();
                for (int idx : indices) {
                    if (idx >= 0 && (size_t)idx < st->ids.size()) st->selectedIds.push_back(st->ids[(size_t)idx]);
                }
                st->accepted = !st->selectedIds.empty();
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            if (id == IDCANCEL) {
                st->accepted = false;
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            if (st) { st->accepted = false; st->done = true; }
            DestroyWindow(hwnd);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void confirmBatchDeleteSkins(AppState& app) {
    const int lang = app.settings.language;
    if (app.skins.skins.empty()) {
        MessageBoxW(app.settingsWnd ? app.settingsWnd : app.menuOwnerHwnd,
                    pickLang(lang, L"\u6682\u65E0\u5DF2\u5BFC\u5165\u7684\u81EA\u5B9A\u4E49\u76AE\u80A4\u3002", L"No imported custom skins yet.", L"Пока нет импортированных скинов."),
                    L"KuroCat", MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
        return;
    }

    static bool reg = false;
    const wchar_t* clsName = L"KuroCatBatchDeleteSkinDlg";
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!reg) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = BatchDeleteSkinDlgProc;
        wc.hInstance = inst;
        wc.lpszClassName = clsName;
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        reg = true;
    }

    BatchDeleteSkinDlgState st;
    st.lang = lang;
    int w = 420, h = 420;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;
    HWND dlg = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_DLGMODALFRAME,
        clsName,
        pickLang(lang, L"\u6279\u91CF\u5220\u9664\u5DF2\u5BFC\u5165\u76AE\u80A4", L"Batch Delete Imported Skins", L"Удаление импортированных скинов"),
        WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        sx, sy, w, h,
        app.settingsWnd ? app.settingsWnd : app.menuOwnerHwnd,
        nullptr, inst, &st
    );
    if (!dlg) return;

    HFONT font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    HWND tipLbl = CreateWindowExW(0, L"STATIC",
        pickLang(lang, L"\u70B9\u51FB\u5217\u8868\u591A\u9009\u8981\u5220\u9664\u7684\u76AE\u80A4\uFF08\u5185\u7F6E\u732B\u54AA\u4E0D\u53D7\u5F71\u54CD\uFF09\uFF1A", L"Click items to toggle selection (built-in cats stay safe):", L"Отметьте скины для удаления (встроенные коты не пострадают):"),
        WS_CHILD | WS_VISIBLE, 16, 14, 376, 20, dlg, nullptr, inst, nullptr);
    HWND selAllBtn = CreateWindowExW(0, L"BUTTON", pickLang(lang, L"\u5168\u9009", L"Select All", L"Выбрать все"),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 16, 38, 72, 24, dlg, (HMENU)1002, inst, nullptr);
    HWND selNoneBtn = CreateWindowExW(0, L"BUTTON", pickLang(lang, L"\u6E05\u7A7A", L"Clear", L"Снять выбор"),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 94, 38, 72, 24, dlg, (HMENU)1003, inst, nullptr);
    st.countLbl = CreateWindowExW(0, L"STATIC", L"",
        WS_CHILD | WS_VISIBLE | SS_RIGHT, 220, 42, 172, 18, dlg, nullptr, inst, nullptr);

    st.listHwnd = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | LBS_MULTIPLESEL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
        16, 68, 376, 260, dlg, (HMENU)1001, inst, nullptr);

    for (const auto& sk : app.skins.skins) {
        st.ids.push_back(sk.id);
        std::string line = app.skins.displayName(sk);
        if (sk.id == app.settings.customSkin) line += (lang == UI_LANG_EN) ? " [Active]" : (lang == UI_LANG_RU) ? " [\xD0\xBD\xD0\xB0\xD0\xB4\xD0\xB5\xD1\x82]" : " [\u6B63\u5728\u7A7F]";
        if (!sk.author.empty()) line += " - " + sk.author;
        SendMessageW(st.listHwnd, LB_ADDSTRING, 0, (LPARAM)utf8ToWide(line).c_str());
    }

    HWND cancelBtn = CreateWindowExW(0, L"BUTTON", pickLang(lang, L"\u53D6\u6D88", L"Cancel", L"Отмена"),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 16, 340, 88, 28, dlg, (HMENU)IDCANCEL, inst, nullptr);
    st.delBtn = CreateWindowExW(0, L"BUTTON", pickLang(lang, L"\u5220\u9664\u6240\u9009 (0)", L"Delete (0)", L"Удалить (0)"),
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 252, 340, 140, 28, dlg, (HMENU)IDOK, inst, nullptr);

    for (HWND c : {tipLbl, selAllBtn, selNoneBtn, st.countLbl, st.listHwnd, cancelBtn, st.delBtn}) {
        SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
    }
    updateBatchDeleteUiCount(st);
    SetForegroundWindow(dlg);
    SetFocus(st.listHwnd);

    MSG m;
    while (!st.done && GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) {
            PostMessageW(dlg, WM_COMMAND, IDCANCEL, 0);
            continue;
        }
        if (!IsDialogMessageW(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    if (!st.accepted || st.selectedIds.empty()) return;

    const std::wstring selN = std::to_wstring(st.selectedIds.size());
    std::wstring msgText = (lang == UI_LANG_EN)
        ? (L"Delete " + selN + L" selected .kurocat skin file(s)?")
        : (lang == UI_LANG_RU)
        ? (L"Удалить выбранные файлы скинов .kurocat (" + selN + L")?\n\nФайлы будут удалены из папки скинов; чтобы снова их использовать, придётся импортировать заново.")
        : (L"\u786E\u8BA4\u6279\u91CF\u5220\u9664\u8FD9 " + std::to_wstring(st.selectedIds.size()) + L" \u6B3E\u76AE\u80A4\uFF1F\n\n\u4F1A\u4ECE\u76AE\u80A4\u6587\u4EF6\u5939\u91CC\u5220\u9664\u5BF9\u5E94\u6587\u4EF6\uFF0C\u5220\u9664\u540E\u9700\u8981\u91CD\u65B0\u5BFC\u5165\u3002");
    if (MessageBoxW(app.settingsWnd ? app.settingsWnd : app.menuOwnerHwnd, msgText.c_str(), L"KuroCat",
                    MB_YESNO | MB_ICONQUESTION | MB_TOPMOST | MB_SETFOREGROUND | MB_DEFBUTTON2) != IDYES) {
        return;
    }

    std::vector<std::string> failed;
    std::vector<std::string> removed = app.skins.removeMany(st.selectedIds, &failed);
    if (std::find(removed.begin(), removed.end(), app.settings.customSkin) != removed.end()) {
        app.settings.customSkin.clear();
        app.settings.saveToRegistry();
    }
    if (!failed.empty()) {
        std::wstring warn = (lang == UI_LANG_EN)
            ? (L"Deleted " + std::to_wstring(removed.size()) + L", failed " + std::to_wstring(failed.size()) + L".")
            : (lang == UI_LANG_RU)
            ? (L"Удалено: " + std::to_wstring(removed.size()) + L", не удалось: " + std::to_wstring(failed.size()) + L".")
            : (L"\u5DF2\u5220\u9664 " + std::to_wstring(removed.size()) + L" \u6B3E\uFF0C\u6709 " + std::to_wstring(failed.size()) + L" \u6B3E\u65E0\u6CD5\u5220\u9664\u3002");
        MessageBoxW(app.settingsWnd ? app.settingsWnd : app.menuOwnerHwnd, warn.c_str(), L"KuroCat", MB_OK | MB_ICONWARNING | MB_TOPMOST);
    }
    syncSkinSwapNow(app);
    refreshDressingRoom(app);
    refreshSettingsWindow(app);
}

// MARK: - Settings window controls drawn in the product's design language
//
// The frame, tab bar and buttons of the settings window were already drawn by hand, while the check
// boxes, drop-downs and the two scroll bars were still stock controls (and without visual styles those
// look like Windows 95), so one window showed two visual styles. The code below replaces their look:
// switches (check boxes underneath), flat drop-downs, sliders, labels that draw themselves in one step.
// It also holds the rules that are the same for all of them: every repaint goes through an offscreen
// buffer (no flicker), the hover state eases in and out, the hand cursor shows only where a control
// reacts to the pointer, and a click with the mouse leaves no focus mark behind. Colours are the design
// tokens shared by every port: near-black on light, off-white on dark, no accent hue.

static void addGdipRoundedRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r);

namespace kuro_ui {
inline Gdiplus::Color pick(bool dark, int lr, int lg, int lb, int dr, int dg, int db) {
    return dark ? Gdiplus::Color(255, (BYTE)dr, (BYTE)dg, (BYTE)db) : Gdiplus::Color(255, (BYTE)lr, (BYTE)lg, (BYTE)lb);
}
// a at t = 0, b at t = 1: what hover transitions blend along.
inline Gdiplus::Color mix(Gdiplus::Color a, Gdiplus::Color b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    const auto step = [t](BYTE from, BYTE to) { return (BYTE)std::lround(from + (to - from) * t); };
    return Gdiplus::Color(step(a.GetA(), b.GetA()), step(a.GetR(), b.GetR()), step(a.GetG(), b.GetG()), step(a.GetB(), b.GetB()));
}
inline Gdiplus::Color cardBg(bool d)           { return pick(d, 255, 255, 255,  32,  32,  35); }
inline Gdiplus::Color surfaceHover(bool d)     { return pick(d, 234, 234, 239,  54,  54,  59); }
inline Gdiplus::Color border(bool d)           { return pick(d, 230, 230, 235,  54,  54,  60); }
inline Gdiplus::Color ink(bool d)              { return pick(d,  19,  19,  22, 245, 245, 247); }
inline Gdiplus::Color secondaryInk(bool d)     { return pick(d, 110, 110, 115, 152, 152, 159); }
inline Gdiplus::Color accent(bool d)           { return pick(d,  24,  24,  27, 240, 240, 243); }
inline Gdiplus::Color accentForeground(bool d) { return pick(d, 255, 255, 255,  19,  19,  22); }
inline Gdiplus::Color switchOff(bool d)        { return pick(d, 218, 218, 224,  68,  68,  74); }
inline Gdiplus::Color switchOffHover(bool d)    { return pick(d, 200, 200, 208,  84,  84,  92); }
inline Gdiplus::Color accentHover(bool d)      { return pick(d,  58,  58,  64, 219, 219, 225); }   // accent under the pointer, a clear step
inline Gdiplus::Color accentDown(bool d)        { return pick(d,  37,  37,  41, 200, 200, 208); }   // accent, pressed
inline Gdiplus::Color borderHover(bool d)       { return pick(d, 165, 165, 172, 104, 104, 114); }   // between border and ink
inline Gdiplus::Color disabledText(bool d)     { return pick(d, 170, 170, 178, 100, 100, 108); }

inline bool isDark() { return g_app && g_app->settingsDark; }
inline float scale() { return (g_app && g_app->settingsScale > 0.1f) ? g_app->settingsScale : 1.0f; }

// Every control below sits on the content card, so that is the colour painted behind it. Plain GDI,
// not GDI+: an anti-aliased GDI+ fill leaves the boundary pixels half-blended, which showed on the
// (initially undefined) offscreen bitmaps as dark lines at the edges of a control.
inline void paintCard(HDC dc, const RECT& rc) {
    const Gdiplus::Color c = cardBg(isDark());
    HBRUSH br = CreateSolidBrush(RGB(c.GetRed(), c.GetGreen(), c.GetBlue()));
    FillRect(dc, &rc, br);
    DeleteObject(br);
}

inline void drawChevron(Gdiplus::Graphics& g, float cx, float cy, Gdiplus::Color c) {
    const float k = scale();
    Gdiplus::Pen pen(c, 1.5f * k);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const Gdiplus::PointF pts[3] = {
        Gdiplus::PointF(cx - 4.0f * k, cy - 2.0f * k), Gdiplus::PointF(cx, cy + 2.0f * k), Gdiplus::PointF(cx + 4.0f * k, cy - 2.0f * k)
    };
    g.DrawLines(&pen, pts, 3);
}

inline void drawLabel(HDC dc, HFONT font, const std::wstring& text, RECT rc, COLORREF color) {
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    HGDIOBJ oldF = font ? SelectObject(dc, font) : nullptr;
    DrawTextW(dc, text.c_str(), -1, &rc, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (oldF) SelectObject(dc, oldF);
}
} // namespace kuro_ui

// Original window procedure of a subclassed control, kept in a window property rather than in
// GWLP_USERDATA so nothing a control stores there itself gets overwritten.
static const wchar_t* const kBaseProcProp = L"KuroCatBaseProc";

// Hands a control's messages over to `proc`; the control's own procedure is kept for it to call.
static void subclassControl(HWND h, WNDPROC proc) {
    SetPropW(h, kBaseProcProp, (HANDLE)GetWindowLongPtrW(h, GWLP_WNDPROC));
    SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)proc);
}

// --- Offscreen drawing --------------------------------------------------------------------------------
// A repaint that draws straight to the screen shows its steps one after another (background, shapes,
// text), which reads as a flicker. Controls draw into this buffer instead and copy the result over in
// one step. The buffer starts undefined: whatever draws into it must cover it completely.
struct Offscreen {
    HDC target = nullptr, mem = nullptr;
    HBITMAP bitmap = nullptr;
    HGDIOBJ oldBitmap = nullptr;
    int w, h;
    Offscreen(HDC targetDc, int width, int height) : target(targetDc), w(std::max(1, width)), h(std::max(1, height)) {
        mem = CreateCompatibleDC(targetDc);
        bitmap = CreateCompatibleBitmap(targetDc, w, h);
        oldBitmap = SelectObject(mem, bitmap);
    }
    ~Offscreen() {
        if (bitmap) { SelectObject(mem, oldBitmap); DeleteObject(bitmap); }
        if (mem) DeleteDC(mem);
    }
    Offscreen(const Offscreen&) = delete;
    Offscreen& operator=(const Offscreen&) = delete;
    void copyTo(int x, int y) const {
        // The buffer's origin is never moved: whatever draws into it uses coordinates that start at its
        // own (0, 0).
        if (mem && bitmap) BitBlt(target, x, y, w, h, mem, 0, 0, SRCCOPY);
    }
};

// --- Hover -------------------------------------------------------------------------------------------
// The stock controls have no visual styles, so nothing told the user what the pointer was over. A
// control that follows the pointer keeps a flag in a window property (kHoverProp); the flag follows the
// pointer position on WM_MOUSEMOVE and is cleared on WM_MOUSELEAVE, which arrives only if the control
// asked for it (TrackMouseEvent). The look does not jump: a 16 ms timer eases a value from 0 to 1
// (kHoverTProp, stored as permille) and back, about 120 ms each way, and the paint code blends between
// the normal and the hovered colour with it (kuro_ui::mix).
static const wchar_t* const kHoverProp = L"KuroCatHover";
static const wchar_t* const kHoverTrackedProp = L"KuroCatHoverTracked";
static const wchar_t* const kHoverTProp = L"KuroCatHoverT";
constexpr UINT_PTR kHoverTimer = 0x4B43;   // timer id inside a control ('KC')

// 0 when not hovered, 1 when fully hovered, and moving in between while a transition runs.
static float hoverAmount(HWND h) {
    return (float)(INT_PTR)GetPropW(h, kHoverTProp) / 1000.0f;
}

// One animation step on the control's timer. Returns true when it handled the message.
static bool stepHoverAnimation(HWND h, UINT msg, WPARAM wp) {
    if (msg != WM_TIMER || wp != kHoverTimer) return false;
    const int target = GetPropW(h, kHoverProp) ? 1000 : 0;
    int t = (int)(INT_PTR)GetPropW(h, kHoverTProp);
    t += (target - t) * 34 / 100;              // eases out: large steps first
    if (std::abs(target - t) < 40) t = target;
    SetPropW(h, kHoverTProp, (HANDLE)(INT_PTR)t);
    if (t == target) KillTimer(h, kHoverTimer);
    InvalidateRect(h, nullptr, FALSE);
    return true;
}

// Whether a pointer at `pt` (control coordinates) is over the part of the control that reacts to it:
// the whole control, unless `active` narrows it. It decides the hover state and the hand cursor.
static bool overActivePart(HWND h, const RECT* active, POINT pt) {
    RECT rc = {};
    GetClientRect(h, &rc);
    if (active) rc = *active;
    return PtInRect(&rc, pt) != FALSE;
}

// The drop-downs of the settings window, to find the one whose list is open.
static std::vector<HWND> g_settingsDropDowns;

// The drop-down next to `control` (a control of the same window) whose list is open, if any.
static HWND openDropDownNextTo(HWND control) {
    const HWND parent = control ? GetParent(control) : nullptr;
    if (!parent) return nullptr;
    for (HWND c : g_settingsDropDowns) {
        if (c && IsWindow(c) && GetParent(c) == parent && SendMessageW(c, CB_GETDROPPEDSTATE, 0, 0) != 0) return c;
    }
    return nullptr;
}

// Common part of every hover-aware subclass: pointer tracking, the transition timer and the hand cursor.
// `active` narrows the part of the control that reacts to the pointer (client coordinates); by default
// it is the whole control. Returns true when the message is fully handled.
static bool handleHoverMessages(HWND h, UINT msg, WPARAM wp, LPARAM lp, const RECT* active = nullptr) {
    if (msg == WM_MOUSEMOVE) {
        if (!GetPropW(h, kHoverTrackedProp)) {
            SetPropW(h, kHoverTrackedProp, (HANDLE)(INT_PTR)1);
            TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, h, 0 };
            TrackMouseEvent(&tme);
        }
        // The flag follows the position this message reports: while a control has the pointer captured
        // (a pressed button) it also hears moves made outside itself.
        POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
        const bool inside = overActivePart(h, active, pt);
        if (inside != (GetPropW(h, kHoverProp) != nullptr)) {
            if (inside) SetPropW(h, kHoverProp, (HANDLE)(INT_PTR)1);
            else RemovePropW(h, kHoverProp);
            SetTimer(h, kHoverTimer, 16, nullptr);
        }
        return false;                           // the control still wants the move
    }
    if (msg == WM_MOUSELEAVE) {
        RemovePropW(h, kHoverTrackedProp);
        if (RemovePropW(h, kHoverProp)) SetTimer(h, kHoverTimer, 16, nullptr);
        return true;
    }
    if (stepHoverAnimation(h, msg, wp)) return true;
    if (msg == WM_SETCURSOR && IsWindowEnabled(h)) {
        // WM_SETCURSOR carries no position (its lParam holds the hit-test code and the mouse message),
        // so the pointer is asked for. The hand shows only over the part of the control that reacts to
        // the pointer; elsewhere the control's own cursor applies.
        if (HWND open = openDropDownNextTo(h); open && open != h) {
            // While a list is open nothing else takes the pointer: a click anywhere else only closes the
            // list. (The list normally holds the mouse, and nobody is asked about the cursor then; this
            // is for a window that is not in the foreground, where the list does not get the mouse.)
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return true;
        }
        POINT pt = {};
        GetCursorPos(&pt);
        ScreenToClient(h, &pt);
        if (!overActivePart(h, active, pt)) return false;
        SetCursor(LoadCursorW(nullptr, IDC_HAND));
        return true;
    }
    return false;
}

// What a subclass answers once handleHoverMessages() has dealt with a message: for WM_SETCURSOR that is
// TRUE ("the cursor is set, process it no further"), for the other messages 0.
static LRESULT hoverAnswer(UINT msg) { return msg == WM_SETCURSOR ? TRUE : 0; }

// Subclass for controls whose painting already happens elsewhere and only needs the hover state:
// the owner-drawn buttons and tabs (painted by WM_DRAWITEM in settingsWndProc).
static LRESULT CALLBACK hoverWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    const WNDPROC base = (WNDPROC)GetPropW(h, kBaseProcProp);
    if (handleHoverMessages(h, msg, wp, lp)) return hoverAnswer(msg);
    if (msg == WM_ERASEBKGND) return 1;   // WM_DRAWITEM paints the whole item; erasing first would flash
    if (msg == WM_NCDESTROY && base) SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)base);
    return base ? CallWindowProcW(base, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

// The type (the BS_* part of the style) of a window of the "Button" class, or -1 for any other window.
static int buttonType(HWND h) {
    wchar_t cls[16] = {};
    GetClassNameW(h, cls, 16);
    if (wcscmp(cls, L"Button") != 0) return -1;
    return (int)(GetWindowLongPtrW(h, GWL_STYLE) & BS_TYPEMASK);
}

// --- Toggle switch -----------------------------------------------------------------------------------
// A check box (BS_AUTOCHECKBOX / BS_CHECKBOX) keeps all of its behaviour (click, Space, focus, BN_CLICKED,
// BM_GETCHECK and its accessible check-box role) and only changes appearance: a label and a switch.

static bool isSwitchControl(HWND h) {
    const int type = buttonType(h);
    return type == BS_CHECKBOX || type == BS_AUTOCHECKBOX;
}

static float labelWidthPx(HDC dc, HFONT font, const wchar_t* text) {
    HGDIOBJ oldF = font ? SelectObject(dc, font) : nullptr;
    SIZE ext = {};
    const bool ok = GetTextExtentPoint32W(dc, text, (int)wcslen(text), &ext) != FALSE;
    if (oldF) SelectObject(dc, oldF);
    return ok ? (float)ext.cx : 0.0f;
}

// Each switch remembers where its label starts and where the switch itself sits, in window pixels
// (see measureSwitchColumns).
static const wchar_t* const kSwitchXProp = L"KuroCatSwitchX";
static const wchar_t* const kSwitchLabelXProp = L"KuroCatSwitchLabelX";

constexpr float kSwitchW = 30.0f;             // design px
constexpr float kSwitchH = 18.0f;
constexpr float kSwitchGap = 6.0f;            // label area to switch
constexpr float kSwitchSlack = 2.0f;          // measuring and drawing a label can differ by a pixel or two
constexpr float kSwitchMinColumnGap = 20.0f;  // kept between the two columns when labels are long

// Works out, for every switch of the settings window, where its label starts and where the switch sits.
// The labels of a column all start at the column's left edge and its switches share one vertical line.
//  * Tabs with several switch rows line their columns up across all tabs: a column is as wide as its
//    longest label (over those tabs) plus gap plus switch, within what its cells offer and so that the
//    two columns keep a minimum distance; the left column is flush left, the right one flush right.
//  * A tab with a single switch per column has nothing to line up with: each of its two groups (label
//    plus switch) is only as wide as its own label, the left group flush left and the right group flush right.
//  * A switch on a row that reaches across both columns (under a wide drop-down) is a group of its own
//    as well: the label at the row's left edge, the switch right after it.
static void measureSwitchColumns(HWND win) {
    AppState* app = g_app;
    HDC dc = GetDC(win);
    if (!app || !dc) return;
    struct Item { HWND h; int col; int tab; float labelW; float cellL; float cellR; bool wide; };
    std::vector<Item> items;
    RECT crc = {};
    GetClientRect(win, &crc);
    for (HWND c = GetWindow(win, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) {
        if (!isSwitchControl(c)) continue;
        Item it = {};
        it.h = c;
        it.tab = -1;
        for (int t = 0; it.tab < 0 && t < 3; ++t) {
            if (std::find(app->settingsTabCtrls[t].begin(), app->settingsTabCtrls[t].end(), c) != app->settingsTabCtrls[t].end()) it.tab = t;
        }
        RECT cr = {};
        GetWindowRect(c, &cr);
        MapWindowPoints(nullptr, win, (POINT*)&cr, 2);
        wchar_t txt[128] = {};
        GetWindowTextW(c, txt, 127);
        it.col = (cr.left * 2 >= crc.right) ? 1 : 0;
        it.cellL = (float)cr.left;
        it.cellR = (float)cr.right;
        // A row of its own that reaches across both columns (a switch under a wide drop-down): more
        // than 60 % of the window wide.
        it.wide = (cr.right - cr.left) * 10 > (crc.right - crc.left) * 6;
        it.labelW = labelWidthPx(dc, app->settingsFont, txt);
        items.push_back(it);
    }
    ReleaseDC(win, dc);
    if (items.empty()) return;

    int perTab[3][2] = {};
    for (const Item& it : items) if (it.tab >= 0 && !it.wide) ++perTab[it.tab][it.col];
    auto hugs = [&perTab](const Item& it) { return it.wide || (it.tab >= 0 && perTab[it.tab][0] <= 1 && perTab[it.tab][1] <= 1); };

    float widest[2] = {0.0f, 0.0f};
    float colL = 1e9f, colR = 0.0f, rightCellL = 1e9f;   // rightCellL: left edge of the right column's cells
    for (const Item& it : items) {
        if (hugs(it)) continue;
        widest[it.col] = std::max(widest[it.col], it.labelW);
        colL = std::min(colL, it.cellL);
        colR = std::max(colR, it.cellR);
        if (it.col == 1) rightCellL = std::min(rightCellL, it.cellL);
    }
    const float k = kuro_ui::scale();
    const float gap = kSwitchGap * k, sw = kSwitchW * k, slack = kSwitchSlack * k;
    // Label area of each column: what its longest label needs. The right column's labels cannot start
    // left of its cells, and together the two groups have to leave a minimum gap between the columns;
    // what a column does not need stays free between the columns. A wider label gets an ellipsis.
    const float need0 = widest[0] + slack, need1 = widest[1] + slack;
    const float areaR = std::max(0.0f, std::min({ need1, colR - rightCellL - gap - sw }));
    const float areaL = std::max(0.0f, std::min({ need0, colR - colL - kSwitchMinColumnGap * k - gap - sw - (areaR + gap + sw) }));
    const float area[2] = { areaL, areaR };

    for (const Item& it : items) {
        const bool hug = hugs(it);
        const float left = hug ? it.cellL : colL;    // where this column's labels start
        const float right = hug ? it.cellR : colR;   // where this column's switches end
        const float a = hug ? (it.labelW + slack) : area[it.col];
        float switchX = right - sw;                  // right column: flush right
        float labelX = left;                         // left column: flush left
        if (it.col == 0) switchX = left + a + gap;
        else labelX = switchX - gap - a;
        // A cell narrower than its column keeps both inside itself.
        labelX = std::max(labelX, it.cellL);
        switchX = std::clamp(switchX, it.cellL, std::max(it.cellL, it.cellR - sw));
        SetPropW(it.h, kSwitchXProp, (HANDLE)(INT_PTR)std::lround(switchX));
        SetPropW(it.h, kSwitchLabelXProp, (HANDLE)(INT_PTR)std::lround(labelX));
    }
}

// Where the pill of this switch starts (sx) and where its label starts, in control pixels. They are
// what measureSwitchColumns() worked out; without a measurement the pill sits at the cell's right
// edge, after its label.
static void switchColumns(HWND h, float w, float& sx, float& labelX) {
    const float k = kuro_ui::scale();
    const float sw = kSwitchW * k, gap = kSwitchGap * k;
    float cellLeft = 0.0f;   // this cell's left edge in the window: the measured positions are window pixels
    if (HWND parent = GetParent(h)) {
        POINT at = {};
        MapWindowPoints(h, parent, &at, 1);
        cellLeft = (float)at.x;
    }
    sx = w - sw;
    labelX = 0.0f;
    if (HANDLE px = GetPropW(h, kSwitchXProp)) {
        sx = (float)(INT_PTR)px - cellLeft;
        labelX = (float)(INT_PTR)GetPropW(h, kSwitchLabelXProp) - cellLeft;
    }
    sx = std::clamp(sx, 0.0f, std::max(0.0f, w - sw));
    labelX = std::clamp(labelX, 0.0f, std::max(0.0f, sx - gap));
}

// The pill itself in control pixels: the part of a switch that reacts to the pointer (hover, hand
// cursor, click). The label beside it does not and behaves like the empty
// window behind it.
static RECT switchPillRect(HWND h) {
    RECT r = {};
    GetClientRect(h, &r);
    const float k = kuro_ui::scale();
    float sx = 0.0f, labelX = 0.0f;
    switchColumns(h, (float)(r.right - r.left), sx, labelX);
    const float sh = kSwitchH * k, sy = ((float)(r.bottom - r.top) - sh) * 0.5f;
    return { (LONG)std::floor(sx), (LONG)std::floor(sy), (LONG)std::ceil(sx + kSwitchW * k), (LONG)std::ceil(sy + sh) };
}

static void drawSwitch(HWND h) {
    PAINTSTRUCT ps = {};
    HDC dc = BeginPaint(h, &ps);
    AppState* app = g_app;
    if (app) {
        const bool dk = app->settingsDark;
        const float k = kuro_ui::scale();
        RECT r = {};
        GetClientRect(h, &r);
        const float w = (float)(r.right - r.left), hgt = (float)(r.bottom - r.top);
        const bool on = SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
        const bool enabled = IsWindowEnabled(h) != FALSE;

        Offscreen buffer(dc, (int)std::lround(w), (int)std::lround(hgt));
        kuro_ui::paintCard(buffer.mem, r);
        Gdiplus::Graphics g(buffer.mem);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

        wchar_t txt[128] = {};
        GetWindowTextW(h, txt, 127);

        const float sw = kSwitchW * k, sh = kSwitchH * k, gap = kSwitchGap * k;
        // Switch and label start where measureSwitchColumns() put them for this control.
        float sx = 0.0f, labelX = 0.0f;
        switchColumns(h, w, sx, labelX);
        const float sy = (hgt - sh) * 0.5f;
        // Focus shows as a faint outline around the item (label through switch, with a little air
        // around it, kept inside the cell). It is for the keyboard: while the pointer holds the switch
        // pressed (the control holds the mouse then) it is not drawn, and after a click the focus has
        // already gone to the window.
        if (enabled && GetFocus() == h && GetCapture() != h) {
            const float itemL = std::max(0.5f, labelX - 2.5f * k);
            const float itemR = std::min(w - 0.5f, sx + sw + 2.5f * k);
            Gdiplus::GraphicsPath ring;
            addGdipRoundedRect(ring, itemL, 0.5f, itemR - itemL, hgt - 1.0f, 7.0f * k);
            const Gdiplus::Color ringCol = kuro_ui::secondaryInk(dk);
            Gdiplus::Pen ringPen(Gdiplus::Color(90, ringCol.GetRed(), ringCol.GetGreen(), ringCol.GetBlue()), 1.0f);
            g.DrawPath(&ringPen, &ring);
        }
        // Under the pointer the track moves one step towards the text colour (the same step the primary
        // button takes) and the knob grows a little (like the slider's core), both eased in over a
        // moment. A disabled switch ignores it.
        const float t = enabled ? hoverAmount(h) : 0.0f;
        Gdiplus::Color trackCol = on ? kuro_ui::mix(kuro_ui::accent(dk), kuro_ui::accentHover(dk), t)
                                     : kuro_ui::mix(kuro_ui::switchOff(dk), kuro_ui::switchOffHover(dk), t);
        Gdiplus::Color knobCol = on ? kuro_ui::accentForeground(dk) : Gdiplus::Color(255, 255, 255, 255);
        if (!enabled) {
            trackCol = Gdiplus::Color(115, trackCol.GetRed(), trackCol.GetGreen(), trackCol.GetBlue());
            knobCol = Gdiplus::Color(185, knobCol.GetRed(), knobCol.GetGreen(), knobCol.GetBlue());
        }
        Gdiplus::GraphicsPath track;
        addGdipRoundedRect(track, sx + 0.5f, sy + 0.5f, sw - 1.0f, sh - 1.0f, sh * 0.5f);
        Gdiplus::SolidBrush trackBr(trackCol);
        g.FillPath(&trackBr, &track);
        const float d = (sh - 4.0f * k) + 2.0f * k * t;
        const float inset = (sh - d) * 0.5f;
        Gdiplus::SolidBrush knobBr(knobCol);
        g.FillEllipse(&knobBr, on ? (sx + sw - d - inset) : (sx + inset), sy + inset, d, d);

        // The label starts at the column's left edge and ends before the switch.
        g.Flush();   // GDI+ draws in batches: settle the canvas before GDI draws on it and it is copied over
        RECT trc = { (LONG)labelX, r.top, (LONG)(sx - gap), r.bottom };
        kuro_ui::drawLabel(buffer.mem, app->settingsFont, txt, trc, (enabled ? kuro_ui::ink(dk) : kuro_ui::disabledText(dk)).ToCOLORREF());
        buffer.copyTo(0, 0);
    }
    EndPaint(h, &ps);
}

static LRESULT CALLBACK switchWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    const WNDPROC base = (WNDPROC)GetPropW(h, kBaseProcProp);
    auto switchFocusToWindow = [h] {
        if (GetFocus() == h) {
            if (HWND parent = GetParent(h)) SetFocus(parent);
        }
    };
    // Only the pill reacts to the pointer: hover, hand cursor, click. The label beside it behaves like
    // the empty window behind it, so a click there is handed on to the window.
    const bool aboutThePointer = msg == WM_MOUSEMOVE || msg == WM_SETCURSOR || msg == WM_LBUTTONDOWN
                              || msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK;
    RECT pill = {};
    if (aboutThePointer) pill = switchPillRect(h);
    if (handleHoverMessages(h, msg, wp, lp, &pill)) return hoverAnswer(msg);
    switch (msg) {
        case WM_PAINT:
            drawSwitch(h);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_MOUSEMOVE:
            // While the switch is pressed it holds the pointer and hears every move. The stock control
            // would draw its own box on these moves, in its own old style, over the label; it is not told
            // about them. Whether the release toggles is decided here anyway, by where it is made.
            if (GetCapture() == h) return 0;
            break;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK: {
            POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
            if (!PtInRect(&pill, pt)) {
                // A click on the label is a click on the window behind it (in that window's coordinates).
                if (HWND parent = GetParent(h)) {
                    ClientToScreen(h, &pt);
                    ScreenToClient(parent, &pt);
                    SendMessageW(parent, msg, wp, MAKELPARAM(pt.x, pt.y));
                }
                return 0;
            }
            // Pressed, the stock control paints its own box at once: the switch is painted over it in
            // the same step. (The focus mark is not drawn while the switch is pressed, see drawSwitch.)
            const LRESULT res = base ? CallWindowProcW(base, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
            RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return res;
        }
        case WM_LBUTTONUP: {
            // A press that began on the pill but ends on the label does not toggle. A click (press and
            // release on the pill) toggles and leaves the focus with the window:
            // the focus mark does not stay on the switch and its label after a click with the mouse.
            POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
            if (!PtInRect(&pill, pt)) {
                if (GetCapture() == h) ReleaseCapture();   // the control drops its pressed state
                switchFocusToWindow();
                RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
                return 0;
            }
            const LRESULT res = base ? CallWindowProcW(base, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
            switchFocusToWindow();
            RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            return res;
        }
        case WM_CAPTURECHANGED:
            // The press ended some other way (another window took the mouse, for instance): whatever was
            // pressed is dropped, and the focus, which the press had given the control, goes back too.
            switchFocusToWindow();
            RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            break;
        case BM_SETCHECK:
        case WM_ENABLE:
        case WM_SETFOCUS:
        case WM_KILLFOCUS: {
            // The control keeps its state machine; only the repaint is ours.
            const LRESULT res = base ? CallWindowProcW(base, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
            InvalidateRect(h, nullptr, FALSE);
            return res;
        }
        case WM_NCDESTROY:
            if (base) SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)base);
            break;
    }
    return base ? CallWindowProcW(base, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

// --- Slider -----------------------------------------------------------------------------------------
// Replaces the two stock scroll bars (scale, rotation). It notifies its owner exactly like a scroll bar
// does (WM_HSCROLL with SB_LINELEFT / SB_PAGERIGHT / SB_THUMBTRACK..., position in the high word) and,
// like a scroll bar, never moves on its own: the owner clamps and writes the position back with kSetPos.
namespace kuro_slider {
constexpr const wchar_t* kClass = L"KuroCatSliderClass";
constexpr UINT kGetPos = WM_USER + 101;      // -> position
constexpr UINT kSetPos = WM_USER + 102;      // wParam = position (clamped to the range), redraws
constexpr UINT kSetRange = WM_USER + 103;    // wParam = minimum, lParam = maximum
constexpr UINT kGetRange = WM_USER + 104;    // -> MAKELRESULT(minimum, maximum)

struct State {
    int lo = 0, hi = 100, pos = 0;
    bool dragging = false;
    int grab = 0;   // pointer offset from the thumb centre while dragging
};

inline int getPos(HWND h) { return (int)SendMessageW(h, kGetPos, 0, 0); }
inline void setPos(HWND h, int pos) { SendMessageW(h, kSetPos, (WPARAM)(INT_PTR)pos, 0); }
inline void setRange(HWND h, int lo, int hi) { SendMessageW(h, kSetRange, (WPARAM)(INT_PTR)lo, (LPARAM)(INT_PTR)hi); }
inline void getRange(HWND h, int& lo, int& hi) {
    const LRESULT r = SendMessageW(h, kGetRange, 0, 0);
    lo = (short)LOWORD(r);
    hi = (short)HIWORD(r);
}

inline float radius() { return 8.0f * kuro_ui::scale(); }
inline float trackSpan(float w) { return std::max(1.0f, w - 2.0f * radius()); }
inline float centreX(const State& s, float w, int pos) {
    const float t = (s.hi > s.lo) ? (float)(pos - s.lo) / (float)(s.hi - s.lo) : 0.0f;
    return radius() + t * trackSpan(w);
}
inline int posAt(const State& s, float w, float x) {
    const float t = std::clamp((x - radius()) / trackSpan(w), 0.0f, 1.0f);
    return s.lo + (int)std::lround(t * (float)(s.hi - s.lo));
}
inline void notify(HWND h, UINT code, int pos) {
    SendMessageW(GetParent(h), WM_HSCROLL, MAKEWPARAM(code, (WORD)(short)pos), (LPARAM)h);
}
inline float pointerX(LPARAM lp) { return (float)(short)LOWORD(lp); }
inline float width(HWND h) {
    RECT r = {};
    GetClientRect(h, &r);
    return (float)(r.right - r.left);
}

// Thin track with the part left of the thumb in the accent colour; round thumb with a small core
// that grows while hovered or dragged.
inline void paint(HWND h, HDC dc) {
    RECT r = {};
    GetClientRect(h, &r);
    const State* s = (const State*)GetWindowLongPtrW(h, GWLP_USERDATA);
    const bool dk = kuro_ui::isDark();
    const float k = kuro_ui::scale();
    const float w = (float)(r.right - r.left), hgt = (float)(r.bottom - r.top), cy = std::round(hgt * 0.5f);
    const float rad = radius();
    const float cx = s ? centreX(*s, w, s->pos) : rad;
    // Hover eases in and out (see handleHoverMessages); while dragged the live look shows at once.
    const float live = std::max(hoverAmount(h), s && s->dragging ? 1.0f : 0.0f);

    Offscreen buffer(dc, (int)std::lround(w), (int)std::lround(hgt));
    kuro_ui::paintCard(buffer.mem, r);
    Gdiplus::Graphics g(buffer.mem);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    Gdiplus::Pen trackPen(kuro_ui::mix(kuro_ui::switchOff(dk), kuro_ui::secondaryInk(dk), live), 4.0f * k);
    trackPen.SetStartCap(Gdiplus::LineCapRound);
    trackPen.SetEndCap(Gdiplus::LineCapRound);
    g.DrawLine(&trackPen, rad, cy, w - rad, cy);
    Gdiplus::Pen done(kuro_ui::accent(dk), 4.0f * k);
    done.SetStartCap(Gdiplus::LineCapRound);
    done.SetEndCap(Gdiplus::LineCapRound);
    g.DrawLine(&done, rad, cy, cx, cy);

    Gdiplus::SolidBrush thumb(kuro_ui::accent(dk));
    g.FillEllipse(&thumb, cx - rad, cy - rad, rad * 2.0f, rad * 2.0f);
    Gdiplus::SolidBrush core(kuro_ui::accentForeground(dk));
    const float ir = (2.5f + 0.5f * live) * k;
    g.FillEllipse(&core, cx - ir, cy - ir, ir * 2.0f, ir * 2.0f);
    g.Flush();   // GDI+ draws in batches: settle the canvas before it is copied over
    buffer.copyTo(0, 0);
}

inline LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    State* s = (State*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (handleHoverMessages(h, msg, wp, lp)) return hoverAnswer(msg);
    switch (msg) {
        case WM_NCCREATE:
            s = new State();
            SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)s);
            break;
        case WM_NCDESTROY:
            delete s;
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            return 0;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            HDC dc = BeginPaint(h, &ps);
            paint(h, dc);
            if (GetFocus() == h) { RECT focus{}; GetClientRect(h, &focus); InflateRect(&focus, -1, -1); DrawFocusRect(dc, &focus); }
            EndPaint(h, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case kGetPos:
            return (LRESULT)(s ? s->pos : 0);
        case kGetRange:
            return s ? MAKELRESULT((WORD)(short)s->lo, (WORD)(short)s->hi) : 0;
        case kSetPos:
            if (s) {
                const int p = std::clamp((int)(INT_PTR)wp, s->lo, s->hi);
                if (p != s->pos) {
                    s->pos = p;
                    InvalidateRect(h, nullptr, FALSE);
                }
            }
            return 0;
        case kSetRange:
            if (s) {
                s->lo = (int)(INT_PTR)wp;
                s->hi = std::max(s->lo, (int)(INT_PTR)lp);
                s->pos = std::clamp(s->pos, s->lo, s->hi);
                InvalidateRect(h, nullptr, FALSE);
            }
            return 0;
        case WM_MOUSEMOVE:
            if (s && s->dragging) {
                const int p = posAt(*s, width(h), pointerX(lp) - (float)s->grab);
                if (p != s->pos) notify(h, SB_THUMBTRACK, p);
            }
            return 0;
        case WM_LBUTTONDOWN: {
            if (!s) return 0;
            SetFocus(h);
            SetCapture(h);
            s->dragging = true;
            const float w = width(h), x = pointerX(lp), cx = centreX(*s, w, s->pos);
            if (std::fabs(x - cx) <= radius()) {
                s->grab = (int)std::lround(x - cx);
            } else {
                // Clicked on the track: jump there, then keep dragging.
                s->grab = 0;
                notify(h, SB_THUMBTRACK, posAt(*s, w, x));
            }
            return 0;
        }
        case WM_LBUTTONUP:
            if (s && s->dragging) {
                s->dragging = false;
                if (GetCapture() == h) ReleaseCapture();
                notify(h, SB_THUMBPOSITION, s->pos);
            }
            return 0;
        case WM_CAPTURECHANGED:
            if (s) {
                s->dragging = false;
                InvalidateRect(h, nullptr, FALSE);
            }
            return 0;
        case WM_MOUSEWHEEL:
            if (s) notify(h, ((short)HIWORD(wp) >= 0) ? SB_LINELEFT : SB_LINERIGHT, s->pos);
            return 0;
        case WM_KEYDOWN:
            if (!s) return 0;
            switch (wp) {
                case VK_LEFT:  notify(h, SB_LINELEFT, s->pos); return 0;
                case VK_RIGHT: notify(h, SB_LINERIGHT, s->pos); return 0;
                case VK_PRIOR: notify(h, SB_PAGELEFT, s->pos); return 0;
                case VK_NEXT:  notify(h, SB_PAGERIGHT, s->pos); return 0;
                case VK_HOME:  notify(h, SB_THUMBTRACK, s->lo); return 0;
                case VK_END:   notify(h, SB_THUMBTRACK, s->hi); return 0;
            }
            break;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

inline void ensureClass() {
    static bool tried = false;
    if (tried) return;
    tried = true;
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);
}
} // namespace kuro_slider

// --- Drop-down list frame ----------------------------------------------------------------------------
// The pop-up list of a drop-down gets a hairline in the theme's border colour and a soft shadow instead
// of the raised system frame. The items themselves are painted by WM_DRAWITEM in settingsWndProc.
// The list is not a child window of its drop-down, so each list keeps a note of which one it belongs to.
static const wchar_t* const kComboProp = L"KuroCatCombo";

// After a click closed the list: the click made on the drop-down's own field, the one that chose a
// row, or the one made elsewhere. All of them leave the drop-down without the focus, as a click on
// empty space does; with the keyboard the focus stays where it is. Then the
// cursor is settled for where the pointer is now.
static void listClosedByClick(HWND list) {
    const HWND combo = (HWND)GetPropW(list, kComboProp);   // the list is not a child of its drop-down
    if (!combo) return;
    if (SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0) != 0) return;   // still open
    if (GetFocus() == combo) {
        if (HWND owner = GetParent(combo)) SetFocus(owner);
    }
    // The cursor was the list's while the list held the mouse. The pointer has not moved since and
    // nobody asks for a cursor until it does: ask the window under the pointer now, as a mouse move
    // would (only a window of this program; elsewhere the ordinary pointer).
    POINT cursor = {};
    GetCursorPos(&cursor);
    HWND under = WindowFromPoint(cursor);
    if (under && under != list && GetCurrentThreadId() == GetWindowThreadProcessId(under, nullptr)) {
        SendMessageW(under, WM_SETCURSOR, (WPARAM)under, MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
    } else {
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    }
}

// Whether the hand shows while a drop-down's list is open for a pointer at `pt` (screen coordinates):
// over the open list and over the drop-down's own field, nowhere beyond.
static bool listHandAt(HWND list, POINT pt) {
    RECT listRc = {}, field = {};
    GetWindowRect(list, &listRc);
    if (HWND combo = (HWND)GetPropW(list, kComboProp)) GetWindowRect(combo, &field);   // the whole dropped area while open
    return PtInRect(&listRc, pt) != FALSE || (field.right > field.left && PtInRect(&field, pt));
}

static LRESULT CALLBACK comboListWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    const WNDPROC base = (WNDPROC)GetPropW(h, kBaseProcProp);
    if (msg == WM_MOUSEMOVE) {
        // While the list is open it holds the mouse, so every movement of the pointer reaches this
        // window wherever the pointer is. The cursor is made to follow the pointer here, so it does not
        // depend on which window the system asks through WM_SETCURSOR: the hand over the open list and
        // the drop-down's field, the ordinary pointer beyond.
        const LRESULT res = base ? CallWindowProcW(base, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
        POINT pt = {};
        GetCursorPos(&pt);
        SetCursor(LoadCursorW(nullptr, listHandAt(h, pt) ? IDC_HAND : IDC_ARROW));
        return res;
    }
    if (msg == WM_SETCURSOR) {
        // While the list is open it holds the pointer and is asked about the cursor wherever that is;
        // before this was answered, the hand stayed on after the pointer had left.
        POINT pt = {};
        GetCursorPos(&pt);
        SetCursor(LoadCursorW(nullptr, listHandAt(h, pt) ? IDC_HAND : IDC_ARROW));
        return TRUE;
    }
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP) {
        // While the list is open it holds the pointer, so the clicks that reach nothing else end here:
        // on the drop-down's field, on a row, or anywhere beyond.
        const LRESULT res = base ? CallWindowProcW(base, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
        listClosedByClick(h);
        return res;
    }
    if (msg == WM_NCPAINT && g_app) {
        DefWindowProcW(h, msg, wp, lp);   // validates the frame so nothing flickers
        HDC dc = GetWindowDC(h);
        if (dc) {
            RECT frame = {};
            GetWindowRect(h, &frame);
            const POINT origin = { frame.left, frame.top };
            RECT client = {};
            GetClientRect(h, &client);
            MapWindowPoints(h, nullptr, (POINT*)&client, 2);
            OffsetRect(&frame, -origin.x, -origin.y);
            OffsetRect(&client, -origin.x, -origin.y);
            ExcludeClipRect(dc, frame.left + 1, frame.top + 1, frame.right - 1, frame.bottom - 1);
            const bool dk = kuro_ui::isDark();
            HBRUSH fill = CreateSolidBrush(kuro_ui::cardBg(dk).ToCOLORREF());
            HBRUSH line = CreateSolidBrush(kuro_ui::border(dk).ToCOLORREF());
            FillRect(dc, &frame, fill);
            FrameRect(dc, &frame, line);
            DeleteObject(fill);
            DeleteObject(line);
            ReleaseDC(h, dc);
        }
        return 0;
    }
    if (msg == WM_NCDESTROY && base) SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)base);
    return base ? CallWindowProcW(base, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

static std::wstring comboItemText(HWND combo, int index) {
    const LRESULT len = SendMessageW(combo, CB_GETLBTEXTLEN, (WPARAM)index, 0);
    if (len <= 0) return std::wstring();
    std::wstring s((size_t)len + 1, L'\0');
    SendMessageW(combo, CB_GETLBTEXT, (WPARAM)index, (LPARAM)s.data());
    s.resize((size_t)len);
    return s;
}

// The closed field, painted whole and offscreen: tinted background, one hairline with rounded corners,
// the selected text, the arrow. An owner-drawn CBS_DROPDOWNLIST would draw its own raised frame and arrow
// button and only hand the text area to WM_DRAWITEM, so the stock painting is skipped entirely (see
// comboWndProc): a field drawn on top of it ended up inside the system chrome, and the chrome flashed
// on screen for a moment before being covered.
static void paintCombo(HWND h, HDC dc) {
    AppState* app = g_app;
    if (!app) return;
    RECT win = {};
    GetWindowRect(h, &win);
    // The whole control: its window rect is the closed field (field row plus the system frame around it);
    // the drop-down list is a separate window.
    const float w = (float)(win.right - win.left);
    const float hgt = (float)(win.bottom - win.top);
    if (w <= 0.0f || hgt <= 0.0f) return;
    const bool dk = app->settingsDark;
    const float k = kuro_ui::scale();
    const bool enabled = IsWindowEnabled(h) != FALSE;
    const bool active = enabled && (GetFocus() == h || SendMessageW(h, CB_GETDROPPEDSTATE, 0, 0) != 0);
    const float t = enabled ? hoverAmount(h) : 0.0f;   // hover eases in and out

    Offscreen buffer(dc, (int)std::lround(w), (int)std::lround(hgt));
    // The card colour goes everywhere first: it is what shows outside the field's rounded corners.
    RECT field = { 0, 0, (LONG)std::lround(w), (LONG)std::lround(hgt) };
    kuro_ui::paintCard(buffer.mem, field);

    Gdiplus::Graphics g(buffer.mem);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::GraphicsPath p;
    addGdipRoundedRect(p, 0.5f, 0.5f, w - 1.0f, hgt - 1.0f, 7.0f * k);
    // Inside the hairline the field takes the hover tint, so the corners stay the card's colour.
    Gdiplus::SolidBrush fieldFill(kuro_ui::mix(kuro_ui::cardBg(dk), kuro_ui::surfaceHover(dk), t));
    g.FillPath(&fieldFill, &p);
    // Border: firm while focused or open; otherwise it firms up a step under the pointer.
    Gdiplus::Color lineCol = kuro_ui::mix(kuro_ui::border(dk), kuro_ui::borderHover(dk), t);
    if (active) lineCol = kuro_ui::ink(dk);
    Gdiplus::Pen line(lineCol, 1.0f);
    g.DrawPath(&line, &p);
    kuro_ui::drawChevron(g, w - 15.0f * k, hgt * 0.5f, enabled ? kuro_ui::mix(kuro_ui::secondaryInk(dk), kuro_ui::ink(dk), t) : kuro_ui::disabledText(dk));

    std::wstring txt;
    const LRESULT sel = SendMessageW(h, CB_GETCURSEL, 0, 0);
    if (sel >= 0) txt = comboItemText(h, (int)sel);
    RECT trc = { (LONG)std::lround(10.0f * k), 0, (LONG)std::lround(w - 26.0f * k), (LONG)std::lround(hgt) };
    g.Flush();   // GDI+ draws in batches: settle the canvas before GDI draws on it and it is copied over
    kuro_ui::drawLabel(buffer.mem, app->settingsFont, txt, trc, (enabled ? kuro_ui::ink(dk) : kuro_ui::disabledText(dk)).ToCOLORREF());
    buffer.copyTo(0, 0);
}

// Paints the closed field whole, over whatever the stock control may have just drawn there.
static void repaintComboField(HWND h) {
    HDC dc = GetWindowDC(h);
    if (dc) {
        paintCombo(h, dc);
        ReleaseDC(h, dc);
    }
}

static LRESULT CALLBACK comboWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    const WNDPROC base = (WNDPROC)GetPropW(h, kBaseProcProp);
    if (msg == WM_MOUSELEAVE && handleHoverMessages(h, msg, wp, lp)) {
        // The control tracks the pointer for its own purposes: let it see the message too.
        return base ? CallWindowProcW(base, h, msg, wp, lp) : 0;
    }
    if (handleHoverMessages(h, msg, wp, lp)) return hoverAnswer(msg);
    switch (msg) {
        case WM_PAINT: {
            // The field is painted in one go by paintCombo(); the stock painting is skipped (see there).
            PAINTSTRUCT ps = {};
            BeginPaint(h, &ps);
            EndPaint(h, &ps);
            repaintComboField(h);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_NCPAINT: {
            // Validate the frame without letting the stock frame be drawn, then paint the field.
            HDC dc = GetDCEx(h, (HRGN)wp == (HRGN)1 ? nullptr : (HRGN)wp, DCX_WINDOW | DCX_INTERSECTRGN | DCX_VALIDATE | DCX_LOCKWINDOWUPDATE);
            if (dc) ReleaseDC(h, dc);
            repaintComboField(h);
            return 0;
        }
        case WM_SETFOCUS:
        case WM_KILLFOCUS: {
            // The border colour depends on focus, so the field has to be repainted when focus moves.
            const LRESULT res = base ? CallWindowProcW(base, h, msg, wp, lp) : 0;
            InvalidateRect(h, nullptr, FALSE);
            return res;
        }
        case WM_NCDESTROY:
            if (base) SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)base);
            break;
    }
    return base ? CallWindowProcW(base, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

static void frameComboList(HWND combo) {
    COMBOBOXINFO info = {};
    info.cbSize = sizeof(info);
    if (!GetComboBoxInfo(combo, &info) || !info.hwndList) return;
    HWND list = info.hwndList;
    SetWindowLongPtrW(list, GWL_STYLE, GetWindowLongPtrW(list, GWL_STYLE) | WS_BORDER);
    SetWindowLongPtrW(list, GWL_EXSTYLE, GetWindowLongPtrW(list, GWL_EXSTYLE) & ~(WS_EX_CLIENTEDGE | WS_EX_WINDOWEDGE));
    SetClassLongPtrW(list, GCL_STYLE, GetClassLongPtrW(list, GCL_STYLE) | CS_DROPSHADOW);
    SetWindowPos(list, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    SetPropW(list, kComboProp, (HANDLE)combo);
    subclassControl(list, comboListWndProc);
}

// Sizes a drop-down's list to what it holds: whole rows, and a scroll bar beyond a maximum. The height
// a drop-down is created with is only the ceiling for its list (see addCtrl); the height set here is
// the one the list opens with. Measured on this control: the list gets
// floor((height - field - 2) / row) rows, field being the item height of the closed part.
static void fitDropDownList(HWND combo) {
    if (SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0) != 0) return;   // not while it is open
    const int rows = (int)SendMessageW(combo, CB_GETCOUNT, 0, 0);
    const int rowH = std::max(1, (int)SendMessageW(combo, CB_GETITEMHEIGHT, 0, 0));
    const int field = (int)SendMessageW(combo, CB_GETITEMHEIGHT, (WPARAM)-1, 0);
    const int maxRows = 8;
    const int shown = std::clamp(rows, 1, maxRows);
    const int height = field + shown * rowH + 2 + (rowH - 1);   // the last term: slack below one more row
    RECT wr = {};
    GetWindowRect(combo, &wr);
    const int width = std::max(1L, wr.right - wr.left);
    SetWindowPos(combo, nullptr, 0, 0, width, height, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    // Resized, a closed drop-down keeps the new height as the height of its window, which would cover
    // the rows below it. Announcing the height of the field again makes the window go back to the
    // closed size; the new height stays with the list (measured on this control).
    SendMessageW(combo, CB_SETITEMHEIGHT, (WPARAM)-1, (LPARAM)field);
}

// True for a control that lies on the content card (between the tab bar and the footer line). It asks
// for the control's real position: the rcItem an owner-drawn button gets is relative to the button
// itself and says nothing about where the button lies.
static bool onSettingsCard(HWND ctl) {
    AppState* app = g_app;
    HWND win = ctl ? GetParent(ctl) : nullptr;
    if (!app || !win) return false;
    RECT cr = {};
    GetWindowRect(ctl, &cr);
    MapWindowPoints(nullptr, win, (POINT*)&cr, 2);
    RECT rc = {};
    GetClientRect(win, &rc);
    const float k = kuro_ui::scale();
    return cr.top >= std::lround(106.0f * k) && cr.bottom <= rc.bottom - std::lround(58.0f * k);
}

// The colour behind a control of the settings window: the card, or the window colour outside it.
static COLORREF settingsSurfaceColor(HWND ctl, bool dk) {
    if (onSettingsCard(ctl)) return kuro_ui::cardBg(dk).ToCOLORREF();
    return dk ? RGB(24, 24, 26) : RGB(255, 255, 255);
}

// --- Text field ----------------------------------------------------------------------------------------
// The one text field of the settings window (the proxy address) is an edit control that keeps all of its
// behaviour (typing, selection, the caret, its accessible role) and gets the frame of the drop-down
// fields: a hairline with rounded corners. Without it the field was invisible: a stock edit control draws
// a frame only for the sunken system border, which has no place among these controls.
// Up to textFieldFrame() px on every side of the control belong to the frame, not to its client area:
// enough for the rounded corners. The text starts further in, like the text of a drop-down.
static int textFieldFrame() { return std::max(1, (int)std::ceil(3.0f * kuro_ui::scale())); }

static int textFieldTextHeight(HWND h) {
    // The height of a line in the control's font.
    HDC dc = GetDC(h);
    int height = 0;
    if (dc) {
        HGDIOBJ old = SelectObject(dc, (HFONT)SendMessageW(h, WM_GETFONT, 0, 0));
        TEXTMETRICW tm = {};
        if (GetTextMetricsW(dc, &tm)) height = (int)tm.tmHeight;
        if (old) SelectObject(dc, old);
        ReleaseDC(h, dc);
    }
    return std::max(1, height);
}

// Paints the frame: everything of the control that lies outside its client area.
static void paintTextFieldFrame(HWND h, HDC dc) {
    AppState* app = g_app;
    if (!app) return;
    RECT win = {};
    GetWindowRect(h, &win);
    const int w = win.right - win.left, hgt = win.bottom - win.top;
    RECT client = {};
    GetClientRect(h, &client);
    const int fx = std::max(0, (w - (int)client.right) / 2), fy = std::max(0, (hgt - (int)client.bottom) / 2);
    if (w <= 0 || hgt <= 0 || fx <= 0 || fy <= 0) return;
    // Only the frame is copied back: the client area is what the control itself paints.
    HRGN frame = CreateRectRgn(0, 0, w, hgt);
    HRGN inner = CreateRectRgn(fx, fy, w - fx, hgt - fy);
    CombineRgn(frame, frame, inner, RGN_DIFF);
    DeleteObject(inner);
    const bool dk = app->settingsDark;
    const float k = kuro_ui::scale();
    const bool enabled = IsWindowEnabled(h) != FALSE;
    const bool active = enabled && GetFocus() == h;
    const float t = enabled ? hoverAmount(h) : 0.0f;
    {
        Offscreen buffer(dc, w, hgt);
        // The surface colour goes everywhere first: it is what shows outside the rounded corners.
        RECT all = { 0, 0, w, hgt };
        HBRUSH surface = CreateSolidBrush(settingsSurfaceColor(h, dk));
        FillRect(buffer.mem, &all, surface);
        DeleteObject(surface);

        Gdiplus::Graphics g(buffer.mem);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::GraphicsPath p;
        addGdipRoundedRect(p, 0.5f, 0.5f, (float)w - 1.0f, (float)hgt - 1.0f, 7.0f * k);
        // Border: firm while the field has the caret; otherwise it firms up a step under the pointer.
        Gdiplus::Color lineCol = kuro_ui::mix(kuro_ui::border(dk), kuro_ui::borderHover(dk), t);
        if (active) lineCol = kuro_ui::ink(dk);
        Gdiplus::Pen line(lineCol, 1.0f);
        g.DrawPath(&line, &p);
        g.Flush();
        SelectClipRgn(dc, frame);
        buffer.copyTo(0, 0);
        SelectClipRgn(dc, nullptr);
    }
    DeleteObject(frame);
}

static void repaintTextFieldFrame(HWND h) {
    HDC dc = GetWindowDC(h);
    if (dc) {
        paintTextFieldFrame(h, dc);
        ReleaseDC(h, dc);
    }
}

static void invalidateTextFieldFrame(HWND h) {
    RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME);
}

static LRESULT CALLBACK textFieldWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    const WNDPROC base = (WNDPROC)GetPropW(h, kBaseProcProp);
    switch (msg) {
        case WM_NCCALCSIZE: {
            const LRESULT res = base ? CallWindowProcW(base, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
            // The frame is taken from the client area on every side. Upright only what is left of the
            // row after a line of text, so that the text is never cut.
            RECT* r = wp ? &((NCCALCSIZE_PARAMS*)lp)->rgrc[0] : (RECT*)lp;
            const int rowH = (int)(r->bottom - r->top);
            const int f = textFieldFrame();
            const int fy = std::clamp((rowH - textFieldTextHeight(h)) / 2 - 1, 1, f);
            r->left += f;
            r->right -= f;
            r->top += fy;
            r->bottom -= fy;
            return res;
        }
        case WM_NCPAINT:
            // Validate the frame without letting anything else be drawn there, then paint it.
            if (HDC dc = GetDCEx(h, (HRGN)wp == (HRGN)1 ? nullptr : (HRGN)wp,
                                 DCX_WINDOW | DCX_INTERSECTRGN | DCX_VALIDATE | DCX_LOCKWINDOWUPDATE)) {
                ReleaseDC(h, dc);
            }
            repaintTextFieldFrame(h);
            return 0;
        case WM_NCHITTEST: {
            // The frame belongs to the field: a click on it moves the caret, like a click beside the text.
            const LRESULT res = base ? CallWindowProcW(base, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
            return res == HTCLIENT ? res : HTCLIENT;
        }
        case WM_MOUSEMOVE: {
            // The pointer is followed for the border only: the I-beam cursor stays the control's own.
            if (!GetPropW(h, kHoverTrackedProp)) {
                SetPropW(h, kHoverTrackedProp, (HANDLE)(INT_PTR)1);
                TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, h, 0 };
                TrackMouseEvent(&tme);
            }
            // While the text is being selected the control has the pointer and hears moves made far
            // outside itself: only a pointer over the field counts.
            RECT rc = {};
            GetClientRect(h, &rc);
            InflateRect(&rc, textFieldFrame(), textFieldFrame());
            const POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
            const bool inside = PtInRect(&rc, pt) != FALSE;
            if (inside != (GetPropW(h, kHoverProp) != nullptr)) {
                if (inside) SetPropW(h, kHoverProp, (HANDLE)(INT_PTR)1);
                else RemovePropW(h, kHoverProp);
                SetTimer(h, kHoverTimer, 16, nullptr);
            }
            break;
        }
        case WM_MOUSELEAVE:
            // The control may track the pointer for its own purposes: it sees this message too.
            RemovePropW(h, kHoverTrackedProp);
            if (RemovePropW(h, kHoverProp)) SetTimer(h, kHoverTimer, 16, nullptr);
            break;
        case WM_TIMER:
            if (stepHoverAnimation(h, msg, wp)) {
                invalidateTextFieldFrame(h);
                return 0;
            }
            break;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
        case WM_ENABLE:
            // The border depends on whether the field has the caret and can be typed in.
            {
                const LRESULT res = base ? CallWindowProcW(base, h, msg, wp, lp) : 0;
                invalidateTextFieldFrame(h);
                return res;
            }
        case WM_NCDESTROY:
            if (base) SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)base);
            break;
    }
    return base ? CallWindowProcW(base, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

// --- Text labels --------------------------------------------------------------------------------------
// A stock static draws in two steps: it erases its box, then draws the text. While a tab appears that
// shows as a blink. The label keeps its text, font and accessible role and draws itself in one step.
static void drawLabelControl(HWND h) {
    PAINTSTRUCT ps = {};
    HDC screen = BeginPaint(h, &ps);
    HWND parent = GetParent(h);
    if (parent) {
        RECT r = {};
        GetClientRect(h, &r);
        Offscreen buffer(screen, r.right - r.left, r.bottom - r.top);
        // The window says what lies behind the label and in which colour the text goes (the same
        // WM_CTLCOLORSTATIC answer the stock control got).
        HBRUSH bg = (HBRUSH)SendMessageW(parent, WM_CTLCOLORSTATIC, (WPARAM)buffer.mem, (LPARAM)h);
        if (bg) FillRect(buffer.mem, &r, bg);
        const LONG style = (LONG)GetWindowLongPtrW(h, GWL_STYLE);
        UINT flags = DT_SINGLELINE | DT_TOP;                       // the stock label starts at the top too
        switch (style & SS_TYPEMASK) {
            case SS_CENTER: flags |= DT_CENTER; break;
            case SS_RIGHT:  flags |= DT_RIGHT;  break;
            default:        flags |= DT_LEFT;   break;
        }
        const DWORD ellipsis = (DWORD)style & SS_ELLIPSISMASK;
        if (ellipsis) flags |= DT_EDITCONTROL | ((ellipsis == SS_PATHELLIPSIS) ? DT_PATH_ELLIPSIS : DT_END_ELLIPSIS);
        if (style & SS_NOPREFIX) flags |= DT_NOPREFIX;
        wchar_t txt[512] = {};
        GetWindowTextW(h, txt, 511);
        HGDIOBJ oldF = SelectObject(buffer.mem, (HGDIOBJ)SendMessageW(h, WM_GETFONT, 0, 0));
        DrawTextW(buffer.mem, txt, -1, &r, flags);
        if (oldF) SelectObject(buffer.mem, oldF);
        buffer.copyTo(0, 0);
    }
    EndPaint(h, &ps);
}

static LRESULT CALLBACK labelWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    const WNDPROC base = (WNDPROC)GetPropW(h, kBaseProcProp);
    switch (msg) {
        case WM_PAINT:
            drawLabelControl(h);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_NCDESTROY:
            if (base) SetWindowLongPtrW(h, GWLP_WNDPROC, (LONG_PTR)base);
            break;
    }
    return base ? CallWindowProcW(base, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

// --- Applying it to the controls showSettingsWindow() just created -----------------------------------
static HBRUSH g_settingsCardBrush = nullptr;   // background of the drop-down lists, colour of the content card

static BOOL CALLBACK restyleSettingsControl(HWND h, LPARAM) {
    if (isSwitchControl(h)) {
        subclassControl(h, switchWndProc);
        return TRUE;
    }
    if (buttonType(h) == BS_OWNERDRAW) {
        // Buttons and tabs are painted by WM_DRAWITEM; they only need the hover flag.
        subclassControl(h, hoverWndProc);
        return TRUE;
    }
    wchar_t cls[16] = {};
    GetClassNameW(h, cls, 16);
    if (wcscmp(cls, L"Static") == 0) {
        subclassControl(h, labelWndProc);
        return TRUE;
    }
    if (wcscmp(cls, L"ComboBox") == 0) {
        // The closed control is the field row plus the system frame around it. Size the row so the closed
        // control is exactly as tall as the 24 px buttons beside it (measure the frame, so this holds at any
        // scale); the rows of the open list get their own comfortable height.
        const LONG buttonH = std::lround(24.0f * kuro_ui::scale());
        SendMessageW(h, CB_SETITEMHEIGHT, (WPARAM)-1, (LPARAM)buttonH);
        RECT wr = {};
        GetWindowRect(h, &wr);
        const LONG frame = std::max(0L, (wr.bottom - wr.top) - buttonH);
        SendMessageW(h, CB_SETITEMHEIGHT, (WPARAM)-1, (LPARAM)std::max(8L, buttonH - frame));
        SendMessageW(h, CB_SETITEMHEIGHT, 0, (LPARAM)std::lround(26.0f * kuro_ui::scale()));
        subclassControl(h, comboWndProc);
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        frameComboList(h);
        fitDropDownList(h);
        g_settingsDropDowns.push_back(h);
    } else if (wcscmp(cls, L"Edit") == 0) {
        // The frame of the drop-down fields (see textFieldWndProc); the text starts as far in as theirs.
        subclassControl(h, textFieldWndProc);
        const int inset = std::max(1, (int)std::lround(10.0f * kuro_ui::scale()));
        const int margin = std::max(1, inset - textFieldFrame());
        SendMessageW(h, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(margin, margin));
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    return TRUE;
}

static void restyleSettingsControls(HWND win) {
    g_settingsDropDowns.clear();   // the window's controls are made anew every time it opens
    EnumChildWindows(win, restyleSettingsControl, 0);
    measureSwitchColumns(win);   // once every control exists: the columns depend on all the labels
}

void syncUpdateControls(AppState& app);   // defined with the update check, far below
bool startUpdateDownload(AppState& app, kuro_update::UpdateSource source);   // defined with the update windows, far below
void handleUpdateDownloadResult(AppState& app, UpdateDownloadResult& res);
std::wstring updateDownloadStatusText(const AppState& app, bool started, unsigned long long received, bool totalKnown, int permille);
void showUpdateChoiceWindow(AppState& app, bool remindOffered, bool bringToFront);

namespace settings_ui {
enum CtrlId : int {
    ID_COAT_COMBO = 2001,
    ID_BTN_DRESSING,
    ID_BTN_RENAME_SKIN,
    ID_BTN_DEL_SKIN,
    ID_BTN_BATCH_DEL_SKIN,
    ID_EYE_COMBO,
    ID_KB_COMBO,
    ID_BTN_IMPORT_KB,
    ID_SCALE_SCROLL,
    ID_SCALE_VAL,
    ID_ROT_SCROLL,
    ID_ROT_VAL,
    ID_BTN_ROT_ZERO,
    ID_CHK_FLIP,
    ID_CHK_OUTLINE,
    ID_BTN_OUTLINE_PRESET_0,
    ID_BTN_OUTLINE_PRESET_1,
    ID_BTN_OUTLINE_PRESET_2,
    ID_BTN_OUTLINE_PRESET_3,
    ID_BTN_OUTLINE_PRESET_4,
    ID_BTN_OUTLINE_CUSTOM,
    ID_BTN_RESET_POS,
    ID_CHK_DRAG_ANIM,
    ID_CHK_ANGER,
    ID_CHK_PET,
    ID_CHK_ALWAYS_HUNT,
    ID_CHK_BADGES,
    ID_GAMEPAD_COMBO,
    ID_CHK_MOUSE_BADGES,
    ID_CHK_LEGENDS,
    ID_CHK_MARQUEE,
    ID_MARQUEE_MODE_COMBO,
    ID_CHK_LEVEL_KEYBOARD,
    ID_CHK_SKIN_SWAP,
    ID_TYPING_LIMB_COMBO,
    ID_TABLET_COMBO,
    ID_KEY_SOUND_COMBO,
    ID_KEY_SOUND_VOLUME_COMBO,
    ID_PURR_MODE_COMBO,
    ID_PURR_VOLUME_COMBO,
    ID_CHK_MUTE_SOUNDS,
    ID_CHK_TOPMOST,
    ID_CHK_AUTOHIDE_FS,
    ID_CHK_AUTO_HEADPHONES,
    ID_CHK_CLICKTHROUGH,
    ID_CHK_AUTOSTART,
    ID_CHK_RUN_ADMIN,
    ID_BTN_RELAUNCH_ADMIN,
    ID_OBS_COMBO,
    ID_CHK_OBS_HIDE,
    ID_BTN_KB_DIR,
    ID_BTN_EDIT_MODE,
    ID_SKINS_DIR_PATH,
    ID_BTN_CHOOSE_SKINS_DIR,
    ID_BTN_OPEN_SKINS_DIR,
    ID_BTN_RESET_SKINS_DIR,
    ID_TAB_0,
    ID_TAB_1,
    ID_TAB_2,
    ID_NIGHT_MODE_COMBO,
    ID_REST_REMINDER_COMBO,
    ID_CHK_IDLE_FIDGETS,
    ID_BTN_STATS,
    ID_FIDGET_COMBO,       // the fidget to show: every one in turn, or a single one
    ID_BTN_FIDGET_SHOW,
    ID_FIDGET_STATUS,      // the line under them: which fidget is playing now
    ID_BTN_PLUGINS,        // the plugins menu, moved here from the tray
    ID_BTN_WORKSHOP,
    ID_BTN_WEBSITE,
    ID_BTN_CHANGELOG,
    ID_CHK_CHECK_UPDATES,   // the look for a newer release after the start (see the update check)
    ID_BTN_CHECK_UPDATES,   // looks for one now and tells what came of it
    ID_EDIT_UPDATE_PROXY,   // "host:port" that request goes through; empty = the network settings of Windows
    ID_HEADER_SUB
};

// Windows has no slider control in this window, so volume is a 5-step dropdown.
static constexpr int kKeySoundVolumeSteps = 5;
static constexpr int kKeySoundVolumeLevels[kKeySoundVolumeSteps] = {20, 40, 60, 80, 100};
static int keySoundVolumeIndex(int volume) {
    int best = 0;
    for (int i = 1; i < kKeySoundVolumeSteps; ++i)
        if (std::abs(kKeySoundVolumeLevels[i] - volume) < std::abs(kKeySoundVolumeLevels[best] - volume)) best = i;
    return best;
}

// The break reminder is a dropdown too: off, or after this many minutes of uninterrupted typing.
static constexpr int kRestReminderSteps = 5;
static constexpr int kRestReminderMinutes[kRestReminderSteps] = {0, 30, 45, 60, 90};
static int restReminderIndex(int minutes) {
    int best = 0;
    for (int i = 1; i < kRestReminderSteps; ++i)
        if (std::abs(kRestReminderMinutes[i] - minutes) < std::abs(kRestReminderMinutes[best] - minutes)) best = i;
    return best;
}

bool isWindowsDarkMode() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &hKey) != ERROR_SUCCESS) return false;
    DWORD val = 1, sz = sizeof(val);
    bool dark = (RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, nullptr, (LPBYTE)&val, &sz) == ERROR_SUCCESS && val == 0);
    RegCloseKey(hKey);
    return dark;
}

void applyDwmDarkTitleBar(HWND hwnd, bool dark) {
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) return;
    using Fn = HRESULT (WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    auto fn = (Fn)GetProcAddress(dwm, "DwmSetWindowAttribute");
    if (fn) {
        BOOL v = dark ? TRUE : FALSE;
        // 20 = DWMWA_USE_IMMERSIVE_DARK_MODE (Win10 2004+ / Win11); 19 = older Win10 1903/1909
        if (FAILED(fn(hwnd, 20, &v, sizeof(v)))) fn(hwnd, 19, &v, sizeof(v));
    }
    FreeLibrary(dwm);
}

void rebuildCombosAndSync(AppState& app) {
    HWND hwnd = app.settingsWnd;
    if (!hwnd) return;
    app.settingsUpdating = true;
    const int lang = app.settings.language;
    auto tr = [&](const wchar_t* zh, const wchar_t* eng, const wchar_t* ru) -> const wchar_t* { return pickLang(lang, zh, eng, ru); };

    // Coat / Skin combo (6 built-in + imported)
    HWND coatCb = GetDlgItem(hwnd, ID_COAT_COMBO);
    if (coatCb) {
        SendMessageW(coatCb, CB_RESETCONTENT, 0, 0);
        const wchar_t* builtins[6] = {
            tr(L"\u7ECF\u5178\u5C0F\u9ED1\u732B", L"Classic Black Cat", L"Классический чёрный кот"),
            tr(L"\u6316\u7164\u66B9\u7F57\u732B", L"Siamese Cat", L"Сиамский кот"),
            tr(L"\u7F8E\u77ED\u94F6\u864E\u6591", L"Silver Tabby Shorthair", L"Серебристый табби с белым"),
            tr(L"\u6A58\u767D\u732B", L"Orange & White Cat", L"Рыже-белый кот"),
            tr(L"\u5446\u732B", L"Dazed Cat", L"Растерянный кот"),
            tr(L"\u72F8\u82B1\u732B", L"Tabby Cat", L"Полосатый кот")
        };
        for (int i = 0; i < 6; ++i) SendMessageW(coatCb, CB_ADDSTRING, 0, (LPARAM)builtins[i]);
        int sel = (int)app.settings.coatTheme;
        for (size_t i = 0; i < app.skins.skins.size(); ++i) {
            SendMessageW(coatCb, CB_ADDSTRING, 0, (LPARAM)utf8ToWide(app.skins.displayName(app.skins.skins[i])).c_str());
            if (!app.settings.customSkin.empty() && app.skins.skins[i].id == app.settings.customSkin) {
                sel = 6 + (int)i;
            }
        }
        SendMessageW(coatCb, CB_SETCURSEL, (WPARAM)sel, 0);
        bool hasCustom = !app.settings.customSkin.empty() && app.skins.find(app.settings.customSkin) != nullptr;
        if (HWND hRen = GetDlgItem(hwnd, ID_BTN_RENAME_SKIN)) {
            EnableWindow(hRen, hasCustom ? TRUE : FALSE);
            InvalidateRect(hRen, nullptr, TRUE);
        }
        if (HWND hDel = GetDlgItem(hwnd, ID_BTN_DEL_SKIN)) {
            EnableWindow(hDel, hasCustom ? TRUE : FALSE);
            InvalidateRect(hDel, nullptr, TRUE);
        }
        if (HWND hBatch = GetDlgItem(hwnd, ID_BTN_BATCH_DEL_SKIN)) {
            size_t cnt = app.skins.skins.size();
            std::wstring bt = cnt > 0
                ? (lang == UI_LANG_EN ? (L"Batch Delete (" + std::to_wstring(cnt) + L")")
                   : lang == UI_LANG_RU ? (L"Удалить скины (" + std::to_wstring(cnt) + L")")
                      : (L"\u6279\u91CF\u5220\u9664\u76AE\u80A4 (" + std::to_wstring(cnt) + L")"))
                : std::wstring(tr(L"\u6279\u91CF\u5220\u9664\u76AE\u80A4", L"Batch Delete", L"Удалить скины"));
            SetWindowTextW(hBatch, bt.c_str());
            EnableWindow(hBatch, cnt > 0 ? TRUE : FALSE);
            InvalidateRect(hBatch, nullptr, TRUE);
        }
        if (HWND hSub = GetDlgItem(hwnd, ID_HEADER_SUB)) {
            std::wstring activeName = localizedSkinName(lang, activeSkin(app));
            size_t cnt = app.skins.skins.size();
            std::wstring sub = cnt > 0
                ? (lang == UI_LANG_EN ? (L"Active: " + activeName + L" \u00B7 " + std::to_wstring(cnt) + L" imported")
                   : lang == UI_LANG_RU ? (L"Текущий: " + activeName + L" \u00B7 импортировано: " + std::to_wstring(cnt))
                      : (L"\u5F53\u524D\u76AE\u80A4\uFF1A" + activeName + L" \u00B7 \u5DF2\u5BFC\u5165 " + std::to_wstring(cnt) + L" \u6B3E"))
                : (lang == UI_LANG_EN ? (L"Active: " + activeName)
                   : lang == UI_LANG_RU ? (L"Текущий: " + activeName)
                      : (L"\u5F53\u524D\u76AE\u80A4\uFF1A" + activeName));
            SetWindowTextW(hSub, sub.c_str());
        }
    }

    // Eye combo
    HWND eyeCb = GetDlgItem(hwnd, ID_EYE_COMBO);
    if (eyeCb) {
        SendMessageW(eyeCb, CB_RESETCONTENT, 0, 0);
        const wchar_t* eyes[7] = {
            tr(L"\u8367\u5149\u9EC4\u7EFF", L"Neon Chartreuse", L"Неоновый шартрёз"),
            tr(L"\u66B9\u7F57\u5B9D\u77F3\u84DD", L"Siamese Ice Blue", L"Сиамский ледяной голубой"),
            tr(L"\u7425\u73C0\u91D1\u77B3", L"Warm Amber", L"Тёплый янтарь"),
            tr(L"\u51B0\u6676\u6D45\u84DD", L"Ice Cyan", L"Ледяной циан"),
            tr(L"\u67D4\u548C\u7425\u73C0", L"Soft Amber", L"Мягкий янтарь"),
            tr(L"\u6DE1\u91D1\u9752\u7EFF", L"Golden Hazel", L"Золотисто-ореховый"),
            tr(L"\u6A44\u6984\u91D1", L"Olive Gold", L"Оливково-золотой")
        };
        for (int i = 0; i < 7; ++i) SendMessageW(eyeCb, CB_ADDSTRING, 0, (LPARAM)eyes[i]);
        SendMessageW(eyeCb, CB_SETCURSEL, (WPARAM)(int)app.settings.eyeTheme, 0);
    }

    // Keyboard combo (3 built-in + imported)
    app.kbLibrary.reload();
    HWND kbCb = GetDlgItem(hwnd, ID_KB_COMBO);
    if (kbCb) {
        SendMessageW(kbCb, CB_RESETCONTENT, 0, 0);
        const wchar_t* kbs[3] = {
            tr(L"\u7ECF\u5178\u5976\u767D\u6696\u9EC4", L"Classic Milk White", L"Классическая молочно-белая"),
            tr(L"\u6697\u591C\u6781\u5BA2\u9ED1", L"Midnight Hacker Black", L"Чёрная «Полночный хакер»"),
            tr(L"\u590D\u53E4\u5976\u6CB9\u7070", L"Retro Cream Gray", L"Ретро кремово-серая")
        };
        for (int i = 0; i < 3; ++i) SendMessageW(kbCb, CB_ADDSTRING, 0, (LPARAM)kbs[i]);
        int sel = (int)app.settings.keyboardTheme;
        for (size_t i = 0; i < app.kbLibrary.skins.size(); ++i) {
            SendMessageW(kbCb, CB_ADDSTRING, 0, (LPARAM)utf8ToWide(app.kbLibrary.skins[i].name).c_str());
            if (!app.settings.customKeyboard.empty() && app.kbLibrary.skins[i].id == app.settings.customKeyboard) {
                sel = 3 + (int)i;
            }
        }
        SendMessageW(kbCb, CB_SETCURSEL, (WPARAM)sel, 0);
    }

    // Scale & Rotation sliders
    int scalePct = std::clamp((int)std::lround(app.settings.scale * 100.0f), 45, 250);
    kuro_slider::setPos(GetDlgItem(hwnd, ID_SCALE_SCROLL), scalePct);
    wchar_t sBuf[32] = {};
    swprintf_s(sBuf, L"%d%%", scalePct);
    SetWindowTextW(GetDlgItem(hwnd, ID_SCALE_VAL), sBuf);

    int rotDeg = std::clamp((int)std::lround(app.settings.rotationDeg), -180, 180);
    kuro_slider::setPos(GetDlgItem(hwnd, ID_ROT_SCROLL), rotDeg);
    wchar_t rBuf[32] = {};
    swprintf_s(rBuf, L"%d\u00B0", rotDeg);
    SetWindowTextW(GetDlgItem(hwnd, ID_ROT_VAL), rBuf);

    auto setChk = [&](int id, bool v) {
        SendMessageW(GetDlgItem(hwnd, id), BM_SETCHECK, v ? BST_CHECKED : BST_UNCHECKED, 0);
    };
    // Every cat sound off: the two sound rows are greyed out below, since they have no effect then.
    const BOOL soundsOn = app.settings.muteAllSounds ? FALSE : TRUE;
    setChk(ID_CHK_MUTE_SOUNDS, app.settings.muteAllSounds);
    setChk(ID_CHK_FLIP, app.settings.flipHorizontal);
    setChk(ID_CHK_OUTLINE, app.settings.whiteOutline);
    for (int sid = ID_BTN_OUTLINE_PRESET_0; sid <= ID_BTN_OUTLINE_CUSTOM; ++sid) {
        if (HWND sw = GetDlgItem(hwnd, sid)) {
            EnableWindow(sw, app.settings.whiteOutline ? TRUE : FALSE);
            InvalidateRect(sw, nullptr, FALSE);
        }
    }
    setChk(ID_CHK_DRAG_ANIM, app.settings.enableDragAnimation);
    setChk(ID_CHK_ANGER, app.settings.enableAnger);
    setChk(ID_CHK_PET, app.settings.petInteraction);
    setChk(ID_CHK_ALWAYS_HUNT, app.settings.alwaysHunt);
    setChk(ID_CHK_BADGES, app.settings.showKeyBadges);
    SendDlgItemMessageW(hwnd,ID_GAMEPAD_COMBO,CB_SETCURSEL,app.settings.gamepad.mode,0);
    setChk(ID_CHK_MOUSE_BADGES, app.settings.showMouseBadges);
    setChk(ID_CHK_LEGENDS, app.settings.showKeyLegends);
    setChk(ID_CHK_MARQUEE, app.settings.keyboardMarquee);
    SendMessageW(GetDlgItem(hwnd, ID_MARQUEE_MODE_COMBO), CB_SETCURSEL,
        (WPARAM)std::clamp(app.settings.marqueeMode, 0, 3), 0);
    EnableWindow(GetDlgItem(hwnd, ID_MARQUEE_MODE_COMBO), app.settings.keyboardMarquee ? TRUE : FALSE);
    setChk(ID_CHK_LEVEL_KEYBOARD, app.settings.levelKeyboard);
    setChk(ID_CHK_SKIN_SWAP, app.settings.skinSwapAnimation);
    setChk(ID_CHK_TOPMOST, app.settings.alwaysOnTop);
    setChk(ID_CHK_AUTOHIDE_FS, app.settings.autoHideFullscreen);
    setChk(ID_CHK_AUTO_HEADPHONES, app.settings.autoHeadphonesOnMusic);
    setChk(ID_CHK_IDLE_FIDGETS, app.settings.idleFidgets);
    setChk(ID_CHK_CLICKTHROUGH, app.settings.fullClickThrough);
    setChk(ID_CHK_AUTOSTART, isAutoStartEnabled());
    setChk(ID_CHK_RUN_ADMIN, app.settings.runAsAdmin);
    setChk(ID_CHK_OBS_HIDE, app.settings.obsHideDesktop);
    EnableWindow(GetDlgItem(hwnd, ID_CHK_OBS_HIDE), app.settings.obsCaptureMode == 1);
    EnableWindow(GetDlgItem(hwnd, ID_BTN_RELAUNCH_ADMIN), !app.isElevated);
    setChk(ID_CHK_CHECK_UPDATES, app.settings.checkUpdates);
    // The proxy field keeps what is being typed in it: it is only filled in from the settings when
    // nobody is typing. The check button and the field then take their state from the setting and
    // from the check that may be running.
    if (HWND hProxy = GetDlgItem(hwnd, ID_EDIT_UPDATE_PROXY)) {
        if (GetFocus() != hProxy) SetWindowTextW(hProxy, utf8ToWide(app.settings.updateProxy).c_str());
    }
    syncUpdateControls(app);

    int limbIdx = app.settings.footEasterEgg
        ? (app.settings.tailEasterEgg ? 0 : 1)
        : (app.settings.tailEasterEgg ? 2 : 3);
    SendMessageW(GetDlgItem(hwnd, ID_TYPING_LIMB_COMBO), CB_SETCURSEL, (WPARAM)limbIdx, 0);
    SendMessageW(GetDlgItem(hwnd, ID_TABLET_COMBO), CB_SETCURSEL, (WPARAM)app.settings.tabletMode, 0);
    SendMessageW(GetDlgItem(hwnd, ID_KEY_SOUND_COMBO), CB_SETCURSEL, (WPARAM)app.settings.keySoundProfile, 0);
    SendMessageW(GetDlgItem(hwnd, ID_KEY_SOUND_VOLUME_COMBO), CB_SETCURSEL,
                 (WPARAM)keySoundVolumeIndex(app.settings.keySoundVolume), 0);
    EnableWindow(GetDlgItem(hwnd, ID_KEY_SOUND_COMBO), soundsOn);
    EnableWindow(GetDlgItem(hwnd, ID_KEY_SOUND_VOLUME_COMBO), soundsOn && app.settings.keySoundProfile != 0);
    SendMessageW(GetDlgItem(hwnd, ID_PURR_MODE_COMBO), CB_SETCURSEL, (WPARAM)app.settings.purrMode, 0);
    SendMessageW(GetDlgItem(hwnd, ID_PURR_VOLUME_COMBO), CB_SETCURSEL,
                 (WPARAM)keySoundVolumeIndex(app.settings.purrVolume), 0);
    EnableWindow(GetDlgItem(hwnd, ID_PURR_MODE_COMBO), soundsOn);
    EnableWindow(GetDlgItem(hwnd, ID_PURR_VOLUME_COMBO), soundsOn && app.settings.purrMode != 0);
    SendMessageW(GetDlgItem(hwnd, ID_OBS_COMBO), CB_SETCURSEL, (WPARAM)app.settings.obsCaptureMode, 0);
    SendMessageW(GetDlgItem(hwnd, ID_NIGHT_MODE_COMBO), CB_SETCURSEL, (WPARAM)companion::clampNightMode(app.settings.nightMode), 0);
    SendMessageW(GetDlgItem(hwnd, ID_REST_REMINDER_COMBO), CB_SETCURSEL, (WPARAM)restReminderIndex(app.settings.restReminderMinutes), 0);

    if (HWND hDir = GetDlgItem(hwnd, ID_SKINS_DIR_PATH)) {
        SetWindowTextW(hDir, SkinLibrary::dir().c_str());
    }
    if (HWND hResetDir = GetDlgItem(hwnd, ID_BTN_RESET_SKINS_DIR)) {
        EnableWindow(hResetDir, SkinLibrary::isUsingCustomDir() ? TRUE : FALSE);
        InvalidateRect(hResetDir, nullptr, TRUE);
    }

    // The fidgets to show on request. A skin whose front paws are drawn by a rig of their own
    // (douni, beagle) only gets the fidgets that leave the paws alone, so the list follows the skin.
    if (HWND fidgetCb = GetDlgItem(hwnd, ID_FIDGET_COMBO)) {
        const LRESULT before = SendMessageW(fidgetCb, CB_GETCURSEL, 0, 0);
        const int chosen = before == CB_ERR ? companion::FidgetShowcase::kAll
                                            : int(SendMessageW(fidgetCb, CB_GETITEMDATA, before, 0));
        SendMessageW(fidgetCb, CB_RESETCONTENT, 0, 0);
        auto addFidget = [&](const std::wstring& text, int choice) {
            const LRESULT i = SendMessageW(fidgetCb, CB_ADDSTRING, 0, (LPARAM)text.c_str());
            SendMessageW(fidgetCb, CB_SETITEMDATA, i, (LPARAM)choice);
        };
        addFidget(tr(L"依次播放全部动作", L"Every fidget in turn", L"Все движения по очереди"), companion::FidgetShowcase::kAll);
        int select = 0, index = 1;
        for (int c = 0; c < companion::kFidgetChoiceCount; ++c) {
            if (!app.physics.fidgetsMovePaws && companion::fidgetNeedsPaw(c)) continue;
            addFidget(utf8ToWide(companion::kFidgetNames[c].ru), c);   // the interface is always Russian
            if (c == chosen) select = index;
            ++index;
        }
        // The red-dot game closes the show. It needs no paw of the skin's own, so every skin has it.
        addFidget(utf8ToWide(companion::kLaserName.ru), companion::FidgetShowcase::kLaserChoice);
        if (chosen == companion::FidgetShowcase::kLaserChoice) select = index;
        SendMessageW(fidgetCb, CB_SETCURSEL, (WPARAM)select, 0);
    }

    // The skin and keyboard lists change in length: every list is sized to what it holds now.
    for (HWND c : g_settingsDropDowns) fitDropDownList(c);

    app.settingsUpdating = false;
}

bool pickFolderDialog(HWND owner, const wchar_t* title, const std::wstring& initialDir, std::wstring& outPath) {
    outPath.clear();
    using CoInitExFn = HRESULT (WINAPI*)(LPVOID, DWORD);
    using CoCreateInstFn = HRESULT (WINAPI*)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID*);
    using CoTaskMemFreeFn = void (WINAPI*)(LPVOID);
    using CoUninitFn = void (WINAPI*)();
    if (HMODULE ole = LoadLibraryW(L"ole32.dll")) {
        auto pCoInit = (CoInitExFn)(void*)GetProcAddress(ole, "CoInitializeEx");
        auto pCoCreate = (CoCreateInstFn)(void*)GetProcAddress(ole, "CoCreateInstance");
        auto pCoFree = (CoTaskMemFreeFn)(void*)GetProcAddress(ole, "CoTaskMemFree");
        auto pCoUninit = (CoUninitFn)(void*)GetProcAddress(ole, "CoUninitialize");
        if (pCoInit && pCoCreate && pCoFree && pCoUninit) {
            static const GUID kCLSID_FileOpenDialog = {0xDC1C5A9C, 0xE88A, 0x4DDE, {0xA5, 0xA1, 0x60, 0xF8, 0x2A, 0x20, 0xAE, 0xF7}};
            static const GUID kIID_IFileDialog      = {0x42F85136, 0xDB7E, 0x439C, {0x85, 0xF1, 0xE4, 0x07, 0x5D, 0x13, 0x5F, 0xC8}};
            static const GUID kIID_IShellItem       = {0x43826D1E, 0xE718, 0x42EE, {0xBC, 0x55, 0xA1, 0xE2, 0x61, 0xC3, 0x7B, 0xFE}};
            HRESULT hrInit = pCoInit(nullptr, 0x2 | 0x4);
            bool needUninit = SUCCEEDED(hrInit);
            if (SUCCEEDED(hrInit) || hrInit == RPC_E_CHANGED_MODE) {
                IFileDialog* pfd = nullptr;
                if (SUCCEEDED(pCoCreate(kCLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, kIID_IFileDialog, (void**)&pfd)) && pfd) {
                    DWORD opts = 0;
                    if (SUCCEEDED(pfd->GetOptions(&opts))) {
                        pfd->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
                    }
                    if (title) pfd->SetTitle(title);
                    if (!initialDir.empty()) {
                        using SHCreateItemFn = HRESULT (WINAPI*)(PCWSTR, IBindCtx*, REFIID, void**);
                        if (HMODULE sh32 = GetModuleHandleW(L"shell32.dll")) {
                            auto pCreateItem = (SHCreateItemFn)(void*)GetProcAddress(sh32, "SHCreateItemFromParsingName");
                            IShellItem* initItem = nullptr;
                            if (pCreateItem && SUCCEEDED(pCreateItem(initialDir.c_str(), nullptr, kIID_IShellItem, (void**)&initItem)) && initItem) {
                                pfd->SetFolder(initItem);
                                initItem->Release();
                            }
                        }
                    }
                    bool picked = false;
                    if (SUCCEEDED(pfd->Show(owner))) {
                        IShellItem* item = nullptr;
                        if (SUCCEEDED(pfd->GetResult(&item)) && item) {
                            PWSTR psz = nullptr;
                            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &psz)) && psz) {
                                outPath = psz;
                                pCoFree(psz);
                                picked = !outPath.empty();
                            }
                            item->Release();
                        }
                    }
                    pfd->Release();
                    if (needUninit) pCoUninit();
                    FreeLibrary(ole);
                    return picked;
                }
                if (needUninit) pCoUninit();
            }
        }
        FreeLibrary(ole);
    }
    BROWSEINFOW bi = {};
    bi.hwndOwner = owner;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return false;
    wchar_t buf[MAX_PATH] = {0};
    bool ok = SHGetPathFromIDListW(pidl, buf) != FALSE && buf[0] != L'\0';
    if (ok) outPath = buf;
    if (HMODULE ole = LoadLibraryW(L"ole32.dll")) {
        auto pCoFree = (CoTaskMemFreeFn)(void*)GetProcAddress(ole, "CoTaskMemFree");
        if (pCoFree) pCoFree(pidl);
        FreeLibrary(ole);
    }
    return ok;
}
} // namespace settings_ui

void showSettingsWindow(AppState& app);
static void fillGamepadSettings(HWND combo,int lang);

void refreshSettingsWindow(AppState& app) {
    if (app.settingsWnd && IsWindow(app.settingsWnd)) {
        settings_ui::rebuildCombosAndSync(app);
    }
}

void applySkinsDirectory(AppState& app, const std::wstring& dirW) {
    std::wstring cleaned = SkinLibrary::trimmedDir(dirW);
    SkinLibrary::customDir() = cleaned;
    app.settings.customSkinsDir = wideToUtf8(cleaned);
    app.settings.saveToRegistry();
    app.skins.reload();
    refreshDressingRoom(app);
    refreshSettingsWindow(app);
}

void switchSettingsTab(AppState& app, int tab) {
    app.settingsTab = std::clamp(tab, 0, 2);
    HWND win = (app.settingsWnd && IsWindow(app.settingsWnd)) ? app.settingsWnd : nullptr;
    // While the window is on screen its controls are shown and hidden without any repaint by the
    // system: hiding a control made the system wipe its area at once, and the card stayed blank until
    // the new tab's controls were drawn. Afterwards the window is repainted as a whole, in one go.
    const UINT redraw = (win && IsWindowVisible(win)) ? SWP_NOREDRAW : 0;
    for (int t = 0; t < 3; ++t) {
        const UINT cmd = (t == app.settingsTab) ? SWP_SHOWWINDOW : SWP_HIDEWINDOW;
        for (HWND c : app.settingsTabCtrls[t]) {
            if (c && IsWindow(c)) {
                SetWindowPos(c, nullptr, 0, 0, 0, 0, cmd | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | redraw);
            }
        }
    }
    if (win) {
        for (int id : { settings_ui::ID_TAB_0, settings_ui::ID_TAB_1, settings_ui::ID_TAB_2 }) {
            if (HWND tb = GetDlgItem(win, id)) InvalidateRect(tb, nullptr, redraw ? FALSE : TRUE);
        }
        if (redraw) {
            RedrawWindow(win, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
        } else {
            InvalidateRect(win, nullptr, TRUE);
        }
    }
}

static void addGdipRoundedRect(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    float d = std::min(r * 2.0f, std::min(w, h));
    if (d <= 0.5f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

// The plugins menu of the Settings window (the «Плагины…» button): the plugins found, each one
// switched on or off, then deleting, importing, the folder and the market.
HMENU buildPluginMenu(AppState& app) {
    HMENU pluginMenu = CreatePopupMenu();
    const int lang = app.settings.language;
    auto tr = [&](const wchar_t* zh, const wchar_t* eng, const wchar_t* ru) -> const wchar_t* { return pickLang(lang, zh, eng, ru); };
    size_t listedPlugins = std::min<size_t>(app.plugins.plugins.size(), CMD_SKIN_RANGE);
    for (size_t i = 0; i < listedPlugins; ++i) {
        const auto& p = app.plugins.plugins[i];
        std::wstring label = utf8ToWide(p.spec.manifest.localizedName(app.settings.language));
        AppendMenuW(pluginMenu, MF_STRING | (p.enabled ? MF_CHECKED : 0),
                    CMD_PLUGIN_TOGGLE_BASE + (UINT)i, label.c_str());
    }
    if (listedPlugins > 0) {
        AppendMenuW(pluginMenu, MF_SEPARATOR, 0, nullptr);
        HMENU delPluginMenu = CreatePopupMenu();
        for (size_t i = 0; i < listedPlugins; ++i) {
            std::wstring label = L"\U0001F5D1 " + utf8ToWide(app.plugins.plugins[i].spec.manifest.localizedName(app.settings.language));
            AppendMenuW(delPluginMenu, MF_STRING, CMD_PLUGIN_DELETE_BASE + (UINT)i, label.c_str());
        }
        AppendMenuW(pluginMenu, MF_POPUP, (UINT_PTR)delPluginMenu,
                    tr(L"\U0001F5D1 删除插件…", L"\U0001F5D1 Delete Plugin...", L"\U0001F5D1 Удалить плагин..."));
        AppendMenuW(pluginMenu, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(pluginMenu, MF_STRING, CMD_PLUGIN_IMPORT,
                tr(L"导入插件 (.kuroplugin)…", L"Import Plugin (.kuroplugin)...", L"Импорт плагина (.kuroplugin)..."));
    AppendMenuW(pluginMenu, MF_STRING, CMD_PLUGIN_OPEN_FOLDER,
                tr(L"打开插件目录", L"Open Plugins Folder", L"Открыть папку плагинов"));
    AppendMenuW(pluginMenu, MF_STRING, CMD_PLUGIN_OPEN_MARKET,
                tr(L"浏览插件市场…", L"Browse Plugin Market...", L"Открыть магазин плагинов..."));
    return pluginMenu;
}

// The commands of the plugins menu, and the wardrobe and the Skin Workshop that were tray commands
// before. Returns true if cmd was one of them.
bool handleMenuCommand(AppState& app, UINT cmd) {
    switch (cmd) {
        case CMD_IMPORT_SKIN:
            showDressingRoom(app);
            return true;
        case CMD_OPEN_WORKSHOP:
            ShellExecuteW(nullptr, L"open", L"https://workshop.kurocat.cc/", nullptr, nullptr, SW_SHOWNORMAL);
            return true;
        case CMD_PLUGIN_IMPORT:
            choosePluginFile(app);
            return true;
        case CMD_PLUGIN_OPEN_FOLDER:
            app.plugins.ensureDirectory();
            ShellExecuteW(nullptr, L"open", app.plugins.directoryWide().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return true;
        case CMD_PLUGIN_OPEN_MARKET:
            ShellExecuteW(nullptr, L"open", L"https://workshop.kurocat.cc/#plugins", nullptr, nullptr, SW_SHOWNORMAL);
            return true;
        default:
            if (cmd >= CMD_PLUGIN_TOGGLE_BASE && cmd < CMD_PLUGIN_TOGGLE_BASE + CMD_SKIN_RANGE && cmd - CMD_PLUGIN_TOGGLE_BASE < app.plugins.plugins.size()) {
                const auto& p = app.plugins.plugins[cmd - CMD_PLUGIN_TOGGLE_BASE];
                app.plugins.setEnabled(p.spec.manifest.id, !p.enabled);
                app.pluginRuntime.syncWithLibrary(app.plugins);
                app.forceRedraw = true;
                return true;
            }
            if (cmd >= CMD_PLUGIN_DELETE_BASE && cmd < CMD_PLUGIN_DELETE_BASE + CMD_SKIN_RANGE && cmd - CMD_PLUGIN_DELETE_BASE < app.plugins.plugins.size()) {
                std::string pid = app.plugins.plugins[cmd - CMD_PLUGIN_DELETE_BASE].spec.manifest.id;
                app.plugins.remove(pid);
                app.pluginRuntime.syncWithLibrary(app.plugins);
                app.forceRedraw = true;
                return true;
            }
            return false;
    }
}

// Opens the plugins menu under the «Плагины…» button of the Settings window and carries out the
// command chosen there.
void showPluginMenu(AppState& app, HWND button) {
    HMENU menu = buildPluginMenu(app);
    RECT r = {};
    GetWindowRect(button, &r);
    POINT pt = { r.left, r.bottom + 1 };
    // The menu belongs to the Settings window: it closes when the window loses the foreground.
    HWND owner = app.settingsWnd ? app.settingsWnd : button;
    SetForegroundWindow(owner);
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_LEFTBUTTON, pt.x, pt.y, 0, owner, nullptr);
    PostMessageW(owner, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (!cmd) return;
    handleMenuCommand(app, cmd);
    refreshSettingsWindow(app);
}

void showChangelogWindow(AppState& app);   // the «Что нового» button of the Settings window
void startManualUpdateCheck(AppState& app); // the «Проверить обновления» button of the Settings window
void readProxyField(AppState& app);         // the proxy field of the Settings window, when it is left

LRESULT CALLBACK settingsWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AppState* app = g_app;
    switch (msg) {
        case WM_ERASEBKGND:
            // WM_PAINT draws the whole window in one step. Erasing first and drawing afterwards left the
            // tab bar, the card and its border missing for a moment whenever the window repainted.
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            HDC screen = BeginPaint(hwnd, &ps);
            if (app) {
                float k = app->settingsScale > 0.1f ? app->settingsScale : 1.0f;
                auto px = [&](float v) { return v * k; };
                bool dk = app->settingsDark;
                RECT crc = {};
                GetClientRect(hwnd, &crc);
                float cw = (float)(crc.right - crc.left);
                float ch = (float)(crc.bottom - crc.top);

                Offscreen buffer(screen, (int)cw, (int)ch);
                HDC hdc = buffer.mem;   // everything below is drawn offscreen and copied over at the end
                RECT all = { 0, 0, (LONG)cw, (LONG)ch };
                if (app->settingsBgBrush) FillRect(hdc, &all, app->settingsBgBrush);

                Gdiplus::Graphics g(hdc);
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

                // 1. Subtle version pill (top-right, no logo)
                {
                    float pw = px(54), ph = px(20);
                    float rx = cw - px(20) - pw, ry = px(14);
                    Gdiplus::GraphicsPath p;
                    addGdipRoundedRect(p, rx, ry, pw, ph, px(6));
                    Gdiplus::SolidBrush br(dk ? Gdiplus::Color(255, 42, 42, 46) : Gdiplus::Color(255, 244, 244, 246));
                    g.FillPath(&br, &p);
                    RECT trc = { (LONG)rx, (LONG)ry, (LONG)(rx + pw), (LONG)(ry + ph) };
                    SetBkMode(hdc, TRANSPARENT);
                    SetTextColor(hdc, dk ? RGB(152, 152, 159) : RGB(110, 110, 115));
                    HGDIOBJ oldF = app->settingsSubFont ? SelectObject(hdc, app->settingsSubFont) : nullptr;
                    std::wstring verTxt = std::wstring(L"v") + APP_VERSION;
                    DrawTextW(hdc, verTxt.c_str(), -1, &trc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                    if (oldF) SelectObject(hdc, oldF);
                }

                // 2. Segmented 3-Tab track
                {
                    float tx = px(20), ty = px(62), tw = cw - px(40), th = px(32);
                    Gdiplus::GraphicsPath p;
                    addGdipRoundedRect(p, tx, ty, tw, th, px(9));
                    Gdiplus::SolidBrush br(dk ? Gdiplus::Color(255, 42, 42, 46) : Gdiplus::Color(255, 244, 244, 246));
                    g.FillPath(&br, &p);
                }

                // 3. Clean white content card with hairline border
                {
                    float cx = px(20), cy = px(106), cardW = cw - px(40), cardH = ch - px(106) - px(58);
                    Gdiplus::GraphicsPath p;
                    addGdipRoundedRect(p, cx + 0.5f, cy + 0.5f, cardW - 1.0f, cardH - 1.0f, px(10));
                    Gdiplus::SolidBrush fill(dk ? Gdiplus::Color(255, 32, 32, 35) : Gdiplus::Color(255, 255, 255, 255));
                    Gdiplus::Pen border(dk ? Gdiplus::Color(255, 54, 54, 60) : Gdiplus::Color(255, 230, 230, 235), 1.0f);
                    g.FillPath(&fill, &p);
                    g.DrawPath(&border, &p);
                }

                // 4. Footer hairline divider
                {
                    float fy = ch - px(50);
                    Gdiplus::Pen divPen(dk ? Gdiplus::Color(255, 45, 45, 50) : Gdiplus::Color(255, 240, 240, 243), 1.0f);
                    g.DrawLine(&divPen, px(20), fy, cw - px(20), fy);
                }
                g.Flush();   // GDI+ draws in batches: settle the canvas before it is copied over
                buffer.copyTo(0, 0);
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN:
            if (app && app->settingsBgBrush) {
                HDC hdc = (HDC)wParam;
                HWND ctl = (HWND)lParam;
                int cid = ctl ? GetDlgCtrlID(ctl) : 0;
                bool isMuted = (cid == settings_ui::ID_HEADER_SUB || cid == settings_ui::ID_SKINS_DIR_PATH
                             || cid == settings_ui::ID_SCALE_VAL || cid == settings_ui::ID_ROT_VAL);
                SetBkMode(hdc, TRANSPARENT);
                if (isMuted) {
                    SetTextColor(hdc, app->settingsDark ? RGB(152, 152, 159) : RGB(110, 110, 115));
                } else {
                    SetTextColor(hdc, app->settingsDark ? RGB(245, 245, 247) : RGB(19, 19, 22));
                }
                // A label fills its box with this brush before drawing its text. Labels on the content
                // card take the card's colour: in dark mode the window background is darker than the
                // card, and the box would show. The header labels keep the window colour.
                const bool onCard = ctl && g_settingsCardBrush && onSettingsCard(ctl);
                return (LRESULT)(onCard ? g_settingsCardBrush : app->settingsBgBrush);
            }
            break;
        case WM_CTLCOLOREDIT:
            // The proxy field takes the colour of the surface it lies on, in both themes; its text is
            // muted while the field cannot be typed in.
            if (app && g_settingsCardBrush) {
                const bool enabled = IsWindowEnabled((HWND)lParam) != FALSE;
                SetTextColor((HDC)wParam, (enabled ? kuro_ui::ink(app->settingsDark) : kuro_ui::disabledText(app->settingsDark)).ToCOLORREF());
                SetBkColor((HDC)wParam, settingsSurfaceColor((HWND)lParam, app->settingsDark));
                return (LRESULT)(onSettingsCard((HWND)lParam) ? g_settingsCardBrush : app->settingsBgBrush);
            }
            break;
        case WM_CTLCOLORLISTBOX:
            // Background of the open drop-down lists (their items are painted over it in WM_DRAWITEM).
            if (app && g_settingsCardBrush) {
                SetBkColor((HDC)wParam, kuro_ui::cardBg(app->settingsDark).ToCOLORREF());
                SetTextColor((HDC)wParam, kuro_ui::ink(app->settingsDark).ToCOLORREF());
                return (LRESULT)g_settingsCardBrush;
            }
            break;
        case WM_HSCROLL: {
            if (!app || app->settingsUpdating) return 0;
            HWND sb = (HWND)lParam;
            int id = GetDlgCtrlID(sb);
            int cur = kuro_slider::getPos(sb);
            int lo = 0, hi = 100;
            kuro_slider::getRange(sb, lo, hi);
            int stepSmall = (id == settings_ui::ID_ROT_SCROLL) ? 1 : 2;
            int stepPage = (id == settings_ui::ID_ROT_SCROLL) ? 15 : 10;
            switch (LOWORD(wParam)) {
                case SB_LINELEFT: cur -= stepSmall; break;
                case SB_LINERIGHT: cur += stepSmall; break;
                case SB_PAGELEFT: cur -= stepPage; break;
                case SB_PAGERIGHT: cur += stepPage; break;
                case SB_THUMBTRACK:
                case SB_THUMBPOSITION: cur = (short)HIWORD(wParam); break;
                default: return 0;
            }
            cur = std::clamp(cur, lo, hi);
            kuro_slider::setPos(sb, cur);
            if (id == settings_ui::ID_SCALE_SCROLL) {
                app->settings.scale = (float)cur / 100.0f;
                applyWindowScaleAndPosition(*app, true, true);
                wchar_t buf[32] = {};
                swprintf_s(buf, L"%d%%", cur);
                SetWindowTextW(GetDlgItem(hwnd, settings_ui::ID_SCALE_VAL), buf);
            } else if (id == settings_ui::ID_ROT_SCROLL) {
                if (std::abs(cur) <= 3) cur = 0;
                else if (std::abs(cur - 90) <= 3) cur = 90;
                else if (std::abs(cur + 90) <= 3) cur = -90;
                kuro_slider::setPos(sb, cur);
                app->settings.rotationDeg = (float)cur;
                app->settings.saveToRegistry();
                wchar_t buf[32] = {};
                swprintf_s(buf, L"%d\u00B0", cur);
                SetWindowTextW(GetDlgItem(hwnd, settings_ui::ID_ROT_VAL), buf);
            }
            return 0;
        }
        case WM_DRAWITEM: {
            auto* dis = (DRAWITEMSTRUCT*)lParam;
            if (dis && app) {
                using namespace settings_ui;
                int cid = (int)dis->CtlID;
                bool dk = app->settingsDark;
                bool disabled = (dis->itemState & ODS_DISABLED) != 0;
                bool pressed = (dis->itemState & ODS_SELECTED) != 0;
                const float hoverT = disabled ? 0.0f : hoverAmount(dis->hwndItem);   // hover eases in and out
                float k = app->settingsScale > 0.1f ? app->settingsScale : 1.0f;

                RECT r = dis->rcItem;
                float w = (float)(r.right - r.left);
                float h = (float)(r.bottom - r.top);

                // Drop-downs: the rows of the open list are drawn here, offscreen like everything else in
                // this window. The closed field is painted as a whole by paintCombo(). Everything below is
                // the owner-drawn tab and button code.
                if (dis->CtlType == ODT_COMBOBOX) {
                    if (dis->itemState & ODS_COMBOBOXEDIT) {
                        // The stock control asks its owner to draw the closed field at moments when it
                        // has just wiped that field itself, in its own colours: white. That happens when
                        // a row was chosen while the drop-down has the focus, and the wipe stayed on
                        // screen (a white field without its text). The field is painted whole here, as
                        // on every repaint.
                        if (HWND combo = dis->hwndItem) RedrawWindow(combo, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
                        return TRUE;
                    }
                    if (dis->itemID == (UINT)-1) return TRUE;   // the list's own request above its first row
                    // A row of the open list. Its rectangle comes in the coordinates of the list; the row
                    // is drawn into the buffer in the buffer's own coordinates (which start at 0, 0)
                    // and copied to where the rectangle is.
                    const RECT cr = dis->rcItem;
                    const float cw = (float)(cr.right - cr.left), ch = (float)(cr.bottom - cr.top);
                    RECT local = { 0, 0, (LONG)std::lround(cw), (LONG)std::lround(ch) };
                    Offscreen buffer(dis->hDC, (int)std::lround(cw), (int)std::lround(ch));
                    kuro_ui::paintCard(buffer.mem, local);
                    Gdiplus::Graphics g(buffer.mem);
                    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                    if (dis->itemState & ODS_SELECTED) {
                        Gdiplus::GraphicsPath p;
                        addGdipRoundedRect(p, 3.0f * k + 0.5f, 1.5f, cw - 6.0f * k - 1.0f, ch - 3.0f, 6.0f * k);
                        Gdiplus::SolidBrush hot(kuro_ui::surfaceHover(dk));
                        g.FillPath(&hot, &p);
                    }
                    const std::wstring txt = comboItemText(dis->hwndItem, (int)dis->itemID);
                    RECT trc = { (LONG)std::lround(10.0f * k), 0, (LONG)std::lround(cw - 10.0f * k), local.bottom };
                    g.Flush();   // GDI+ draws in batches: settle the canvas before GDI draws on it and it is copied over
                    kuro_ui::drawLabel(buffer.mem, app->settingsFont, txt, trc, kuro_ui::ink(dk).ToCOLORREF());
                    buffer.copyTo(cr.left, cr.top);
                    return TRUE;
                }

                // Clear item background first with what lies behind the button: the tab bar's track, the
                // card for a button on it, the window colour for the footer buttons. Its rounded corners
                // then blend into that surface.
                const bool isTab = (cid == ID_TAB_0 || cid == ID_TAB_1 || cid == ID_TAB_2);
                const COLORREF outerBg = isTab ? (dk ? RGB(42, 42, 46) : RGB(244, 244, 246))
                                               : settingsSurfaceColor(dis->hwndItem, dk);
                // The item is drawn into a buffer and copied over in one step: clearing, shapes and text
                // drawn straight to the screen show as a flicker on every hover repaint. (The rectangle
                // of an owner-drawn button starts at 0, 0 of the device context it comes with.)
                const HDC target = dis->hDC;
                Offscreen buffer(target, (int)std::lround(w), (int)std::lround(h));
                DRAWITEMSTRUCT onBuffer = *dis;
                onBuffer.hDC = buffer.mem;
                dis = &onBuffer;

                HBRUSH clearBr = CreateSolidBrush(outerBg);
                FillRect(dis->hDC, &r, clearBr);
                DeleteObject(clearBr);

                Gdiplus::Graphics g(dis->hDC);
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

                COLORREF txtCol = dk ? RGB(245, 245, 247) : RGB(19, 19, 22);
                bool useBold = false;

                const bool isOutlineSwatch = (cid >= ID_BTN_OUTLINE_PRESET_0 && cid <= ID_BTN_OUTLINE_CUSTOM);
                if (isOutlineSwatch) {
                    const float cx = (float)r.left + w * 0.5f;
                    const float cy = (float)r.top + h * 0.5f;
                    const float box = std::min(w, h);
                    const BYTE alpha = disabled ? 92 : 255;
                    const int activePreset = kuro_outline::presetIndex(app->settings.outlineColor);
                    const bool isCustomBtn = (cid == ID_BTN_OUTLINE_CUSTOM);
                    const int presetIdx = cid - ID_BTN_OUTLINE_PRESET_0;
                    const bool selected = isCustomBtn ? (activePreset < 0) : (activePreset == presetIdx);

                    if (selected) {
                        const float ringR = box * 0.5f - 1.2f * k;
                        const Gdiplus::Color acc = kuro_ui::accent(dk);
                        Gdiplus::Pen ringPen(Gdiplus::Color(alpha, acc.GetRed(), acc.GetGreen(), acc.GetBlue()), 1.6f * k);
                        g.DrawEllipse(&ringPen, cx - ringR, cy - ringR, ringR * 2.0f, ringR * 2.0f);
                    } else if (!disabled && hoverT > 0.01f) {
                        const float ringR = box * 0.5f - 1.2f * k;
                        const Gdiplus::Color hov = kuro_ui::borderHover(dk);
                        Gdiplus::Pen hovPen(Gdiplus::Color((BYTE)std::lround(190.0f * hoverT), hov.GetRed(), hov.GetGreen(), hov.GetBlue()), 1.2f * k);
                        g.DrawEllipse(&hovPen, cx - ringR, cy - ringR, ringR * 2.0f, ringR * 2.0f);
                    }

                    const float dotR = box * 0.5f - (selected ? 3.5f : 2.6f) * k;
                    if (isCustomBtn && !selected) {
                        Gdiplus::Color bg = pressed
                            ? (dk ? Gdiplus::Color(alpha, 70, 70, 78) : Gdiplus::Color(alpha, 224, 224, 232))
                            : kuro_ui::mix(kuro_ui::cardBg(dk), kuro_ui::surfaceHover(dk), disabled ? 0.0f : hoverT);
                        Gdiplus::SolidBrush bgBr(Gdiplus::Color(alpha, bg.GetRed(), bg.GetGreen(), bg.GetBlue()));
                        g.FillEllipse(&bgBr, cx - dotR, cy - dotR, dotR * 2.0f, dotR * 2.0f);
                        const Gdiplus::Color bd = kuro_ui::border(dk);
                        Gdiplus::Pen bdPen(Gdiplus::Color(alpha, bd.GetRed(), bd.GetGreen(), bd.GetBlue()), 1.0f);
                        g.DrawEllipse(&bdPen, cx - dotR, cy - dotR, dotR * 2.0f, dotR * 2.0f);
                        const Gdiplus::Color plusCol = disabled ? kuro_ui::disabledText(dk) : kuro_ui::ink(dk);
                        Gdiplus::Pen plusPen(Gdiplus::Color(alpha, plusCol.GetRed(), plusCol.GetGreen(), plusCol.GetBlue()), 1.35f * k);
                        plusPen.SetStartCap(Gdiplus::LineCapRound);
                        plusPen.SetEndCap(Gdiplus::LineCapRound);
                        const float arm = dotR * 0.48f;
                        g.DrawLine(&plusPen, cx - arm, cy, cx + arm, cy);
                        g.DrawLine(&plusPen, cx, cy - arm, cx, cy + arm);
                    } else {
                        const kuro_outline::RGB c = isCustomBtn
                            ? kuro_outline::parseOrDefault(app->settings.outlineColor)
                            : kuro_outline::kPresets[presetIdx].rgb;
                        Gdiplus::SolidBrush dotBr(Gdiplus::Color(alpha, c.r, c.g, c.b));
                        g.FillEllipse(&dotBr, cx - dotR, cy - dotR, dotR * 2.0f, dotR * 2.0f);
                        const Gdiplus::Color rimCol = dk ? Gdiplus::Color((BYTE)(alpha * 68 / 255), 255, 255, 255)
                                                         : Gdiplus::Color((BYTE)(alpha * 64 / 255), 0, 0, 0);
                        Gdiplus::Pen rimPen(rimCol, 0.9f);
                        g.DrawEllipse(&rimPen, cx - dotR + 0.35f, cy - dotR + 0.35f, dotR * 2.0f - 0.7f, dotR * 2.0f - 0.7f);
                    }
                    g.Flush();
                    buffer.copyTo(r.left, r.top);
                    return TRUE;
                }

                if (isTab) {
                    int tabIdx = (cid == ID_TAB_0) ? 0 : ((cid == ID_TAB_1) ? 1 : 2);
                    bool active = (app->settingsTab == tabIdx);
                    const Gdiplus::Color trackCol(dk ? Gdiplus::Color(255, 42, 42, 46) : Gdiplus::Color(255, 244, 244, 246));
                    const Gdiplus::Color pillCol(dk ? Gdiplus::Color(255, 60, 60, 66) : Gdiplus::Color(255, 255, 255, 255));
                    const Gdiplus::Color pillBorder(dk ? Gdiplus::Color(255, 72, 72, 80) : Gdiplus::Color(220, 226, 226, 232));
                    if (active) {
                        Gdiplus::GraphicsPath p;
                        addGdipRoundedRect(p, (float)r.left + 0.5f, (float)r.top + 0.5f, w - 1.0f, h - 1.0f, 6.5f * k);
                        Gdiplus::SolidBrush fill(pillCol);
                        Gdiplus::Pen border(pillBorder, 1.0f);
                        g.FillPath(&fill, &p);
                        g.DrawPath(&border, &p);
                        txtCol = dk ? RGB(245, 245, 247) : RGB(19, 19, 22);
                        useBold = true;
                    } else if (hoverT > 0.0f) {
                        // An inactive tab rises towards the active pill under the pointer and its text darkens
                        // from the secondary to the normal colour; both ease in and out.
                        Gdiplus::GraphicsPath p;
                        addGdipRoundedRect(p, (float)r.left + 0.5f, (float)r.top + 0.5f, w - 1.0f, h - 1.0f, 6.5f * k);
                        Gdiplus::SolidBrush fill(kuro_ui::mix(trackCol, pillCol, hoverT));
                        g.FillPath(&fill, &p);
                        Gdiplus::Pen border(Gdiplus::Color((BYTE)std::lround(255.0f * 0.86f * hoverT), pillBorder.GetRed(), pillBorder.GetGreen(), pillBorder.GetBlue()), 1.0f);
                        g.DrawPath(&border, &p);
                        txtCol = kuro_ui::mix(kuro_ui::secondaryInk(dk), kuro_ui::ink(dk), hoverT).ToCOLORREF();
                    } else {
                        txtCol = dk ? RGB(152, 152, 159) : RGB(110, 110, 115);
                    }
                } else {
                    bool isPrimary = (cid == ID_BTN_DRESSING);
                    bool isDanger = (cid == ID_BTN_DEL_SKIN || cid == ID_BTN_BATCH_DEL_SKIN);
                    Gdiplus::Color fillCol;
                    Gdiplus::Color strokeCol(0, 0, 0, 0);
                    bool hasStroke = true;

                    if (disabled) {
                        fillCol = dk ? Gdiplus::Color(255, 36, 36, 40) : Gdiplus::Color(255, 246, 246, 248);
                        strokeCol = dk ? Gdiplus::Color(255, 50, 50, 56) : Gdiplus::Color(255, 232, 232, 237);
                        txtCol = dk ? RGB(100, 100, 108) : RGB(170, 170, 178);
                    } else if (isPrimary) {
                        hasStroke = false;
                        // Under the pointer the near-black button lightens by a clearly visible step;
                        // pressing goes back towards its resting colour.
                        fillCol = pressed ? kuro_ui::accentDown(dk)
                                          : kuro_ui::mix(kuro_ui::accent(dk), kuro_ui::accentHover(dk), hoverT);
                        txtCol = dk ? RGB(19, 19, 22) : RGB(255, 255, 255);
                        useBold = true;
                    } else if (isDanger) {
                        fillCol = pressed
                            ? (dk ? Gdiplus::Color(255, 76, 32, 34) : Gdiplus::Color(255, 254, 226, 226))
                            : kuro_ui::mix(kuro_ui::cardBg(dk),
                                           dk ? Gdiplus::Color(255, 58, 30, 32) : Gdiplus::Color(255, 254, 242, 242), hoverT);
                        strokeCol = dk ? kuro_ui::mix(Gdiplus::Color(110, 239, 68, 68), Gdiplus::Color(150, 239, 68, 68), hoverT)
                                       : kuro_ui::mix(Gdiplus::Color(95, 220, 38, 38), Gdiplus::Color(140, 220, 38, 38), hoverT);
                        txtCol = dk ? RGB(239, 68, 68) : RGB(220, 38, 38);
                    } else {
                        // Hovering tints the button and firms the hairline; pressing goes one step further.
                        fillCol = pressed
                            ? (dk ? Gdiplus::Color(255, 70, 70, 78) : Gdiplus::Color(255, 221, 221, 228))
                            : kuro_ui::mix(kuro_ui::cardBg(dk), kuro_ui::surfaceHover(dk), hoverT);
                        strokeCol = kuro_ui::mix(kuro_ui::border(dk), kuro_ui::borderHover(dk), hoverT);
                        if (pressed) strokeCol = dk ? Gdiplus::Color(255, 120, 120, 132) : Gdiplus::Color(255, 150, 150, 162);
                        txtCol = dk ? RGB(245, 245, 247) : RGB(19, 19, 22);
                    }

                    Gdiplus::GraphicsPath p;
                    addGdipRoundedRect(p, (float)r.left + 0.5f, (float)r.top + 0.5f, w - 1.0f, h - 1.0f, 7.0f * k);
                    Gdiplus::SolidBrush fill(fillCol);
                    g.FillPath(&fill, &p);
                    if (hasStroke) {
                        Gdiplus::Pen border(strokeCol, 1.0f);
                        g.DrawPath(&border, &p);
                    }
                }

                g.Flush();   // GDI+ draws in batches: settle the canvas before GDI draws on it and it is copied over
                SetBkMode(dis->hDC, TRANSPARENT);
                SetTextColor(dis->hDC, txtCol);
                HFONT f = useBold ? app->settingsBoldFont : app->settingsFont;
                HGDIOBJ oldF = f ? SelectObject(dis->hDC, f) : nullptr;
                wchar_t txt[128] = {};
                GetWindowTextW(dis->hwndItem, txt, 127);
                // A caption wider than its button (some Russian ones) ends with an ellipsis instead of
                // spilling out over both rounded borders.
                DrawTextW(dis->hDC, txt, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                if (oldF) SelectObject(dis->hDC, oldF);
                buffer.copyTo(r.left, r.top);
                return TRUE;
            }
            break;
        }
        case WM_LBUTTONDOWN:
            // A click on empty space belongs to the window itself and leaves no control focused, so a
            // drop-down that was clicked before does not stay with its firm border. A click on a
            // switch's label arrives here too: only the pill of a switch reacts to the pointer.
            SetFocus(hwnd);
            return 0;
        case WM_COMMAND: {
            if (!app || app->settingsUpdating) return 0;
            int id = LOWORD(wParam);
            int code = HIWORD(wParam);
            using namespace settings_ui;
            // The proxy address belongs to the settings as soon as its field is left.
            if (id == ID_EDIT_UPDATE_PROXY && code == EN_KILLFOCUS) {
                readProxyField(*app);
                return 0;
            }
            if (code == CBN_SELCHANGE) {
                int sel = (int)SendMessageW((HWND)lParam, CB_GETCURSEL, 0, 0);
                if (sel < 0) return 0;
                if (id == ID_GAMEPAD_COMBO) {
                    app->settings.gamepad.mode = sel;
                    app->gamepadDeferred = false;
                    app->settings.saveToRegistry();
                    app->forceRedraw = true;
                    return 0;
                }
                if (id == ID_COAT_COMBO) {
                    app->settings.overrideSkinIris = false;
                    if (sel < 6) {
                        app->settings.customSkin.clear();
                        app->settings.coatTheme = (CatCoatTheme)sel;
                        switch (app->settings.coatTheme) {
                            case CatCoatTheme::ClassicBlack: app->settings.eyeTheme = EyeColorTheme::NeonChartreuse; break;
                            case CatCoatTheme::Siamese:      app->settings.eyeTheme = EyeColorTheme::SiameseBlue; break;
                            case CatCoatTheme::Shorthair:    app->settings.eyeTheme = EyeColorTheme::ReferenceHazel; break;
                            case CatCoatTheme::OrangeWhite:  app->settings.eyeTheme = EyeColorTheme::WarmAmber; break;
                            case CatCoatTheme::Dazed:        app->settings.eyeTheme = EyeColorTheme::SoftAmber; break;
                            case CatCoatTheme::Tabby:        app->settings.eyeTheme = EyeColorTheme::OliveGold; break;
                        }
                    } else if ((size_t)(sel - 6) < app->skins.skins.size()) {
                        app->settings.customSkin = app->skins.skins[sel - 6].id;
                    }
                    app->settings.saveToRegistry();
                    syncSkinSwapNow(*app);
                    refreshDressingRoom(*app);
                    refreshSettingsWindow(*app);
                } else if (id == ID_EYE_COMBO && sel <= (int)EyeColorTheme::OliveGold) {
                    app->settings.overrideSkinIris = true;
                    app->settings.eyeTheme = (EyeColorTheme)sel;
                    app->settings.saveToRegistry();
                    syncSkinSwapNow(*app);
                } else if (id == ID_KB_COMBO) {
                    if (sel < 3) {
                        app->settings.customKeyboard.clear();
                        app->settings.keyboardTheme = (KeyboardTheme)sel;
                    } else if ((size_t)(sel - 3) < app->kbLibrary.skins.size()) {
                        app->settings.customKeyboard = app->kbLibrary.skins[sel - 3].id;
                    }
                    app->settings.saveToRegistry();
                } else if (id == ID_TYPING_LIMB_COMBO && sel <= 3) {
                    app->settings.footEasterEgg = (sel == 0 || sel == 1);
                    app->settings.tailEasterEgg = (sel == 0 || sel == 2);
                    app->settings.saveToRegistry();
                } else if (id == ID_TABLET_COMBO && sel <= 2) {
                    app->settings.tabletMode = sel;
                    app->settings.saveToRegistry();
                } else if (id == ID_KEY_SOUND_COMBO && sel >= 0 && sel <= 4) {
                    app->settings.keySoundProfile = sel;
                    app->settings.saveToRegistry();
                    app->keySound.configure(app->settings.keySoundProfile, app->settings.keySoundVolume);
                    app->keySound.preview();
                    EnableWindow(GetDlgItem(hwnd, ID_KEY_SOUND_VOLUME_COMBO), sel != 0);
                } else if (id == ID_KEY_SOUND_VOLUME_COMBO && sel >= 0 && sel < kKeySoundVolumeSteps) {
                    app->settings.keySoundVolume = kKeySoundVolumeLevels[sel];
                    app->settings.saveToRegistry();
                    app->keySound.configure(app->settings.keySoundProfile, app->settings.keySoundVolume);
                    app->keySound.preview();
                } else if (id == ID_PURR_MODE_COMBO && sel >= 0 && sel <= 2) {
                    app->settings.purrMode = sel;
                    app->settings.saveToRegistry();
                    app->keySound.configurePurr(app->settings.purrMode, app->settings.purrVolume);
                    app->keySound.previewPurr();
                    EnableWindow(GetDlgItem(hwnd, ID_PURR_VOLUME_COMBO), sel != 0);
                } else if (id == ID_MARQUEE_MODE_COMBO && sel >= 0 && sel <= 3) {
                    app->settings.marqueeMode = sel;
                    app->settings.saveToRegistry();
                    app->forceRedraw = true;
                } else if (id == ID_PURR_VOLUME_COMBO && sel >= 0 && sel < kKeySoundVolumeSteps) {
                    app->settings.purrVolume = kKeySoundVolumeLevels[sel];
                    app->settings.saveToRegistry();
                    app->keySound.configurePurr(app->settings.purrMode, app->settings.purrVolume);
                    app->keySound.previewPurr();
                } else if (id == ID_OBS_COMBO && sel <= 2) {
                    app->settings.obsCaptureMode = sel;
                    if (sel != 1) app->settings.obsHideDesktop = false;
                    app->settings.saveToRegistry();
                    applyOBSMode(*app);
                    refreshSettingsWindow(*app);
                } else if (id == ID_NIGHT_MODE_COMBO) {
                    app->settings.nightMode = companion::clampNightMode(sel);
                    app->settings.saveToRegistry();
                } else if (id == ID_REST_REMINDER_COMBO && sel >= 0 && sel < kRestReminderSteps) {
                    app->settings.restReminderMinutes = kRestReminderMinutes[sel];
                    app->settings.saveToRegistry();
                }
                return 0;
            }
            if (code == BN_CLICKED) {
                auto isChk = [&](int cid) { return SendMessageW(GetDlgItem(hwnd, cid), BM_GETCHECK, 0, 0) == BST_CHECKED; };
                switch (id) {
                    case ID_TAB_0: switchSettingsTab(*app, 0); break;
                    case ID_TAB_1: switchSettingsTab(*app, 1); break;
                    case ID_TAB_2: switchSettingsTab(*app, 2); break;
                    case ID_BTN_DRESSING: showDressingRoom(*app); break;
                    case ID_BTN_RENAME_SKIN:
                        if (!app->settings.customSkin.empty()) promptRenameSkin(*app, app->settings.customSkin);
                        break;
                    case ID_BTN_DEL_SKIN:
                        if (!app->settings.customSkin.empty()) confirmDeleteSkin(*app, app->settings.customSkin);
                        break;
                    case ID_BTN_BATCH_DEL_SKIN:
                        confirmBatchDeleteSkins(*app);
                        break;
                    case ID_BTN_IMPORT_KB: chooseKeyboardSkinFile(*app); break;
                    case ID_BTN_ROT_ZERO:
                        app->settings.rotationDeg = 0.0f;
                        app->settings.saveToRegistry();
                        refreshSettingsWindow(*app);
                        break;
                    case ID_BTN_RESET_POS:
                        app->settings.scale = 1.0f;
                        app->settings.rotationDeg = 0.0f;
                        app->settings.flipHorizontal = false;
                        app->settings.posX = -99999;
                        app->settings.posY = -99999;
                        applyWindowScaleAndPosition(*app, false, true);
                        refreshSettingsWindow(*app);
                        break;
                    case ID_BTN_EDIT_MODE:
                        app->settings.isEditMode = !app->settings.isEditMode;
                        break;
                    case ID_CHK_FLIP:
                        app->settings.flipHorizontal = isChk(id);
                        app->settings.saveToRegistry();
                        break;
                    case ID_CHK_OUTLINE:
                        app->settings.whiteOutline = isChk(id);
                        app->settings.saveToRegistry();
                        for (int sid = ID_BTN_OUTLINE_PRESET_0; sid <= ID_BTN_OUTLINE_CUSTOM; ++sid) {
                            if (HWND sw = GetDlgItem(hwnd, sid)) {
                                EnableWindow(sw, app->settings.whiteOutline ? TRUE : FALSE);
                                InvalidateRect(sw, nullptr, FALSE);
                            }
                        }
                        app->forceRedraw = true;
                        break;
                    case ID_BTN_OUTLINE_PRESET_0:
                    case ID_BTN_OUTLINE_PRESET_1:
                    case ID_BTN_OUTLINE_PRESET_2:
                    case ID_BTN_OUTLINE_PRESET_3:
                    case ID_BTN_OUTLINE_PRESET_4: {
                        const int idx = id - ID_BTN_OUTLINE_PRESET_0;
                        if (idx >= 0 && idx < kuro_outline::kPresetCount) {
                            app->settings.outlineColor = kuro_outline::kPresets[idx].hex;
                            app->settings.saveToRegistry();
                            for (int sid = ID_BTN_OUTLINE_PRESET_0; sid <= ID_BTN_OUTLINE_CUSTOM; ++sid) {
                                if (HWND sw = GetDlgItem(hwnd, sid)) InvalidateRect(sw, nullptr, FALSE);
                            }
                            app->forceRedraw = true;
                        }
                        SetFocus(hwnd);
                        break;
                    }
                    case ID_BTN_OUTLINE_CUSTOM: {
                        // Load comdlg32 on demand to keep existing link libraries unchanged.
                        typedef BOOL (WINAPI *ChooseColorFn)(LPCHOOSECOLORW);
                        HMODULE dlg = LoadLibraryW(L"comdlg32.dll");
                        auto chooseCol = dlg ? (ChooseColorFn)(void*)GetProcAddress(dlg, "ChooseColorW") : nullptr;
                        if (chooseCol) {
                            static COLORREF customCols[16] = {
                                RGB(0xFF, 0xFF, 0xFF), RGB(0x1F, 0x23, 0x28), RGB(0x6B, 0x4F, 0x3B), RGB(0x9C, 0xA3, 0xAF),
                                RGB(0xE6, 0xA2, 0x3C), RGB(0xF4, 0x72, 0xB6), RGB(0x60, 0xA5, 0xFA), RGB(0x34, 0xD3, 0x99),
                                RGB(0xFF, 0xFF, 0xFF), RGB(0xFF, 0xFF, 0xFF), RGB(0xFF, 0xFF, 0xFF), RGB(0xFF, 0xFF, 0xFF),
                                RGB(0xFF, 0xFF, 0xFF), RGB(0xFF, 0xFF, 0xFF), RGB(0xFF, 0xFF, 0xFF), RGB(0xFF, 0xFF, 0xFF)
                            };
                            const kuro_outline::RGB cur = kuro_outline::parseOrDefault(app->settings.outlineColor);
                            CHOOSECOLORW cc = {};
                            cc.lStructSize = sizeof(cc);
                            cc.hwndOwner = hwnd;
                            cc.rgbResult = RGB(cur.r, cur.g, cur.b);
                            cc.lpCustColors = customCols;
                            cc.Flags = CC_FULLOPEN | CC_RGBINIT;
                            if (chooseCol(&cc)) {
                                app->settings.outlineColor = kuro_outline::formatHex(
                                    GetRValue(cc.rgbResult), GetGValue(cc.rgbResult), GetBValue(cc.rgbResult));
                                app->settings.saveToRegistry();
                                for (int sid = ID_BTN_OUTLINE_PRESET_0; sid <= ID_BTN_OUTLINE_CUSTOM; ++sid) {
                                    if (HWND sw = GetDlgItem(hwnd, sid)) InvalidateRect(sw, nullptr, FALSE);
                                }
                                app->forceRedraw = true;
                            }
                        }
                        if (dlg) FreeLibrary(dlg);
                        SetFocus(hwnd);
                        break;
                    }
                    case ID_CHK_DRAG_ANIM:
                        app->settings.enableDragAnimation = isChk(id);
                        app->settings.saveToRegistry();
                        break;
                    case ID_CHK_ANGER:
                        app->settings.enableAnger = isChk(id);
                        app->settings.saveToRegistry();
                        break;
                    case ID_CHK_PET:
                        app->settings.petInteraction = isChk(id);
                        app->settings.saveToRegistry();
                        break;
                    case ID_CHK_ALWAYS_HUNT:
                        app->settings.alwaysHunt = isChk(id);
                        app->settings.saveToRegistry();
                        app->forceRedraw = true;
                        break;
                    case ID_CHK_BADGES:
                        app->settings.showKeyBadges = isChk(id);
                        app->settings.saveToRegistry();
                        break;
                    case ID_CHK_MOUSE_BADGES:
                        app->settings.showMouseBadges = isChk(id);
                        app->settings.saveToRegistry();
                        break;
                    case ID_CHK_LEGENDS:
                        app->settings.showKeyLegends = isChk(id);
                        app->settings.saveToRegistry();
                        break;
                    case ID_CHK_MARQUEE:
                        app->settings.keyboardMarquee = isChk(id);
                        EnableWindow(GetDlgItem(hwnd, ID_MARQUEE_MODE_COMBO), app->settings.keyboardMarquee ? TRUE : FALSE);
                        app->settings.saveToRegistry();
                        break;
                    case ID_CHK_LEVEL_KEYBOARD:
                        app->settings.levelKeyboard = isChk(id);
                        KeyboardLayout::levelKeyboard() = app->settings.levelKeyboard;
                        app->settings.saveToRegistry();
                        break;
                    case ID_CHK_SKIN_SWAP:
                        app->settings.skinSwapAnimation = isChk(id);
                        app->settings.saveToRegistry();
                        break;
                    case ID_CHK_IDLE_FIDGETS:
                        app->settings.idleFidgets = isChk(id);
                        app->settings.saveToRegistry();
                        break;
                    case ID_BTN_STATS:
                        kuro_stats_window::open(app->statsView, GetModuleHandleW(nullptr), app->stats,
                                                app->settings.language, settings_ui::isWindowsDarkMode());
                        break;
                    case ID_BTN_FIDGET_SHOW: {
                        // Show the fidget chosen in the drop-down beside the button (every one in turn
                        // by default), whatever the "Idle Fidgets" setting is.
                        const LRESULT sel = SendDlgItemMessageW(hwnd, settings_ui::ID_FIDGET_COMBO, CB_GETCURSEL, 0, 0);
                        const int choice = sel == CB_ERR ? companion::FidgetShowcase::kAll
                                                        : int(SendDlgItemMessageW(hwnd, settings_ui::ID_FIDGET_COMBO, CB_GETITEMDATA, sel, 0));
                        app->physics.startFidgetShowcase(choice);
                        app->forceRedraw = true;
                        break;
                    }
                    case ID_CHK_TOPMOST:
                        app->settings.alwaysOnTop = isChk(id);
                        applyWindowScaleAndPosition(*app, false, true);
                        break;
                    case ID_CHK_AUTOHIDE_FS:
                        app->settings.autoHideFullscreen = isChk(id);
                        app->settings.saveToRegistry();
                        if (!app->settings.autoHideFullscreen && app->hiddenByFullscreen) {
                            app->hiddenByFullscreen = false;
                            if (app->isVisible) { ShowWindow(app->hwnd, SW_SHOWNOACTIVATE); assertTopmost(*app); }
                        }
                        app->nextHousekeepingTime = 0.0;
                        break;
                    case ID_CHK_AUTO_HEADPHONES:
                        app->settings.autoHeadphonesOnMusic = isChk(id);
                        if (!app->settings.autoHeadphonesOnMusic) app->physics.isMusicPlaying = false;
                        app->settings.saveToRegistry();
                        break;
                    case ID_CHK_CLICKTHROUGH:
                        app->settings.fullClickThrough = isChk(id);
                        app->settings.saveToRegistry();
                        if (app->settings.fullClickThrough) {
                            showTrayBalloon(*app,
                                pickLang(app->settings.language, L"KuroCat \u5DF2\u5F00\u542F\u5B8C\u5168\u9F20\u6807\u7A7F\u900F", L"KuroCat full click-through is on", L"KuroCat: клики полностью проходят сквозь кота"),
                                pickLang(app->settings.language, L"\u53D6\u6D88\u65B9\u5F0F\uFF1A\u6309 Ctrl+Alt+Shift+P\uFF0C\u6216\u6309\u4F4F Alt \u952E\u53F3\u952E\u5C0F\u732B\uFF0C\u6216\u70B9\u53F3\u4E0B\u89D2\u6258\u76D8\u56FE\u6807", L"Turn it off: press Ctrl+Alt+Shift+P, hold Alt and right-click the cat, or click the tray icon", L"Как выключить: нажмите Ctrl+Alt+Shift+P, зажмите Alt и щёлкните ПКМ по коту или нажмите на значок в трее"));
                        }
                        break;
                    case ID_CHK_MUTE_SOUNDS:
                        app->settings.muteAllSounds = isChk(id);
                        app->settings.saveToRegistry();
                        app->keySound.setMuted(app->settings.muteAllSounds);
                        refreshSettingsWindow(*app);
                        break;
                    case ID_CHK_AUTOSTART:
                        setAutoStartEnabled(isChk(id));
                        break;
                    case ID_CHK_RUN_ADMIN:
                        app->settings.runAsAdmin = isChk(id);
                        app->settings.saveToRegistry();
                        if (app->settings.runAsAdmin && !app->isElevated && relaunchSelfElevated(L"--takeover --no-elevate")) {
                            quitApp(*app);
                        }
                        break;
                    case ID_BTN_RELAUNCH_ADMIN:
                        if (!app->isElevated && relaunchSelfElevated(L"--takeover --no-elevate")) quitApp(*app);
                        break;
                    case ID_CHK_OBS_HIDE:
                        app->settings.obsHideDesktop = app->settings.obsCaptureMode == 1 && isChk(id);
                        app->settings.saveToRegistry();
                        applyOBSMode(*app);
                        break;
                    case ID_BTN_OPEN_SKINS_DIR:
                        SkinLibrary::ensureDir();
                        ShellExecuteW(nullptr, L"open", SkinLibrary::dir().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                        break;
                    case ID_BTN_CHOOSE_SKINS_DIR: {
                        std::wstring chosen;
                        if (settings_ui::pickFolderDialog(hwnd,
                                pickLang(app->settings.language, L"\u9009\u62E9\u76AE\u80A4\u6587\u4EF6\u5939", L"Choose Skins Folder", L"Выбрать папку скинов"),
                                SkinLibrary::dir(), chosen)) {
                            applySkinsDirectory(*app, chosen);
                        }
                        break;
                    }
                    case ID_BTN_RESET_SKINS_DIR:
                        applySkinsDirectory(*app, L"");
                        break;
                    case ID_BTN_KB_DIR:
                        KeyboardSkinLibrary::ensureDir();
                        ShellExecuteW(nullptr, L"open", KeyboardSkinLibrary::directory().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                        break;
                    case ID_BTN_PLUGINS:
                        showPluginMenu(*app, GetDlgItem(hwnd, id));
                        break;
                    case ID_BTN_WORKSHOP:
                        ShellExecuteW(nullptr, L"open", L"https://workshop.kurocat.cc/", nullptr, nullptr, SW_SHOWNORMAL);
                        break;
                    case ID_BTN_WEBSITE:
                        ShellExecuteW(nullptr, L"open", L"https://kurocat.cc", nullptr, nullptr, SW_SHOWNORMAL);
                        break;
                    case ID_BTN_CHANGELOG:
                        showChangelogWindow(*app);
                        break;
                    case ID_CHK_CHECK_UPDATES:
                        app->settings.checkUpdates = isChk(id);
                        app->settings.saveToRegistry();
                        // The check button and the proxy field follow the switch.
                        settings_ui::rebuildCombosAndSync(*app);
                        break;
                    case ID_BTN_CHECK_UPDATES:
                        startManualUpdateCheck(*app);
                        break;
                }
            }
            return 0;
        }
        case WM_CLOSE:
            // What was typed in the proxy field belongs to the settings.
            if (app) readProxyField(*app);
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            if (app && app->settingsWnd == hwnd) {
                readProxyField(*app);   // when the program quits with the window open
                app->settingsWnd = nullptr;
                for (int t = 0; t < 3; ++t) app->settingsTabCtrls[t].clear();
                if (app->settingsFont) { DeleteObject(app->settingsFont); app->settingsFont = nullptr; }
                if (app->settingsBoldFont) { DeleteObject(app->settingsBoldFont); app->settingsBoldFont = nullptr; }
                if (app->settingsTitleFont) { DeleteObject(app->settingsTitleFont); app->settingsTitleFont = nullptr; }
                if (app->settingsSubFont) { DeleteObject(app->settingsSubFont); app->settingsSubFont = nullptr; }
                if (app->settingsBgBrush) { DeleteObject(app->settingsBgBrush); app->settingsBgBrush = nullptr; }
                if (g_settingsCardBrush) { DeleteObject(g_settingsCardBrush); g_settingsCardBrush = nullptr; }
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void showSettingsWindow(AppState& app) {
    if (app.settingsWnd && IsWindow(app.settingsWnd)) {
        refreshSettingsWindow(app);
        ShowWindow(app.settingsWnd, SW_SHOWNORMAL);
        SetForegroundWindow(app.settingsWnd);
        return;
    }
    HINSTANCE inst = GetModuleHandleW(nullptr);
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = settingsWndProc;
        wc.hInstance = inst;
        // The window shows the cat of the tray as its icon, in the title bar and wherever Windows lists
        // the window. Each size is drawn at the size this display uses. They belong to the window class.
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = createCatIcon(GetSystemMetrics(SM_CXICON));
        wc.hIconSm = createCatIcon(GetSystemMetrics(SM_CXSMICON));
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszClassName = SETTINGS_WINDOW_CLASS;
        registered = RegisterClassExW(&wc) != 0;
    }

    HDC screen = GetDC(nullptr);
    float dpiScale = GetDeviceCaps(screen, LOGPIXELSY) / 96.0f;
    ReleaseDC(nullptr, screen);

    const int W = 520, H = 758;
    // WS_CLIPCHILDREN: when the window repaints itself (a tab switch), its erasing and painting leave
    // the controls alone. Without it the whole content was wiped first and drawn again control by
    // control, which showed as the card going blank for a moment.
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    RECT frameRc = { 0, 0, 0, 0 };
    AdjustWindowRectEx(&frameRc, style, FALSE, 0);
    int frameW = frameRc.right - frameRc.left, frameH = frameRc.bottom - frameRc.top;
    RECT work = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int maxClientW = std::max(360, (int)(work.right - work.left) - frameW - 24);
    int maxClientH = std::max(380, (int)(work.bottom - work.top) - frameH - 24);
    float k = std::min({ dpiScale, (float)maxClientW / (float)W, (float)maxClientH / (float)H });
    if (k < 0.65f) k = 0.65f;
    app.settingsScale = k;
    auto px = [&](int v) { return (int)std::lround(v * k); };

    app.settingsDark = settings_ui::isWindowsDarkMode();
    app.settingsBgBrush = CreateSolidBrush(app.settingsDark ? RGB(24, 24, 26) : RGB(255, 255, 255));
    g_settingsCardBrush = CreateSolidBrush(kuro_ui::cardBg(app.settingsDark).ToCOLORREF());
    kuro_slider::ensureClass();
    app.settingsFont = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    app.settingsBoldFont = CreateFontW(-px(13), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    app.settingsTitleFont = CreateFontW(-px(17), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    app.settingsSubFont = CreateFontW(-px(11), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

    const int lang = app.settings.language;
    auto tr = [&](const wchar_t* zh, const wchar_t* eng, const wchar_t* ru) -> const wchar_t* { return pickLang(lang, zh, eng, ru); };

    RECT rc = { 0, 0, px(W), px(H) };
    AdjustWindowRectEx(&rc, style, FALSE, 0);
    int winW = rc.right - rc.left, winH = rc.bottom - rc.top;
    int posX = std::max((int)work.left, (int)(work.left + work.right - winW) / 2);
    int posY = std::max((int)work.top, (int)(work.top + work.bottom - winH) / 2);
    HWND win = CreateWindowExW(0, SETTINGS_WINDOW_CLASS,
        tr(L"KuroCat \u8BBE\u7F6E", L"KuroCat Settings", L"Настройки KuroCat"), style,
        posX, posY,
        winW, winH, nullptr, nullptr, inst, nullptr);
    if (!win) return;
    app.settingsWnd = win;
    for (int t = 0; t < 3; ++t) app.settingsTabCtrls[t].clear();
    settings_ui::applyDwmDarkTitleBar(win, app.settingsDark);

    auto addCtrl = [&](const wchar_t* cls, const wchar_t* txt, DWORD st, int x, int y, int w, int h, int id, HFONT font = nullptr) -> HWND {
        // Drop-downs are owner-drawn so they can be painted in the window's style (paintCombo / WM_DRAWITEM).
        if (wcscmp(cls, L"COMBOBOX") == 0) {
            st |= CBS_OWNERDRAWFIXED | CBS_HASSTRINGS;
            // The height a drop-down is created with is the ceiling for the height of its open list and
            // cannot be raised afterwards. Every list gets the same generous ceiling (eight rows);
            // fitDropDownList() then gives each list exactly the height its rows need.
            h = 240;
        }
        HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | st,
            px(x), px(y), px(w), px(h), win, (HMENU)(INT_PTR)id, inst, nullptr);
        if (c) SendMessageW(c, WM_SETFONT, (WPARAM)(font ? font : app.settingsFont), TRUE);
        return c;
    };
    auto addTabCtrl = [&](int tab, const wchar_t* cls, const wchar_t* txt, DWORD st, int x, int y, int w, int h, int id, HFONT font = nullptr) -> HWND {
        HWND c = addCtrl(cls, txt, st, x, y, w, h, id, font);
        if (c && tab >= 0 && tab < 3) app.settingsTabCtrls[tab].push_back(c);
        return c;
    };

    using namespace settings_ui;
    // Minimal Typographic Header (no logo, no bulky banner)
    addCtrl(L"STATIC", tr(L"KuroCat \u8BBE\u7F6E", L"KuroCat Settings", L"Настройки KuroCat"), SS_LEFT, 20, 12, 260, 22, 0, app.settingsTitleFont);
    addCtrl(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS | SS_NOPREFIX, 20, 36, 410, 16, ID_HEADER_SUB, app.settingsSubFont);

    // 3-Tab Minimal Segmented Bar (no emoji)
    addCtrl(L"BUTTON", tr(L"\u5916\u89C2", L"Appearance", L"Внешний вид"), BS_OWNERDRAW | WS_TABSTOP, 23, 65, 158, 26, ID_TAB_0);
    addCtrl(L"BUTTON", tr(L"\u4E92\u52A8", L"Interaction", L"Взаимодействие"), BS_OWNERDRAW | WS_TABSTOP, 181, 65, 158, 26, ID_TAB_1);
    addCtrl(L"BUTTON", tr(L"\u7CFB\u7EDF", L"System", L"Система"), BS_OWNERDRAW | WS_TABSTOP, 339, 65, 158, 26, ID_TAB_2);

    // Rows. Every row of every tab is dy high, and a control h px tall is centred on the row's line,
    // whatever it is (a 24 px button or drop-down sits at y, a 22 px switch at y + 1, a label at y + 2).
    constexpr int dy = 38;
    int y = 0;
    auto mid = [&](int h) { return y + (24 - h) / 2; };

    // --- Tab 0: Appearance ---
    {
        const int xL = 36, xC = 120;
        y = 122;

        addTabCtrl(0, L"STATIC", tr(L"\u732B\u54AA\u76AE\u80A4", L"Cat Skin", L"Скин кота"), SS_LEFT, xL, mid(20), 80, 20, 0);
        addTabCtrl(0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, xC, y, 246, 220, ID_COAT_COMBO);
        addTabCtrl(0, L"BUTTON", tr(L"\u6539\u540D", L"Rename", L"Переименовать"), BS_OWNERDRAW | WS_TABSTOP, 372, y, 52, 24, ID_BTN_RENAME_SKIN);
        addTabCtrl(0, L"BUTTON", tr(L"\u5220\u9664", L"Delete", L"Удалить"), BS_OWNERDRAW | WS_TABSTOP, 430, y, 54, 24, ID_BTN_DEL_SKIN);
        y += dy;

        addTabCtrl(0, L"STATIC", tr(L"\u76AE\u80A4\u76EE\u5F55", L"Skins Dir", L"Папка"), SS_LEFT, xL, mid(20), 80, 20, 0);
        addTabCtrl(0, L"STATIC", L"", SS_LEFT | SS_PATHELLIPSIS | SS_NOPREFIX, xC, mid(18), 162, 18, ID_SKINS_DIR_PATH, app.settingsSubFont);
        addTabCtrl(0, L"BUTTON", tr(L"\u66F4\u6539", L"Choose", L"Изменить"), BS_OWNERDRAW | WS_TABSTOP, 288, y, 60, 24, ID_BTN_CHOOSE_SKINS_DIR);
        addTabCtrl(0, L"BUTTON", tr(L"\u6253\u5F00", L"Open", L"Открыть"), BS_OWNERDRAW | WS_TABSTOP, 354, y, 58, 24, ID_BTN_OPEN_SKINS_DIR);
        addTabCtrl(0, L"BUTTON", tr(L"\u9ED8\u8BA4", L"Reset", L"Сбросить"), BS_OWNERDRAW | WS_TABSTOP, 418, y, 66, 24, ID_BTN_RESET_SKINS_DIR);
        y += dy;

        addTabCtrl(0, L"STATIC", tr(L"\u952E\u76D8\u914D\u8272", L"Keyboard", L"Клавиатура"), SS_LEFT, xL, mid(20), 80, 20, 0);
        addTabCtrl(0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, xC, y, 280, 220, ID_KB_COMBO);
        addTabCtrl(0, L"BUTTON", tr(L"\u5BFC\u5165\u2026", L"Import...", L"Импорт..."), BS_OWNERDRAW | WS_TABSTOP, 406, y, 78, 24, ID_BTN_IMPORT_KB);
        y += dy;

        addTabCtrl(0, L"STATIC", tr(L"\u77B3\u8272", L"Eye Color", L"Глаза"), SS_LEFT, xL, mid(20), 80, 20, 0);
        addTabCtrl(0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, xC, y, 280, 220, ID_EYE_COMBO);
        addTabCtrl(0, L"BUTTON", tr(L"\u6846\u9009\u8C03\u6574", L"Edit Box", L"Рамка правки"), BS_OWNERDRAW | WS_TABSTOP, 406, y, 78, 24, ID_BTN_EDIT_MODE);
        y += dy;

        addTabCtrl(0, L"BUTTON", tr(L"\u8F6E\u5ED3\u63CF\u8FB9", L"Outline", L"Обводка"), BS_AUTOCHECKBOX | WS_TABSTOP, xL, mid(22), 144, 22, ID_CHK_OUTLINE);
        for (int i = 0; i < kuro_outline::kPresetCount; ++i) {
            addTabCtrl(0, L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 320 + i * 28, mid(22), 22, 22, ID_BTN_OUTLINE_PRESET_0 + i);
        }
        addTabCtrl(0, L"BUTTON", L"", BS_OWNERDRAW | WS_TABSTOP, 462, mid(22), 22, 22, ID_BTN_OUTLINE_CUSTOM);
        y += dy;

        addTabCtrl(0, L"BUTTON", tr(L"\u6C34\u5E73\u955C\u50CF\u7FFB\u8F6C", L"Flip Horizontal", L"Отразить по горизонтали"), BS_AUTOCHECKBOX | WS_TABSTOP, xL, mid(22), 448, 22, ID_CHK_FLIP);
        y += dy;

        addTabCtrl(0, L"STATIC", tr(L"\u65CB\u8F6C\u89D2\u5EA6", L"Rotation", L"Поворот"), SS_LEFT, xL, mid(20), 80, 20, 0);
        HWND rotSb = addTabCtrl(0, kuro_slider::kClass, L"", WS_TABSTOP, xC, mid(18), 228, 18, ID_ROT_SCROLL);
        kuro_slider::setRange(rotSb, -180, 180);
        addTabCtrl(0, L"STATIC", L"0\u00B0", SS_RIGHT, 354, mid(20), 44, 20, ID_ROT_VAL);
        addTabCtrl(0, L"BUTTON", tr(L"\u56DE\u6B63 0\u00B0", L"Reset 0\u00B0", L"На 0°"), BS_OWNERDRAW | WS_TABSTOP, 406, y, 78, 24, ID_BTN_ROT_ZERO);
        y += dy;

        addTabCtrl(0, L"STATIC", tr(L"\u684C\u5BA0\u5927\u5C0F", L"Scale", L"Размер"), SS_LEFT, xL, mid(20), 80, 20, 0);
        HWND scaleSb = addTabCtrl(0, kuro_slider::kClass, L"", WS_TABSTOP, xC, mid(18), 228, 18, ID_SCALE_SCROLL);
        kuro_slider::setRange(scaleSb, 45, 250);
        addTabCtrl(0, L"STATIC", L"100%", SS_RIGHT, 354, mid(20), 44, 20, ID_SCALE_VAL);
        addTabCtrl(0, L"BUTTON", tr(L"\u91CD\u7F6E\u4F4D\u7F6E", L"Reset", L"Сбросить"), BS_OWNERDRAW | WS_TABSTOP, 406, y, 78, 24, ID_BTN_RESET_POS);
    }

    // --- Tab 1: Interaction ---
    {
        const int xL = 36, xR = 264;
        y = 122;

        addTabCtrl(1, L"BUTTON", tr(L"\u62CE\u8D77\u62D6\u62FD\u52A8\u753B", L"Scruff-Drag Lift Animation", L"Анимация «за шкирку» при перетаскивании"), BS_AUTOCHECKBOX | WS_TABSTOP, xL, mid(22), 220, 22, ID_CHK_DRAG_ANIM);
        addTabCtrl(1, L"BUTTON", tr(L"\u6253\u5B57\u8FC7\u5FEB\u751F\u6C14\u8868\u60C5", L"Angry on Fast Typing", L"Злится при быстром наборе"), BS_AUTOCHECKBOX | WS_TABSTOP, xR, mid(22), 220, 22, ID_CHK_ANGER);
        y += dy;

        addTabCtrl(1, L"BUTTON", tr(L"\u6478\u732B\u4E92\u52A8\u4E0E\u5495\u565C\u7279\u6548", L"Petting & Purr Sparkles", L"Поглаживание и искорки мурчания"), BS_AUTOCHECKBOX | WS_TABSTOP, xL, mid(22), 220, 22, ID_CHK_PET);
        addTabCtrl(1, L"BUTTON", tr(L"\u663E\u793A\u6309\u952E\u6C14\u6CE1", L"Show Key Badges", L"Пузырьки клавиш"), BS_AUTOCHECKBOX | WS_TABSTOP, xR, mid(22), 220, 22, ID_CHK_BADGES);
        y += dy;

        addTabCtrl(1, L"BUTTON", tr(L"\u663E\u793A\u9F20\u6807\u70B9\u51FB\u63D0\u793A", L"Show Mouse Badges", L"Подсказки кликов мыши"), BS_AUTOCHECKBOX | WS_TABSTOP, xL, mid(22), 220, 22, ID_CHK_MOUSE_BADGES);
        addTabCtrl(1, L"BUTTON", tr(L"\u663E\u793A\u952E\u76D8\u5B57\u7B26", L"Show Keycap Legends", L"Символы на клавишах"), BS_AUTOCHECKBOX | WS_TABSTOP, xR, mid(22), 220, 22, ID_CHK_LEGENDS);
        y += dy;

        addTabCtrl(1, L"BUTTON", tr(L"\u952E\u76D8\u8DD1\u9A6C\u706F\u6D41\u5149", L"Keyboard RGB Marquee", L"RGB-подсветка клавиатуры"), BS_AUTOCHECKBOX | WS_TABSTOP, xL, mid(22), 220, 22, ID_CHK_MARQUEE);
        // The pattern of the glow: one wave (as before), a seamless loop, a ripple from the centre, or all three in turn.
        HWND marqueeCb = addTabCtrl(1, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, xR, y, 220, 160, ID_MARQUEE_MODE_COMBO);
        SendMessageW(marqueeCb, CB_SETDROPPEDWIDTH, 260, 0);
        SendMessageW(marqueeCb, CB_ADDSTRING, 0, (LPARAM)tr(L"单向扫描（左 → 右）", L"Single Wave (L to R)", L"Одна волна (слева направо)"));
        SendMessageW(marqueeCb, CB_ADDSTRING, 0, (LPARAM)tr(L"循环环绕（无缝衔接）", L"Seamless Loop", L"Бесшовный цикл"));
        SendMessageW(marqueeCb, CB_ADDSTRING, 0, (LPARAM)tr(L"涟漪扩散（中心向两侧）", L"Ripple (Centre to Edges)", L"Рябь (от центра к краям)"));
        SendMessageW(marqueeCb, CB_ADDSTRING, 0, (LPARAM)tr(L"循环播放全部（自动轮换）", L"All in Turn (Auto-Rotate)", L"Все по кругу (автосмена)"));
        y += dy;

        addTabCtrl(1, L"STATIC", tr(L"\u591A\u952E\u6253\u5B57\u65B9\u5F0F", L"Multi-Key", L"Несколько клавиш"), SS_LEFT, xL, mid(20), 120, 20, 0);
        HWND limbCb = addTabCtrl(1, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 156, y, 328, 140, ID_TYPING_LIMB_COMBO);
        SendMessageW(limbCb, CB_ADDSTRING, 0, (LPARAM)tr(L"\u540E\u811A + \u5C3E\u5DF4\uFF083\u952E\u540E\u811A / 4\u952E\u5C3E\u5DF4\uFF09", L"Hind Foot + Tail (3-Key / 4-Key)", L"Задняя лапа + хвост (3 клавиши / 4 клавиши)"));
        SendMessageW(limbCb, CB_ADDSTRING, 0, (LPARAM)tr(L"\u4EC5\u540E\u811A\u6253\u5B57", L"3rd Hind Foot Only", L"Только задняя лапа"));
        SendMessageW(limbCb, CB_ADDSTRING, 0, (LPARAM)tr(L"\u4EC5\u5C3E\u5DF4\u6253\u5B57", L"Tail Typing Only", L"Только хвост"));
        SendMessageW(limbCb, CB_ADDSTRING, 0, (LPARAM)tr(L"\u4EC5\u4E24\u53EA\u524D\u722A\u6253\u5B57", L"Two Front Paws Only", L"Только две передние лапы"));
        y += dy;

        addTabCtrl(1, L"STATIC", tr(L"\u6570\u4F4D\u677F\u4E0E\u89E6\u63A7\u7B14", L"Tablet & Stylus", L"Планшет и стилус"), SS_LEFT, xL, mid(20), 120, 20, 0);
        HWND tabCb = addTabCtrl(1, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 156, y, 328, 120, ID_TABLET_COMBO);
        SendMessageW(tabCb, CB_ADDSTRING, 0, (LPARAM)tr(L"\u81EA\u52A8\u68C0\u6D4B", L"Auto-Detect", L"Автоопределение"));
        SendMessageW(tabCb, CB_ADDSTRING, 0, (LPARAM)tr(L"\u59CB\u7EC8\u663E\u793A\u6570\u4F4D\u677F", L"Always Show Tablet", L"Всегда показывать планшет"));
        SendMessageW(tabCb, CB_ADDSTRING, 0, (LPARAM)tr(L"\u59CB\u7EC8\u663E\u793A\u9F20\u6807", L"Always Show Mouse", L"Всегда показывать мышь"));
        y += dy;
        addTabCtrl(1, L"BUTTON", tr(L"始终保持狩猎姿态", L"Always Stay in Hunting Pose", L"Всегда в охотничьей позе"),
                   BS_AUTOCHECKBOX | WS_TABSTOP, xL, mid(22), 220, 22, ID_CHK_ALWAYS_HUNT);
        addTabCtrl(1, L"BUTTON", tr(L"\u952E\u76D8\u6C34\u5E73\u6446\u653E", L"Level Keyboard", L"Ровная клавиатура"), BS_AUTOCHECKBOX | WS_TABSTOP, xR, mid(22), 220, 22, ID_CHK_LEVEL_KEYBOARD);
        y += dy;
        addTabCtrl(1, L"BUTTON", tr(L"换肤动画（新猫滑入并顶头换位）", L"Skin Swap Animation", L"Анимация смены скина"),
                   BS_AUTOCHECKBOX | WS_TABSTOP, xL, mid(22), 448, 22, ID_CHK_SKIN_SWAP);
        y += dy;
        addTabCtrl(1,L"STATIC",tr(L"手柄模式",L"Gamepad Layout",L"Геймпад"),SS_LEFT,xL,mid(20),120,20,0);
        const auto padCb = addTabCtrl(1,L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP,156,y,328,160,ID_GAMEPAD_COMBO);
        fillGamepadSettings(padCb,lang);
        y += dy;

        // Optional mechanical keyboard sounds (off by default) + volume.
        addTabCtrl(1, L"STATIC", tr(L"键盘音效", L"Keyboard Sound", L"Звук клавиатуры"), SS_LEFT, xL, mid(20), 96, 20, 0);
        HWND soundCb = addTabCtrl(1, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 156, y, 204, 140, ID_KEY_SOUND_COMBO);
        SendMessageW(soundCb, CB_SETDROPPEDWIDTH, 256, 0);   // the list opens wide enough for its longest row
        SendMessageW(soundCb, CB_ADDSTRING, 0, (LPARAM)tr(L"关闭", L"Off", L"Выкл."));
        SendMessageW(soundCb, CB_ADDSTRING, 0, (LPARAM)tr(L"红轴（线性 · 沉稳）", L"Linear (Red Switch)", L"Линейные (красные)"));
        SendMessageW(soundCb, CB_ADDSTRING, 0, (LPARAM)tr(L"茶轴（段落 · 温润）", L"Tactile (Brown Switch)", L"Тактильные (коричневые)"));
        SendMessageW(soundCb, CB_ADDSTRING, 0, (LPARAM)tr(L"青轴（清脆 · 咔哒）", L"Clicky (Blue Switch)", L"Кликающие (синие)"));
        SendMessageW(soundCb, CB_ADDSTRING, 0, (LPARAM)tr(L"麻将音（厚润 · 咯哒）", L"Mahjong (Marbly Thock)", L"Маджонг (гулкий клик)"));
        HWND volCb = addTabCtrl(1, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 370, y, 114, 160, ID_KEY_SOUND_VOLUME_COMBO);
        for (int i = 0; i < kKeySoundVolumeSteps; ++i) {
            const std::wstring item = std::wstring(tr(L"音量 ", L"Volume ", L"Громкость ")) +
                                      std::to_wstring(kKeySoundVolumeLevels[i]) + L"%";
            SendMessageW(volCb, CB_ADDSTRING, 0, (LPARAM)item.c_str());
        }
        y += dy;

        // Cat purring sound (pet/sleep by default, or continuous white noise; stops on anger/dizzy).
        addTabCtrl(1, L"STATIC", tr(L"呼噜声", L"Cat Purring", L"Мурлыканье"), SS_LEFT, xL, mid(20), 96, 20, 0);
        HWND purrCb = addTabCtrl(1, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 156, y, 204, 140, ID_PURR_MODE_COMBO);
        SendMessageW(purrCb, CB_SETDROPPEDWIDTH, 256, 0);
        SendMessageW(purrCb, CB_ADDSTRING, 0, (LPARAM)tr(L"关闭", L"Off", L"Выкл."));
        SendMessageW(purrCb, CB_ADDSTRING, 0, (LPARAM)tr(L"摸头与睡觉（默认）", L"Pet & Sleep (Default)", L"Поглаживание и сон"));
        SendMessageW(purrCb, CB_ADDSTRING, 0, (LPARAM)tr(L"常驻白噪音（生气/眩晕停止）", L"Always White Noise", L"Постоянное (белый шум)"));
        HWND purrVolCb = addTabCtrl(1, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 370, y, 114, 160, ID_PURR_VOLUME_COMBO);
        for (int i = 0; i < kKeySoundVolumeSteps; ++i) {
            const std::wstring item = std::wstring(tr(L"音量 ", L"Volume ", L"Громкость ")) +
                                      std::to_wstring(kKeySoundVolumeLevels[i]) + L"%";
            SendMessageW(purrVolCb, CB_ADDSTRING, 0, (LPARAM)item.c_str());
        }
        y += dy;

        // Master mute: no key sounds and no purr, and the audio device is never opened.
        addTabCtrl(1, L"BUTTON", tr(L"关闭小猫所有声音", L"Mute All Cat Sounds", L"Отключить все звуки кота"),
                   BS_AUTOCHECKBOX | WS_TABSTOP, xL, mid(22), 448, 22, ID_CHK_MUTE_SOUNDS);
    }

    // --- Tab 2: System ---
    {
        const int xL = 36, xR = 264;
        y = 122;

        addTabCtrl(2, L"BUTTON", tr(L"\u7A97\u53E3\u7F6E\u9876\u663E\u793A", L"Always On Top", L"Поверх всех окон"), BS_AUTOCHECKBOX | WS_TABSTOP, xL, mid(22), 220, 22, ID_CHK_TOPMOST);
        addTabCtrl(2, L"BUTTON", tr(L"\u5168\u5C4F\u5E94\u7528\u65F6\u81EA\u52A8\u9690\u85CF", L"Auto-Hide in Fullscreen", L"Скрывать в полноэкранном режиме"), BS_AUTOCHECKBOX | WS_TABSTOP, xR, mid(22), 220, 22, ID_CHK_AUTOHIDE_FS);
        y += dy;

        addTabCtrl(2, L"BUTTON", tr(L"\u5B8C\u5168\u9F20\u6807\u7A7F\u900F\uFF08Alt \u62D6\u52A8\uFF09", L"Full Click-Through (Alt)", L"Полностью пропускать клики (Alt)"), BS_AUTOCHECKBOX | WS_TABSTOP, xR, mid(22), 220, 22, ID_CHK_CLICKTHROUGH);
        addTabCtrl(2, L"BUTTON", tr(L"\u5F00\u673A\u81EA\u52A8\u542F\u52A8", L"Launch at Startup", L"Запускать вместе с Windows"), BS_AUTOCHECKBOX | WS_TABSTOP, xL, mid(22), 220, 22, ID_CHK_AUTOSTART);
        y += dy;

        addTabCtrl(2, L"BUTTON", tr(L"\u542C\u6B4C\u81EA\u52A8\u6234\u8033\u673A", L"Auto Headphones on Music", L"Наушники, когда играет музыка"), BS_AUTOCHECKBOX | WS_TABSTOP, xL, mid(22), 220, 22, ID_CHK_AUTO_HEADPHONES);
        addTabCtrl(2, L"BUTTON", tr(L"手动启动时以管理员运行", L"Run as Admin on Manual Launch", L"Ручной запуск от админа"), BS_AUTOCHECKBOX | WS_TABSTOP, xR, mid(22), 220, 22, ID_CHK_RUN_ADMIN);
        y += dy;

        addTabCtrl(2, L"BUTTON", app.isElevated ? tr(L"\u5DF2\u7BA1\u7406\u5458\u8FD0\u884C", L"Running as Admin", L"Запущено от имени администратора")
                                                : tr(L"\u7BA1\u7406\u5458\u8EAB\u4EFD\u91CD\u542F", L"Restart as Admin", L"Перезапустить от имени администратора"),
                   BS_OWNERDRAW | WS_TABSTOP, xL, y, 150, 24, ID_BTN_RELAUNCH_ADMIN);
        addTabCtrl(2, L"BUTTON", tr(L"\u952E\u76D8\u76EE\u5F55", L"Keyboards", L"Клавиатуры"), BS_OWNERDRAW | WS_TABSTOP, 402, y, 82, 24, ID_BTN_KB_DIR);
        y += dy;

        addTabCtrl(2, L"STATIC", tr(L"OBS \u76F4\u64AD\u6355\u83B7", L"OBS Capture", L"Захват в OBS"), SS_LEFT, xL, mid(20), 96, 20, 0);
        HWND obsCb = addTabCtrl(2, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 140, y, 344, 120, ID_OBS_COMBO);
        SendMessageW(obsCb, CB_SETDROPPEDWIDTH, 610, 0);
        SendMessageW(obsCb, CB_ADDSTRING, 0, (LPARAM)tr(L"\u5173\u95ED\uFF08\u6B63\u5E38\u60AC\u6D6E\uFF09", L"Off (Normal Overlay)", L"Выкл. (обычное окно поверх)"));
        SendMessageW(obsCb, CB_ADDSTRING, 0, (LPARAM)tr(L"透明窗口（OBS / 抖音直播伴侣 WGC）", L"Transparent (OBS / Douyin WGC)", L"Прозрачное (OBS / Douyin WGC)"));
        SendMessageW(obsCb, CB_ADDSTRING, 0, (LPARAM)tr(L"直播窗口（绿幕 #00FF00，推荐 B站直播姬 / OBS）", L"Live window (#00FF00, recommended for Bilibili / OBS)", L"Окно трансляции (#00FF00, рекомендуется для Bilibili / OBS)"));
        // The switch belongs to the drop-down above (it only applies while a capture mode is on), so it
        // keeps its place close under that row instead of the uniform row pitch. The next row follows a
        // full row below the switch.
        addTabCtrl(2, L"BUTTON", tr(L"\u540E\u53F0\u9690\u85CF\u684C\u9762", L"Hide Desktop", L"Скрыть на рабочем столе"), BS_AUTOCHECKBOX | WS_TABSTOP, 140, y + 28, 344, 22, ID_CHK_OBS_HIDE);
        y += 28 + dy;

        // Bedtime window: at night the cat gets sleepy much sooner and wakes with a startle.
        addTabCtrl(2, L"STATIC", tr(L"作息", L"Bedtime", L"Режим сна"), SS_LEFT, xL, mid(20), 110, 20, 0);
        HWND nightCb = addTabCtrl(2, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 154, y, 330, 150, ID_NIGHT_MODE_COMBO);
        SendMessageW(nightCb, CB_SETDROPPEDWIDTH, 330, 0);
        SendMessageW(nightCb, CB_ADDSTRING, 0, (LPARAM)tr(L"关闭", L"Off", L"Выкл."));
        SendMessageW(nightCb, CB_ADDSTRING, 0, (LPARAM)tr(L"早睡（21:00–07:00）", L"Early (21:00-07:00)", L"Рано (21:00–07:00)"));
        SendMessageW(nightCb, CB_ADDSTRING, 0, (LPARAM)tr(L"标准（22:00–08:00）", L"Normal (22:00-08:00)", L"Обычно (22:00–08:00)"));
        SendMessageW(nightCb, CB_ADDSTRING, 0, (LPARAM)tr(L"夜猫（23:00–09:00）", L"Late (23:00-09:00)", L"Поздно (23:00–09:00)"));
        SendMessageW(nightCb, CB_ADDSTRING, 0, (LPARAM)tr(L"零点后（00:00–08:00）", L"Midnight (00:00-08:00)", L"После полуночи (00:00–08:00)"));
        SendMessageW(nightCb, CB_ADDSTRING, 0, (LPARAM)tr(L"熬夜（01:00–10:00）", L"Night Owl (01:00-10:00)", L"Совы (01:00–10:00)"));
        y += dy;

        // Break reminder after long uninterrupted typing; the cat lies down for a moment when it fires.
        addTabCtrl(2, L"STATIC", tr(L"休息提醒", L"Rest Reminder", L"Отдых"), SS_LEFT, xL, mid(20), 110, 20, 0);
        HWND restCb = addTabCtrl(2, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 154, y, 330, 150, ID_REST_REMINDER_COMBO);
        for (int i = 0; i < kRestReminderSteps; ++i) {
            const std::wstring item = kRestReminderMinutes[i] == 0
                ? std::wstring(tr(L"关闭", L"Off", L"Выкл."))
                : std::wstring(tr(L"连续打字 ", L"After ", L"После ")) + std::to_wstring(kRestReminderMinutes[i]) + tr(L" 分钟", L" min", L" мин");
            SendMessageW(restCb, CB_ADDSTRING, 0, (LPARAM)item.c_str());
        }
        y += dy;

        // Small moves while waiting for the user: looking around, ear flicks, a sniff, grooming.
        addTabCtrl(2, L"BUTTON", tr(L"等待时的小动作", L"Idle Fidgets", L"Движения в ожидании"), BS_AUTOCHECKBOX | WS_TABSTOP, xL, mid(22), 220, 22, ID_CHK_IDLE_FIDGETS);
        addTabCtrl(2, L"BUTTON", tr(L"统计…", L"Statistics...", L"Статистика…"), BS_OWNERDRAW | WS_TABSTOP, 402, y, 82, 24, ID_BTN_STATS);
        y += dy;

        // Every fidget on request: a drop-down with the fidgets and a button that shows the chosen
        // one (the list is filled in settings_ui::rebuildCombosAndSync).
        addTabCtrl(2, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, xL, y, 316, 240, ID_FIDGET_COMBO);
        addTabCtrl(2, L"BUTTON", tr(L"播放", L"Show", L"Показать"), BS_OWNERDRAW | WS_TABSTOP, 360, y, 124, 24, ID_BTN_FIDGET_SHOW);
        y += dy;
        addTabCtrl(2, L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS | SS_NOPREFIX, xL, mid(18), 448, 18, ID_FIDGET_STATUS, app.settingsSubFont);
        y += dy;

        // Plugins, the Skin Workshop, the website and the list of changes: they were in the tray menu
        // and are reached from here.
        addTabCtrl(2, L"BUTTON", tr(L"插件…", L"Plugins...", L"Плагины…"), BS_OWNERDRAW | WS_TABSTOP, xL, y, 220, 24, ID_BTN_PLUGINS);
        addTabCtrl(2, L"BUTTON", tr(L"皮肤工坊…", L"Skin Workshop...", L"Мастерская скинов…"), BS_OWNERDRAW | WS_TABSTOP, xR, y, 220, 24, ID_BTN_WORKSHOP);
        y += dy;
        addTabCtrl(2, L"BUTTON", tr(L"官网 (kurocat.cc)", L"Website (kurocat.cc)", L"Сайт (kurocat.cc)"), BS_OWNERDRAW | WS_TABSTOP, xL, y, 220, 24, ID_BTN_WEBSITE);
        addTabCtrl(2, L"BUTTON", (std::wstring(tr(L"更新日志 (v", L"What's New (v", L"Что нового (v")) + APP_VERSION + L")").c_str(),
                   BS_OWNERDRAW | WS_TABSTOP, xR, y, 220, 24, ID_BTN_CHANGELOG);
        y += dy;

        // Looking for a newer release: by itself after the start (the switch), whenever asked for
        // (the button), and through the proxy given here when the network is reached through one.
        addTabCtrl(2, L"BUTTON", tr(L"\u68C0\u67E5\u66F4\u65B0", L"Check for Updates", L"Проверять обновления"), BS_AUTOCHECKBOX | WS_TABSTOP, xL, mid(22), 220, 22, ID_CHK_CHECK_UPDATES);
        addTabCtrl(2, L"BUTTON", tr(L"\u68C0\u67E5\u66F4\u65B0\u2026", L"Check for Updates...", L"Проверить обновления\u2026"), BS_OWNERDRAW | WS_TABSTOP, xR, y, 220, 24, ID_BTN_CHECK_UPDATES);
        y += dy;
        addTabCtrl(2, L"STATIC", tr(L"\u66F4\u65B0\u4EE3\u7406", L"Proxy for Updates", L"Прокси для обновлений"), SS_LEFT, xL, mid(20), 220, 20, 0);
        HWND proxyEdit = addTabCtrl(2, L"EDIT", utf8ToWide(app.settings.updateProxy).c_str(), WS_TABSTOP | ES_AUTOHSCROLL, xR, y, 220, 24, ID_EDIT_UPDATE_PROXY);
        SendMessageW(proxyEdit, EM_SETLIMITTEXT, 63, 0);
        if (app.settingsDark) {
            // The dark frame of a text field. uxtheme.dll is loaded only for this one call.
            if (HMODULE hUx = LoadLibraryW(L"uxtheme.dll")) {
                using SetThemeFn = HRESULT(WINAPI*)(HWND, LPCWSTR, LPCWSTR);
                auto setTheme = reinterpret_cast<SetThemeFn>(GetProcAddress(hUx, "SetWindowTheme"));
                if (setTheme) setTheme(proxyEdit, L"DarkMode_Explorer", nullptr);
                FreeLibrary(hUx);
            }
        }
    }

    // Bottom Clean Action Bar (no emoji)
    addCtrl(L"BUTTON", tr(L"\u6279\u91CF\u5220\u9664\u76AE\u80A4", L"Batch Delete", L"Удалить скины"), BS_OWNERDRAW | WS_TABSTOP, 20, H - 40, 148, 28, ID_BTN_BATCH_DEL_SKIN);
    addCtrl(L"BUTTON", tr(L"\u5BFC\u5165\u76AE\u80A4\u2026", L"Import Skin...", L"Импорт скина..."), BS_OWNERDRAW | WS_TABSTOP, W - 20 - 128, H - 40, 128, 28, ID_BTN_DRESSING);

    restyleSettingsControls(win);
    settings_ui::rebuildCombosAndSync(app);
    switchSettingsTab(app, app.settingsTab);
    ShowWindow(win, SW_SHOWNORMAL);
    SetForegroundWindow(win);
}

namespace update_ui {
constexpr int ID_UPD_HEADING   = 3001;
constexpr int ID_UPD_BODY      = 3002;
constexpr int ID_UPD_SECONDARY = 3003;
constexpr int ID_UPD_CLOUD     = 3004;   // «Скачать из облака»: take the file from the cloud folder
constexpr int ID_UPD_GITHUB    = 3005;   // «Скачать с GitHub»: take the file from the release
constexpr int ID_UPD_REMIND    = 3006;   // «Больше не напоминать»
constexpr int ID_UPD_PAGE      = 3007;   // «Открыть страницу выпуска»

/// The buttons of the window that offers an update: the two places the file of the newer
/// release is taken from, and two lesser ones. The window is made with them only when GitHub
/// published the SHA-256 of the file, so that a downloaded copy can be told to be the real one.
struct UpdateChoice {
    std::wstring cloudLabel;    // empty = the cloud folder is not offered
    std::wstring gitHubLabel;
    std::wstring remindLabel;   // «Больше не напоминать»; empty = not offered (asked for by hand)
    std::wstring pageLabel;
};
#ifndef DM_GETDEFID
#define DM_GETDEFID (WM_USER + 0)
#endif
#ifndef DC_HASDEFID
#define DC_HASDEFID 0x534B
#endif

float monitorDpiScale(HMONITOR mon) {
    if (mon) {
        if (HMODULE shcore = LoadLibraryW(L"shcore.dll")) {
            using GetDpiForMonFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
            auto fn = (GetDpiForMonFn)(void*)GetProcAddress(shcore, "GetDpiForMonitor");
            UINT dx = 96, dy = 96;
            bool ok = (fn && SUCCEEDED(fn(mon, 0 /* MDT_EFFECTIVE_DPI */, &dx, &dy)) && dy > 0);
            FreeLibrary(shcore);
            if (ok) return (float)dy / 96.0f;
        }
    }
    HDC screen = GetDC(nullptr);
    float s = screen ? (GetDeviceCaps(screen, LOGPIXELSY) / 96.0f) : 1.0f;
    if (screen) ReleaseDC(nullptr, screen);
    return s > 0.0f ? s : 1.0f;
}

int measureTextWidth(HWND refWnd, HFONT font, const std::wstring& text) {
    if (text.empty()) return 0;
    HDC screen = GetDC(refWnd);
    HDC mem = CreateCompatibleDC(screen);
    HGDIOBJ oldF = mem ? SelectObject(mem, font) : nullptr;
    RECT rc = { 0, 0, 0, 0 };
    if (mem) {
        DrawTextW(mem, text.c_str(), (int)text.size(), &rc, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(mem, oldF);
        DeleteDC(mem);
    }
    if (screen) ReleaseDC(refWnd, screen);
    return (int)(rc.right - rc.left);
}

int measureWrappedTextHeight(HWND refWnd, HFONT font, const std::wstring& text, int widthPx) {
    if (text.empty()) return 0;
    HDC screen = GetDC(refWnd);
    HDC mem = CreateCompatibleDC(screen);
    HGDIOBJ oldF = mem ? SelectObject(mem, font) : nullptr;
    RECT rc = { 0, 0, std::max(40, widthPx), 0 };
    if (mem) {
        DrawTextW(mem, text.c_str(), (int)text.size(), &rc,
                  DT_CALCRECT | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX);
        SelectObject(mem, oldF);
        DeleteDC(mem);
    }
    if (screen) ReleaseDC(refWnd, screen);
    return std::max(16, (int)(rc.bottom - rc.top));
}

void cleanupGdiResources(AppState& app) {
    if (app.updateFont) { DeleteObject(app.updateFont); app.updateFont = nullptr; }
    if (app.updateBoldFont) { DeleteObject(app.updateBoldFont); app.updateBoldFont = nullptr; }
    if (app.updateHeadingFont) { DeleteObject(app.updateHeadingFont); app.updateHeadingFont = nullptr; }
    if (app.updateBgBrush) { DeleteObject(app.updateBgBrush); app.updateBgBrush = nullptr; }
}
} // namespace update_ui

LRESULT CALLBACK updateWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AppState* app = g_app;
    switch (msg) {
        case WM_ERASEBKGND:
            if (app && app->updateBgBrush) {
                RECT rc = {};
                GetClientRect(hwnd, &rc);
                FillRect((HDC)wParam, &rc, app->updateBgBrush);
                return TRUE;
            }
            break;
        case WM_CTLCOLORSTATIC:
            if (app && app->updateBgBrush) {
                HDC hdc = (HDC)wParam;
                SetBkMode(hdc, TRANSPARENT);
                SetTextColor(hdc, app->updateDark ? RGB(236, 238, 242) : RGB(28, 30, 34));
                return (LRESULT)app->updateBgBrush;
            }
            break;
        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            HDC hdc = BeginPaint(hwnd, &ps);
            if (app) {
                HDC screen = GetDC(hwnd);
                float dpi = screen ? (GetDeviceCaps(screen, LOGPIXELSY) / 96.0f) : 1.0f;
                if (screen) ReleaseDC(hwnd, screen);
                int icoSz = std::max(24, (int)std::lround(36.0f * dpi));
                int icoX = std::max(14, (int)std::lround(20.0f * dpi));
                int icoY = std::max(14, (int)std::lround(20.0f * dpi));
                LPCWSTR iconId = app->updateIsWarning ? IDI_WARNING : IDI_INFORMATION;
                HICON hIco = (HICON)LoadImageW(nullptr, iconId, IMAGE_ICON, icoSz, icoSz, LR_SHARED);
                if (!hIco) hIco = LoadIconW(nullptr, iconId);
                if (hIco) {
                    DrawIconEx(hdc, icoX, icoY, hIco, icoSz, icoSz, 0, nullptr, DI_NORMAL);
                }
                // The bar of the download: how much of the file arrived out of what is expected.
                if (app->updateDialogKind == UpdateDialogKind::Downloading &&
                    app->updateProgressRect.right > app->updateProgressRect.left) {
                    RECT track = app->updateProgressRect;
                    HBRUSH trackBrush = CreateSolidBrush(app->updateDark ? RGB(60, 60, 66) : RGB(214, 216, 220));
                    FillRect(hdc, &track, trackBrush);
                    DeleteObject(trackBrush);
                    const int filled = track.left + (int)((long long)(track.right - track.left) * app->updateProgressPermille / 1000);
                    RECT fill = { track.left, track.top, (std::min)(filled, (int)track.right), track.bottom };
                    HBRUSH fillBrush = CreateSolidBrush(app->updateDark ? RGB(130, 170, 255) : RGB(0, 120, 215));
                    FillRect(hdc, &fill, fillBrush);
                    DeleteObject(fillBrush);
                }
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case DM_GETDEFID:
            if (app) return MAKELRESULT((WORD)app->updateDefaultBtnId, DC_HASDEFID);
            break;
        case WM_UPDATE_DOWNLOAD_PROGRESS:
            // A report of the download that is running: how much of the file arrived.
            if (app && app->updateDialogKind == UpdateDialogKind::Downloading &&
                (int)((wParam >> 16) & 0x7FFF) == app->updateDownloadGeneration) {
                const bool totalKnown = (wParam & 0x8000u) != 0;
                const int permille = (int)(wParam & 0x7FFF);
                app->updateProgressPermille = totalKnown ? permille : 0;
                if (HWND body = GetDlgItem(hwnd, update_ui::ID_UPD_BODY)) {
                    SetWindowTextW(body, updateDownloadStatusText(*app, true, (unsigned long long)lParam, totalKnown, permille).c_str());
                }
                if (app->updateProgressRect.right > app->updateProgressRect.left) InvalidateRect(hwnd, &app->updateProgressRect, FALSE);
                return 0;
            }
            break;
        case WM_COMMAND: {
            if (!app) return 0;
            int id = LOWORD(wParam);
            if (id == update_ui::ID_UPD_CLOUD || id == update_ui::ID_UPD_GITHUB) {
                // The user named the place: the file is fetched, checked against the SHA-256
                // GitHub published, and installed when it is the real one.
                startUpdateDownload(*app, id == update_ui::ID_UPD_CLOUD ? kuro_update::UpdateSource::Cloud
                                                                        : kuro_update::UpdateSource::GitHub);
                return 0;
            }
            if (id == update_ui::ID_UPD_PAGE) {
                // The page of the release opens; the window stays, the choice can still be made.
                if (!app->updateDialogUrl.empty()) {
                    ShellExecuteW(nullptr, L"open", app->updateDialogUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
                return 0;
            }
            if (id == update_ui::ID_UPD_REMIND) {
                // «Больше не напоминать»: this release stays in the tray menu, but its dialog
                // stops coming back by itself at every start. The next release reminds again.
                app->settings.suppressedUpdateVersion.assign(app->availableUpdateVersion.begin(), app->availableUpdateVersion.end());
                app->settings.saveToRegistry();
                DestroyWindow(hwnd);
                return 0;
            }
            if (id == IDOK) {
                // For a found update the main button opens the page of the release; the other
                // dialogs have nothing to do but close.
                const bool openPage = app->updateDialogKind == UpdateDialogKind::UpdateAvailable;
                std::wstring url = app->updateDialogUrl;
                DestroyWindow(hwnd);
                if (openPage && !url.empty()) {
                    ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
                return 0;
            }
            if (id == update_ui::ID_UPD_SECONDARY) {
                if (app->updateDialogKind == UpdateDialogKind::UpdateAvailable) {
                    // «Больше не напоминать»: this release stays in the tray menu, but its dialog
                    // stops coming back by itself at every start. The next release reminds again.
                    app->settings.suppressedUpdateVersion.assign(app->availableUpdateVersion.begin(), app->availableUpdateVersion.end());
                    app->settings.saveToRegistry();
                    DestroyWindow(hwnd);
                } else {
                    std::wstring url = app->updateDialogUrl.empty() ? UPDATE_PAGE_URL : app->updateDialogUrl;
                    DestroyWindow(hwnd);
                    ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
                return 0;
            }
            if (id == IDCANCEL) {
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        }
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            if (app && app->updateWnd == hwnd) {
                app->updateWnd = nullptr;
                // Closing the window while the file arrives ends the download: nothing is installed
                // that the user stopped watching. The thread reports its end all the same.
                if (app->isUpdating && app->updateCancelEvent) SetEvent(app->updateCancelEvent);
                app->updateDialogKind = UpdateDialogKind::None;
                app->updateDialogUrl.clear();
                update_ui::cleanupGdiResources(*app);
                if (!app->replacingUpdateWnd) {
                    restoreTopmostAfterUpdateDialog(*app);
                }
            }
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void showUpdateResultWindow(AppState& app,
                            UpdateDialogKind kind,
                            const std::wstring& title,
                            const std::wstring& heading,
                            const std::wstring& body,
                            bool isWarning,
                            bool bringToFront,
                            const std::wstring& url,
                            const std::wstring& primaryLabel,
                            const std::wstring& secondaryLabel,
                            const std::wstring& cancelLabel,
                            const update_ui::UpdateChoice* choice = nullptr) {
    if (app.updateWnd && IsWindow(app.updateWnd)) {
        app.replacingUpdateWnd = true;
        DestroyWindow(app.updateWnd);
        app.replacingUpdateWnd = false;
    }
    update_ui::cleanupGdiResources(app);

    HINSTANCE inst = GetModuleHandleW(nullptr);
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = updateWndProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
        wc.lpszClassName = UPDATE_WINDOW_CLASS;
        registered = RegisterClassExW(&wc) != 0;
    }

    POINT curPt = {};
    GetCursorPos(&curPt);
    HWND fg = GetForegroundWindow();
    HMONITOR mon = (fg && IsWindow(fg) && IsWindowVisible(fg) && fg != app.hwnd && fg != app.menuOwnerHwnd)
        ? MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST)
        : MonitorFromPoint(curPt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    RECT work = {};
    if (GetMonitorInfoW(mon, &mi)) {
        work = mi.rcWork;
    } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    }

    float dpiScale = update_ui::monitorDpiScale(mon);
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    RECT frameRc = { 0, 0, 0, 0 };
    AdjustWindowRectEx(&frameRc, style, FALSE, 0);
    int frameW = frameRc.right - frameRc.left, frameH = frameRc.bottom - frameRc.top;
    int maxClientW = std::max(320, (int)(work.right - work.left) - frameW - 24);
    int maxClientH = std::max(180, (int)(work.bottom - work.top) - frameH - 24);
    const int baseW = choice ? 568 : 472;
    float k = std::min(dpiScale, (float)maxClientW / (float)baseW);
    if (k < 0.65f) k = 0.65f;
    auto px = [&](int v) { return (int)std::lround(v * k); };

    app.updateDark = settings_ui::isWindowsDarkMode();
    app.updateIsWarning = isWarning;
    app.updateDialogKind = kind;
    app.updateDialogUrl = url;
    app.updateProgressRect = {};
    app.updateProgressPermille = 0;
    app.updateDefaultBtnId = IDOK;
    app.updateBgBrush = CreateSolidBrush(app.updateDark ? RGB(32, 32, 36) : RGB(246, 246, 248));
    app.updateFont = CreateFontW(-px(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    app.updateBoldFont = CreateFontW(-px(13), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    app.updateHeadingFont = CreateFontW(-px(15), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

    int clientW = px(baseW);
    int textX = px(72);
    int textW = std::max(120, clientW - textX - px(22));
    int headH = update_ui::measureWrappedTextHeight(nullptr, app.updateHeadingFont, heading, textW) + px(2);
    int bodyH = update_ui::measureWrappedTextHeight(nullptr, app.updateFont, body, textW) + px(6);
    int btnH = px(28);
    // The bar of the download sits under the text while the file arrives.
    const int progressH = kind == UpdateDialogKind::Downloading ? px(24) : 0;
    const int rowGap = px(8);
    const int buttonsH = choice ? 2 * btnH + rowGap : btnH;
    int btnY = std::max(px(72), px(20) + headH + px(8) + bodyH + px(14) + progressH);
    int clientH = std::min(maxClientH, btnY + buttonsH + px(18));
    if (clientH < btnY + buttonsH + px(12)) {
        btnY = std::max(px(40), clientH - buttonsH - px(14));
        bodyH = std::max(px(24), btnY - (px(20) + headH + px(8) + px(14)) - progressH);
    }
    if (progressH) {
        const int barY = px(20) + headH + px(8) + bodyH + px(8);
        app.updateProgressRect = { textX, barY, textX + textW, barY + px(8) };
    }

    RECT rc = { 0, 0, clientW, clientH };
    AdjustWindowRectEx(&rc, style, FALSE, 0);
    int winW = rc.right - rc.left, winH = rc.bottom - rc.top;
    int posX = std::max((int)work.left, (int)(work.left + work.right - winW) / 2);
    int posY = std::max((int)work.top, (int)(work.top + work.bottom - winH) / 2);

    // Yield topmost on the cat / dressing room before showing the non-modal dialog so the
    // dialog is never obscured by the overlay window while remaining non-topmost itself.
    demoteTopmostForUpdateDialog(app);

    HWND win = CreateWindowExW(0, UPDATE_WINDOW_CLASS, title.c_str(), style,
        posX, posY, winW, winH, nullptr, nullptr, inst, nullptr);
    if (!win) {
        update_ui::cleanupGdiResources(app);
        app.updateDialogKind = UpdateDialogKind::None;
        app.updateDialogUrl.clear();
        restoreTopmostAfterUpdateDialog(app);
        return;
    }
    app.updateWnd = win;
    settings_ui::applyDwmDarkTitleBar(win, app.updateDark);

    HWND hHead = CreateWindowExW(0, L"STATIC", heading.c_str(),
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_EDITCONTROL | SS_NOPREFIX,
        textX, px(20), textW, headH, win, (HMENU)(INT_PTR)update_ui::ID_UPD_HEADING, inst, nullptr);
    if (hHead) SendMessageW(hHead, WM_SETFONT, (WPARAM)app.updateHeadingFont, TRUE);

    HWND hBody = CreateWindowExW(0, L"STATIC", body.c_str(),
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_EDITCONTROL | SS_NOPREFIX,
        textX, px(20) + headH + px(8), textW, bodyH, win, (HMENU)(INT_PTR)update_ui::ID_UPD_BODY, inst, nullptr);
    if (hBody) SendMessageW(hBody, WM_SETFONT, (WPARAM)app.updateFont, TRUE);

    auto addBtn = [&](const std::wstring& label, int id, bool isDefault, int x, int y, int bw) {
        if (label.empty()) return;
        HFONT fnt = isDefault ? app.updateBoldFont : app.updateFont;
        HWND b = CreateWindowExW(0, L"BUTTON", label.c_str(),
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | (isDefault ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON),
            x, y, bw, btnH, win, (HMENU)(INT_PTR)id, inst, nullptr);
        if (b) SendMessageW(b, WM_SETFONT, (WPARAM)fnt, TRUE);
    };
    // One row at the right edge, added right to left, each button as wide as its words: the
    // Russian labels are longer than the English and Chinese ones, and the upper bound used to
    // clip them.
    auto addRightRow = [&](int y, int defaultId,
                           const std::wstring& right, int rightId,
                           const std::wstring& middle, int middleId,
                           const std::wstring& left, int leftId) {
        int rightEdge = clientW - px(20);
        auto place = [&](const std::wstring& label, int id, bool isDefault) {
            if (label.empty()) return;
            HFONT fnt = isDefault ? app.updateBoldFont : app.updateFont;
            int measuredW = update_ui::measureTextWidth(win, fnt, label);
            int wanted = measuredW + px(28);
            int bw = std::clamp(wanted, px(84), std::max(px(176), wanted));
            rightEdge -= bw;
            addBtn(label, id, isDefault, rightEdge, y, bw);
            rightEdge -= px(8);
        };
        place(right, rightId, rightId == defaultId);
        place(middle, middleId, middleId == defaultId);
        place(left, leftId, leftId == defaultId);
    };

    if (choice) {
        // The two places, side by side, each half of the width of the text; the cloud folder
        // first, as it is the nearer one where GitHub is far. Under them, the lesser two.
        const bool cloudOffered = !choice->cloudLabel.empty();
        if (cloudOffered) {
            const int half = (textW - px(8)) / 2;
            addBtn(choice->cloudLabel, update_ui::ID_UPD_CLOUD, true, textX, btnY, half);
            addBtn(choice->gitHubLabel, update_ui::ID_UPD_GITHUB, false, textX + half + px(8), btnY, textW - half - px(8));
        } else {
            addBtn(choice->gitHubLabel, update_ui::ID_UPD_GITHUB, true, textX, btnY, textW);
        }
        addRightRow(btnY + btnH + rowGap, 0, choice->pageLabel, update_ui::ID_UPD_PAGE,
                    choice->remindLabel, update_ui::ID_UPD_REMIND, L"", 0);
        app.updateDefaultBtnId = cloudOffered ? update_ui::ID_UPD_CLOUD : update_ui::ID_UPD_GITHUB;
    } else {
        // Add right-to-left: Cancel -> Secondary -> Primary
        addRightRow(btnY, IDOK, cancelLabel, IDCANCEL, secondaryLabel, update_ui::ID_UPD_SECONDARY, primaryLabel, IDOK);
        app.updateDefaultBtnId = IDOK;
    }

    bool fullscreenFg = isForegroundFullscreen(app.hwnd);
    bool shouldSurface = bringToFront || !fullscreenFg;
    ShowWindow(win, SW_SHOWNOACTIVATE);
    if (shouldSurface) {
        // Briefly raise via HWND_TOPMOST -> HWND_NOTOPMOST so the dialog appears visibly
        // above normal windows the user switched to, without staying permanently topmost.
        SetWindowPos(win, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        SetWindowPos(win, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    } else {
        SetWindowPos(win, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    if (app.hwnd && IsWindow(app.hwnd) && app.isVisible && !app.hiddenByFullscreen &&
        !(app.settings.obsCaptureMode == 1 && app.settings.obsHideDesktop)) {
        SetWindowPos(app.hwnd, win, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }
    if (shouldSurface) {
        AllowSetForegroundWindow(ASFW_ANY);
        BringWindowToTop(win);
        SetForegroundWindow(win);
        if (GetForegroundWindow() == win) {
            if (HWND defBtn = GetDlgItem(win, app.updateDefaultBtnId)) SetFocus(defBtn);
        }
    }
}

void showChangelogWindow(AppState& app) {
    const int lang = app.settings.language;
    std::string verUtf8;
    for (wchar_t ch : std::wstring(APP_VERSION)) verUtf8.push_back((char)ch);
    app.settings.lastSeenChangelogVersion = verUtf8;
    app.settings.saveToRegistry();

    std::wstring title = (lang == UI_LANG_EN)
        ? (L"KuroCat v" + std::wstring(APP_VERSION) + L" What's New")
        : (lang == UI_LANG_RU)
        ? (L"KuroCat v" + std::wstring(APP_VERSION) + L": что нового")
        : (L"KuroCat v" + std::wstring(APP_VERSION) + L" \u66F4\u65B0\u65E5\u5FD7");
    std::wstring heading = (lang == UI_LANG_EN)
        ? (L"Welcome to KuroCat v" + std::wstring(APP_VERSION))
        : (lang == UI_LANG_RU)
        ? (L"Добро пожаловать в KuroCat v" + std::wstring(APP_VERSION))
        : (L"\u6B22\u8FCE\u4F7F\u7528 KuroCat v" + std::wstring(APP_VERSION) + L"\uFF01\u672C\u6B21\u6838\u5FC3\u5347\u7EA7\uFF1A");
    // The list of everything that changed since v1.8.0: moves first, then settings.
    std::wstring body = pickLang(lang,
        L"• 发现新版本时，可以选择从云端文件夹（cloud01.gov35.ru）或从 GitHub 下载。小猫会下载文件，按 GitHub 为这个版本公布的 SHA-256 校验，安装后重新启动；校验不通过的文件不会被安装。云端文件夹里的文件由脚本 scripts/publish-cloud.ps1 上传。\n\n"
        L"• 设置「系统」页的「更新代理」地址栏有了边框，看得出是可以填写的输入框。\n\n"
        L"• 等待时的小动作更安静：上一个动作结束后隔 5–11 秒才开始下一个，随机选取的动作不会是最近播放过的三个之一。\n\n"
        L"• 新的等待小动作：小猫会伸懒腰、打哈欠、摇尾巴、竖耳听、警觉张望和挪爪子。等待时的小动作一共十三种。\n\n"
        L"• 小猫还会洗脸、挠耳朵；睡着时会抖动耳朵和爪子，像在梦里追猎。\n\n"
        L"• 小猫会用爪子扑鼠标指针：把指针停在前爪附近，小猫就抬起一只爪子跟着它，指针一停下就用爪子扑上去。\n\n"
        L"• 「闻一闻」「卷尾巴」「摇尾巴」更明显了。\n\n"
        L"• 激光点游戏：长时间没有输入时小猫会自己开始玩，菜单项已移除。开始打字即可结束游戏；关闭「等待时的小动作」也会关闭它。\n\n"
        L"• 设置的「系统」页新增「显示」按钮：播放所选的小动作，或依次播放全部。\n\n"
        L"• 新增开关「关闭小猫的全部声音」。\n\n"
        L"• 托盘菜单更短了：插件、皮肤工坊、官网和更新日志移到了设置的「系统」页，平整键盘与直播捕获只在设置中更改。「开机自启动」仍留在菜单里。\n\n"
        L"• 程序会在 GitHub（b0numn0cte/KuroCat）上查找新版本：启动几秒后询问最新发布，如果有更新，会显示变更列表。这个请求是程序自己发送的唯一网络请求。开关「检查更新」、按钮「检查更新…」和代理地址栏都在「系统」页。",
        L"• When a newer version is found, the window offers two places to take its file from: the cloud folder (cloud01.gov35.ru) or GitHub. The cat downloads the file, checks it against the SHA-256 GitHub published for that version, installs it and restarts; a file that does not match is never installed. The files for the cloud folder are put there by the script scripts/publish-cloud.ps1.\n\n"
        L"• The proxy field on the System tab of Settings now has a frame, so it is recognisable as a field to fill in.\n\n"
        L"• The idle fidgets are calmer now: the next one begins 5–11 seconds after the one before ended, and a fidget chosen at random is never one of the last three played.\n\n"
        L"• New idle fidgets: the cat stretches, yawns, wags its tail, pricks up its ears, looks alert and shifts its paws. Thirteen fidgets in all while it waits.\n\n"
        L"• It also washes and scratches behind an ear, and twitches an ear and a paw in its sleep, as if dreaming of a hunt.\n\n"
        L"• The cat pounces on the mouse pointer with a paw: keep the pointer by its front paws and it lifts a paw and follows it, bringing the paw down on the pointer whenever it stops.\n\n"
        L"• Sniff, Tail Curl and Tail Wag are easier to see now.\n\n"
        L"• The laser-dot game is one of the moves the cat makes on its own in a long pause; the menu item is gone. Start typing to end the game; the Idle Fidgets switch turns the game off too.\n\n"
        L"• Settings, System tab, has a Show button that plays the chosen fidget, or every one in turn.\n\n"
        L"• New switch: turn off all sounds of the cat.\n\n"
        L"• The tray menu is shorter: plugins, the Skin Workshop, the website and this list moved to Settings (System tab), where the level keyboard and stream capture already were. Launch at Startup stays in the menu.\n\n"
        L"• The program looks for a newer version on GitHub (b0numn0cte/KuroCat): a few seconds after it starts it asks about the latest release and, when that is newer, shows a window with the list of changes. This request is the only thing the program sends into the network by itself. The Check for Updates switch, the Check for Updates button and the proxy field are on the System tab.",
        L"• Новую версию можно установить прямо из программы: в окне об обновлении выберите, откуда скачать файл — из облачной папки (cloud01.gov35.ru) или с GitHub. Кот скачает его, проверит по контрольной сумме SHA-256, которую GitHub опубликовал для этой версии, установит и перезапустится; файл, не совпавший с контрольной суммой, не устанавливается. Файлы для облачной папки выкладываются скриптом scripts/publish-cloud.ps1.\n\n"
        L"• Поле «Прокси для обновлений» на вкладке «Система» получило рамку: теперь видно, что это поле для заполнения.\n\n"
        L"• Движения в ожидании стали спокойнее: следующее начинается через 5–11 секунд после того, как закончилось предыдущее, и случайно выбранное движение никогда не повторяет одно из трёх последних.\n\n"
        L"• Новые движения в ожидании: кот потягивается, зевает, качает хвостом, прислушивается, настораживается и переставляет лапы. Всего движений в ожидании — тринадцать.\n\n"
        L"• Ещё кот умывается и чешет за ухом, а во сне дёргает ухом и лапой, будто охотится во сне.\n\n"
        L"• Кот ловит курсор лапой: задержите указатель мыши возле его передних лап, и кот начнёт следить за ним поднятой лапой, а как только курсор замрёт — накроет его.\n\n"
        L"• Движения «Принюхивается», «Завивает хвост» и «Качает хвостом» стали заметнее.\n\n"
        L"• Игра с лазерной точкой: теперь кот начинает её сам в долгих паузах, пункт меню больше не нужен. Начните печатать, чтобы прервать игру; выключатель «Движения в ожидании» отключает и её.\n\n"
        L"• В настройках, на вкладке «Система», появилась кнопка «Показать»: кот показывает выбранное движение или все по очереди.\n\n"
        L"• Новый выключатель «Отключить все звуки кота».\n\n"
        L"• Меню в трее стало короче: плагины, мастерская скинов, сайт и «Что нового» перенесены в настройки, на вкладку «Система»; ровная клавиатура и захват трансляции тоже настраиваются только там. Галочка «Запускать вместе с Windows» осталась в меню.\n\n"
        L"• Программа ищет новую версию на GitHub (b0numn0cte/KuroCat): через несколько секунд после запуска она спрашивает о последнем выпуске и, если он новее, показывает окно со списком изменений. Этот запрос — единственное, что программа отправляет в сеть сама. Выключатель «Проверять обновления», кнопка «Проверить обновления…» и поле «Прокси для обновлений» — на вкладке «Система»."
    );
    showUpdateResultWindow(
        app, UpdateDialogKind::UpToDate, title, heading, body, false, false,
        L"", pickLang(lang,L"知道了",L"Got It",L"Понятно"), L"", L"");
}

/// Opens the page of the release that was found (or of the newest release) in the browser.
void openReleasePage(AppState& app) {
    std::wstring url = app.availableUpdateUrl.empty() ? UPDATE_PAGE_URL : app.availableUpdateUrl;
    ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

/// Takes the proxy address typed in the Settings window into the settings, when it changed.
void readProxyField(AppState& app) {
    HWND win = (app.settingsWnd && IsWindow(app.settingsWnd)) ? app.settingsWnd : nullptr;
    HWND edit = win ? GetDlgItem(win, settings_ui::ID_EDIT_UPDATE_PROXY) : nullptr;
    if (!edit) return;
    wchar_t buf[128] = {};
    GetWindowTextW(edit, buf, 127);
    std::wstring typedW(buf);
    const size_t first = typedW.find_first_not_of(L" \t\r\n");
    const size_t last = typedW.find_last_not_of(L" \t\r\n");
    typedW = (first == std::wstring::npos) ? std::wstring() : typedW.substr(first, last - first + 1);
    if (typedW.size() > 63) return;   // longer than the field holds (the window of the Settings was not ours)
    const std::string typed = wideToUtf8(typedW);
    if (typed == app.settings.updateProxy) return;
    app.settings.updateProxy = typed;
    app.settings.saveToRegistry();
}

/// The check button and the proxy field of the Settings window follow the setting and the state
/// of the check: while a check runs the button says so and cannot be pressed again.
void syncUpdateControls(AppState& app) {
    HWND win = (app.settingsWnd && IsWindow(app.settingsWnd)) ? app.settingsWnd : nullptr;
    if (!win) return;
    const int lang = app.settings.language;
    const bool on = app.settings.checkUpdates;
    if (HWND btn = GetDlgItem(win, settings_ui::ID_BTN_CHECK_UPDATES)) {
        EnableWindow(btn, on && !app.isManualUpdateCheck);
        SetWindowTextW(btn, app.isManualUpdateCheck
            ? pickLang(lang, L"\u6B63\u5728\u68C0\u67E5\u2026", L"Checking...", L"Проверяю\u2026")
            : pickLang(lang, L"\u68C0\u67E5\u66F4\u65B0\u2026", L"Check for Updates...", L"Проверить обновления\u2026"));
        InvalidateRect(btn, nullptr, TRUE);
    }
    if (HWND edit = GetDlgItem(win, settings_ui::ID_EDIT_UPDATE_PROXY)) EnableWindow(edit, on);
}

void handleUpdateCheckResult(AppState& app, const UpdateCheckResult& res);

/// The check asked for from the Settings window. The address typed in the proxy field is used at once.
void startManualUpdateCheck(AppState& app) {
    if (app.isManualUpdateCheck || !app.settings.checkUpdates || !app.menuOwnerHwnd) return;
    readProxyField(app);
    // An address the request cannot use is said so at once: quietly going without the proxy would
    // look like a network problem.
    if (!app.settings.updateProxy.empty() && kuro_update::cleanProxyAddress(app.settings.updateProxy).empty()) {
        const int lang = app.settings.language;
        const std::wstring typed = utf8ToWide(app.settings.updateProxy);
        std::wstring body = (lang == UI_LANG_EN)
            ? (L"The proxy address \"" + typed + L"\" is not understood. It has the form host:port, for example 127.0.0.1:2080. Correct it in the proxy field and try again.")
            : (lang == UI_LANG_RU)
            ? (L"Адрес прокси \"" + typed + L"\" не понят. Нужен адрес вида «хост:порт», например 127.0.0.1:2080. Исправьте его в поле «Прокси для обновлений» и попробуйте снова.")
            : (L"\u4EE3\u7406\u5730\u5740\u300C" + typed + L"\u300D\u65E0\u6CD5\u8BC6\u522B\u3002"
               L"\u5E94\u586B\u5199\u4E3A\u300C\u4E3B\u673A:\u7AEF\u53E3\u300D\uFF0C\u4F8B\u5982 127.0.0.1:2080\u3002"
               L"\u8BF7\u5728\u300C\u66F4\u65B0\u4EE3\u7406\u300D\u680F\u4E2D\u6539\u6B63\u540E\u91CD\u8BD5\u3002");   // 代理地址「…」无法识别。应填写为「主机:端口」，例如 127.0.0.1:2080。请在「更新代理」栏中改正后重试。
        showUpdateResultWindow(
            app, UpdateDialogKind::CheckFailed,
            pickLang(lang, L"KuroCat \u68C0\u67E5\u66F4\u65B0", L"KuroCat Check for Updates", L"KuroCat: проверка обновлений"),
            pickLang(lang, L"\u65E0\u6CD5\u68C0\u67E5\u66F4\u65B0", L"Unable to check for updates", L"Не удалось проверить обновления"),
            body, true, true, L"",
            pickLang(lang, L"\u597D", L"OK", L"ОК"), L"", L"");
        return;
    }
    if (!startAsyncUpdateCheck(app.menuOwnerHwnd, true, 0, updateProxyForRequest(app))) {
        // The check could not even be started: it is said the same way as a check without an answer.
        UpdateCheckResult notStarted;
        notStarted.manual = true;
        handleUpdateCheckResult(app, notStarted);
        return;
    }
    app.isManualUpdateCheck = true;
    syncUpdateControls(app);
}

void handleUpdateCheckResult(AppState& app, const UpdateCheckResult& res) {
    if (res.manual) app.isManualUpdateCheck = false;
    syncUpdateControls(app);
    const int lang = app.settings.language;
    if (res.ok && res.hasUpdate) {
        app.availableUpdateVersion = res.latestTag;
        // GitHub names the page of the release; without a usable address it is the list of releases.
        const std::wstring page = res.releaseUrl.empty() ? UPDATE_PAGE_URL : res.releaseUrl;
        app.availableUpdateUrl = page;
        app.availableUpdateSha256 = res.programSha256;
        app.availableUpdateBytes = res.programBytes;
        app.updateNotes = res.notes;
        if (!res.manual) {
            // A release whose reminder was switched off stays in the tray menu only.
            std::string tagUtf8(res.latestTag.begin(), res.latestTag.end());
            if (tagUtf8 == app.settings.suppressedUpdateVersion) return;
        }

        // The window offers the two places to take the file from, when GitHub published its SHA-256.
        showUpdateChoiceWindow(app, res.manual, res.manual);
    } else if (res.ok) {
        // The newest release is not newer than this program: nothing waits in the tray menu any more.
        app.availableUpdateVersion.clear();
        app.availableUpdateUrl.clear();
        app.availableUpdateSha256.clear();
        app.availableUpdateBytes = 0;
        app.updateNotes.clear();
        if (!res.manual) return;   // the automatic check has nothing to say
        std::wstring title = pickLang(lang, L"KuroCat \u68C0\u67E5\u66F4\u65B0", L"KuroCat Check for Updates", L"KuroCat: проверка обновлений");
        std::wstring heading = pickLang(lang, L"\u5DF2\u662F\u6700\u65B0\u7248\u672C", L"You are up to date", L"У вас последняя версия");
        std::wstring body = (lang == UI_LANG_EN)
            ? (L"Current version v" + std::wstring(APP_VERSION) + L" is already the latest version.")
            : (lang == UI_LANG_RU)
            ? (L"Версия v" + std::wstring(APP_VERSION) + L" \u2014 последняя.")
            : (L"\u5F53\u524D\u7248\u672C v" + std::wstring(APP_VERSION) + L" \u5DF2\u662F\u6700\u65B0\u7248\u672C\u3002");
        showUpdateResultWindow(
            app, UpdateDialogKind::UpToDate, title, heading, body, false, true,
            UPDATE_PAGE_URL,
            pickLang(lang, L"\u597D", L"OK", L"ОК"),
            pickLang(lang, L"\u53D1\u5E03\u9875\u9762", L"Release Page", L"Страница релизов"),
            L"");
    } else if (res.manual) {
        std::wstring title = pickLang(lang, L"KuroCat \u68C0\u67E5\u66F4\u65B0", L"KuroCat Check for Updates", L"KuroCat: проверка обновлений");
        std::wstring heading = pickLang(lang, L"\u65E0\u6CD5\u68C0\u67E5\u66F4\u65B0", L"Unable to check for updates", L"Не удалось проверить обновления");
        std::wstring body = (lang == UI_LANG_EN)
            ? (L"GitHub (api.github.com) gave no answer. Check the network connection. "
               "If the computer reaches the network through a proxy, enter its address in the proxy field of this tab and try again.")
            : (lang == UI_LANG_RU)
            ? (L"Кот не получил ответ от GitHub (api.github.com). Проверьте подключение к сети. "
               "Если компьютер выходит в интернет через прокси, впишите его адрес в поле «Прокси для обновлений» на этой вкладке и попробуйте снова.")
            : (L"\u65E0\u6CD5\u4ECE GitHub \u83B7\u53D6\u56DE\u7B54\u3002\u8BF7\u68C0\u67E5\u7F51\u7EDC\u8FDE\u63A5\uFF1B"
               L"\u5982\u679C\u7535\u8111\u901A\u8FC7\u4EE3\u7406\u4E0A\u7F51\uFF0C\u8BF7\u5728\u8BBE\u7F6E\u7684\u300C\u7CFB\u7EDF\u300D\u9875"
               L"\u7684\u300C\u66F4\u65B0\u4EE3\u7406\u300D\u680F\u586B\u5199\u4EE3\u7406\u5730\u5740\u540E\u91CD\u8BD5\u3002");
        showUpdateResultWindow(
            app, UpdateDialogKind::CheckFailed, title, heading, body, true, true,
            UPDATE_PAGE_URL,
            pickLang(lang, L"\u597D", L"OK", L"ОК"),
            pickLang(lang, L"\u53D1\u5E03\u9875\u9762", L"Release Page", L"Страница релизов"),
            L"");
    }
}

// MARK: - The windows of an update: the choice of the place, the download, and what came of it

/// The text of the download window: where the file comes from and how much of it arrived.
std::wstring updateDownloadStatusText(const AppState& app, bool started, unsigned long long received,
                                      bool totalKnown, int permille) {
    const int lang = app.settings.language;
    auto megabytes = [&](unsigned long long bytes) {
        // One decimal with the separator the language writes; no locale is relied upon.
        const unsigned long long tenths = bytes * 10 / (1024 * 1024);
        wchar_t buf[40] = {};
        swprintf(buf, 40, lang == UI_LANG_RU ? L"%llu,%llu \u041C\u0411" : L"%llu.%llu MB", tenths / 10, tenths % 10);
        return std::wstring(buf);
    };
    const bool fromCloud = app.updateDownloadSource == kuro_update::UpdateSource::Cloud;
    std::wstring text;
    if (lang == UI_LANG_RU) {
        text = fromCloud ? L"\u0421\u043A\u0430\u0447\u0438\u0432\u0430\u043D\u0438\u0435 \u0438\u0437 \u043E\u0431\u043B\u0430\u043A\u0430" : L"\u0421\u043A\u0430\u0447\u0438\u0432\u0430\u043D\u0438\u0435 \u0441 GitHub";
    } else if (lang == UI_LANG_EN) {
        text = fromCloud ? L"Downloading from the cloud folder" : L"Downloading from GitHub";
    } else {
        text = fromCloud ? L"\u6B63\u5728\u4ECE\u4E91\u7AEF\u4E0B\u8F7D" : L"\u6B63\u5728\u4ECE GitHub \u4E0B\u8F7D";
    }
    if (started) {
        text += pickLang(lang, L"\uFF1A", L": ", L": ") + megabytes(received);
        if (totalKnown) {
            text += pickLang(lang, L" / ", L" of ", L" \u0438\u0437 ") + megabytes(app.updateDownloadTotal)
                  + pickLang(lang, L"\uFF08", L" (", L" (") + std::to_wstring(permille / 10) + pickLang(lang, L"%\uFF09", L" %)", L" %)");
        }
    } else {
        text += L"\u2026";
    }
    return text + L"\n\n" + pickLang(lang, L"\u6587\u4EF6\u4F1A\u6309 GitHub \u516C\u5E03\u7684 SHA-256 \u6821\u9A8C\uFF0C\u5B89\u88C5\u540E\u5C0F\u732B\u91CD\u65B0\u542F\u52A8\u3002\u5173\u95ED\u6B64\u7A97\u53E3\u53EF\u53D6\u6D88\u3002",
        L"The file is checked against the SHA-256 published by GitHub, installed, and the cat restarts. Close this window to cancel.",
        L"\u0424\u0430\u0439\u043B \u0431\u0443\u0434\u0435\u0442 \u043F\u0440\u043E\u0432\u0435\u0440\u0435\u043D \u043F\u043E \u043A\u043E\u043D\u0442\u0440\u043E\u043B\u044C\u043D\u043E\u0439 \u0441\u0443\u043C\u043C\u0435 GitHub, \u0443\u0441\u0442\u0430\u043D\u043E\u0432\u043B\u0435\u043D, \u0438 \u043A\u043E\u0442 \u043F\u0435\u0440\u0435\u0437\u0430\u043F\u0443\u0441\u0442\u0438\u0442\u0441\u044F. \u0417\u0430\u043A\u0440\u043E\u0439\u0442\u0435 \u044D\u0442\u043E \u043E\u043A\u043D\u043E, \u0447\u0442\u043E\u0431\u044B \u043E\u0442\u043C\u0435\u043D\u0438\u0442\u044C.");
}

/// The window that asks where the newer version is taken from. With the SHA-256 GitHub published
/// for the file of the release it offers the cloud folder and GitHub; without one it only tells
/// about the release and opens its page, as the program did before (nothing can then be checked).
void showUpdateChoiceWindow(AppState& app, bool remindOffered, bool bringToFront) {
    const int lang = app.settings.language;
    const std::wstring tag = app.availableUpdateVersion;
    const std::wstring page = app.availableUpdateUrl.empty() ? UPDATE_PAGE_URL : app.availableUpdateUrl;
    const std::string tagUtf8(tag.begin(), tag.end());
    const bool canCheck = kuro_update::isLowerHex64(app.availableUpdateSha256) && kuro_update::isSafeTagForAddress(tagUtf8);
    std::wstring title = pickLang(lang, L"KuroCat \u66F4\u65B0\u63D0\u9192", L"KuroCat Update Available", L"\u0414\u043E\u0441\u0442\u0443\u043F\u043D\u043E \u043E\u0431\u043D\u043E\u0432\u043B\u0435\u043D\u0438\u0435 KuroCat");
    std::wstring heading = (lang == UI_LANG_EN) ? (L"New KuroCat version " + tag + L" is available")
        : (lang == UI_LANG_RU) ? (L"\u0414\u043E\u0441\u0442\u0443\u043F\u043D\u0430 \u043D\u043E\u0432\u0430\u044F \u0432\u0435\u0440\u0441\u0438\u044F KuroCat " + tag)
        : (L"\u53D1\u73B0 KuroCat \u65B0\u7248\u672C " + tag);
    std::wstring notesBlock;
    if (!app.updateNotes.empty()) {
        notesBlock = L"\n\n" + pickLang(lang, L"\u66F4\u65B0\u5185\u5BB9\uFF1A", L"What's new in " + tag + L":", L"\u0427\u0442\u043E \u043D\u043E\u0432\u043E\u0433\u043E \u0432 " + tag + L":")
                   + L"\n" + app.updateNotes;
    }
    if (!canCheck) {
        std::wstring body = (lang == UI_LANG_EN)
            ? (L"Current version: v" + std::wstring(APP_VERSION) + notesBlock
                + L"\n\nThe new file is on the release page. If you already downloaded it, just start the new exe and it takes the place of this copy.")
            : (lang == UI_LANG_RU)
            ? (L"\u0422\u0435\u043A\u0443\u0449\u0430\u044F \u0432\u0435\u0440\u0441\u0438\u044F: v" + std::wstring(APP_VERSION) + notesBlock
                + L"\n\n\u041D\u043E\u0432\u044B\u0439 \u0444\u0430\u0439\u043B \u043B\u0435\u0436\u0438\u0442 \u043D\u0430 \u0441\u0442\u0440\u0430\u043D\u0438\u0446\u0435 \u0432\u044B\u043F\u0443\u0441\u043A\u0430. \u0415\u0441\u043B\u0438 \u0432\u044B \u0435\u0433\u043E \u0443\u0436\u0435 \u0441\u043A\u0430\u0447\u0430\u043B\u0438, \u043F\u0440\u043E\u0441\u0442\u043E \u0437\u0430\u043F\u0443\u0441\u0442\u0438\u0442\u0435 \u043D\u043E\u0432\u044B\u0439 exe \u2014 \u043E\u043D \u0441\u0430\u043C \u0437\u0430\u043C\u0435\u043D\u0438\u0442 \u044D\u0442\u0443 \u043A\u043E\u043F\u0438\u044E.")
            : (L"\u5F53\u524D\u7248\u672C\uFF1Av" + std::wstring(APP_VERSION) + notesBlock
                + L"\n\n\u65B0\u6587\u4EF6\u5728\u53D1\u5E03\u9875\u9762\u4E0A\u3002\u5982\u679C\u4F60\u5DF2\u7ECF\u4E0B\u8F7D\u8FC7\u65B0\u7248\uFF0C\u76F4\u63A5\u53CC\u51FB\u65B0\u7248 exe \u5373\u53EF\u81EA\u52A8\u66FF\u6362\u6389\u8FD9\u4E2A\u65E7\u7248\u3002");
        showUpdateResultWindow(app, UpdateDialogKind::UpdateAvailable, title, heading, body, false, bringToFront, page,
            pickLang(lang, L"\u6253\u5F00\u53D1\u5E03\u9875\u9762", L"Open Release Page", L"\u041E\u0442\u043A\u0440\u044B\u0442\u044C \u0441\u0442\u0440\u0430\u043D\u0438\u0446\u0443 \u0432\u044B\u043F\u0443\u0441\u043A\u0430"),
            remindOffered ? pickLang(lang, L"\u4E0D\u518D\u63D0\u9192", L"Don't Remind Me", L"\u0411\u043E\u043B\u044C\u0448\u0435 \u043D\u0435 \u043D\u0430\u043F\u043E\u043C\u0438\u043D\u0430\u0442\u044C") : L"",
            L"");
        return;
    }
    std::wstring body = (lang == UI_LANG_EN)
        ? (L"Current version: v" + std::wstring(APP_VERSION) + notesBlock
            + L"\n\nChoose where to download the new version from. The cat downloads the file, checks it against the SHA-256 "
              "published by GitHub, installs it and restarts.")
        : (lang == UI_LANG_RU)
        ? (L"\u0422\u0435\u043A\u0443\u0449\u0430\u044F \u0432\u0435\u0440\u0441\u0438\u044F: v" + std::wstring(APP_VERSION) + notesBlock
            + L"\n\n\u0412\u044B\u0431\u0435\u0440\u0438\u0442\u0435, \u043E\u0442\u043A\u0443\u0434\u0430 \u0441\u043A\u0430\u0447\u0430\u0442\u044C \u043D\u043E\u0432\u0443\u044E \u0432\u0435\u0440\u0441\u0438\u044E. \u041A\u043E\u0442 \u0441\u043A\u0430\u0447\u0430\u0435\u0442 \u0444\u0430\u0439\u043B, \u043F\u0440\u043E\u0432\u0435\u0440\u0438\u0442 \u0435\u0433\u043E \u043F\u043E \u043A\u043E\u043D\u0442\u0440\u043E\u043B\u044C\u043D\u043E\u0439 \u0441\u0443\u043C\u043C\u0435 GitHub, \u0443\u0441\u0442\u0430\u043D\u043E\u0432\u0438\u0442 \u0438 \u043F\u0435\u0440\u0435\u0437\u0430\u043F\u0443\u0441\u0442\u0438\u0442\u0441\u044F.")
        : (L"\u5F53\u524D\u7248\u672C\uFF1Av" + std::wstring(APP_VERSION) + notesBlock + L"\n\n" + L"\u8BF7\u9009\u62E9\u65B0\u7248\u672C\u7684\u4E0B\u8F7D\u4F4D\u7F6E\u3002\u5C0F\u732B\u4F1A\u4E0B\u8F7D\u6587\u4EF6\uFF0C\u6309 GitHub \u516C\u5E03\u7684 SHA-256 \u6821\u9A8C\uFF0C\u5B89\u88C5\u540E\u91CD\u65B0\u542F\u52A8\u3002");
    update_ui::UpdateChoice choice;
    choice.cloudLabel = pickLang(lang, L"\u4ECE\u4E91\u7AEF\u4E0B\u8F7D", L"Download from Cloud", L"\u0421\u043A\u0430\u0447\u0430\u0442\u044C \u0438\u0437 \u043E\u0431\u043B\u0430\u043A\u0430");
    choice.gitHubLabel = pickLang(lang, L"\u4ECE GitHub \u4E0B\u8F7D", L"Download from GitHub", L"\u0421\u043A\u0430\u0447\u0430\u0442\u044C \u0441 GitHub");
    choice.pageLabel = pickLang(lang, L"\u53D1\u5E03\u9875\u9762", L"Release Page", L"\u0421\u0442\u0440\u0430\u043D\u0438\u0446\u0430 \u0432\u044B\u043F\u0443\u0441\u043A\u0430");
    choice.remindLabel = remindOffered ? pickLang(lang, L"\u4E0D\u518D\u63D0\u9192", L"Don't Remind Me", L"\u0411\u043E\u043B\u044C\u0448\u0435 \u043D\u0435 \u043D\u0430\u043F\u043E\u043C\u0438\u043D\u0430\u0442\u044C") : L"";
    showUpdateResultWindow(app, UpdateDialogKind::UpdateAvailable, title, heading, body, false, bringToFront, page,
                           L"", L"", L"", &choice);
}

/// The window of a download: what is being fetched, how much of it arrived, and the way to end it.
void showUpdateDownloadWindow(AppState& app, kuro_update::UpdateSource source) {
    app.updateDownloadSource = source;
    ++app.updateDownloadGeneration;
    const int lang = app.settings.language;
    const std::wstring page = app.availableUpdateUrl.empty() ? UPDATE_PAGE_URL : app.availableUpdateUrl;
    showUpdateResultWindow(app, UpdateDialogKind::Downloading,
        pickLang(lang, L"KuroCat \u66F4\u65B0", L"KuroCat Update", L"\u041E\u0431\u043D\u043E\u0432\u043B\u0435\u043D\u0438\u0435 KuroCat"),
        pickLang(lang, std::wstring(L"\u6B63\u5728\u4E0B\u8F7D\u66F4\u65B0") + L" " + app.availableUpdateVersion,
                 L"Downloading update " + app.availableUpdateVersion,
                 L"\u0421\u043A\u0430\u0447\u0438\u0432\u0430\u0435\u0442\u0441\u044F \u043E\u0431\u043D\u043E\u0432\u043B\u0435\u043D\u0438\u0435 " + app.availableUpdateVersion),
        updateDownloadStatusText(app, false, 0, false, 0), false, false, page, L"", L"",
        pickLang(lang, L"\u53D6\u6D88", L"Cancel", L"\u041E\u0442\u043C\u0435\u043D\u0430"));
}

/// Starts fetching the file of the newer release from the chosen place on a thread of its own.
/// The answer comes as WM_UPDATE_DOWNLOAD_DONE on the menu owner's window.
bool startUpdateDownload(AppState& app, kuro_update::UpdateSource source) {
    if (app.isUpdating || !app.menuOwnerHwnd) return false;
    const std::string tag(app.availableUpdateVersion.begin(), app.availableUpdateVersion.end());
    if (!kuro_update::isLowerHex64(app.availableUpdateSha256) || !kuro_update::isSafeTagForAddress(tag)) return false;
    if (!app.updateCancelEvent) app.updateCancelEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!app.updateCancelEvent) return false;
    ResetEvent(app.updateCancelEvent);
    app.updateDownloadTotal = app.availableUpdateBytes;
    showUpdateDownloadWindow(app, source);
    auto* params = new UpdateDownloadThreadParams{ app.menuOwnerHwnd, app.updateWnd, app.updateDownloadGeneration,
                                                  app.updateCancelEvent, source, tag,
                                                  app.availableUpdateSha256, app.availableUpdateBytes, updateProxyForRequest(app) };
    HANDLE thread = CreateThread(nullptr, 0, updateDownloadThreadProc, params, 0, nullptr);
    if (thread) {
        app.isUpdating = true;
        CloseHandle(thread);
        return true;
    }
    delete params;
    return false;
}

/// Why a download ended without the file, in the words of the interface language. Each reason
/// says what to try next; the window under it offers the other place again.
std::wstring updateDownloadFailureText(const AppState& app, const UpdateDownloadResult& res) {
    const int lang = app.settings.language;
    const bool cloud = res.source == kuro_update::UpdateSource::Cloud;
    auto say = [&](const wchar_t* zhText, const std::wstring& en, const std::wstring& ru) { return pickLang(lang, zhText, en, ru); };
    switch (res.error) {
        case kuro_update::UpdateDownloadError::HttpError:
            if (res.httpStatus == 404) {
                if (cloud) {
                    return say(L"\u4E91\u7AEF\u6587\u4EF6\u5939\u91CC\u6CA1\u6709\u8FD9\u4E2A\u7248\u672C\u7684\u6587\u4EF6\u3002\u8BF7\u6539\u7528 GitHub \u4E0B\u8F7D\u3002",
                        L"The cloud folder holds no file of this version. Download from GitHub instead.",
                        L"\u0412 \u043E\u0431\u043B\u0430\u0447\u043D\u043E\u0439 \u043F\u0430\u043F\u043A\u0435 \u043D\u0435\u0442 \u0444\u0430\u0439\u043B\u0430 \u044D\u0442\u043E\u0439 \u0432\u0435\u0440\u0441\u0438\u0438. \u0421\u043A\u0430\u0447\u0430\u0439\u0442\u0435 \u043E\u0431\u043D\u043E\u0432\u043B\u0435\u043D\u0438\u0435 \u0441 GitHub.");
                }
                return say(L"GitHub \u7684\u53D1\u5E03\u4E2D\u6CA1\u6709 KuroCat.exe \u6587\u4EF6\u3002\u8BF7\u6539\u7528\u4E91\u7AEF\u4E0B\u8F7D\uFF0C\u6216\u6253\u5F00\u53D1\u5E03\u9875\u9762\u3002",
                    L"The release on GitHub holds no KuroCat.exe. Download from the cloud folder instead, or open the release page.",
                    L"\u0412 \u0432\u044B\u043F\u0443\u0441\u043A\u0435 \u043D\u0430 GitHub \u043D\u0435\u0442 \u0444\u0430\u0439\u043B\u0430 KuroCat.exe. \u0421\u043A\u0430\u0447\u0430\u0439\u0442\u0435 \u043E\u0431\u043D\u043E\u0432\u043B\u0435\u043D\u0438\u0435 \u0438\u0437 \u043E\u0431\u043B\u0430\u043A\u0430 \u0438\u043B\u0438 \u043E\u0442\u043A\u0440\u043E\u0439\u0442\u0435 \u0441\u0442\u0440\u0430\u043D\u0438\u0446\u0443 \u0432\u044B\u043F\u0443\u0441\u043A\u0430.");
            }
            return say((std::wstring(L"\u670D\u52A1\u5668\u8FD4\u56DE\u4E86 HTTP \u9519\u8BEF ") + std::to_wstring(res.httpStatus) + L"\u3002\u8BF7\u5C1D\u8BD5\u53E6\u4E00\u4E2A\u6765\u6E90\u3002").c_str(),
                std::wstring(L"The server answered with HTTP error ") + std::to_wstring(res.httpStatus) + L". Try the other place.",
                std::wstring(L"\u0421\u0435\u0440\u0432\u0435\u0440 \u043E\u0442\u0432\u0435\u0442\u0438\u043B \u043E\u0448\u0438\u0431\u043A\u043E\u0439 HTTP ") + std::to_wstring(res.httpStatus) + L". \u041F\u043E\u043F\u0440\u043E\u0431\u0443\u0439\u0442\u0435 \u0434\u0440\u0443\u0433\u043E\u0439 \u0438\u0441\u0442\u043E\u0447\u043D\u0438\u043A.");
        case kuro_update::UpdateDownloadError::NoConnection:
            if (app.settings.updateProxy.empty()) {
                return say(L"\u670D\u52A1\u5668\u6CA1\u6709\u54CD\u5E94\u3002\u8BF7\u68C0\u67E5\u7F51\u7EDC\u8FDE\u63A5\uFF1B\u5982\u679C\u7535\u8111\u901A\u8FC7\u4EE3\u7406\u4E0A\u7F51\uFF0C\u8BF7\u5728\u8BBE\u7F6E\u7684\u201C\u66F4\u65B0\u4EE3\u7406\u201D\u680F\u586B\u5199\u4EE3\u7406\u5730\u5740\uFF0C\u7136\u540E\u91CD\u8BD5\uFF0C\u6216\u9009\u62E9\u53E6\u4E00\u4E2A\u6765\u6E90\u3002",
                    L"No server answered. Check the network connection; if the computer reaches the network through a proxy, "
                    "enter its address in the \u00AB\u041F\u0440\u043E\u043A\u0441\u0438 \u0434\u043B\u044F \u043E\u0431\u043D\u043E\u0432\u043B\u0435\u043D\u0438\u0439\u00BB field of the Settings, "
                    "then try again, or choose the other place.",
                    L"\u0421\u0435\u0440\u0432\u0435\u0440 \u043D\u0435 \u043E\u0442\u0432\u0435\u0442\u0438\u043B. \u041F\u0440\u043E\u0432\u0435\u0440\u044C\u0442\u0435 \u043F\u043E\u0434\u043A\u043B\u044E\u0447\u0435\u043D\u0438\u0435 \u043A \u0441\u0435\u0442\u0438; "
                    L"\u0435\u0441\u043B\u0438 \u043A\u043E\u043C\u043F\u044C\u044E\u0442\u0435\u0440 \u0432\u044B\u0445\u043E\u0434\u0438\u0442 \u0432 \u0438\u043D\u0442\u0435\u0440\u043D\u0435\u0442 \u0447\u0435\u0440\u0435\u0437 \u043F\u0440\u043E\u043A\u0441\u0438, "
                    L"\u0432\u043F\u0438\u0448\u0438\u0442\u0435 \u0435\u0433\u043E \u0430\u0434\u0440\u0435\u0441 \u0432 \u043F\u043E\u043B\u0435 \u00AB\u041F\u0440\u043E\u043A\u0441\u0438 \u0434\u043B\u044F \u043E\u0431\u043D\u043E\u0432\u043B\u0435\u043D\u0438\u0439\u00BB \u0432 \u043D\u0430\u0441\u0442\u0440\u043E\u0439\u043A\u0430\u0445 "
                    L"\u0438 \u043F\u043E\u043F\u0440\u043E\u0431\u0443\u0439\u0442\u0435 \u0441\u043D\u043E\u0432\u0430, \u0438\u043B\u0438 \u0432\u044B\u0431\u0435\u0440\u0438\u0442\u0435 \u0434\u0440\u0443\u0433\u043E\u0439 \u0438\u0441\u0442\u043E\u0447\u043D\u0438\u043A.");
            }
            return say(L"\u670D\u52A1\u5668\u6CA1\u6709\u54CD\u5E94\u3002\u8BF7\u68C0\u67E5\u7F51\u7EDC\u8FDE\u63A5\u540E\u91CD\u8BD5\uFF0C\u6216\u9009\u62E9\u53E6\u4E00\u4E2A\u6765\u6E90\u3002", L"No server answered. Check the network connection and try again, or choose the other place.",
                       L"\u0421\u0435\u0440\u0432\u0435\u0440 \u043D\u0435 \u043E\u0442\u0432\u0435\u0442\u0438\u043B. \u041F\u0440\u043E\u0432\u0435\u0440\u044C\u0442\u0435 \u043F\u043E\u0434\u043A\u043B\u044E\u0447\u0435\u043D\u0438\u0435 \u043A \u0441\u0435\u0442\u0438 \u0438 \u043F\u043E\u043F\u0440\u043E\u0431\u0443\u0439\u0442\u0435 \u0435\u0449\u0451 \u0440\u0430\u0437, \u0438\u043B\u0438 \u0432\u044B\u0431\u0435\u0440\u0438\u0442\u0435 \u0434\u0440\u0443\u0433\u043E\u0439 \u0438\u0441\u0442\u043E\u0447\u043D\u0438\u043A.");
        case kuro_update::UpdateDownloadError::BadRedirect:
            return say(L"GitHub \u628A\u8BF7\u6C42\u8F6C\u5411\u4E86\u610F\u5916\u7684\u5730\u5740\uFF0C\u6587\u4EF6\u6CA1\u6709\u4E0B\u8F7D\u3002\u8BF7\u5C1D\u8BD5\u53E6\u4E00\u4E2A\u6765\u6E90\u3002",
                L"GitHub sent the request to an unexpected address, and the file was not downloaded. Try the other place.",
                L"GitHub \u043D\u0430\u043F\u0440\u0430\u0432\u0438\u043B \u0437\u0430\u043F\u0440\u043E\u0441 \u043D\u0430 \u043D\u0435\u043E\u0436\u0438\u0434\u0430\u043D\u043D\u044B\u0439 \u0430\u0434\u0440\u0435\u0441, \u0438 \u0444\u0430\u0439\u043B \u043D\u0435 \u0431\u044B\u043B \u0441\u043A\u0430\u0447\u0430\u043D. \u041F\u043E\u043F\u0440\u043E\u0431\u0443\u0439\u0442\u0435 \u0434\u0440\u0443\u0433\u043E\u0439 \u0438\u0441\u0442\u043E\u0447\u043D\u0438\u043A.");
        case kuro_update::UpdateDownloadError::TooLarge:
        case kuro_update::UpdateDownloadError::SizeMismatch:
            return say(L"\u4E0B\u8F7D\u5230\u7684\u6587\u4EF6\u5927\u5C0F\u4E0E GitHub \u516C\u5E03\u7684\u4E0D\u4E00\u81F4\uFF0C\u56E0\u6B64\u4E0D\u4F1A\u88AB\u5B89\u88C5\u3002\u8BF7\u5C1D\u8BD5\u53E6\u4E00\u4E2A\u6765\u6E90\u3002",
                L"The downloaded file is not of the size GitHub stated, so it will not be installed. Try the other place.",
                L"\u0421\u043A\u0430\u0447\u0430\u043D\u043D\u044B\u0439 \u0444\u0430\u0439\u043B \u043E\u043A\u0430\u0437\u0430\u043B\u0441\u044F \u043D\u0435 \u0442\u043E\u0433\u043E \u0440\u0430\u0437\u043C\u0435\u0440\u0430, \u0447\u0442\u043E \u0437\u0430\u044F\u0432\u043B\u0435\u043D \u043D\u0430 GitHub, \u0438 \u043D\u0435 \u0431\u0443\u0434\u0435\u0442 \u0443\u0441\u0442\u0430\u043D\u043E\u0432\u043B\u0435\u043D. \u041F\u043E\u043F\u0440\u043E\u0431\u0443\u0439\u0442\u0435 \u0434\u0440\u0443\u0433\u043E\u0439 \u0438\u0441\u0442\u043E\u0447\u043D\u0438\u043A.");
        case kuro_update::UpdateDownloadError::CannotStart:
            return say(L"\u65E0\u6CD5\u5199\u5165\u6216\u542F\u52A8\u5DF2\u6821\u9A8C\u7684\u66F4\u65B0\u6587\u4EF6\u3002\u8BF7\u6253\u5F00\u53D1\u5E03\u9875\u9762\u624B\u52A8\u4E0B\u8F7D\u3002",
                L"The checked file could not be written, or the copy that installs it could not be started. "
                "Open the release page and download the file by hand.",
                L"\u041D\u0435 \u0443\u0434\u0430\u043B\u043E\u0441\u044C \u0437\u0430\u043F\u0438\u0441\u0430\u0442\u044C \u043F\u0440\u043E\u0432\u0435\u0440\u0435\u043D\u043D\u044B\u0439 \u0444\u0430\u0439\u043B \u0438\u043B\u0438 \u0437\u0430\u043F\u0443\u0441\u0442\u0438\u0442\u044C \u043A\u043E\u043F\u0438\u044E, \u043A\u043E\u0442\u043E\u0440\u0430\u044F \u0443\u0441\u0442\u0430\u043D\u0430\u0432\u043B\u0438\u0432\u0430\u0435\u0442 \u043E\u0431\u043D\u043E\u0432\u043B\u0435\u043D\u0438\u0435. "
                L"\u041E\u0442\u043A\u0440\u043E\u0439\u0442\u0435 \u0441\u0442\u0440\u0430\u043D\u0438\u0446\u0443 \u0432\u044B\u043F\u0443\u0441\u043A\u0430 \u0438 \u0441\u043A\u0430\u0447\u0430\u0439\u0442\u0435 \u0444\u0430\u0439\u043B \u0432\u0440\u0443\u0447\u043D\u0443\u044E.");
        case kuro_update::UpdateDownloadError::BadAddress:
        case kuro_update::UpdateDownloadError::ChecksumMismatch:
        default:
            return say(L"\u4E0B\u8F7D\u5230\u7684\u6587\u4EF6\u4E0E GitHub \u4E3A\u8FD9\u4E2A\u7248\u672C\u516C\u5E03\u7684 SHA-256 \u6821\u9A8C\u548C\u4E0D\u4E00\u81F4\uFF0C\u56E0\u6B64\u4E0D\u4F1A\u88AB\u5B89\u88C5\u3002\u8BF7\u5C1D\u8BD5\u53E6\u4E00\u4E2A\u6765\u6E90\uFF0C\u6216\u6253\u5F00\u53D1\u5E03\u9875\u9762\u624B\u52A8\u4E0B\u8F7D\u3002",
                L"The downloaded file does not match the SHA-256 GitHub published for this version, so it will not be installed. "
                "Try the other place, or open the release page and download the file by hand.",
                L"\u0421\u043A\u0430\u0447\u0430\u043D\u043D\u044B\u0439 \u0444\u0430\u0439\u043B \u043D\u0435 \u0441\u043E\u0432\u043F\u0430\u043B \u0441 \u043A\u043E\u043D\u0442\u0440\u043E\u043B\u044C\u043D\u043E\u0439 \u0441\u0443\u043C\u043C\u043E\u0439 SHA-256, \u043A\u043E\u0442\u043E\u0440\u0443\u044E GitHub \u043E\u043F\u0443\u0431\u043B\u0438\u043A\u043E\u0432\u0430\u043B \u0434\u043B\u044F \u044D\u0442\u043E\u0439 \u0432\u0435\u0440\u0441\u0438\u0438, "
                L"\u043F\u043E\u044D\u0442\u043E\u043C\u0443 \u043E\u043D \u043D\u0435 \u0431\u0443\u0434\u0435\u0442 \u0443\u0441\u0442\u0430\u043D\u043E\u0432\u043B\u0435\u043D. \u041F\u043E\u043F\u0440\u043E\u0431\u0443\u0439\u0442\u0435 \u0434\u0440\u0443\u0433\u043E\u0439 \u0438\u0441\u0442\u043E\u0447\u043D\u0438\u043A \u0438\u043B\u0438 \u0441\u043A\u0430\u0447\u0430\u0439\u0442\u0435 \u0444\u0430\u0439\u043B \u0432\u0440\u0443\u0447\u043D\u0443\u044E \u0441\u043E \u0441\u0442\u0440\u0430\u043D\u0438\u0446\u044B \u0432\u044B\u043F\u0443\u0441\u043A\u0430.");
    }
}

/// The window after a download that gave no file: why, and the choice of the place once more.
void showUpdateFailedWindow(AppState& app, const UpdateDownloadResult& res) {
    const int lang = app.settings.language;
    const std::wstring page = app.availableUpdateUrl.empty() ? UPDATE_PAGE_URL : app.availableUpdateUrl;
    update_ui::UpdateChoice choice;
    choice.cloudLabel = pickLang(lang, L"\u4ECE\u4E91\u7AEF\u4E0B\u8F7D", L"Download from Cloud", L"\u0421\u043A\u0430\u0447\u0430\u0442\u044C \u0438\u0437 \u043E\u0431\u043B\u0430\u043A\u0430");
    choice.gitHubLabel = pickLang(lang, L"\u4ECE GitHub \u4E0B\u8F7D", L"Download from GitHub", L"\u0421\u043A\u0430\u0447\u0430\u0442\u044C \u0441 GitHub");
    choice.pageLabel = pickLang(lang, L"\u53D1\u5E03\u9875\u9762", L"Release Page", L"\u0421\u0442\u0440\u0430\u043D\u0438\u0446\u0430 \u0432\u044B\u043F\u0443\u0441\u043A\u0430");
    showUpdateResultWindow(app, UpdateDialogKind::DownloadFailed,
        pickLang(lang, L"KuroCat \u66F4\u65B0", L"KuroCat Update", L"\u041E\u0431\u043D\u043E\u0432\u043B\u0435\u043D\u0438\u0435 KuroCat"),
        pickLang(lang, L"\u65E0\u6CD5\u4E0B\u8F7D\u66F4\u65B0", L"The update could not be downloaded", L"\u041D\u0435 \u0443\u0434\u0430\u043B\u043E\u0441\u044C \u0441\u043A\u0430\u0447\u0430\u0442\u044C \u043E\u0431\u043D\u043E\u0432\u043B\u0435\u043D\u0438\u0435"),
        updateDownloadFailureText(app, res), true, true, page, L"", L"", L"", &choice);
}

/// The download ended: the file is installed, or the window says why it is not.
void handleUpdateDownloadResult(AppState& app, UpdateDownloadResult& res) {
    app.isUpdating = false;
    const bool windowOpen = app.updateWnd && IsWindow(app.updateWnd) && app.updateDialogKind == UpdateDialogKind::Downloading;
    if (res.ok) {
        // The checked file is started as the copy that replaces the program once this process
        // has ended; it measures its own file once more before it replaces anything.
        wchar_t programPath[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, programPath, MAX_PATH);
        const bool started = windowOpen && launchUpdateHelper(GetCurrentProcessId(), res.newExePath, programPath, app.availableUpdateSha256);
        if (started) {
            const int lang = app.settings.language;
            showUpdateResultWindow(app, UpdateDialogKind::Downloading,
                pickLang(lang, L"KuroCat \u66F4\u65B0", L"KuroCat Update", L"\u041E\u0431\u043D\u043E\u0432\u043B\u0435\u043D\u0438\u0435 KuroCat"),
                pickLang(lang, std::wstring(L"\u6B63\u5728\u5B89\u88C5\u66F4\u65B0") + L" " + app.availableUpdateVersion,
                         L"Installing update " + app.availableUpdateVersion,
                         L"\u0423\u0441\u0442\u0430\u043D\u043E\u0432\u043A\u0430 \u043E\u0431\u043D\u043E\u0432\u043B\u0435\u043D\u0438\u044F " + app.availableUpdateVersion),
                pickLang(lang, L"\u6587\u4EF6\u5DF2\u901A\u8FC7 GitHub \u6821\u9A8C\u3002\u5C0F\u732B\u6B63\u5728\u5B89\u88C5\u66F4\u65B0\uFF0C\u968F\u540E\u91CD\u65B0\u542F\u52A8\u3002",
                         L"The file passed GitHub's check. The cat is installing the update and restarts in a moment.",
                         L"\u0424\u0430\u0439\u043B \u043F\u0440\u043E\u0432\u0435\u0440\u0435\u043D \u043F\u043E \u043A\u043E\u043D\u0442\u0440\u043E\u043B\u044C\u043D\u043E\u0439 \u0441\u0443\u043C\u043C\u0435 GitHub. "
                         L"\u041A\u043E\u0442 \u0443\u0441\u0442\u0430\u043D\u0430\u0432\u043B\u0438\u0432\u0430\u0435\u0442 \u043E\u0431\u043D\u043E\u0432\u043B\u0435\u043D\u0438\u0435 \u0438 \u0441\u0435\u0439\u0447\u0430\u0441 \u043F\u0435\u0440\u0435\u0437\u0430\u043F\u0443\u0441\u0442\u0438\u0442\u0441\u044F."),
                false, true, app.updateDialogUrl, L"", L"", L"");
            quitApp(app);
            return;
        }
        DeleteFileW(res.newExePath.c_str());   // the user closed the window, or the copy could not be started
        if (windowOpen) res.error = kuro_update::UpdateDownloadError::CannotStart;
    }
    // A download the user ended by closing the window is told of nowhere.
    if (!windowOpen || res.error == kuro_update::UpdateDownloadError::Cancelled) return;
    showUpdateFailedWindow(app, res);
}

void showContextMenu(AppState& app, POINT screenPt) {
    HMENU menu = CreatePopupMenu();
    const int lang = app.settings.language;
    auto tr = [&](const wchar_t* zh, const wchar_t* eng, const wchar_t* ru) -> const wchar_t* { return pickLang(lang, zh, eng, ru); };

    // Status & live stats header
    std::wstring statusStr = app.input.isRawInputRegistered
        ? tr(L"\u25CF \u786C\u4EF6\u7EA7\u5168\u72B6\u6001\u76D1\u542C\u4E2D (Raw Input)",
             L"\u25CF Hardware Input Active (Raw Input)", L"\u25CF Аппаратный ввод активен (Raw Input)")
        : tr(L"\u26A0 Raw Input \u672A\u542F\u52A8", L"\u26A0 Raw Input Inactive", L"\u26A0 Raw Input не активен");
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, statusStr.c_str());
    if (!app.isElevated && app.lastBlockedForegroundTime > 0.0 && nowSeconds() - app.lastBlockedForegroundTime < 600.0) {
        AppendMenuW(menu, MF_STRING, CMD_RELAUNCH_ADMIN,
            tr(L"\u26A0 \u68C0\u6D4B\u5230\u7BA1\u7406\u5458\u7A97\u53E3\u62E6\u622A\u952E\u76D8\uFF0C\u70B9\u6B64\u7BA1\u7406\u5458\u91CD\u542F",
               L"\u26A0 Admin app blocked keys — Restart as Administrator", L"\u26A0 Окно администратора перехватывает клавиши — перезапустите от имени администратора"));
    }

    std::wstring stats = (lang == UI_LANG_EN)
        ? (L"Today " + std::to_wstring(app.input.totalKeystrokesToday)
            + L"  \u00B7  KPM " + std::to_wstring(app.input.currentKPM())
            + L"  \u00B7  Pets " + std::to_wstring(app.physics.totalPetSessions))
        : (lang == UI_LANG_RU)
        ? (L"Сегодня " + std::to_wstring(app.input.totalKeystrokesToday)
            + L"  \u00B7  KPM " + std::to_wstring(app.input.currentKPM())
            + L"  \u00B7  Погладили " + std::to_wstring(app.physics.totalPetSessions))
        : (L"\u4ECA\u65E5\u51FB\u952E " + std::to_wstring(app.input.totalKeystrokesToday)
            + L"  \u00B7  KPM " + std::to_wstring(app.input.currentKPM())
            + L"  \u00B7  \u6478\u732B " + std::to_wstring(app.physics.totalPetSessions) + L" \u6B21");
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, stats.c_str());
    AppendMenuW(menu, MF_STRING, CMD_OPEN_STATS, tr(L"\U0001F4CA 统计…", L"\U0001F4CA Statistics...", L"\U0001F4CA Статистика…"));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    // Essential quick actions
    AppendMenuW(menu, MF_STRING, CMD_TOGGLE_VISIBLE,
        app.isVisible ? tr(L"\u9690\u85CF\u684C\u5BA0", L"Hide Pet", L"Скрыть питомца")
                      : tr(L"\U0001F431 \u663E\u793A\u684C\u5BA0", L"\U0001F431 Show Pet", L"\U0001F431 Показать питомца"));
    if (!app.isVisible) {
        SetMenuDefaultItem(menu, CMD_TOGGLE_VISIBLE, FALSE);
    }

    // Quick Cat Skin switcher
    HMENU coatMenu = CreatePopupMenu();
    bool customActive = app.skins.find(app.settings.customSkin) != nullptr;
    auto coatCheck = [&](CatCoatTheme c) -> UINT { return !customActive && app.settings.coatTheme == c ? MF_CHECKED : 0; };
    AppendMenuW(coatMenu, MF_STRING | coatCheck(CatCoatTheme::ClassicBlack), CMD_COAT_BLACK, tr(L"\u7ECF\u5178\u5C0F\u9ED1\u732B (\u539F\u7248)", L"Classic Black Cat", L"Классический чёрный кот"));
    AppendMenuW(coatMenu, MF_STRING | coatCheck(CatCoatTheme::Siamese), CMD_COAT_SIAMESE, tr(L"\u6316\u7164\u66B9\u7F57\u732B", L"Siamese Cat", L"Сиамский кот"));
    AppendMenuW(coatMenu, MF_STRING | coatCheck(CatCoatTheme::Shorthair), CMD_COAT_SHORTHAIR, tr(L"\u7F8E\u77ED\uFF08\u94F6\u864E\u6591\u52A0\u767D\uFF09", L"Silver Tabby Shorthair", L"Серебристый табби с белым"));
    AppendMenuW(coatMenu, MF_STRING | coatCheck(CatCoatTheme::OrangeWhite), CMD_COAT_ORANGE_WHITE, tr(L"\u6A58\u767D\u732B", L"Orange & White Cat", L"Рыже-белый кот"));
    AppendMenuW(coatMenu, MF_STRING | coatCheck(CatCoatTheme::Dazed), CMD_COAT_DAZED, tr(L"\u5446\u732B", L"Dazed Cat", L"Растерянный кот"));
    AppendMenuW(coatMenu, MF_STRING | coatCheck(CatCoatTheme::Tabby), CMD_COAT_TABBY, tr(L"\u72F8\u82B1\u732B", L"Tabby Cat", L"Полосатый кот"));
    size_t listed = std::min<size_t>(app.skins.skins.size(), CMD_SKIN_RANGE);
    if (listed) AppendMenuW(coatMenu, MF_SEPARATOR, 0, nullptr);
    for (size_t i = 0; i < listed; ++i) {
        const SkinSpec& s = app.skins.skins[i];
        AppendMenuW(coatMenu, MF_STRING | (app.settings.customSkin == s.id ? MF_CHECKED : 0),
                    CMD_SKIN_SELECT_BASE + (UINT)i, utf8ToWide(app.skins.displayName(s)).c_str());
    }
    if (listed) {
        AppendMenuW(coatMenu, MF_SEPARATOR, 0, nullptr);
        HMENU renameMenu = CreatePopupMenu();
        HMENU deleteMenu = CreatePopupMenu();
        for (size_t i = 0; i < listed; ++i) {
            std::wstring label = utf8ToWide(app.skins.displayName(app.skins.skins[i]));
            AppendMenuW(renameMenu, MF_STRING, CMD_SKIN_RENAME_BASE + (UINT)i, (L"\u270F " + label).c_str());
            AppendMenuW(deleteMenu, MF_STRING, CMD_SKIN_DELETE_BASE + (UINT)i, (L"\U0001F5D1 " + label).c_str());
        }
        AppendMenuW(coatMenu, MF_POPUP, (UINT_PTR)renameMenu, tr(L"\u270F \u91CD\u547D\u540D\u76AE\u80A4\u2026", L"\u270F Rename Skin...", L"\u270F Переименовать скин..."));
        AppendMenuW(coatMenu, MF_POPUP, (UINT_PTR)deleteMenu, tr(L"\U0001F5D1 \u5220\u9664\u5DF2\u5BFC\u5165\u76AE\u80A4\u2026", L"\U0001F5D1 Delete Imported Skin...", L"\U0001F5D1 Удалить импортированный скин..."));
        AppendMenuW(coatMenu, MF_STRING, CMD_BATCH_DELETE_SKINS, tr(L"\U0001F4E6 \u6279\u91CF\u5220\u9664\u76AE\u80A4\u2026", L"\U0001F4E6 Batch Delete Skins...", L"\U0001F4E6 Удалить несколько скинов..."));
    }
    AppendMenuW(coatMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(coatMenu, MF_STRING, CMD_IMPORT_SKIN, tr(L"\u5BFC\u5165\u76AE\u80A4 / \u6362\u88C5\u95F4\u2026", L"Import Skin / Wardrobe...", L"Импорт скина / гардероб..."));
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)coatMenu, tr(L"\u732B\u54AA\u76AE\u80A4 \U0001F431", L"Cat Skin \U0001F431", L"Скин кота \U0001F431"));

    // Plugins, the Skin Workshop, the website and the list of changes live in the Settings window
    // (tab «Система»); the level keyboard and stream capture are there too (tabs «Взаимодействие»
    // and «Система»). The tray keeps the everyday items only. The red-dot game is one of the moves
    // the cat makes while it waits.

    // Launch at login: the check mark mirrors the HKCU Run entry, so the tray and the Settings
    // window always agree.
    AppendMenuW(menu, MF_STRING | (isAutoStartEnabled() ? MF_CHECKED : 0), CMD_TOGGLE_AUTOSTART,
        tr(L"\u5F00\u673A\u81EA\u52A8\u542F\u52A8", L"Launch at Startup", L"Запускать вместе с Windows"));

    // Unified Settings window
    AppendMenuW(menu, MF_STRING, CMD_OPEN_SETTINGS, tr(L"\u2699\uFE0F \u8BBE\u7F6E\u2026", L"\u2699\uFE0F Settings...", L"\u2699\uFE0F Настройки..."));

    // A newer version takes one line here only once one has been found; the check itself is asked
    // for in the Settings, so until then the menu stays as short as it is.
    std::wstring updateTxt;
    if (!app.availableUpdateVersion.empty()) {
        updateTxt = (std::wstring(tr(L"\U0001F195 \u53D1\u73B0\u65B0\u7248\u672C ", L"\U0001F195 Update Available ", L"\U0001F195 Доступно обновление ")) + app.availableUpdateVersion);
    } else if (app.isManualUpdateCheck) {
        updateTxt = tr(L"\u23F3 \u6B63\u5728\u68C0\u67E5\u66F4\u65B0...", L"\u23F3 Checking for Updates...", L"\u23F3 Проверка обновлений...");
    }
    if (!updateTxt.empty()) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (app.availableUpdateVersion.empty() ? MF_GRAYED : 0), CMD_OPEN_UPDATE, updateTxt.c_str());
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, CMD_QUIT, tr(L"\u9000\u51FA KuroCat", L"Quit KuroCat", L"Выйти из KuroCat"));

    HWND menuOwner = app.menuOwnerHwnd ? app.menuOwnerHwnd : app.hwnd;
    app.inContextMenu = true;
    if (app.menuOwnerHwnd) {
        SetWindowPos(menuOwner, HWND_TOPMOST, screenPt.x, screenPt.y, 1, 1, SWP_NOACTIVATE);
        ShowWindow(menuOwner, SW_SHOWNA);
    }
    HWND fg = GetForegroundWindow();
    DWORD curTid = GetCurrentThreadId();
    DWORD fgTid = (fg && fg != menuOwner) ? GetWindowThreadProcessId(fg, nullptr) : 0;
    bool attached = (fgTid && fgTid != curTid) ? (AttachThreadInput(curTid, fgTid, TRUE) != FALSE) : false;
    AllowSetForegroundWindow(ASFW_ANY);
    BringWindowToTop(menuOwner);
    SetForegroundWindow(menuOwner);
    if (attached) AttachThreadInput(curTid, fgTid, FALSE);
    UINT cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screenPt.x, screenPt.y, 0, menuOwner, nullptr);
    PostMessageW(menuOwner, WM_NULL, 0, 0);
    if (app.menuOwnerHwnd) {
        ShowWindow(menuOwner, SW_HIDE);
    }
    app.inContextMenu = false;
    DestroyMenu(menu);

    switch (cmd) {
        case CMD_TOGGLE_VISIBLE:
            setPetVisible(app, !app.isVisible, true);
            break;
        case CMD_TOGGLE_AUTOSTART: {
            bool enable = !isAutoStartEnabled();
            setAutoStartEnabled(enable);
            settings_ui::rebuildCombosAndSync(app);
            break;
        }
        case CMD_COAT_BLACK:
            app.settings.overrideSkinIris = false;
            app.settings.customSkin.clear();
            app.settings.coatTheme = CatCoatTheme::ClassicBlack;
            app.settings.eyeTheme = EyeColorTheme::NeonChartreuse;
            app.settings.saveToRegistry();
            break;
        case CMD_COAT_SIAMESE:
            app.settings.overrideSkinIris = false;
            app.settings.customSkin.clear();
            app.settings.coatTheme = CatCoatTheme::Siamese;
            app.settings.eyeTheme = EyeColorTheme::SiameseBlue;
            app.settings.saveToRegistry();
            break;
        case CMD_COAT_TABBY:
            app.settings.overrideSkinIris = false;
            app.settings.customSkin.clear();
            app.settings.coatTheme = CatCoatTheme::Tabby;
            app.settings.eyeTheme = EyeColorTheme::OliveGold;
            app.settings.saveToRegistry();
            break;
        case CMD_COAT_SHORTHAIR:
        case CMD_COAT_ORANGE_WHITE:
            app.settings.overrideSkinIris = false;
            app.settings.customSkin.clear();
            app.settings.coatTheme = cmd == CMD_COAT_SHORTHAIR ? CatCoatTheme::Shorthair : CatCoatTheme::OrangeWhite;
            app.settings.eyeTheme = cmd == CMD_COAT_SHORTHAIR ? EyeColorTheme::ReferenceHazel : EyeColorTheme::WarmAmber;
            app.settings.saveToRegistry();
            break;
        case CMD_COAT_DAZED:
            app.settings.overrideSkinIris = false;
            app.settings.customSkin.clear();
            app.settings.coatTheme = CatCoatTheme::Dazed;
            app.settings.eyeTheme = EyeColorTheme::SoftAmber;
            app.settings.saveToRegistry();
            break;
        case CMD_OPEN_UPDATE:
            if (!app.availableUpdateVersion.empty()) {
                // The window of the update: where to take the file from, when GitHub published
                // its SHA-256; the page of the release otherwise.
                showUpdateChoiceWindow(app, false, true);
            } else {
                openReleasePage(app);
            }
            break;
        case CMD_RELAUNCH_ADMIN:
            // The elevated copy starts with --takeover and waits for this one to exit.
            if (relaunchSelfElevated(L"--takeover --no-elevate")) quitApp(app);
            break;
        case CMD_OPEN_STATS:
            // The window follows the UI language and the light / dark system setting each time it opens.
            kuro_stats_window::open(app.statsView, GetModuleHandleW(nullptr), app.stats, app.settings.language,
                                   settings_ui::isWindowsDarkMode());
            break;
        case CMD_OPEN_SETTINGS:
            showSettingsWindow(app);
            break;
        case CMD_BATCH_DELETE_SKINS:
            confirmBatchDeleteSkins(app);
            break;
        case CMD_QUIT:
            quitApp(app);
            break;
        default:
            if (!handleMenuCommand(app, cmd) && cmd >= CMD_SKIN_SELECT_BASE && cmd < CMD_SKIN_SELECT_BASE + CMD_SKIN_RANGE && cmd - CMD_SKIN_SELECT_BASE < app.skins.skins.size()) {
                app.settings.overrideSkinIris = false;
                app.settings.customSkin = app.skins.skins[cmd - CMD_SKIN_SELECT_BASE].id;
                app.settings.saveToRegistry();
            } else if (cmd >= CMD_SKIN_DELETE_BASE && cmd < CMD_SKIN_DELETE_BASE + CMD_SKIN_RANGE && cmd - CMD_SKIN_DELETE_BASE < app.skins.skins.size()) {
                confirmDeleteSkin(app, app.skins.skins[cmd - CMD_SKIN_DELETE_BASE].id);
            } else if (cmd >= CMD_SKIN_RENAME_BASE && cmd < CMD_SKIN_RENAME_BASE + CMD_SKIN_RANGE && cmd - CMD_SKIN_RENAME_BASE < app.skins.skins.size()) {
                promptRenameSkin(app, app.skins.skins[cmd - CMD_SKIN_RENAME_BASE].id);
            }
            break;
    }
    syncSkinSwapNow(app);   // a coat or a skin chosen from the menu starts the swap at once
    refreshDressingRoom(app);   // keep the 换装间 preview in sync with menu skin switches
    if (app.menuOwnerHwnd && IsWindow(app.menuOwnerHwnd) && app.hwnd && IsWindow(app.hwnd)) {
        if (app.pendingUpdateCheck) {
            UpdateCheckResult* pending = app.pendingUpdateCheck;
            app.pendingUpdateCheck = nullptr;
            if (!PostMessageW(app.menuOwnerHwnd, WM_UPDATE_CHECK_DONE, 0, reinterpret_cast<LPARAM>(pending))) {
                delete pending;
            }
        }
        if (app.pendingUpdateDownload) {
            UpdateDownloadResult* pending = app.pendingUpdateDownload;
            app.pendingUpdateDownload = nullptr;
            if (!PostMessageW(app.menuOwnerHwnd, WM_UPDATE_DOWNLOAD_DONE, 0, reinterpret_cast<LPARAM>(pending))) {
                delete pending;
            }
        }
    }
}

enum { PadPicker = 201, PadConfirm = 202, PadLater = 203 };

static void fillGamepadSettings(HWND combo,int lang) {
    for (const auto* name : {
        pickLang(lang,L"自动询问",L"Ask Automatically",L"Спрашивать при подключении"),
        L"Xbox",L"PlayStation",L"Nintendo Switch",
        pickLang(lang,L"关闭手柄模式",L"Off",L"Выключено")
    }) {
        SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
    }
}

static void dismissGamepadPrompt(AppState& app) {
    if (app.gamepadPrompt) DestroyWindow(app.gamepadPrompt);
}

static LRESULT CALLBACK gamepadPromptProc(HWND hwnd,UINT msg,WPARAM wParam,LPARAM lParam) {
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto* app = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if (!app) return DefWindowProcW(hwnd,msg,wParam,lParam);
    switch (msg) {
        case WM_COMMAND:
            if (LOWORD(wParam) == PadConfirm) {
                const int layout = static_cast<int>(SendDlgItemMessageW(hwnd,PadPicker,CB_GETCURSEL,0,0))+1;
                app->settings.gamepad.confirm(app->gamepadID,layout);
                app->settings.saveToRegistry();
                DestroyWindow(hwnd);
                return 0;
            }
            if (LOWORD(wParam) == PadLater || LOWORD(wParam) == IDCANCEL) {
                app->gamepadDeferred = true;
                DestroyWindow(hwnd);
                return 0;
            }
            break;
        case WM_CLOSE:
            app->gamepadDeferred = true;
            DestroyWindow(hwnd);
            return 0;
        case WM_CTLCOLORSTATIC:
            SetBkColor(reinterpret_cast<HDC>(wParam),RGB(255,255,255));
            SetTextColor(reinterpret_cast<HDC>(wParam),RGB(38,39,48));
            return reinterpret_cast<LRESULT>(GetStockObject(WHITE_BRUSH));
        case WM_NCDESTROY:
            if (app->gamepadPrompt == hwnd) app->gamepadPrompt = nullptr;
            break;
    }
    return DefWindowProcW(hwnd,msg,wParam,lParam);
}

static void showGamepadPrompt(AppState& app,int recommendation) {
    if (app.gamepadPrompt) return;
    const auto instance = GetModuleHandleW(nullptr);
    constexpr wchar_t cls[] = L"KuroCatGamepadPicker";
    WNDCLASSW wc{};
    wc.lpfnWndProc = gamepadPromptProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr,IDC_ARROW);
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
    wc.lpszClassName = cls;
    if (!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS) return;
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
    const auto lang = app.settings.language;
    auto tr = [lang](const wchar_t* zh,const wchar_t* en,const wchar_t* ru) {
        return pickLang(lang,zh,en,ru);
    };
    const DWORD style = WS_CAPTION|WS_SYSMENU;
    const HDC screen = GetDC(nullptr);
    const int dpi = screen ? GetDeviceCaps(screen,LOGPIXELSY) : 96;
    if (screen) ReleaseDC(nullptr,screen);
    auto px = [&](int n) { return MulDiv(n,dpi,96); };
    RECT size{0,0,px(450),px(132)};
    const DWORD extendedStyle = WS_EX_TOOLWINDOW|WS_EX_CONTROLPARENT|WS_EX_TOPMOST;
    AdjustWindowRectEx(&size,style,FALSE,extendedStyle);
    const int width = size.right-size.left, height = size.bottom-size.top;
    auto hwnd = CreateWindowExW(extendedStyle,cls,
        tr(L"首次连接手柄 · 请选择键位分布",L"Gamepad Connected · Choose Button Layout",L"Геймпад подключён · Выберите раскладку"),
        style,(work.left+work.right-width)/2,(work.top+work.bottom-height)/2,width,height,
        app.settingsWnd,nullptr,instance,&app);
    if (!hwnd) return;
    app.gamepadPrompt = hwnd;
    auto child = [&](const wchar_t* type,const wchar_t* title,DWORD flags,int x,int y,int w,int h,int id) {
        const auto control = CreateWindowExW(0,type,title,WS_VISIBLE|WS_CHILD|flags,px(x),px(y),px(w),px(h),hwnd,
                          reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),instance,nullptr);
        SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);
        return control;
    };
    child(L"STATIC",tr(L"按键气泡按所选键位显示。",L"Button badges use your chosen layout.",
                       L"Подсказки кнопок следуют выбранной раскладке."),SS_LEFT,18,15,410,22,0);
    const auto combo = child(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP,18,42,414,150,PadPicker);
    for (const auto* name : {
        tr(L"Xbox · 下 A 右 B · 错位摇杆",L"Xbox · Bottom A, right B · Offset sticks",
           L"Xbox · A снизу, B справа · Асимметричные стики"),
        tr(L"PlayStation · ✕ ○ □ △ · 对称摇杆",L"PlayStation · ✕ ○ □ △ · Symmetric sticks",
           L"PlayStation · ✕ ○ □ △ · Симметричные стики"),
        tr(L"Nintendo Switch · 下 B 右 A · 错位摇杆",L"Nintendo Switch · Bottom B, right A · Offset sticks",
           L"Nintendo Switch · B снизу, A справа · Асимметричные стики")
    }) SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(name));
    SendMessageW(combo,CB_SETCURSEL,recommendation-1,0);
    child(L"BUTTON",tr(L"稍后",L"Later",L"Позже"),BS_PUSHBUTTON|WS_TABSTOP,247,88,88,28,PadLater);
    child(L"BUTTON",tr(L"确认",L"Confirm",L"Выбрать"),BS_DEFPUSHBUTTON|WS_TABSTOP,344,88,88,28,PadConfirm);
    ShowWindow(hwnd,SW_SHOWNOACTIVATE);
}

static void updateGamepad(AppState& app,double now,float dt,bool supportsGamepad) {
    const auto device = app.gamepadInput.poll(now,app.settings.gamepad.mode != 4);
    if (app.gamepadID != device.id) {
        dismissGamepadPrompt(app);
        app.gamepadID = device.id;
        app.gamepadDeferred = false;
        app.physics.gamepad = {};
    }
    const int layout = device.id.empty() ? 0 : app.settings.gamepad.choice(device);
    if (!supportsGamepad || device.id.empty() || layout) dismissGamepadPrompt(app);
    else if (!app.gamepadDeferred) showGamepadPrompt(app,device.recommendation);
    app.physics.gamepad.update(device.input,supportsGamepad ? layout : 0,std::clamp(dt,0.0f,0.15f));
}

bool physicsLooksSane(const CatPhysics& p) {
    const float vals[] = {
        p.leftPaw.x.value, p.leftPaw.y.value, p.rightPaw.x.value, p.rightPaw.y.value,
        p.hindFoot.x.value, p.hindFoot.y.value, p.bodyShiftX.value, p.bodyTilt.value,
        p.bodySquash.value, p.headTilt.value, p.headYaw.value, p.headPitch.value,
        p.headOffsetY.value, p.eyeGaze.x.value, p.eyeGaze.y.value, p.pupilScale.value,
        p.huntIntensity.value, p.scruffDrag.value, p.scruffSwing.value, p.scruffSwingY.value, p.scruffTailSwing.value,
        p.douniLeftRaise.value, p.douniRightRaise.value,
        p.douniLeftKeyTarget.x.value, p.douniLeftKeyTarget.y.value,
        p.douniRightKeyTarget.x.value, p.douniRightKeyTarget.y.value,
        p.douniMouseBlend.value, p.douniLoafBlend.value,
        p.kbImpactY.value, p.kbImpactTilt.value,
        p.mouseOffset.x.value, p.mouseOffset.y.value, p.time
    };
    for (float v : vals) {
        if (!std::isfinite(v) || std::fabs(v) > 1.0e6f) return false;
    }
    return true;
}

// Keeps the line under the fidget drop-down up to date: which asked-for fidget the cat is playing
// now, or that it is waiting for a moment at which it can fidget.
static void syncFidgetShowcaseStatus(AppState& app) {
    HWND line = app.settingsWnd ? GetDlgItem(app.settingsWnd, settings_ui::ID_FIDGET_STATUS) : nullptr;
    if (!line) return;
    const companion::FidgetShowcase& show = app.physics.fidgetShowcase;
    std::wstring text;
    const int which = show.current();   // -1 until the first item of the show has started
    const bool laser = which == companion::FidgetShowcase::kLaserChoice;   // the red-dot game closes the show
    if (which >= 0 && which < companion::FidgetShowcase::kShowItems && (laser ? app.physics.laser.active() : app.physics.fidgetPlaying())) {
        text = std::wstring(pickLang(app.settings.language, L"正在播放：", L"Now: ", L"Сейчас: "))
             + utf8ToWide(companion::FidgetShowcase::name(which).ru);
        if (show.total() > 1) text += L" (" + std::to_wstring(show.position()) + L" " + pickLang(app.settings.language, L"/ ", L"of ", L"из ") + std::to_wstring(show.total()) + L")";
    } else if (show.running()) {
        text = pickLang(app.settings.language, L"等小猫空闲下来就开始…", L"Starts as soon as the cat is free...", L"Начнётся, как только кот освободится...");
    }
    if (text == app.fidgetStatusText) return;
    app.fidgetStatusText = text;
    SetWindowTextW(line, text.c_str());
}

void tickAndRender(AppState& app) {
    if (!app.isVisible || app.hiddenByFullscreen || !app.hwnd || IsIconic(app.hwnd)) { app.keySound.silencePurr(); return; }

    double now = nowSeconds();
    app.lastRenderTime = now;
    float dt = (float)(now - app.lastTickTime);
    app.lastTickTime = now;
    if (dt <= 0.0f || dt > 0.2f) dt = 1.0f / 60.0f;

    if (app.settings.obsCaptureMode == 2 && app.pendingDragMove) {
        flushPendingDragMove(app);
    }
    RECT wr = {};
    wr = catCanvasRect(app.hwnd);
    int w = std::max(1, (int)(wr.right - wr.left));
    int h = std::max(1, (int)(wr.bottom - wr.top));
    const bool atomicDragMove = (app.pendingDragMove && app.settings.obsCaptureMode != 2);
    if (atomicDragMove) {
        wr.left = app.pendingDragX;
        wr.top = app.pendingDragY;
        wr.right = wr.left + w;
        wr.bottom = wr.top + h;
    }

    const SkinSpec& curSkin = activeSkin(app);
    bool isClassicBuiltIn = (curSkin.id == "builtin:0" || curSkin.id == "builtin:1" || curSkin.id == "builtin:2" || curSkin.id == "builtin:3");
    if (!app.isDragging) {
        updateGamepad(app,now,dt,curSkin.supportsGamepad());
    }
    app.physics.setPasswordFieldFocused(app.passwordFocus.isPassword());
    if (app.pluginRuntime.hasActivePlugins()) {
        app.pluginRuntime.onPasswordFocus(app.physics.passwordFieldFocused);
        if (app.pluginRuntime.needsCapsPolling()) {
            app.pluginRuntime.onCapsLock((GetKeyState(VK_CAPITAL) & 1) != 0);
        }
        if (curSkin.id != app.lastPluginSkinId) {
            if (!app.lastPluginSkinId.empty()) {
                app.pluginRuntime.onSkinSwap(now, app.lastPluginSkinName, curSkin.name);
            }
            app.lastPluginSkinId = curSkin.id;
            app.lastPluginSkinName = curSkin.name;
        }
        if (app.pluginRuntime.needsAppFocusPolling() && now - app.lastPluginAppCheck >= 0.45) {
            app.lastPluginAppCheck = now;
            std::string procName = queryForegroundProcessNameWin();
            if (!procName.empty()) app.pluginRuntime.onAppFocus(now, procName);
        }
        app.pluginRuntime.tick(now, dt);
        const auto& pv = app.pluginRuntime.visual();
        app.physics.pluginOpacity = pv.opacity;
        app.physics.pluginPrivacyCover = pv.privacyCover;
        app.physics.pluginPrivacyStyle = (int)pv.privacyStyle;
        app.physics.pluginEarFold = pv.earFold;
        app.physics.pluginMood = (int)pv.mood;
        if (pv.bounceTriggered) app.physics.triggerPluginBounce();
    } else {
        app.physics.pluginOpacity = 1.0f;
        app.physics.pluginPrivacyCover = false;
        app.physics.pluginPrivacyStyle = 0;
        app.physics.pluginEarFold = 0.0f;
        app.physics.pluginMood = 0;
        app.lastPluginSkinId = curSkin.id;
        app.lastPluginSkinName = curSkin.name;
    }
    // The swap is registered before the physics step: the idle timer does not run during the swap.
    if (app.physics.skinSwap.update(curSkin, dt, app.settings.skinSwapAnimation,
                                    static_cast<int>(app.settings.eyeTheme), app.settings.overrideSkinIris)) {
        app.physics.wakeForSkinSwap(now);
    }
    RECT gazeRect = wr;
    if (app.settings.obsCaptureMode == 1 && app.settings.obsHideDesktop) {
        // The window is parked past the screen edge; the cat looks from its logical place.
        gazeRect = resolveLogicalDesktopRect(app, w, h);
    }
    app.physics.step(dt, gazeRect, app.input, app.settings,
                     curSkin.typingStyle == SkinTypingStyle::Douni,
                     curSkin.renderStyle == SkinRenderStyle::Douni,
                     isClassicBuiltIn,
                     curSkin.renderStyle == SkinRenderStyle::Beagle);
    syncFidgetShowcaseStatus(app);
    app.keySound.updatePurrMood(std::max(app.physics.petHeadIntensity, app.physics.petBodyIntensity),
                                app.physics.sleepiness,
                                app.physics.lieIntensity.value,
                                app.physics.angerIntensity.value,
                                app.physics.dizzyIntensity.value,
                                app.physics.scruffDizzyIntensity.value);
    if (app.physics.restReminderDue) showRestReminder(app);
    if (!physicsLooksSane(app.physics)) {
        // A single non-finite value would otherwise make every later frame draw nothing (the cat
        // "vanishes" until restart). Rebuild the pose but keep the session statistics.
        int pets = app.physics.totalPetSessions;
        app.physics = CatPhysics();
        app.physics.totalPetSessions = pets;
        app.physics.skinSwap.seed(curSkin, static_cast<int>(app.settings.eyeTheme), app.settings.overrideSkinIris);
    }

    if (app.settings.obsCaptureMode == 1 && app.settings.obsHideDesktop) {
        app.hasLastHover = false;
        app.physics.updateTailHover(nullptr);
    }
    if (app.isDragging && !app.pendingDragRecapture && GetCapture() != app.hwnd) {
        finishCatPointerInteraction(app, app.hwnd, true, false);
    }
    // The pointer counts as "by the paws" only where the block below finds it; nowhere else.
    app.physics.updatePointerPosition(nullptr);
    // Smart Click-Through + Petting Detection
    if (!(app.settings.obsCaptureMode == 1 && app.settings.obsHideDesktop) &&
        !app.isDragging && app.activeResizeCorner < 0 && !app.isRotating) {
        POINT cur = {};
        GetCursorPos(&cur);
        if (PtInRect(&wr, cur)) {
            Pt rawCp = {
                (float)(cur.x - wr.left) / (float)w * CatPhysics::CanvasWidth,
                (float)(cur.y - wr.top)  / (float)h * CatPhysics::CanvasHeight
            };
            if (app.settings.isEditMode) {
                setClickThrough(app.hwnd, false);
                app.hasLastHover = false;
            } else {
                Pt cp = CatRenderer::canvasPointToCatSpace(rawCp, app.settings.flipHorizontal, app.settings.rotationDeg);
                CatHitZone zone = CatRenderer::hitTest(cp, app.physics, activeSkin(app));
                app.physics.updateTailHover(&cp);
                app.physics.updatePointerPosition(&cp);
                if (app.pluginRuntime.hasActivePlugins()) {
                    int pZone = CatRenderer::hitTestPluginHoverZone(cp, app.physics, curSkin);
                    bool hoverCat = (pZone == 1 || pZone == 2);
                    bool hoverAcc = (pZone == 3 || pZone == 4);
                    app.pluginRuntime.onHover(now, hoverCat, hoverAcc);
                }
                if (zone == CatHitZone::Head) {
                    bool skipPetForHunt = ((curSkin.renderStyle == SkinRenderStyle::Douni || curSkin.renderStyle == SkinRenderStyle::Beagle) && app.physics.huntIntensity.value > 0.20f);
                    if (!skipPetForHunt && app.hasLastHover) {
                        float d = std::hypot(cp.x - app.lastHoverCanvas.x, cp.y - app.lastHoverCanvas.y);
                        if (d > 1.2f && d < 80.0f) {
                            app.physics.registerPetStroke(cp, d, true, app.settings);
                            if (app.physics.totalPetSessions != app.lastSavedPetSessions) {
                                app.lastSavedPetSessions = app.physics.totalPetSessions;
                                CatSettings::saveStatsToRegistry(app.statsDay, app.input.totalKeystrokesToday, app.physics.totalPetSessions);
                            }
                        }
                    }
                    app.lastHoverCanvas = cp;
                    app.hasLastHover = true;
                } else {
                    app.hasLastHover = false;
                }
                // Holding Alt temporarily unlocks click-through so user can ALWAYS right-click or drag the cat!
                // In Green Screen mode (non-layered window), keep WS_EX_TRANSPARENT off unless fullClickThrough is active,
                // so window capture tools never skip or misread the solid green-screen window.
                bool altHeld = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
                bool holdClickable = app.rButtonDown || app.pendingMenuAfterAlt;
                bool overInteractivePlugin = app.pluginRuntime.hitTestInteractive(rawCp.x, rawCp.y);
                bool clickThrough = !holdClickable && !overInteractivePlugin && ((app.settings.fullClickThrough && !altHeld)
                                  || (app.settings.obsCaptureMode != 2 && zone == CatHitZone::None));
                setClickThrough(app.hwnd, clickThrough);
            }
        } else {
            app.hasLastHover = false;
            app.physics.updateTailHover(nullptr);
            if (app.pluginRuntime.hasActivePlugins()) {
                app.pluginRuntime.onHover(now, false, false);
            }
            bool altHeld = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
            bool holdClickable = app.rButtonDown || app.pendingMenuAfterAlt;
            bool clickThrough = !holdClickable && ((app.settings.fullClickThrough && !altHeld) || (app.settings.obsCaptureMode != 2));
            setClickThrough(app.hwnd, clickThrough);
        }
    }

    if (app.pendingMenuAfterAlt) {
        if ((GetAsyncKeyState(VK_MENU) & 0x8000) == 0) {
            if (app.pendingMenuAltUpTime <= 0.0) {
                app.pendingMenuAltUpTime = now;
            }
            if (now - app.pendingMenuAltUpTime >= 0.05) {
                app.pendingMenuAfterAlt = false;
                app.pendingMenuAltUpTime = 0.0;
                POINT pt = app.pendingMenuPt;
                showContextMenu(app, pt);
            }
        } else {
            app.pendingMenuAltUpTime = 0.0;
        }
    }

    RenderedPoseSnapshot curPose;
    curPose.w = w;
    curPose.h = h;
    curPose.skinId = curSkin.id;
    curPose.kbSkinId = activeKeyboardSkin(app).id;
    curPose.coatTheme = (int)app.settings.coatTheme;
    curPose.eyeTheme = (int)app.settings.eyeTheme;
    curPose.tabletMode = app.settings.tabletMode;
    curPose.obsCaptureMode = app.settings.obsCaptureMode;
    curPose.flipHorizontal = app.settings.flipHorizontal;
    curPose.whiteOutline = app.settings.whiteOutline;
    curPose.outlineColorRgb = kuro_outline::rgb24OrDefault(app.settings.outlineColor);
    curPose.rotationDeg10 = (int)std::lround(app.settings.rotationDeg * 10.0f);
    curPose.isEditMode = app.settings.isEditMode;
    curPose.showKeyOverlay = app.settings.showKeyBadges;
    curPose.showStats = app.settings.showMouseBadges;
    curPose.language = app.settings.language;
    curPose.isMusicPlaying = app.physics.isMusicPlaying;
    curPose.gamepadFrame = app.physics.holdsGamepad() ? (int)(app.physics.time * 20.0f) : -1;
    curPose.foregroundBlocksKeys = app.foregroundBlocksKeys;
    curPose.passwordFieldFocused = app.physics.passwordFieldFocused;
    curPose.leftMouseDown = app.input.leftMouseDown;
    curPose.rightMouseDown = app.input.rightMouseDown;
    curPose.activeKeyCount = app.input.activeKeys.size();
    uint64_t kh = 14695981039346656037ULL;
    for (PhysicalKey k : app.input.activeKeys) {
        kh ^= (uint64_t)k;
        kh *= 1099511628211ULL;
    }
    curPose.activeKeyHash = kh;
    curPose.totalKeystrokesToday = app.input.totalKeystrokesToday;
    curPose.totalPetSessions = app.physics.totalPetSessions;
    curPose.headX10 = (int)std::lround(app.physics.bodyShiftX.value * 10.0f + app.physics.headYaw.value * 20.0f);
    curPose.headY10 = (int)std::lround(app.physics.headOffsetY.value * 10.0f + app.physics.headPitch.value * 20.0f);
    curPose.leftPawY10 = (int)std::lround(app.physics.leftPaw.y.value * 10.0f);
    curPose.rightPawY10 = (int)std::lround(app.physics.rightPaw.y.value * 10.0f);
    curPose.thirdPawY10 = (int)std::lround(app.physics.hindFoot.y.value * 10.0f);
    curPose.breath100 = (int)std::lround(app.physics.breathingOffset() * 100.0f);
    curPose.blink100 = (int)std::lround(app.physics.blinkProgress() * 100.0f);
    curPose.sleep100 = (int)std::lround(app.physics.sleepiness * 100.0f);
    curPose.tail10 = (int)std::lround(app.physics.tailTip.x.value * 10.0f + app.physics.tailPhase * 10.0f);
    curPose.purr100 = (int)std::lround(app.physics.petHeadIntensity * 100.0f);
    curPose.happy100 = (int)std::lround(app.physics.petBodyIntensity * 100.0f);
    curPose.sparkleCount = (int)app.physics.sparkles.size();
    curPose.music100 = (int)std::lround(app.physics.musicIntensity * 100.0f);
    curPose.musicPhase20 = (app.physics.musicIntensity > 0.01f) ? (int)std::lround(app.physics.musicPhase * 20.0f) : 0;
    curPose.marquee20 = app.settings.showsKeyboardMarquee() ? (int)std::lround(app.physics.marqueePhase * 20.0f) : 0;
    // The laser dot, a startle and the idle fidgets move springs that this snapshot does not
    // follow (ears, gaze), so the frame number keeps the frames coming while they play.
    curPose.companionFrame = app.physics.companionAnimating() ? (int)std::lround(app.physics.time * 60.0f) : -1;
    curPose.skinSwapMs = app.physics.isSkinSwapping() ? (int)std::lround(app.physics.skinSwap.elapsed() * 1000.0f) : -1;
    curPose.pluginOpacity100 = (int)std::lround(app.physics.pluginOpacity * 100.0f);
    curPose.pluginCover100 = (int)std::lround(app.physics.pluginFrontPawCoverProgress * 100.0f);
    curPose.pluginMood = app.physics.pluginMood;
    curPose.pluginOverlaySig = app.pluginRuntime.overlayVisualSignature();

    const bool dragAnimating = app.isDragging || atomicDragMove
        || app.physics.scruffDrag.value > 0.005f || app.physics.scruffDropTimer > 0.005f
        || std::fabs(app.physics.scruffSwing.value) > 0.005f
        || std::fabs(app.physics.scruffSwingY.value) > 0.005f
        || std::fabs(app.physics.scruffTailSwing.value) > 0.005f
        || app.physics.scruffDizzyIntensity.value > 0.01f;

    if (!app.forceRedraw && !dragAnimating && curPose == app.lastRenderedPose) {
        return;
    }
    app.lastRenderedPose = curPose;
    app.forceRedraw = false;

    // Share the PARGB DIB between native WM_PAINT capture and transparent layered presentation.
    app.ensureBuffer(w, h);
    if (!app.memDC || !app.dibBits) { app.forceRedraw = true; return; }

    double drawStart = nowSeconds();
    {
        Gdiplus::Bitmap bmp(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(app.dibBits));
        Gdiplus::Graphics g(&bmp);
        g.Clear(app.settings.obsCaptureMode == 2 ? Gdiplus::Color(255, 0, 255, 0) : Gdiplus::Color(0, 0, 0, 0));
        g.ScaleTransform((float)w / CatPhysics::CanvasWidth, (float)h / CatPhysics::CanvasHeight);
        CatRenderer::draw(g, app.physics, app.settings, activeSkin(app), activeKeyboardSkin(app));
        g.Flush(Gdiplus::FlushIntentionSync);
        // Apply hover-transparent plugin fade to cat pixels before drawing crisp plugin overlays on top
        if (app.settings.obsCaptureMode != 2 && app.physics.pluginOpacity < 0.995f) {
            unsigned aScale = (unsigned)std::clamp((int)std::lround(app.physics.pluginOpacity * 255.0f), 28, 255);
            BYTE* px = static_cast<BYTE*>(app.dibBits);
            size_t totalBytes = (size_t)w * (size_t)h * 4u;
            for (size_t i = 0; i < totalBytes; ++i) {
                px[i] = (BYTE)((px[i] * aScale + 127u) / 255u);
            }
        }
        if (app.pluginRuntime.hasActivePlugins() && app.pluginRuntime.overlay().hasAnyOverlay) {
            kuro_win_plugin_ui::drawOverlays(g, app.pluginRuntime.overlay());
            g.Flush(Gdiplus::FlushIntentionSync);
        }
    }
    if (app.settings.obsCaptureMode == 2) {
        InvalidateRect(app.hwnd, nullptr, FALSE);
        UpdateWindow(app.hwnd);
        app.ulwFailures = 0;
    } else {
        POINT ptDst = { wr.left, wr.top };
        if (app.isDragging) {
            // Re-sample the live hardware cursor right before DWM presentation so the window
            // never snaps back to the 3-6 ms pre-render coordinate while dragging.
            POINT cur = {};
            if (GetCursorPos(&cur)) {
                int nx = app.dragStartWinOrigin.x + (cur.x - app.dragStartCursor.x);
                int ny = app.dragStartWinOrigin.y + (cur.y - app.dragStartCursor.y);
                if (nx != app.dragLastWinOrigin.x || ny != app.dragLastWinOrigin.y) {
                    float stepDx = (float)(nx - app.dragLastWinOrigin.x);
                    float stepDy = (float)(ny - app.dragLastWinOrigin.y);
                    app.dragLastWinOrigin = { nx, ny };
                    float rad = -app.settings.rotationDeg * (3.14159265f / 180.0f);
                    float c = std::cos(rad), s = std::sin(rad);
                    float localDx = stepDx * c - stepDy * s;
                    float localDy = stepDx * s + stepDy * c;
                    app.physics.setDragging(app.settings.enableDragAnimation, app.settings.flipHorizontal ? -localDx : localDx, localDy);
                }
                ptDst = { nx, ny };
                app.pendingDragX = nx;
                app.pendingDragY = ny;
            }
        }
        SIZE szWnd = { w, h };
        POINT ptSrc = { 0, 0 };
        BLENDFUNCTION blend = {};
        blend.BlendOp = AC_SRC_OVER;
        blend.SourceConstantAlpha = 255;
        blend.AlphaFormat = AC_SRC_ALPHA;

        HDC screenDC = GetDC(nullptr);
        BOOL presented = UpdateLayeredWindow(app.hwnd, screenDC, &ptDst, &szWnd, app.memDC, &ptSrc, 0, &blend, ULW_ALPHA);
        ReleaseDC(nullptr, screenDC);
        if (presented) {
            app.ulwFailures = 0;
            if (atomicDragMove || app.isDragging) app.pendingDragMove = false;
        } else {
            if (app.isDragging) {
                setCatClientBounds(app, ptDst.x, ptDst.y, 0, 0, nullptr, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                app.pendingDragMove = false;
            }
            if (++app.ulwFailures > 30) {
                // Surface lost (typically after Win+L / display reconnect): rebuild the DIB next frame.
                app.ulwFailures = 0;
                app.destroyBuffer();
            }
        }
    }
    if (app.isDragging) {
        double drawSec = std::clamp(nowSeconds() - drawStart, 0.0005, 0.05);
        app.dragDrawSec = app.dragDrawSec * 0.75 + drawSec * 0.25;
    }
}

double desiredFrameInterval(const AppState& app, double now) {
    if (!app.isVisible || app.hiddenByFullscreen) return 0.25; // 4 Hz when hidden
    bool active = app.physics.gamepad.keys != 0 || !app.input.activeKeys.empty() ||
                  app.input.leftMouseDown || app.input.rightMouseDown || app.input.otherMouseDown ||
                  app.isDragging || app.activeResizeCorner >= 0 ||
                  app.isRotating || app.pendingMenuAfterAlt ||
                  (now - app.input.lastKeyActivityTime < 1.5) ||
                  (now - app.input.lastMouseMoveTime < 1.5) ||
                  (now - app.input.lastMouseClickTime < 1.5) ||
                  app.physics.scruffDrag.value > 0.005f ||
                  app.physics.scruffDropTimer > 0.005f ||
                  std::fabs(app.physics.scruffSwing.value) > 0.01f ||
                  std::fabs(app.physics.scruffSwingY.value) > 0.01f ||
                  std::fabs(app.physics.scruffTailSwing.value) > 0.01f ||
                  app.physics.scruffDizzyIntensity.value > 0.01f ||
                  app.physics.petHeadIntensity > 0.05f ||
                  app.physics.petBodyIntensity > 0.05f ||
                  app.physics.isSkinSwapping();
    if (active) return FRAME_INTERVAL; // 60 Hz when active
    // The laser dot, a startle and the idle fidgets animate on their own.
    if (app.physics.companionAnimating()) return FRAME_INTERVAL;
    // Keep the headphone animation at 30 Hz after keyboard and mouse input stops (#52).
    if (app.physics.musicIntensity > 0.01f || app.physics.isMusicPlaying) return 1.0 / 30.0;
    if (app.physics.sleepiness > 0.5f) return 0.10; // 10 Hz when sleeping
    return 0.05; // 20 Hz when idle awake
}

/// Renders at most once per desiredFrameInterval; called from both the main loop and WM_TIMER (the latter
/// keeps the cat alive while a menu / message box runs its own modal loop).
void renderIfDue(AppState& app) {
    double now = nowSeconds();
    if (now < app.nextFrameTime) return;
    double interval = (app.isDragging && app.settings.obsCaptureMode != 2)
        ? activeDragFrameInterval(app, now)
        : desiredFrameInterval(app, now);
    setHighResTimer(app, interval <= (1.0 / 30.0) + 0.001);
    app.nextFrameTime = (now - app.nextFrameTime < interval) ? app.nextFrameTime + interval
                                                             : now + interval;
    tickAndRender(app);
}

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    AppState* app = g_app;
    switch (msg) {
        case InputEngine::WM_HOOK_KEY_EVENT:
            if (app) {
                app->input.drainHookEvents();
                wakeFrameLoop(*app);
            }
            return 0;
        case WM_INPUT:
            if (app) {
                app->gamepadInput.raw(reinterpret_cast<HRAWINPUT>(lParam));
                app->input.handleRawInput(lParam);
                wakeFrameLoop(*app);
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        case WM_INPUT_DEVICE_CHANGE:
            if (app) {
                app->gamepadInput.changed(wParam,reinterpret_cast<HANDLE>(lParam));
                if (wParam == GIDC_REMOVAL) app->input.removeKeyboardDevice(reinterpret_cast<HANDLE>(lParam));
                app->input.invalidateDeviceCache();
                app->forceRedraw = true;
            }
            return 0;

        case WM_TIMER:
            if (wParam == TIMER_RENDER && app && hwnd == app->hwnd) renderIfDue(*app);
            else if (wParam == TIMER_CHANGELOG && app && hwnd == app->hwnd) {
                KillTimer(hwnd, TIMER_CHANGELOG);
                app->changelogPending = false;
                showChangelogWindow(*app);
            } else if (wParam == TIMER_STATS_SAVE && app && hwnd == app->hwnd) saveStats(*app);
            return 0;

        case WM_WTSSESSION_CHANGE:
            if (app && hwnd == app->hwnd) {
                switch (wParam) {
                    case WTS_SESSION_LOCK:
                    case WTS_CONSOLE_DISCONNECT:
                    case WTS_REMOTE_DISCONNECT:
                        // Win+L: the key-ups for Win and L go to the secure desktop, never to us.
                        finishCatPointerInteraction(*app, hwnd, false, true);
                        app->input.resetAllState();
                        break;
                    case WTS_SESSION_UNLOCK:
                    case WTS_SESSION_LOGON:
                    case WTS_CONSOLE_CONNECT:
                    case WTS_REMOTE_CONNECT:
                        recoverAfterSystemEvent(*app);
                        break;
                    default:
                        break;
                }
            }
            return 0;

        case WM_POWERBROADCAST:
            if (app && hwnd == app->hwnd &&
                (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND)) {
                recoverAfterSystemEvent(*app);
            }
            return TRUE;

        case WM_SIZE:
            if (app && hwnd == app->hwnd) {
                app->forceRedraw = true;
                app->nextFrameTime = 0;
            }
            return 0;

        case WM_ENTERSIZEMOVE:
            if (app && hwnd == app->hwnd) {
                app->inNativeSizeMove = true;
            }
            return 0;

        case WM_EXITSIZEMOVE:
            if (app && hwnd == app->hwnd) {
                app->inNativeSizeMove = false;
                if (!app->obsParkedOffscreen) {
                    RECT bounds = catCanvasRect(hwnd);
                    app->settings.posX = bounds.left;
                    app->settings.posY = bounds.top;
                    app->settings.saveToRegistry();
                }
            }
            return 0;

        case WM_MOVE:
            if (app && hwnd == app->hwnd && app->settings.obsCaptureMode == 2 &&
                !app->applyingBounds && !app->isDragging && !app->inNativeSizeMove &&
                !app->isRecreatingHwnd && app->activeResizeCorner < 0 &&
                !IsIconic(hwnd) && IsWindowVisible(hwnd)) {
                RECT bounds = catCanvasRect(hwnd);
                app->settings.posX = bounds.left;
                app->settings.posY = bounds.top;
            }
            return 0;

        case WM_DPICHANGED:
            if (app && hwnd == app->hwnd) {
                // Keep the current canvas origin and configured physical canvas size;
                // only native-framed mode (obsCaptureMode == 2) needs its outer frame recomputed.
                // Calling applyWindowScaleAndPosition() here would read the stale settings.posX/posY
                // and snap the window back to the old monitor mid-drag.
                if (app->settings.obsCaptureMode == 2 && !app->handlingDpiChange) {
                    app->handlingDpiChange = true;
                    const int newW = (int)std::round(CatPhysics::CanvasWidth * app->settings.scale);
                    const int newH = (int)std::round(CatPhysics::CanvasHeight * app->settings.scale);
                    const UINT newDpi = HIWORD(wParam);
                    const DWORD ex = static_cast<DWORD>(GetWindowLongPtrW(hwnd, GWL_EXSTYLE));
                    const RECT outer = catOuterRect(hwnd, 2, ex, newW, newH, newDpi);
                    const int outerW = outer.right - outer.left;
                    const int outerH = outer.bottom - outer.top;
                    if (app->isDragging || app->activeResizeCorner >= 0 || !lParam) {
                        SetWindowPos(hwnd, nullptr, 0, 0, outerW, outerH,
                                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
                    } else {
                        const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
                        SetWindowPos(hwnd, nullptr, suggested->left, suggested->top, outerW, outerH,
                                     SWP_NOZORDER | SWP_NOACTIVATE);
                        if (!app->inNativeSizeMove && !app->isRecreatingHwnd && !app->applyingBounds) {
                            RECT bounds = catCanvasRect(hwnd);
                            app->settings.posX = bounds.left;
                            app->settings.posY = bounds.top;
                            app->settings.saveToRegistry();
                        }
                    }
                    app->handlingDpiChange = false;
                }
                app->dragRefreshHz = monitorRefreshHz(hwnd);
                app->dragRefreshCheckTime = nowSeconds();
                app->forceRedraw = true;
            }
            return 0;

        case WM_DISPLAYCHANGE:
            // Fullscreen games often switch resolution; the cat could end up off-screen or with a
            // stale surface. Re-place it (without touching the saved position) and rebuild the buffer.
            if (app && hwnd == app->hwnd) recoverAfterSystemEvent(*app);
            return 0;

        case WM_REQUEST_QUIT:
            if (app) quitApp(*app);
            return 0;

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                if (app && hwnd == app->hwnd && app->settings.isEditMode) {
                    RECT wr = {};
                    wr = catCanvasRect(hwnd);
                    int w = std::max(1, (int)(wr.right - wr.left));
                    int h = std::max(1, (int)(wr.bottom - wr.top));
                    POINT cur = {};
                    GetCursorPos(&cur);
                    Pt rawCp = {
                        (float)(cur.x - wr.left) / (float)w * CatPhysics::CanvasWidth,
                        (float)(cur.y - wr.top)  / (float)h * CatPhysics::CanvasHeight
                    };
                    int hit = CatRenderer::hitTestEditOverlay(rawCp);
                    if (hit == 0 || hit == 3) { SetCursor(LoadCursorW(nullptr, IDC_SIZENWSE)); return TRUE; }
                    if (hit == 1 || hit == 2) { SetCursor(LoadCursorW(nullptr, IDC_SIZENESW)); return TRUE; }
                    if (hit == 20) { SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE; }
                    if (hit == 12) { SetCursor(LoadCursorW(nullptr, IDC_SIZEALL)); return TRUE; }
                    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                    return TRUE;
                }
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;

        case WM_LBUTTONDBLCLK:
            if (app && hwnd == app->hwnd) {
                if (app->settings.isEditMode) {
                    RECT wr = {};
                    wr = catCanvasRect(hwnd);
                    int w = std::max(1, (int)(wr.right - wr.left));
                    int h = std::max(1, (int)(wr.bottom - wr.top));
                    POINT cur = {};
                    GetCursorPos(&cur);
                    Pt rawCp = {
                        (float)(cur.x - wr.left) / (float)w * CatPhysics::CanvasWidth,
                        (float)(cur.y - wr.top)  / (float)h * CatPhysics::CanvasHeight
                    };
                    if (CatRenderer::hitTestEditOverlay(rawCp) == 20) {
                        app->settings.rotationDeg = 0.0f;
                        app->settings.saveToRegistry();
                        refreshSettingsWindow(*app);
                        return 0;
                    }
                }
                app->settings.isEditMode = !app->settings.isEditMode;
            }
            return 0;

        case WM_LBUTTONDOWN: {
            bool altHeld = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
            if (app && hwnd == app->hwnd && (app->settings.isEditMode || app->settings.obsCaptureMode == 2 || !app->settings.fullClickThrough || altHeld)) {
                RECT wr = {};
                wr = catCanvasRect(hwnd);
                int w = std::max(1, (int)(wr.right - wr.left));
                int h = std::max(1, (int)(wr.bottom - wr.top));
                POINT cur = {};
                GetCursorPos(&cur);
                if (app->settings.isEditMode) {
                    Pt rawCp = {
                        (float)(cur.x - wr.left) / (float)w * CatPhysics::CanvasWidth,
                        (float)(cur.y - wr.top)  / (float)h * CatPhysics::CanvasHeight
                    };
                    int hit = CatRenderer::hitTestEditOverlay(rawCp);
                    if (hit == 20) {
                        app->isRotating = true;
                        app->rotateMoved = false;
                        float cx = (float)wr.left + (float)w * 0.5f;
                        float cy = (float)wr.top + (float)h * 0.5f;
                        app->rotateStartAngle = std::atan2((float)cur.y - cy, (float)cur.x - cx);
                        app->rotateStartDeg = app->settings.rotationDeg;
                        SetCapture(hwnd);
                        return 0;
                    }
                    if (hit >= 0 && hit <= 3) {
                        app->activeResizeCorner = hit;
                        // Windows screen Y is top-down: anchor opposite corner
                        if (hit == 0) app->resizeAnchorScreenPt = { wr.right, wr.bottom };
                        else if (hit == 1) app->resizeAnchorScreenPt = { wr.left, wr.bottom };
                        else if (hit == 2) app->resizeAnchorScreenPt = { wr.right, wr.top };
                        else app->resizeAnchorScreenPt = { wr.left, wr.top };
                        SetCapture(hwnd);
                        return 0;
                    }
                    if (hit < 0) {
                        app->settings.isEditMode = false;
                        return 0;
                    }
                } else if (app->pluginRuntime.hasActivePlugins()) {
                    Pt rawCp = {
                        (float)(cur.x - wr.left) / (float)w * CatPhysics::CanvasWidth,
                        (float)(cur.y - wr.top)  / (float)h * CatPhysics::CanvasHeight
                    };
                    if (app->pluginRuntime.handleClick(rawCp.x, rawCp.y)) {
                        app->forceRedraw = true;
                        return 0;
                    }
                }
                app->isDragging = true;
                app->pendingDragMove = false;
                app->dragRefreshHz = monitorRefreshHz(hwnd);
                app->dragRefreshCheckTime = nowSeconds();
                setHighResTimer(*app, true);
                app->dragMouseButton = 1;
                app->pendingDragRecapture = false;
                app->dragRecaptureAttempts = 0;
                app->dragRecaptureWindowStart = 0.0;
                app->dragStartForeground = GetForegroundWindow();
                app->dragStartCursor = cur;
                app->dragStartWinOrigin = { wr.left, wr.top };
                app->dragLastWinOrigin = { wr.left, wr.top };
                app->physics.setDragging(app->settings.enableDragAnimation, 0.0f);
                wakeFrameLoop(*app);
                SetCapture(hwnd);
            }
            return 0;
        }

        case WM_MOUSEMOVE:
            if (app && app->isRotating) {
                RECT wr = {};
                wr = catCanvasRect(hwnd);
                int w = std::max(1, (int)(wr.right - wr.left));
                int h = std::max(1, (int)(wr.bottom - wr.top));
                POINT cur = {};
                GetCursorPos(&cur);
                float cx = (float)wr.left + (float)w * 0.5f;
                float cy = (float)wr.top + (float)h * 0.5f;
                float angle = std::atan2((float)cur.y - cy, (float)cur.x - cx);
                float deltaDeg = (angle - app->rotateStartAngle) * (180.0f / 3.14159265f);
                while (deltaDeg > 180.0f) deltaDeg -= 360.0f;
                while (deltaDeg < -180.0f) deltaDeg += 360.0f;
                if (std::fabs(deltaDeg) > 1.5f) app->rotateMoved = true;
                if (app->rotateMoved) {
                    float deg = app->rotateStartDeg + deltaDeg;
                    while (deg > 180.0f) deg -= 360.0f;
                    while (deg <= -180.0f) deg += 360.0f;
                    // Soft-snap to cardinal angles within +/-5 deg
                    const float snaps[5] = { 0.0f, 90.0f, -90.0f, 180.0f, -180.0f };
                    for (float s : snaps) {
                        if (std::fabs(deg - s) <= 5.0f) { deg = (s == -180.0f ? 180.0f : s); break; }
                    }
                    app->settings.rotationDeg = deg;
                }
                return 0;
            }
            if (app && app->activeResizeCorner >= 0) {
                POINT cur = {};
                GetCursorPos(&cur);
                float dx = std::fabs((float)(cur.x - app->resizeAnchorScreenPt.x));
                float dy = std::fabs((float)(cur.y - app->resizeAnchorScreenPt.y));
                float newScale = std::clamp(std::max(dx / CatPhysics::CanvasWidth, dy / CatPhysics::CanvasHeight), 0.45f, 2.50f);
                int nw = (int)std::round(CatPhysics::CanvasWidth * newScale);
                int nh = (int)std::round(CatPhysics::CanvasHeight * newScale);
                int nx = (app->activeResizeCorner == 0 || app->activeResizeCorner == 2)
                    ? (app->resizeAnchorScreenPt.x - nw) : app->resizeAnchorScreenPt.x;
                int ny = (app->activeResizeCorner == 0 || app->activeResizeCorner == 1)
                    ? (app->resizeAnchorScreenPt.y - nh) : app->resizeAnchorScreenPt.y;
                app->settings.scale = newScale;
                setCatClientBounds(*app, nx, ny, nw, nh, nullptr, SWP_NOZORDER | SWP_NOACTIVATE);
                return 0;
            }
            // When Windows mouse buttons are swapped (SM_SWAPBUTTON), also allow dragging via the
            // secondary button (physical left) once moved past the drag threshold, while preserving
            // normal click-to-open-menu when released without dragging.
            if (app && hwnd == app->hwnd && app->rButtonDown && !app->isDragging && GetSystemMetrics(SM_SWAPBUTTON) != 0) {
                POINT cur = {};
                GetCursorPos(&cur);
                int threshX = std::max(5, GetSystemMetrics(SM_CXDRAG));
                int threshY = std::max(5, GetSystemMetrics(SM_CYDRAG));
                if (std::abs(cur.x - app->rButtonDownCursor.x) >= threshX ||
                    std::abs(cur.y - app->rButtonDownCursor.y) >= threshY) {
                    RECT wr = {};
                    wr = catCanvasRect(hwnd);
                    app->rButtonDown = false;
                    app->isDragging = true;
                    app->pendingDragMove = false;
                    app->dragRefreshHz = monitorRefreshHz(hwnd);
                    app->dragRefreshCheckTime = nowSeconds();
                    setHighResTimer(*app, true);
                    app->dragMouseButton = 2;
                    app->pendingDragRecapture = false;
                    app->dragRecaptureAttempts = 0;
                    app->dragRecaptureWindowStart = 0.0;
                    app->dragStartForeground = GetForegroundWindow();
                    app->dragStartCursor = app->rButtonDownCursor;
                    app->dragStartWinOrigin = { wr.left, wr.top };
                    app->dragLastWinOrigin = { wr.left, wr.top };
                    app->physics.setDragging(app->settings.enableDragAnimation, 0.0f);
                    wakeFrameLoop(*app);
                }
            }
            if (app && app->isDragging) {
                bool activeBtnDown = (app->dragMouseButton == 2)
                    ? ((wParam & MK_RBUTTON) != 0)
                    : ((wParam & MK_LBUTTON) != 0);
                if (!activeBtnDown) {
                    finishCatPointerInteraction(*app, hwnd, true, true);
                    return 0;
                }
                applyDragCursorPosition(*app, hwnd);
            }
            return 0;

        case WM_LBUTTONUP:
            if (app && app->isRotating) {
                app->isRotating = false;
                ReleaseCapture();
                if (!app->rotateMoved) {
                    app->settings.flipHorizontal = !app->settings.flipHorizontal;
                }
                app->settings.saveToRegistry();
                refreshSettingsWindow(*app);
                return 0;
            }
            if (app && app->activeResizeCorner >= 0) {
                app->activeResizeCorner = -1;
                ReleaseCapture();
                if (!app->obsParkedOffscreen) {
                    RECT wr = {};
                    wr = catCanvasRect(hwnd);
                    app->settings.posX = wr.left;
                    app->settings.posY = wr.top;
                    app->settings.saveToRegistry();
                }
                refreshSettingsWindow(*app);
                return 0;
            }
            if (app && app->isDragging && app->dragMouseButton != 2) {
                finishCatPointerInteraction(*app, hwnd, true, true);
            }
            return 0;

        case WM_MOUSEWHEEL:
            if (app && hwnd == app->hwnd) {
                bool altHeld = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
                if (app->settings.obsCaptureMode == 2 || !app->settings.fullClickThrough || altHeld) {
                    short wheelDelta = GET_WHEEL_DELTA_WPARAM(wParam);
                    if (wheelDelta != 0) {
                        float steps = (float)wheelDelta / (float)WHEEL_DELTA;
                        float stepFactor = ((GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL) != 0) ? 0.08f : 0.06f;
                        float factor = 1.0f + std::clamp(steps * stepFactor, -0.25f, 0.25f);
                        app->settings.scale = std::clamp(app->settings.scale * factor, 0.45f, 2.50f);
                        applyWindowScaleAndPosition(*app, true, true);
                        refreshSettingsWindow(*app);
                    }
                }
                return 0;
            }
            break;

        case WM_RBUTTONDOWN:
            if (app && hwnd == app->hwnd) {
                bool altHeld = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
                if (app->settings.obsCaptureMode == 2 || !app->settings.fullClickThrough || altHeld) {
                    app->rButtonDown = true;
                    GetCursorPos(&app->rButtonDownCursor);
                    SetCapture(hwnd);
                }
            }
            return 0;

        case WM_RBUTTONUP:
            if (app && hwnd == app->hwnd) {
                if (app->isDragging && app->dragMouseButton == 2) {
                    finishCatPointerInteraction(*app, hwnd, true, true);
                    return 0;
                }
                if (app->rButtonDown) {
                    app->rButtonDown = false;
                    if (GetCapture() == hwnd) ReleaseCapture();
                    POINT pt = {};
                    GetCursorPos(&pt);
                    if ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) {
                        // Defer opening the popup menu until shortly after Alt is released so Windows'
                        // WM_SYSKEYUP/SC_KEYMENU finishes cleanly before TrackPopupMenu enters its modal loop.
                        app->pendingMenuAfterAlt = true;
                        app->pendingMenuAltUpTime = 0.0;
                        app->pendingMenuPt = pt;
                    } else {
                        showContextMenu(*app, pt);
                    }
                }
            }
            return 0;

        case WM_SYSCOMMAND:
            if ((wParam & 0xFFF0) == SC_KEYMENU) return 0;
            break;

        case WM_ACTIVATE:
            if (app && hwnd == app->hwnd && LOWORD(wParam) == WA_INACTIVE) {
                finishCatPointerInteraction(*app, hwnd, true, true);
            }
            break;

        case WM_KILLFOCUS:
            if (app && hwnd == app->hwnd) {
                finishCatPointerInteraction(*app, hwnd, true, true);
            }
            break;

        case WM_SHOWWINDOW:
            if (app && hwnd == app->hwnd && wParam == FALSE) {
                finishCatPointerInteraction(*app, hwnd, true, true);
            }
            break;

        case WM_CANCELMODE:
            if (app && hwnd == app->hwnd) {
                finishCatPointerInteraction(*app, hwnd, true, true);
            }
            return 0;

        case WM_CAPTURECHANGED:
            if (app && hwnd == app->hwnd) {
                HWND newCapture = reinterpret_cast<HWND>(lParam);
                if (newCapture == hwnd) return 0;
                app->rButtonDown = false;
                if (newCapture == nullptr && canKeepDragCapture(*app, hwnd)) {
                    // Crossing a monitor boundary can drop capture with lParam == nullptr while the
                    // drag button is still held. Defer SetCapture outside WM_CAPTURECHANGED so
                    // system modal transitions (WM_CANCELMODE / Alt+Tab / Win key) settle first.
                    const double now = nowSeconds();
                    if (app->dragRecaptureWindowStart <= 0.0 || (now - app->dragRecaptureWindowStart) > 0.5) {
                        app->dragRecaptureWindowStart = now;
                        app->dragRecaptureAttempts = 0;
                    }
                    constexpr int kMaxDragRecapturesPerWindow = 4;
                    if (app->dragRecaptureAttempts < kMaxDragRecapturesPerWindow) {
                        ++app->dragRecaptureAttempts;
                        if (!app->pendingDragRecapture) {
                            app->pendingDragRecapture = true;
                            if (PostMessageW(hwnd, WM_RECOVER_DRAG_CAPTURE, 0, 0)) {
                                return 0;
                            }
                            app->pendingDragRecapture = false;
                        } else {
                            return 0;
                        }
                    }
                }
                finishCatPointerInteraction(*app, hwnd, true, false);
            }
            return 0;

        case WM_RECOVER_DRAG_CAPTURE:
            if (app && hwnd == app->hwnd) {
                if (!app->pendingDragRecapture) return 0;
                app->pendingDragRecapture = false;
                if (!canKeepDragCapture(*app, hwnd)) {
                    finishCatPointerInteraction(*app, hwnd, true, false);
                    return 0;
                }
                HWND currentCapture = GetCapture();
                if (currentCapture == hwnd) return 0;
                if (currentCapture != nullptr) {
                    finishCatPointerInteraction(*app, hwnd, true, false);
                    return 0;
                }
                SetCapture(hwnd);
                if (GetCapture() != hwnd || !canKeepDragCapture(*app, hwnd)) {
                    finishCatPointerInteraction(*app, hwnd, true, true);
                    return 0;
                }
                applyDragCursorPosition(*app, hwnd);
            }
            return 0;

        case WM_TRAYICON:
            if (app && lParam == WM_LBUTTONDBLCLK) {
                if (!app->isVisible || app->hiddenByFullscreen) {
                    setPetVisible(*app, true);
                }
            } else if (app && (lParam == WM_RBUTTONUP || lParam == WM_LBUTTONUP || lParam == WM_CONTEXTMENU)) {
                POINT pt = {};
                GetCursorPos(&pt);
                showContextMenu(*app, pt);
            }
            return 0;

        case WM_HOTKEY:
            if (app && wParam == HOTKEY_CLICKTHROUGH_ID) {
                app->settings.fullClickThrough = !app->settings.fullClickThrough;
                app->settings.saveToRegistry();
                if (app->settings.fullClickThrough) {
                    showTrayBalloon(*app,
                        pickLang(app->settings.language, L"KuroCat \u5DF2\u5F00\u542F\u5B8C\u5168\u9F20\u6807\u7A7F\u900F", L"KuroCat full click-through is on", L"KuroCat: клики полностью проходят сквозь кота"),
                        pickLang(app->settings.language, L"\u518D\u6B21\u6309 Ctrl+Alt+Shift+P \u6216\u6309\u4F4F Alt \u53F3\u952E\u5C0F\u732B\u5373\u53EF\u53D6\u6D88", L"Press Ctrl+Alt+Shift+P again or hold Alt and right-click the cat to turn it off", L"Чтобы выключить, снова нажмите Ctrl+Alt+Shift+P или зажмите Alt и щёлкните ПКМ по коту"));
                } else {
                    showTrayBalloon(*app,
                        pickLang(app->settings.language, L"KuroCat \u5DF2\u53D6\u6D88\u5B8C\u5168\u9F20\u6807\u7A7F\u900F", L"KuroCat full click-through is off", L"KuroCat: пропуск кликов выключен"),
                        pickLang(app->settings.language, L"\u73B0\u5728\u53EF\u4EE5\u6B63\u5E38\u62D6\u52A8\u3001\u6478\u5934\u548C\u53F3\u952E\u6253\u5F00\u83DC\u5355\u4E86", L"You can drag, pet and right-click the cat as usual again", L"Кота снова можно перетаскивать, гладить и открывать меню правой кнопкой"));
                }
            }
            return 0;

        case WM_WAKE_EXISTING:
            if (app) {
                // Re-launching KuroCat.exe unlocks click-through, restores visibility & opens settings menu!
                if (app->settings.fullClickThrough) {
                    app->settings.fullClickThrough = false;
                    app->settings.saveToRegistry();
                }
                if (!app->isVisible || app->hiddenByFullscreen) {
                    setPetVisible(*app, true);
                }
                POINT pt = {};
                GetCursorPos(&pt);
                showContextMenu(*app, pt);
            }
            return 0;

        case WM_UPDATE_CHECK_DONE: {
            auto* res = reinterpret_cast<UpdateCheckResult*>(lParam);
            if (res) {
                if (app) {
                    if (res->manual) app->isManualUpdateCheck = false;
                    if (app->inContextMenu) {
                        if (app->pendingUpdateCheck && app->pendingUpdateCheck->manual && !res->manual) {
                            delete res;
                        } else {
                            delete app->pendingUpdateCheck;
                            app->pendingUpdateCheck = res;
                        }
                        return 0;
                    }
                    handleUpdateCheckResult(*app, *res);
                }
                delete res;
            }
            return 0;
        }

        case WM_UPDATE_DOWNLOAD_DONE: {
            // The download ended: the file replaces the program, or the window says why not.
            auto* res = reinterpret_cast<UpdateDownloadResult*>(lParam);
            if (res) {
                if (app && app->inContextMenu) {
                    // No window is changed under the open menu; it is seen to once the menu is closed.
                    delete app->pendingUpdateDownload;
                    app->pendingUpdateDownload = res;
                    return 0;
                }
                if (app) handleUpdateDownloadResult(*app, *res);
                delete res;
            }
            return 0;
        }

        case WM_ERASEBKGND:
            if (app && hwnd == app->hwnd) {
                if (app->settings.obsCaptureMode == 2 && (!app->memDC || !app->dibBits)) {
                    RECT rect = {};
                    GetClientRect(hwnd, &rect);
                    HBRUSH green = CreateSolidBrush(RGB(0, 255, 0));
                    FillRect((HDC)wParam, &rect, green);
                    DeleteObject(green);
                }
                return 1;
            }
            break;

        case WM_PAINT:
            if (app && hwnd == app->hwnd) {
                PAINTSTRUCT ps = {};
                HDC hdc = BeginPaint(hwnd, &ps);
                if (app->memDC && app->dibBits && app->bufW > 0 && app->bufH > 0) {
                    BitBlt(hdc, 0, 0, app->bufW, app->bufH, app->memDC, 0, 0, SRCCOPY);
                } else if (app->settings.obsCaptureMode == 2) {
                    RECT rect = {};
                    GetClientRect(hwnd, &rect);
                    HBRUSH green = CreateSolidBrush(RGB(0, 255, 0));
                    FillRect(hdc, &rect, green);
                    DeleteObject(green);
                }
                EndPaint(hwnd, &ps);
                return 0;
            }
            break;

        case WM_PRINT:
            // Let user32 paint the native frame and translate the HDC to the client
            // origin before it sends WM_PRINTCLIENT. Direct copying at (0,0) here
            // would shift the canvas into the caption in full-window captures.
            if (app && hwnd == app->hwnd && app->settings.obsCaptureMode == 2)
                return DefWindowProcW(hwnd, msg, wParam, lParam);
            [[fallthrough]];
        case WM_PRINTCLIENT:
            if (app && hwnd == app->hwnd) {
                HDC hdc = (HDC)wParam;
                if (hdc && app->memDC && app->bufW > 0 && app->bufH > 0) {
                    BitBlt(hdc, 0, 0, app->bufW, app->bufH, app->memDC, 0, 0, SRCCOPY);
                }
                return 0;
            }
            break;

        case WM_DROPFILES:
            // A .kurocat dropped onto the cat is imported and worn right away.
            if (app) importDroppedFiles(*app, (HDROP)wParam);
            else DragFinish((HDROP)wParam);
            return 0;

        case WM_CLOSE:
            if (app && hwnd == app->menuOwnerHwnd) return 0;
            if (app && hwnd == app->hwnd && app->settings.obsCaptureMode == 2) {
                app->settings.obsCaptureMode = 0;
                applyOBSMode(*app);
                refreshSettingsWindow(*app);
                return 0;
            }
            break;

        case WM_DESTROY:
            if (app && app->isRecreatingHwnd) return 0;
            if (hwnd == (app ? app->hwnd : nullptr)) {
                KillTimer(hwnd, TIMER_RENDER);
                KillTimer(hwnd, TIMER_STATS_SAVE);
                if (app) {
                    saveStats(*app);
                    if (app->sessionNotifyRegistered) {
                        WTSUnRegisterSessionNotification(hwnd);
                        app->sessionNotifyRegistered = false;
                    }
                    if (app->foregroundHook) {
                        UnhookWinEvent(app->foregroundHook);
                        app->foregroundHook = nullptr;
                    }
                    // Delete tray icon while menuOwnerHwnd (nid.hWnd) is still a valid window!
                    Shell_NotifyIconW(NIM_DELETE, &app->nid);
                    app->nid.hWnd = nullptr;
                    if (app->trayIcon) { DestroyIcon(app->trayIcon); app->trayIcon = nullptr; }
                    if (app->menuOwnerHwnd) {
                        UnregisterHotKey(app->menuOwnerHwnd, HOTKEY_CLICKTHROUGH_ID);
                        RemovePropW(app->menuOwnerHwnd, VERSION_PROP);
                        DestroyWindow(app->menuOwnerHwnd);
                        app->menuOwnerHwnd = nullptr;
                    }
                    if (app->dressingRoom) DestroyWindow(app->dressingRoom);
                    if (app->updateWnd && IsWindow(app->updateWnd)) {
                        app->replacingUpdateWnd = true;
                        DestroyWindow(app->updateWnd);
                        app->replacingUpdateWnd = false;
                    }
                    delete app->pendingUpdateCheck;
                    app->pendingUpdateCheck = nullptr;
                    delete app->pendingUpdateDownload;
                    app->pendingUpdateDownload = nullptr;
                    if (app->updateCancelEvent) { CloseHandle(app->updateCancelEvent); app->updateCancelEvent = nullptr; }
                    app->destroyBuffer();
                }
                PostQuitMessage(0);
            }
            return 0;
    }
    if (g_msgTaskbarCreated != 0 && msg == g_msgTaskbarCreated && app && hwnd == app->menuOwnerHwnd) {
        registerTrayIcon(*app);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void CALLBACK onForegroundChanged(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    // A game just came to the front: many make themselves topmost right after showing, so
    // re-assert our own topmost state shortly afterwards instead of staying buried ("vanished").
    if (g_app && !g_app->inContextMenu) g_app->pendingTopmostTime = nowSeconds() + 0.4;
}

/// Asks the already-running KuroCat to exit and waits for it. Builds <= 1.3.2 do not know
/// WM_REQUEST_QUIT, but they shut down cleanly when their overlay window receives WM_CLOSE.
bool shutDownRunningInstance(HWND owner, DWORD timeoutMs) {
    DWORD pid = 0;
    if (owner) GetWindowThreadProcessId(owner, &pid);
    HANDLE hProc = pid ? OpenProcess(SYNCHRONIZE, FALSE, pid) : nullptr;
    if (owner) PostMessageW(owner, WM_REQUEST_QUIT, 0, 0);
    if (HWND overlay = FindWindowW(OVERLAY_CLASS, nullptr)) PostMessageW(overlay, WM_CLOSE, 0, 0);
    bool gone = false;
    if (hProc) {
        gone = (WaitForSingleObject(hProc, timeoutMs) == WAIT_OBJECT_0);
        CloseHandle(hProc);
    } else {
        for (DWORD waited = 0; waited <= timeoutMs; waited += 100) {
            if (!FindWindowW(TRAY_OWNER_CLASS, nullptr) && !FindWindowW(OVERLAY_CLASS, nullptr)) { gone = true; break; }
            Sleep(100);
        }
    }
    return gone;
}

// Wide keys (space, enter, shift, backspace, caps lock) get the deeper stabilised sound.
static bool isWideKeySound(PhysicalKey k) {
    switch (k) {
    case PhysicalKey::Space: case PhysicalKey::Enter: case PhysicalKey::Backspace:
    case PhysicalKey::LeftShift: case PhysicalKey::RightShift: case PhysicalKey::CapsLock:
        return true;
    default:
        return false;
    }
}

std::wstring layoutKeyBadge(PhysicalKey key, UINT scanCode) {
    const auto fallback = keyBadgeLabel(key);
    if (fallback.size() != 1 || fallback.front() > 0x7f) return {};
    // Windows 10 1607 introduced ToUnicodeEx's no-state-change flag.
    static const bool canTranslateWithoutChangingState = [] {
        using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
        const auto getVersion = reinterpret_cast<RtlGetVersionFn>(
            GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"));
        OSVERSIONINFOW version = {};
        version.dwOSVersionInfoSize = sizeof(version);
        return getVersion && getVersion(&version) == 0 &&
            (version.dwMajorVersion > 10 || (version.dwMajorVersion == 10 && version.dwBuildNumber >= 14393));
    }();
    if (!canTranslateWithoutChangingState) return {};

    if (scanCode == 0) {
        for (UINT candidate = 1; candidate < 0x36; ++candidate) {
            if (mapRawInputKey(static_cast<USHORT>(candidate), 0, 0) == key) {
                scanCode = candidate;
                break;
            }
        }
    }
    // The keypad's digits and operations have their own fixed key labels.
    if (scanCode == 0 || scanCode >= 0x47) return {};
    const HWND foreground = GetForegroundWindow();
    const DWORD thread = foreground ? GetWindowThreadProcessId(foreground, nullptr) : 0;
    const HKL layout = GetKeyboardLayout(thread);
    UINT vk = MapVirtualKeyExW(scanCode, MAPVK_VSC_TO_VK_EX, layout);
    const UINT mappedVk = static_cast<UINT>(InputEngine::physicalKeyToVk(key));
    if (mappedVk != 0 && vk != mappedVk) {
        vk = mappedVk;
        UINT mappedScan = MapVirtualKeyExW(mappedVk, MAPVK_VK_TO_VSC, layout);
        if (mappedScan != 0) scanCode = mappedScan;
    }
    if (!vk) return {};
    BYTE keys[256] = {};
    WCHAR chars[8] = {};
    const int length = ToUnicodeEx(vk, scanCode, keys, chars, ARRAYSIZE(chars), 4, layout);
    if (length == 0 || chars[0] <= L' ' || chars[0] == 0x7f) return {};
    const int count = length < 0 ? 1 : length;
    CharUpperBuffW(chars, count);
    return std::wstring(chars, count);
}

} // namespace

static LONG WINAPI kuroCrashFilter(EXCEPTION_POINTERS* ep) {
    wchar_t localAppData[MAX_PATH] = {};
    DWORD envLen = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
    if (envLen > 0 && envLen < MAX_PATH - 32) {
        wchar_t dir[MAX_PATH] = {};
        std::swprintf(dir, MAX_PATH, L"%ls\\KuroCat", localAppData);
        CreateDirectoryW(dir, nullptr);
        wchar_t path[MAX_PATH] = {};
        std::swprintf(path, MAX_PATH, L"%ls\\KuroCat\\crash.log", localAppData);
        HANDLE h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD code = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionCode : 0;
            void* addr = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionAddress : nullptr;
            uintptr_t addrVal = reinterpret_cast<uintptr_t>(addr);
            uintptr_t rva = 0;
            char modUtf8[128] = "<unknown>";
            HMODULE mod = nullptr;
            if (addr && GetModuleHandleExW(
                    GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                    reinterpret_cast<LPCWSTR>(addr), &mod) && mod) {
                rva = addrVal - reinterpret_cast<uintptr_t>(mod);
                wchar_t modPath[MAX_PATH] = {};
                DWORD modLen = GetModuleFileNameW(mod, modPath, MAX_PATH);
                if (modLen > 0 && modLen < MAX_PATH) {
                    const wchar_t* base = modPath;
                    for (const wchar_t* p = modPath; *p; ++p) {
                        if (*p == L'\\' || *p == L'/') base = p + 1;
                    }
                    int n = WideCharToMultiByte(CP_UTF8, 0, base, -1, modUtf8, (int)sizeof(modUtf8), nullptr, nullptr);
                    if (n <= 0) lstrcpynA(modUtf8, "<unknown>", (int)sizeof(modUtf8));
                }
            }
            SYSTEMTIME st = {};
            GetLocalTime(&st);
            char line[384] = {};
            int len = std::snprintf(
                line, sizeof(line),
                "%04u-%02u-%02u %02u:%02u:%02u.%03u v1.8.9 code=0x%08lX addr=0x%016llX mod=%s rva=0x%llX\r\n",
                st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                static_cast<unsigned long>(code), static_cast<unsigned long long>(addrVal),
                modUtf8, static_cast<unsigned long long>(rva));
            if (len > 0) {
                DWORD written = 0;
                WriteFile(h, line, static_cast<DWORD>(std::min<size_t>((size_t)len, sizeof(line) - 1)), &written, nullptr);
            }
            CloseHandle(h);
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    SetUnhandledExceptionFilter(kuroCrashFilter);
    // A copy started only to apply an update does that and ends; a run that follows an update
    // cleans up after the copy that applied it.
    if (handleNativeSelfUpdateIfRequested()) return 0;
    { // skins carrying a newer minAppVersion are refused with an upgrade hint
        std::wstring v = APP_VERSION;
        SkinSpec::appVersion.assign(v.begin(), v.end());
    }
    // Enable best available DPI awareness (Per-Monitor V2 on Win10/11, Per-Monitor on Win8.1, System DPI on Win7)
    enableBestDpiAwareness();

    const int myVersion = versionToNumber(APP_VERSION);
    const bool forceTakeover = commandLineHasFlag(L"--takeover");   // admin relaunch
    const bool noElevate = commandLineHasFlag(L"--no-elevate");
    const wchar_t* kMutexName = L"Local\\KuroCatDesktopPetSingleInstance";

    // Single-instance guard. Re-launching the SAME version wakes the existing cat (cancels full
    // click-through and pops the menu so users never get stuck). Launching a NEWER version (e.g. a
    // freshly downloaded exe while the old one still sits in the tray or autostarts from another
    // folder) now replaces the old process instead of silently waking it — previously the old
    // version kept running and kept reporting "new version available".
    HANDLE hMutex = CreateMutexW(nullptr, FALSE, kMutexName);
    DWORD mutexErr = GetLastError();
    bool alreadyRunning = (hMutex && mutexErr == ERROR_ALREADY_EXISTS) || (!hMutex && mutexErr == ERROR_ACCESS_DENIED);
    if (alreadyRunning) {
        HWND owner = FindWindowW(TRAY_OWNER_CLASS, nullptr);
        if (!owner && forceTakeover) {
            // The instance we replace is already shutting down; give it a moment to disappear.
            for (int i = 0; i < 50 && FindWindowW(OVERLAY_CLASS, nullptr); ++i) Sleep(100);
        } else if (!owner) {
            if (hMutex) CloseHandle(hMutex);
            return 0;
        }
        if (owner) {
            int runningVersion = (int)(INT_PTR)GetPropW(owner, VERSION_PROP);
            bool replace = forceTakeover || runningVersion < myVersion;
            if (!replace || !shutDownRunningInstance(owner, 6000)) {
                PostMessageW(owner, WM_WAKE_EXISTING, 0, 0);
                if (hMutex) CloseHandle(hMutex);
                return 0;
            }
        }
        if (!hMutex) hMutex = CreateMutexW(nullptr, FALSE, kMutexName);
    }

    AppState app;
    g_app = &app;
    app.settings.loadFromRegistry();
    app.keySound.configure(app.settings.keySoundProfile, app.settings.keySoundVolume);
    app.keySound.configurePurr(app.settings.purrMode, app.settings.purrVolume);
    app.keySound.setMuted(app.settings.muteAllSounds);
    SkinLibrary::customDir() = utf8ToWide(app.settings.customSkinsDir);
    KeyboardLayout::levelKeyboard() = app.settings.levelKeyboard;
    CatSettings::loadStatsFromRegistry(app.statsDay, app.input.totalKeystrokesToday, app.physics.totalPetSessions);
    app.lastSavedPetSessions = app.physics.totalPetSessions;
    loadStats(app);
    app.statsView.onReset = [&] { saveStats(app); }; // "Reset statistics" also clears the file at once
    app.skins.reload();
    app.kbLibrary.reload();
    app.plugins.reload();
    app.physics.skinSwap.seed(activeSkin(app), static_cast<int>(app.settings.eyeTheme), app.settings.overrideSkinIris);
    app.pluginRuntime.syncWithLibrary(app.plugins);
    app.isElevated = isCurrentProcessElevated();

    // Manual launches can hand over to an elevated copy. If the user declines, carry on
    // non-elevated. The login startup command supplies --no-elevate.
    if (app.settings.runAsAdmin && !app.isElevated && !noElevate) {
        if (hMutex) { CloseHandle(hMutex); hMutex = nullptr; }
        if (relaunchSelfElevated(L"--takeover --no-elevate")) {
            CatSettings::saveStatsToRegistry(app.statsDay, app.input.totalKeystrokesToday, app.physics.totalPetSessions);
            g_app = nullptr;
            return 0;
        }
        hMutex = CreateMutexW(nullptr, FALSE, kMutexName);
    }

    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    HRESULT comHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    app.passwordFocus.start();

    Gdiplus::GdiplusStartupInput gdipInput;
    ULONG_PTR gdipToken = 0;
    Gdiplus::GdiplusStartup(&gdipToken, &gdipInput, nullptr);

    // Refresh auto-start exe path if user enabled auto-start and moved KuroCat.exe
    if (isAutoStartEnabled()) {
        setAutoStartEnabled(true);
    }

    app.input.suppressStats = [&] { return app.passwordFocus.isPassword(); };
    // The Statistics window keeps the numbers only (never which keys, never any text) and, like the
    // tray counter, skips everything typed while a password field has the focus.
    app.input.onCountedKey = [&](PhysicalKey k) { app.stats.addKey(keyMakesCharacter(k), statsNow()); };
    app.input.onWheel = [&](int notches) { app.stats.addWheel(notches, statsNow()); };
    app.input.onMouseTravel = [&](float px) { app.stats.addTravel(px, statsNow()); };
    app.input.onKeyDown = [&](PhysicalKey k, UINT scanCode) {
        if (app.passwordFocus.isPassword()) return;
        std::string today = CatSettings::todayDateString();
        if (today != app.statsDay) {
            app.statsDay = today;
            app.input.totalKeystrokesToday = 1;
            CatSettings::saveStatsToRegistry(app.statsDay, app.input.totalKeystrokesToday, app.physics.totalPetSessions);
        } else if (app.input.totalKeystrokesToday % 10 == 0) {
            CatSettings::saveStatsToRegistry(app.statsDay, app.input.totalKeystrokesToday, app.physics.totalPetSessions);
        }
        if (app.passwordFocus.isPassword()) return;
        auto label = app.settings.showKeyBadges ? layoutKeyBadge(k, scanCode) : std::wstring{};
        app.physics.triggerKeyDown(k, app.settings, activeSkin(app).typingStyle == SkinTypingStyle::Douni,
                                   &app.input.activeKeys, label);
        if (app.pluginRuntime.hasActivePlugins()) {
            app.pluginRuntime.onTypingBeat(nowSeconds(), prefersViewerLeftPaw(k), false);
        }
        app.keySound.keyDown(isWideKeySound(k));
    };
    app.input.onKeyUp = [&](PhysicalKey k) {
        if (!app.passwordFocus.isPassword()) app.keySound.keyUp(isWideKeySound(k));
    };
    app.input.onMouseClick = [&](int btn, bool down) {
        if (down) app.stats.addClick(btn, statsNow());
        if (down && app.settings.isEditMode && !app.isDragging && !app.isRotating && app.activeResizeCorner < 0) {
            RECT frame = catCanvasRect(app.hwnd);
            POINT cursor = {};
            if (GetCursorPos(&cursor)) {
                const float width = static_cast<float>(frame.right - frame.left);
                const float height = static_cast<float>(frame.bottom - frame.top);
                const bool onOverlay = WindowFromPoint(cursor) == app.hwnd;
                // WM_LBUTTONDOWN handles the edit overlay's own border and drag controls.
                const bool inside = onOverlay && (btn == 0 || (width > 0 && height > 0 &&
                    CatRenderer::hitTestEditOverlay({
                        (cursor.x - frame.left) / width * CatPhysics::CanvasWidth,
                        (cursor.y - frame.top) / height * CatPhysics::CanvasHeight
                    }) >= 0));
                if (!inside) {
                    app.settings.isEditMode = false;
                    app.forceRedraw = true;
                }
            }
        }
        app.physics.triggerMouseClick(btn, down, app.settings, activeSkin(app).renderStyle == SkinRenderStyle::Douni || activeSkin(app).renderStyle == SkinRenderStyle::Beagle);
    };

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = OVERLAY_CLASS;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);

    // Dedicated hidden tray/menu owner window (NO WS_EX_NOACTIVATE / WS_EX_TRANSPARENT)
    WNDCLASSEXW trayWc = {};
    trayWc.cbSize = sizeof(trayWc);
    trayWc.lpfnWndProc = wndProc;
    trayWc.hInstance = hInst;
    trayWc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    trayWc.lpszClassName = TRAY_OWNER_CLASS;
    RegisterClassExW(&trayWc);

    app.menuOwnerHwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_LAYERED,
        trayWc.lpszClassName,
        L"KuroCatTray",
        WS_POPUP,
        0, 0, 1, 1,
        nullptr, nullptr, hInst, nullptr
    );
    if (app.menuOwnerHwnd) {
        SetLayeredWindowAttributes(app.menuOwnerHwnd, 0, 0, LWA_ALPHA);
        SetPropW(app.menuOwnerHwnd, VERSION_PROP, (HANDLE)(INT_PTR)myVersion);
        // When elevated, UIPI would drop messages from the (non-elevated) taskbar and from a
        // re-launched KuroCat. Explicitly allow the few messages we rely on.
        const UINT allowed[] = { WM_TRAYICON, WM_WAKE_EXISTING, WM_REQUEST_QUIT };
        for (UINT m : allowed) ChangeWindowMessageFilterEx(app.menuOwnerHwnd, m, MSGFLT_ALLOW, nullptr);
        if (g_msgTaskbarCreated) ChangeWindowMessageFilterEx(app.menuOwnerHwnd, g_msgTaskbarCreated, MSGFLT_ALLOW, nullptr);
    }

    int initW = (int)std::round(CatPhysics::CanvasWidth * app.settings.scale);
    int initH = (int)std::round(CatPhysics::CanvasHeight * app.settings.scale);
    int initX = 0, initY = 0;
    if (app.settings.posX != -99999 && app.settings.posY != -99999) {
        initX = app.settings.posX; initY = app.settings.posY;
    } else {
        computeDefaultOrigin(initW, initH, initX, initY);
    }

    app.hwnd = createCatWindow(app, initX, initY);
    if (!app.hwnd) {
        if (app.menuOwnerHwnd) DestroyWindow(app.menuOwnerHwnd);
        Gdiplus::GdiplusShutdown(gdipToken);
        if (hMutex) CloseHandle(hMutex);
        return 1;
    }

    applyWindowScaleAndPosition(app, false);
    DragAcceptFiles(app.hwnd, TRUE);   // drop a .kurocat onto the cat to wear it
    allowDropsWhenElevated(app.hwnd);
    app.input.registerRawInput(app.hwnd);
    app.gamepadInput.start(app.hwnd);
    app.input.installKeyboardHook(app.hwnd);
    if (app.settings.obsCaptureMode == 1 && app.settings.obsHideDesktop) {
        applyOBSMode(app);
    }
    registerTrayIcon(app);

    // Win+L / fast-user-switch notifications (see recoverAfterSystemEvent)
    app.sessionNotifyRegistered = WTSRegisterSessionNotification(app.hwnd, NOTIFY_FOR_THIS_SESSION) != FALSE;
    // Foreground changes (games launching) -> re-assert topmost
    app.foregroundHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                         onForegroundChanged, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);

    // Global shortcut Ctrl+Alt+Shift+P to toggle full click-through anytime!
    if (app.menuOwnerHwnd) {
        RegisterHotKey(app.menuOwnerHwnd, HOTKEY_CLICKTHROUGH_ID, MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_NOREPEAT, 'P');
        // The look for a newer release comes once the «Что нового» window of a new version has had
        // its turn, so that the two never appear together.
        if (app.settings.checkUpdates) startAsyncUpdateCheck(app.menuOwnerHwnd, false, 6000, updateProxyForRequest(app));
    }

    app.lastTickTime = nowSeconds();
    tickAndRender(app);
    ShowWindow(app.hwnd, app.settings.obsCaptureMode == 2 ? SW_SHOW : SW_SHOWNOACTIVATE);
    app.nextFrameTime = nowSeconds() + FRAME_INTERVAL;
    SetTimer(app.hwnd, TIMER_RENDER, 16, nullptr);
    SetTimer(app.hwnd, TIMER_STATS_SAVE, 20000, nullptr);
    {
        std::string curVerUtf8;
        for (wchar_t ch : std::wstring(APP_VERSION)) curVerUtf8.push_back((char)ch);
        if (app.settings.lastSeenChangelogVersion != curVerUtf8) {
            app.changelogPending = true;
            SetTimer(app.hwnd, TIMER_CHANGELOG, 1200, nullptr);
        }
    }

    app.audioPollingEnabled.store(app.settings.autoHeadphonesOnMusic, std::memory_order_relaxed);
    app.audioThread = std::thread([&app]() {
        HRESULT hrCom = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        double sustainedSince = 0.0;
        double lastPlayingSeen = 0.0;
        while (!app.audioThreadStop.load(std::memory_order_relaxed)) {
            if (app.audioPollingEnabled.load(std::memory_order_relaxed)) {
                double t = nowSeconds();
                if (isMediaAudiblyPlaying()) {
                    if (sustainedSince == 0.0) sustainedSince = t;
                    lastPlayingSeen = t;
                    if ((t - sustainedSince) >= 0.8) {
                        app.audioSustainedPlaying.store(true, std::memory_order_relaxed);
                    }
                } else {
                    bool wasPlaying = app.audioSustainedPlaying.load(std::memory_order_relaxed);
                    if (wasPlaying && (t - lastPlayingSeen) < 1.8) {
                        // Brief pause/silence tolerance (< 1.8s) so headphones don't flicker between tracks or speech pauses.
                    } else {
                        sustainedSince = 0.0;
                        app.audioSustainedPlaying.store(false, std::memory_order_relaxed);
                    }
                }
            } else {
                sustainedSince = 0.0;
                lastPlayingSeen = 0.0;
                app.audioSustainedPlaying.store(false, std::memory_order_relaxed);
            }
            std::unique_lock<std::mutex> lk(app.audioThreadMu);
            app.audioThreadCv.wait_for(lk, std::chrono::milliseconds(800), [&app]() {
                return app.audioThreadStop.load(std::memory_order_relaxed);
            });
        }
        smtcShutdown();  // COM objects must go before CoUninitialize, not at static destruction
        if (SUCCEEDED(hrCom)) CoUninitialize();
    });

    // Frame loop. WM_TIMER is only generated when the queue is empty, so a 1000-8000 Hz gaming mouse
    // (one WM_INPUT per report) could starve it and freeze the cat. Here frames are driven by time:
    // drain messages for at most ~10 ms, then render if a frame is due. WM_TIMER still calls
    // renderIfDue() so the cat keeps animating inside menus / message boxes (their own modal loops).
    MSG msg = {};
    int exitCode = 0;
    bool running = true;
    while (running) {
        double now = nowSeconds();
        double waitSec = std::clamp(app.nextFrameTime - now, 0.0, 0.25);
        if (waitSec > 0.0) {
            MsgWaitForMultipleObjectsEx(0, nullptr, (DWORD)(waitSec * 1000.0), QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        }
        double drainUntil = nowSeconds() + 0.010;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                running = false;
                exitCode = (int)msg.wParam;
                break;
            }
            if (app.gamepadPrompt && msg.hwnd &&
                (msg.hwnd == app.gamepadPrompt || IsChild(app.gamepadPrompt,msg.hwnd))) {
                if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
                    SendMessageW(app.gamepadPrompt,WM_COMMAND,PadLater,0);
                    continue;
                }
                if (IsDialogMessageW(app.gamepadPrompt,&msg)) continue;
            }
            if (app.updateWnd && IsWindow(app.updateWnd) && msg.hwnd &&
                (msg.hwnd == app.updateWnd || IsChild(app.updateWnd, msg.hwnd)) &&
                IsDialogMessageW(app.updateWnd, &msg)) {
                if (nowSeconds() > drainUntil) break;
                continue;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (nowSeconds() > drainUntil) break;
        }
        if (!running) break;
        renderIfDue(app);
        if (!app.isDragging || app.settings.obsCaptureMode == 2) {
            flushPendingDragMove(app);
        }
        if (!app.isDragging) {
            housekeeping(app);
        }
    }

    setHighResTimer(app, false);
    app.audioThreadStop.store(true, std::memory_order_relaxed);
    app.audioThreadCv.notify_all();
    if (app.audioThread.joinable()) app.audioThread.join();

    CatSettings::saveStatsToRegistry(app.statsDay, app.input.totalKeystrokesToday, app.physics.totalPetSessions);
    g_app = nullptr;
    CatRenderer::cleanupGdiplusCaches();
    Gdiplus::GdiplusShutdown(gdipToken);
    if (SUCCEEDED(comHr)) CoUninitialize();
    if (hMutex) CloseHandle(hMutex);
    return exitCode;
}
