// DepthTether.cpp : Definiert den Einstiegspunkt für die Anwendung.
// 
// Source code created with the help of ChatGPT. It was a great help for me.
//

#include "framework.h"
#include "DepthTether.h"
#include <string>
#include <memory>
#include <vector>
#include <unordered_map>
#include <locale>
#include <codecvt>
#include <shellapi.h>
#include "helpers.h"
#include "Rokid.h"
#include "ViewportTracking.h"
#include "SpatialCalibration.h"
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <cwctype>
#include <iterator>
#include <regex>
#include "easylogging++.h"
#include <vector>
#include <valarray>

INITIALIZE_EASYLOGGINGPP

#define MAX_LOADSTRING 100

#define WM_MYMESSAGE (WM_USER + 100)

constexpr UINT ID_TRAY_EXIT = 1;
constexpr UINT ID_TRAY_ABOUT = 2;
constexpr UINT ID_TRAY_SETTINGS = 3;
constexpr UINT ID_TRAY_RECENTER = 4;
constexpr UINT ID_TRAY_CALIBRATE = 5;
constexpr UINT ID_TRAY_CLEAR_CALIBRATION = 6;
constexpr UINT ID_TRAY_MODE_AUTO = 10;
constexpr UINT ID_TRAY_MODE_2D = 11;
constexpr UINT ID_TRAY_MODE_HALF_SBS = 12;
constexpr UINT ID_TRAY_MODE_FULL_SBS = 13;
constexpr UINT ID_TRAY_ROOM_WORLD = 20;
constexpr UINT ID_TRAY_ROOM_FIT = 21;
constexpr UINT ID_TRAY_SOURCE_ALL = 30;     // 31.. = individual displays
constexpr UINT ID_TRAY_SOURCE_LAST = 59;
constexpr UINT_PTR REINIT_TIMER_ID = 42;
constexpr int ID_HOTKEY_RECENTER = 1;
constexpr int ID_HOTKEY_CALIBRATE = 2;
// Registered only while the calibration overlay is shown.
constexpr int ID_HOTKEY_CAL_SPACE = 3;
constexpr int ID_HOTKEY_CAL_ENTER = 4;
constexpr int ID_HOTKEY_CAL_ESCAPE = 5;

constexpr int IDC_HORIZONTAL_SENSITIVITY = 2001;
constexpr int IDC_VERTICAL_SENSITIVITY = 2002;
constexpr int IDC_SMOOTHING = 2003;
constexpr int IDC_DEAD_ZONE = 2004;
constexpr int IDC_LOCK_VERTICAL = 2005;
constexpr int IDC_APPLY_TRACKING = 2006;
constexpr int IDC_RECENTER_TRACKING = 2007;
constexpr int IDC_INVERT_HORIZONTAL = 2008;
constexpr int IDC_CALIBRATE_ROOM = 2009;

constexpr wchar_t TRACKING_SETTINGS_WINDOW_CLASS[] = L"DepthTetherTrackingSettings";

//! Helper define to make code more readable.
#define U_1_000_000_000 (1000 * 1000 * 1000)

static inline uint64_t
get_ns(void) noexcept
{
    LARGE_INTEGER qpc;
    QueryPerformanceCounter(&qpc);

    static int64_t qpc_frequency = 0;
    if (qpc_frequency == 0) {
        LARGE_INTEGER freq;
        QueryPerformanceFrequency(&freq);
        qpc_frequency = freq.QuadPart;
    }

    return static_cast<uint64_t>(
        (static_cast<long double>(qpc.QuadPart) * U_1_000_000_000) /
        static_cast<long double>(qpc_frequency));
}



// Globale Variablen:
HINSTANCE hInst;                                // Aktuelle Instanz
WCHAR szTitle[MAX_LOADSTRING];                  // Titelleistentext
WCHAR szWindowClass[MAX_LOADSTRING];            // Der Klassenname des Hauptfensters.
Rokid rokid_device;  // Pointer to Rokid Max
UINT_PTR timerId = 0;                           // timer to copy part of screen to Rokid Max
uint64_t lastViewportUpdateTimestamp = 0;
UINT timerInterval = 16;                        // set to the glasses' refresh period at init
RECT virtualScreenRectWithoutRokidMax;          // values of the virtual screen without the X axis from Rokid Max
//HWND hWnd = NULL;                               // main window
bool running = false;
RECT sourceRect = { 500, 500, 2420, 1580 };
HDC hdcScreen = NULL;
HWND mainWindow = NULL;
ViewportTrackingState viewportTracking;
// Output modes requested by the glasses over DisplayPort:
//   2D        1920x1080, one image for both eyes
//   Half SBS  1920x1080, left/right halves (960 px each) stretched per eye
//   Full SBS  3840x1080, one 1920x1080 image per eye
// 2D and half SBS have the same resolution, so half SBS must be chosen by
// the user (tray menu or [device] sbs=half). The same viewport goes to both
// eyes, so the desktop always appears as a flat screen.
enum class DisplayModeSetting { Auto, Mono, HalfSbs, FullSbs };
enum class OutputMode { Mono, HalfSbs, FullSbs };
DisplayModeSetting displayModeSetting = DisplayModeSetting::Auto;
OutputMode outputMode = OutputMode::Mono;
DWORD rokidDisplayWidth = 0;
DWORD rokidDisplayHeight = 0;

// Off-screen image of one eye; presented to the window per output mode.
HDC eyeDc = NULL;
HBITMAP eyeBitmap = NULL;
HGDIOBJ eyeOldBitmap = NULL;
SIZE eyeBitmapSize = { 0, 0 };

// Room calibration.
SpatialCalibration spatialCalibration;
enum class CalibrationStep { None, Left, Right, ScaleA, ScaleB, Result };
CalibrationStep calibrationStep = CalibrationStep::None;
double calibrationYawScaleA = 0.0;

// Display(s) the viewport moves over. Empty = all displays except the
// glasses; otherwise the monitor device path of one display.
std::wstring sourceDisplaySetting;
struct DisplayInfo
{
    std::wstring friendlyName;
    std::wstring devicePath;
    std::wstring gdiName;
    RECT rect{};
    bool isRokid = false;
};
std::vector<DisplayInfo> sourceMenuDisplays;   // as listed in the tray menu
int reinitAttempts = 0;
std::wstring calibrationHint;        // shown when a capture was rejected
// Head-motion prediction for room mode, hides capture/display latency.
double predictionSeconds = 0.030;

static bool CalibrationCapturing() noexcept
{
    return calibrationStep == CalibrationStep::Left || calibrationStep == CalibrationStep::Right ||
        calibrationStep == CalibrationStep::ScaleA || calibrationStep == CalibrationStep::ScaleB;
}

// Horizontal distance of the scale marker from the centre, in eye pixels.
static LONG ScaleMarkerOffset(LONG eyeWidth) noexcept
{
    return static_cast<LONG>(std::lround(eyeWidth * 0.35));
}
double calibrationYawLeft = 0.0;
double calibrationPitchLeft = 0.0;
ULONGLONG calibrationResultUntil = 0;
std::wstring calibrationResultText;
std::wstring calibrateHotkeyLabel;   // empty if no hotkey could be registered

// Width of the desktop region shown per eye for a given window width.
static LONG EyeSourceWidth(LONG clientWidth) noexcept
{
    return outputMode == OutputMode::FullSbs ? clientWidth / 2 : clientWidth;
}

static OutputMode ResolveOutputMode() noexcept
{
    switch (displayModeSetting) {
    case DisplayModeSetting::Mono: return OutputMode::Mono;
    case DisplayModeSetting::HalfSbs: return OutputMode::HalfSbs;
    case DisplayModeSetting::FullSbs: return OutputMode::FullSbs;
    case DisplayModeSetting::Auto:
    default:
        // 3840x1080 (32:9) can only be full SBS. 1920x1080 is 2D or half
        // SBS, which look identical over DisplayPort, so assume 2D.
        return (rokidDisplayHeight > 0 && rokidDisplayWidth >= rokidDisplayHeight * 3)
            ? OutputMode::FullSbs : OutputMode::Mono;
    }
}

static const char* OutputModeName(OutputMode mode) noexcept
{
    switch (mode) {
    case OutputMode::HalfSbs: return "half SBS";
    case OutputMode::FullSbs: return "full SBS";
    case OutputMode::Mono:
    default: return "2D";
    }
}
std::wstring trackingIniPath;
HWND trackingSettingsWindow = NULL;

// Declare global variables
NOTIFYICONDATA nid;

// Vorwärtsdeklarationen der in diesem Codemodul enthaltenen Funktionen:
ATOM                MyRegisterClass(HINSTANCE hInstance) noexcept;
BOOL                InitInstance(HINSTANCE, int, HWND& hWnd);
BOOL                DeInitInstance();
LRESULT CALLBACK    WndProc(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK    About(HWND, UINT, WPARAM, LPARAM) noexcept;
LRESULT CALLBACK    TrackingSettingsWndProc(HWND, UINT, WPARAM, LPARAM);
bool                InitializeRokidWindow(HWND hWnd);
void                AddTaskbarIcon(HWND hWnd) noexcept;
void                RemoveTaskbarIcon() noexcept;
void                ShowTrackingSettingsWindow(HWND owner);
void                RecenterViewport() noexcept;
void                StartCalibration() noexcept;
void                ConfirmCalibrationStep() noexcept;
void                CancelCalibration() noexcept;
void                AbortCalibration() noexcept;
void                ClearCalibration() noexcept;
void                SetDisplayModeSetting(HWND hWnd, DisplayModeSetting setting) noexcept;
void                SetSourceDisplay(HWND hWnd, const std::wstring& devicePath) noexcept;
std::vector<DisplayInfo> EnumerateDisplays();

std::wstring GetTrackingIniPath()
{
    wchar_t module_path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(NULL, module_path, MAX_PATH);
    std::wstring path(module_path, length);
    const size_t separator = path.find_last_of(L"\\/");
    if (separator != std::wstring::npos) {
        path.resize(separator + 1);
    }
    else {
        path.clear();
    }
    const std::wstring folder = path;
    path += L"depthtether.ini";

    // One-time migration: keep the settings and room calibration saved by
    // Vardian (or by earlier builds of this project) next to the exe.
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        const std::wstring legacy = folder + L"vardian.ini";
        if (GetFileAttributesW(legacy.c_str()) != INVALID_FILE_ATTRIBUTES) {
            CopyFileW(legacy.c_str(), path.c_str(), TRUE);
        }
    }
    return path;
}

int APIENTRY wWinMain(_In_ HINSTANCE hInstance,
                     _In_opt_ HINSTANCE hPrevInstance,
                     _In_ LPWSTR    lpCmdLine,
                     _In_ int       nCmdShow)
{
    UNREFERENCED_PARAMETER(hPrevInstance);
    UNREFERENCED_PARAMETER(lpCmdLine);

    wchar_t my_filename[MAX_PATH]; 
    GetModuleFileName(NULL, my_filename, MAX_PATH);

    std::wstring my_filename_str(my_filename);
    my_filename_str += L".err.log";

    el::Configurations defaultConf;
    defaultConf.setToDefault();
    // Values are always std::string
    defaultConf.set(el::Level::Global,
        el::ConfigurationType::Format, "%datetime %fbase %func %level >> %msg");
    defaultConf.set(el::Level::Global, el::ConfigurationType::ToFile, "true");
    defaultConf.set(el::Level::Global, el::ConfigurationType::ToStandardOutput, "true");
    defaultConf.set(el::Level::Global, el::ConfigurationType::Filename, ws2s(my_filename_str) );
    defaultConf.set(el::Level::Global, el::ConfigurationType::MaxLogFileSize, "2097152");

    // default logger uses default configurations
    el::Loggers::reconfigureLogger("default", defaultConf);


    // TODO: Hier Code einfügen.
    LOG(INFO) << "Start DepthTether";

    trackingIniPath = GetTrackingIniPath();
    viewportTracking.set_settings(load_viewport_tracking_settings(trackingIniPath));
    {
        // [device] fusion=true|false  -> 3DoF fusion or raw gyro integration
        // [device] sbs=auto|on|off    -> side-by-side (3D mode) output
        wchar_t fusion_text[16]{};
        GetPrivateProfileStringW(L"device", L"fusion", L"true", fusion_text, 16, trackingIniPath.c_str());
        const std::wstring fusion_value(fusion_text);
        const bool fusion = !(fusion_value == L"false" || fusion_value == L"0" ||
            fusion_value == L"off" || fusion_value == L"no");
        rokid_device.set_use_fusion(fusion);
        wchar_t sbs_text[16]{};
        GetPrivateProfileStringW(L"device", L"sbs", L"auto", sbs_text, 16, trackingIniPath.c_str());
        const std::wstring sbs_value(sbs_text);
        if (sbs_value == L"full" || sbs_value == L"on" || sbs_value == L"true" || sbs_value == L"1") {
            displayModeSetting = DisplayModeSetting::FullSbs;
        }
        else if (sbs_value == L"half") {
            displayModeSetting = DisplayModeSetting::HalfSbs;
        }
        else if (sbs_value == L"off" || sbs_value == L"2d" || sbs_value == L"false" || sbs_value == L"0") {
            displayModeSetting = DisplayModeSetting::Mono;
        }
        wchar_t source_text[512]{};
        GetPrivateProfileStringW(L"device", L"source", L"all", source_text, 512, trackingIniPath.c_str());
        sourceDisplaySetting = std::wstring(source_text) == L"all" ? L"" : source_text;
        wchar_t prediction_text[16]{};
        GetPrivateProfileStringW(L"device", L"prediction_ms", L"30", prediction_text, 16, trackingIniPath.c_str());
        const double prediction_ms = std::wcstod(prediction_text, nullptr);
        if (std::isfinite(prediction_ms) && prediction_ms >= 0.0 && prediction_ms <= 100.0) {
            predictionSeconds = prediction_ms / 1000.0;
        }
        LOG(INFO) << "Device settings: fusion=" << (fusion ? "true" : "false")
            << ", sbs=" << ws2s(sbs_value) << ", prediction_ms=" << predictionSeconds * 1000.0;
    }
    spatialCalibration.load(trackingIniPath);
    if (spatialCalibration.is_calibrated()) {
        LOG(INFO) << std::format("Room calibration loaded: span {:.1f} deg",
            spatialCalibration.span() * 57.29578);
    }

    // Globale Zeichenfolgen initialisieren
    LoadStringW(hInstance, IDS_APP_TITLE, szTitle, MAX_LOADSTRING);
    LoadStringW(hInstance, IDC_DEPTHTETHER, szWindowClass, MAX_LOADSTRING);
    MyRegisterClass(hInstance);

    HWND hWnd = nullptr;

    // Anwendungsinitialisierung ausführen:
    if (!InitInstance (hInstance, nCmdShow, hWnd))
    {
        return FALSE;
    }

    if (!RegisterHotKey(hWnd, ID_HOTKEY_RECENTER,
        MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, L'R')) {
        LOG(WARNING) << "Could not register Ctrl+Alt+R recenter hotkey: "
            << getErrorCodeDescription(GetLastError());
    }
    {
        // Ctrl+Alt+C is often taken by other tools; fall back to alternatives.
        struct Candidate { UINT modifiers; UINT key; const wchar_t* label; };
        const Candidate candidates[] = {
            { MOD_CONTROL | MOD_ALT, L'C', L"Ctrl+Alt+C" },
            { MOD_CONTROL | MOD_ALT, L'K', L"Ctrl+Alt+K" },
            { MOD_CONTROL | MOD_ALT | MOD_SHIFT, L'C', L"Ctrl+Alt+Shift+C" },
        };
        calibrateHotkeyLabel.clear();
        for (const auto& candidate : candidates) {
            if (RegisterHotKey(hWnd, ID_HOTKEY_CALIBRATE, candidate.modifiers | MOD_NOREPEAT, candidate.key)) {
                calibrateHotkeyLabel = candidate.label;
                break;
            }
            LOG(WARNING) << "Could not register " << ws2s(candidate.label)
                << " calibration hotkey: " << getErrorCodeDescription(GetLastError());
        }
        if (!calibrateHotkeyLabel.empty()) {
            LOG(INFO) << "Room calibration hotkey: " << ws2s(calibrateHotkeyLabel);
        }
    }

    HACCEL hAccelTable = LoadAccelerators(hInstance, MAKEINTRESOURCE(IDC_DEPTHTETHER));

    // 1 ms timer resolution so the update timer can follow 90/120 Hz.
    timeBeginPeriod(1);

    // Find Rokid Max device and start screen copy functionality
    if (!InitializeRokidWindow(hWnd)) {
        SetTimer(hWnd, REINIT_TIMER_ID, 2000, NULL);
    }
 
    // Add taskbar icon
    AddTaskbarIcon(hWnd);

    MSG msg;

    // Hauptnachrichtenschleife:
    while (GetMessage(&msg, nullptr, 0, 0))
    {
        if (!TranslateAccelerator(msg.hwnd, hAccelTable, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }

    }

    timeEndPeriod(1);

    // Remove taskbar icon
    RemoveTaskbarIcon();

    if (!DeInitInstance()) {
        return FALSE;
    }

    LOG(INFO) << "Finish DepthTether";

    return (int) msg.wParam;
}



//
//  FUNKTION: MyRegisterClass()
//
//  ZWECK: Registriert die Fensterklasse.
//
// Loads the app icon at the exact size Windows wants (small: tray, title
// bar; large: Alt+Tab), so the hand-tuned 16/20/24 px images are used
// instead of a scaled-down 32 px one.
HICON LoadAppIcon(HINSTANCE instance, bool small_icon) noexcept
{
    const int cx = GetSystemMetrics(small_icon ? SM_CXSMICON : SM_CXICON);
    const int cy = GetSystemMetrics(small_icon ? SM_CYSMICON : SM_CYICON);
    return static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_DEPTHTETHER),
        IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR | LR_SHARED));
}

ATOM MyRegisterClass(HINSTANCE hInstance) noexcept
{
    WNDCLASSEXW wcex{};

    wcex.cbSize = sizeof(WNDCLASSEX);

    wcex.style          = CS_HREDRAW | CS_VREDRAW;
    wcex.lpfnWndProc    = WndProc;
    wcex.cbClsExtra     = 0;
    wcex.cbWndExtra     = 0;
    wcex.hInstance      = hInstance;
    wcex.hIcon          = LoadAppIcon(hInstance, false);
    wcex.hCursor        = LoadCursor(nullptr, IDC_NO);
    wcex.hbrBackground  = (HBRUSH)(COLOR_WINDOW+1);
    wcex.lpszMenuName   = MAKEINTRESOURCEW(IDC_DEPTHTETHER);
    wcex.lpszClassName  = szWindowClass;
    wcex.hIconSm        = LoadAppIcon(hInstance, true);

    return RegisterClassExW(&wcex);
}

//
//   FUNKTION: InitInstance(HINSTANCE, int)
//
//   ZWECK: Speichert das Instanzenhandle und erstellt das Hauptfenster.
//
//   KOMMENTARE:
//
//        In dieser Funktion wird das Instanzenhandle in einer globalen Variablen gespeichert, und das
//        Hauptprogrammfenster wird erstellt und angezeigt.
//
BOOL InitInstance(HINSTANCE hInstance, int nCmdShow, HWND& hWnd)
{
   hInst = hInstance; // Instanzenhandle in der globalen Variablen speichern

   // create small window
   hWnd = CreateWindowEx(WS_EX_TOPMOST | WS_EX_LAYERED /* WS_EX_TOOLWINDOW */,
       szWindowClass, szTitle, 
       /* WS_SIZEBOX | WS_SYSMENU | */ WS_CLIPCHILDREN | /* WS_CAPTION  |  WS_MAXIMIZEBOX | */ WS_POPUP,
       0,
       0,
       0,
       0,
       nullptr, nullptr, hInstance, nullptr);

   if (!hWnd)
   {
       LOG(ERROR) << "Could not create main window.";
       return FALSE;
   }

   mainWindow = hWnd;

   // Make the window opaque.
   SetLayeredWindowAttributes(hWnd, 0, 255, LWA_ALPHA);

   ShowWindow(hWnd, SW_SHOWMINIMIZED );
   UpdateWindow(hWnd);

   return TRUE;
}

//
//   FUNKTION: DeInitInstance()
//
//   ZWECK: Stop Timer and deinitialize Rokid Max handle
//
//   KOMMENTARE:
//
//        In dieser Funktion wird das Instanzenhandle in einer globalen Variablen gespeichert, und das
//        Hauptprogrammfenster wird erstellt und angezeigt.
//
BOOL DeInitInstance()
{
    if (mainWindow != NULL && timerId != 0) {
        KillTimer(mainWindow, timerId);
        timerId = 0;
    }
    rokid_device.stop();

    return TRUE;
}

/// <summary>
   /// Get Intersection point
   /// </summary>
   /// <param name="a1">a1 is line1 start</param>
   /// <param name="a2">a2 is line1 end</param>
   /// <param name="b1">b1 is line2 start</param>
   /// <param name="b2">b2 is line2 end</param>
   /// <returns></returns>
bool Intersects(const POINT& p0, const POINT& p1, const POINT& p2, const POINT& p3, POINT& i)
{
        double denom, s_numer, t_numer, t;

        LONG s10_x, s10_y, s32_x, s32_y, s02_x, s02_y;
        s10_x = p1.x - p0.x;
        s10_y = p1.y - p0.y;
        s32_x = p3.x - p2.x;
        s32_y = p3.y - p2.y;

        denom = s10_x * s32_y - s32_x * s10_y;
        if (denom == 0)
            return false; // Collinear
        bool denomPositive = denom > 0;

        s02_x = p0.x - p2.x;
        s02_y = p0.y - p2.y;
        s_numer = s10_x * s02_y - s10_y * s02_x;
        if ((s_numer < 0) == denomPositive)
            return false; // No collision

        t_numer = s32_x * s02_y - s32_y * s02_x;
        if ((t_numer < 0) == denomPositive)
            return false; // No collision

        if (((s_numer > denom) == denomPositive) || ((t_numer > denom) == denomPositive))
            return false; // No collision
        // Collision detected
        t = t_numer / denom;
        i.x = p0.x + (t * s10_x);
        i.y = p0.y + (t * s10_y);

        return true;
}

bool Intersects_Once(const POINT& a1, const POINT& a2, const RECT& rect, POINT& result, bool& resultTop, bool& resultBottom, bool& resultLeft, bool& resultRight ) {
    POINT left_top = { rect.left, rect.top };
    POINT left_bottom = { rect.left, rect.bottom };
    POINT right_top = { rect.right, rect.top };
    POINT right_bottom = { rect.right, rect.bottom };


    // test all four edges of the rectangle
    resultLeft = Intersects(a1, a2, left_top, left_bottom, result);
    resultBottom = Intersects(a1, a2, left_bottom, right_bottom, result);
    resultRight = Intersects(a1, a2, right_bottom, right_top, result);
    resultTop = Intersects(a1, a2, right_top, left_top, result);
    if (resultTop xor resultBottom xor resultLeft xor resultRight ) {
        return true;
    }
    else {
        return false;
    }
}

struct MYICON_INFO
{
    int     nWidth;
    int     nHeight;
    int     nBitsPerPixel;
};

MYICON_INFO MyGetIconInfo(HICON hIcon);

// =======================================

MYICON_INFO MyGetIconInfo(HICON hIcon)
{
    MYICON_INFO myinfo;
    ZeroMemory(&myinfo, sizeof(myinfo));

    ICONINFO info;
    ZeroMemory(&info, sizeof(info));

    BOOL bRes = FALSE;

    bRes = GetIconInfo(hIcon, &info);
    if (!bRes)
        return myinfo;

    BITMAP bmp;
    ZeroMemory(&bmp, sizeof(bmp));

    if (info.hbmColor)
    {
        const int nWrittenBytes = GetObject(info.hbmColor, sizeof(bmp), &bmp);
        if (nWrittenBytes > 0)
        {
            myinfo.nWidth = bmp.bmWidth;
            myinfo.nHeight = bmp.bmHeight;
            myinfo.nBitsPerPixel = bmp.bmBitsPixel;
        }
    }
    else if (info.hbmMask)
    {
        // Icon has no color plane, image data stored in mask
        const int nWrittenBytes = GetObject(info.hbmMask, sizeof(bmp), &bmp);
        if (nWrittenBytes > 0)
        {
            myinfo.nWidth = bmp.bmWidth;
            myinfo.nHeight = bmp.bmHeight / 2;
            myinfo.nBitsPerPixel = 1;
        }
    }

    if (info.hbmColor)
        DeleteObject(info.hbmColor);
    if (info.hbmMask)
        DeleteObject(info.hbmMask);

    return myinfo;
}

//
// Draws the visible desktop region (sourceRect) plus mouse cursor into one
// eye image. eyeRect is the eye image rectangle at (0,0).
//
static void PaintDesktopEye(HDC hdc, const RECT& eyeRect)
{
            RECT intersectSource;

            IntersectRect(&intersectSource, &sourceRect, &virtualScreenRectWithoutRokidMax);

            SIZE intersectSize = { 0,0 };
            intersectSize.cx = intersectSource.right - intersectSource.left;
            intersectSize.cy = intersectSource.bottom - intersectSource.top;

            // client rect is always at 0,0. Thus, move the intersectSource to client area
            RECT intersectClientRect = intersectSource;
            OffsetRect(&intersectClientRect, -sourceRect.left, -sourceRect.top);

                // The source DC is the entire screen, and the destination DC is the current window (HWND).
                const BOOL bitblt_result = BitBlt(hdc,
                    intersectClientRect.left, intersectClientRect.top,
                    intersectSize.cx, intersectSize.cy,
                    hdcScreen,
                    intersectSource.left, intersectSource.top,
                    SRCCOPY);
                if (!bitblt_result) {
                    std::string the_out = std::string("BitBlt failed: ") +
                        " intersectSource.left, top, width x heigt:  " + std::to_string(intersectSource.left) +
                        ", " + std::to_string(intersectSource.top) +
                        ", " + std::to_string(intersectSource.right - intersectSource.left) + " x " + std::to_string(intersectSource.bottom - intersectSource.top) +
                        " intersectClientRect.left, top, width x height  " + std::to_string(intersectClientRect.left) +
                        ", " + std::to_string(intersectClientRect.top) +
                        ", " + std::to_string(intersectSize.cx) + " x " + std::to_string(intersectSize.cy) +
                        " eyeRect.left, top, width x height  " + std::to_string(eyeRect.left) +
                        ", " + std::to_string(eyeRect.top) +
                        ", " + std::to_string(eyeRect.right - eyeRect.left) + " x " + std::to_string(eyeRect.bottom - eyeRect.top) +
                        ", GetLastError: " + getErrorCodeDescription(GetLastError());
                    LOG(ERROR) << the_out.c_str();
                }

                HRGN clientRgn = CreateRectRgnIndirect(&intersectClientRect);
                HRGN targetWindowRgn = CreateRectRgnIndirect(&eyeRect);
                HRGN destRgn = CreateRectRgn(0, 0, 1, 1);

                // we only have to fill a region if it is a COMPLEXREGION or a simple rect
                const int regionType = CombineRgn(destRgn, targetWindowRgn, clientRgn, RGN_XOR);

                if ((regionType == SIMPLEREGION) || (regionType == COMPLEXREGION)) {
                    FillRgn(hdc, destRgn, (HBRUSH)GetStockObject(BLACK_BRUSH));
                }

                DeleteObject(clientRgn);
                DeleteObject(targetWindowRgn);
                DeleteObject(destRgn);

                // Draw frame around valid virtual screen
                RECT frameRect = virtualScreenRectWithoutRokidMax;
                OffsetRect(&frameRect, -sourceRect.left, -sourceRect.top);

                FrameRect(hdc, &frameRect, (HBRUSH)GetStockObject(GRAY_BRUSH));

                SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
                CURSORINFO cursor = { sizeof(cursor) };
                if (GetCursorInfo(&cursor) == FALSE) {
                    LOG(ERROR) << std::format("GetCursorInfo failed with error: {}",
                        getErrorCodeDescription(GetLastError()));
                }
                
                if (cursor.flags == CURSOR_SHOWING) {
                    ICONINFO info = { sizeof(info) };
                    if (GetIconInfo(cursor.hCursor, &info) == FALSE) {
                        LOG(ERROR) << std::format("GetIconInfo failed with error: {}",
                            getErrorCodeDescription(GetLastError()));
                    }

                    const int x = cursor.ptScreenPos.x - sourceRect.left - info.xHotspot;
                    const int y = cursor.ptScreenPos.y - sourceRect.top - info.yHotspot;

                    // is the cursor inside drawing area
                    if ((cursor.ptScreenPos.x >= intersectSource.left) and (cursor.ptScreenPos.x <= intersectSource.right) and
                        (cursor.ptScreenPos.y >= intersectSource.top) and (cursor.ptScreenPos.y <= intersectSource.bottom)) {
                        // mouse inside drawing area ==> draw cursor bitmap
                        BITMAP bmpCursor = { 0 };

                        const int result = GetObject(info.hbmColor, sizeof(bmpCursor), &bmpCursor);
                        if (result == 0) {
                            const DWORD last_error = GetLastError();
                            if (last_error != 0) {
                                // it seams to be 0 if cursor bitmap was already there - I do not know
                                LOG(ERROR) << std::format("GetObject for Cursor bitmap failed with error: {}",
                                    getErrorCodeDescription(GetLastError()));
                            }
                        }
                        if (DrawIconEx(hdc, x, y, cursor.hCursor, bmpCursor.bmWidth, bmpCursor.bmHeight,
                            0, NULL, DI_NORMAL) == 0)
                        {
                            LOG(ERROR) << std::format("DrawIconEx failed with error: {}",
                                getErrorCodeDescription(GetLastError()));
                        }
                    }
                    else {
                        // mouse curoor outsite drawing area ==> draw direction mouse cursor dependend on position of mouse outside sourceRect
                        // https://learn.microsoft.com/en-us/windows/win32/menurc/about-cursors
                        // calculate middle of sourceRect
                        POINT middlePoint;
                        middlePoint.x = intersectSource.left + (intersectSource.right - intersectSource.left) / 2;
                        middlePoint.y = intersectSource.top + (intersectSource.bottom - intersectSource.top) / 2;

                        POINT mousePoint;
                        mousePoint.x = cursor.ptScreenPos.x - info.xHotspot;
                        mousePoint.y = cursor.ptScreenPos.y - info.yHotspot;

                        POINT intersectionPoint;
                        bool resultTop = false;
                        bool resultBottom = false;
                        bool resultLeft = false;
                        bool resultRight = false;

                        if (Intersects_Once(middlePoint, mousePoint, intersectSource, intersectionPoint, resultTop, resultBottom, resultLeft, resultRight )) {
                            const LONG imagepos_x = intersectionPoint.x - sourceRect.left;
                            const LONG imagepos_y = intersectionPoint.y - sourceRect.top;
                            LONG mult_iconsize_x = 0;
                            LONG mult_iconsize_y = 0;

                            LPWSTR icon_resource_string = NULL;


                            // found one intersection point and intersected rectangle side
                            if (resultLeft) {
                                icon_resource_string = MAKEINTRESOURCE(IDI_ISLEFT);
                                mult_iconsize_x = 1; // upper left corner from icon is the size of the icon away from left border
                                mult_iconsize_y = 0;
                            } else if (resultRight) {
                                icon_resource_string = MAKEINTRESOURCE(IDI_ISRIGHT);
                                mult_iconsize_x = -2; // upper left corner from icon is double the size of the icon away from right border
                                mult_iconsize_y = 0;
                            } else if (resultTop) {
                                icon_resource_string = MAKEINTRESOURCE(IDI_ISTOP);
                                mult_iconsize_x = 0; // upper left corner from icon is double the size of the icon away from right border
                                mult_iconsize_y = 1;
                            } else if (resultBottom) {
                                icon_resource_string = MAKEINTRESOURCE(IDI_ISBOTTOM);
                                mult_iconsize_x = 0; // upper left corner from icon is double the size of the icon away from right border
                                mult_iconsize_y = -2;
                            }

                            HICON new_icon = LoadIcon(hInst, icon_resource_string);
                            const MYICON_INFO icon_info = MyGetIconInfo(new_icon);

                            if (new_icon == NULL)
                            {
                                LOG(ERROR) << std::format("LoadIcon failed with error: {}",
                                    getErrorCodeDescription(GetLastError()));
                            }

                            if (DrawIconEx(hdc, imagepos_x + mult_iconsize_x * icon_info.nWidth, imagepos_y + mult_iconsize_y * icon_info.nHeight,
                                new_icon, 0, 0,
                                0, NULL, DI_NORMAL) == 0)
                            {
                                LOG(ERROR) << std::format("DrawIconEx failed with error: {}",
                                    getErrorCodeDescription(GetLastError()));
                            }
                        }
                    }
                    DeleteObject(info.hbmColor);
                    DeleteObject(info.hbmMask);
                }

}

static void ReleaseEyeBuffer() noexcept
{
    if (eyeDc != NULL) {
        SelectObject(eyeDc, eyeOldBitmap);
        DeleteDC(eyeDc);
        eyeDc = NULL;
    }
    if (eyeBitmap != NULL) {
        DeleteObject(eyeBitmap);
        eyeBitmap = NULL;
    }
    eyeBitmapSize = { 0, 0 };
}

static bool EnsureEyeBuffer(HDC hdc, LONG width, LONG height) noexcept
{
    if (eyeDc != NULL && eyeBitmapSize.cx == width && eyeBitmapSize.cy == height) {
        return true;
    }
    ReleaseEyeBuffer();
    eyeDc = CreateCompatibleDC(hdc);
    eyeBitmap = CreateCompatibleBitmap(hdc, width, height);
    if (eyeDc == NULL || eyeBitmap == NULL) {
        LOG(ERROR) << "Could not create eye buffer: " << getErrorCodeDescription(GetLastError());
        ReleaseEyeBuffer();
        return false;
    }
    eyeOldBitmap = SelectObject(eyeDc, eyeBitmap);
    eyeBitmapSize = { width, height };
    return true;
}

// Copies the eye image to the window according to the output mode.
static void PresentEye(HDC hdc, const RECT& client, LONG eyeWidth, LONG eyeHeight) noexcept
{
    const LONG width = client.right - client.left;
    const LONG height = client.bottom - client.top;
    const LONG half = width / 2;

    switch (outputMode) {
    case OutputMode::FullSbs:
        BitBlt(hdc, 0, 0, eyeWidth, eyeHeight, eyeDc, 0, 0, SRCCOPY);
        BitBlt(hdc, half, 0, eyeWidth, eyeHeight, eyeDc, 0, 0, SRCCOPY);
        break;
    case OutputMode::HalfSbs:
        // Each eye gets the full viewport squeezed to half width; the
        // glasses stretch it back to full width.
        SetStretchBltMode(hdc, HALFTONE);
        SetBrushOrgEx(hdc, 0, 0, NULL);
        StretchBlt(hdc, 0, 0, half, height, eyeDc, 0, 0, eyeWidth, eyeHeight, SRCCOPY);
        StretchBlt(hdc, half, 0, width - half, height, eyeDc, 0, 0, eyeWidth, eyeHeight, SRCCOPY);
        break;
    case OutputMode::Mono:
    default:
        BitBlt(hdc, 0, 0, eyeWidth, eyeHeight, eyeDc, 0, 0, SRCCOPY);
        break;
    }
}

static void DrawCalibrationOverlay(HDC dc, LONG width, LONG height) noexcept
{
    // Black is see-through on the glasses, so the room stays visible.
    RECT all = { 0, 0, width, height };
    FillRect(dc, &all, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));

    const COLORREF green = RGB(0, 255, 90);
    const COLORREF white = RGB(235, 235, 235);
    const int cx = width / 2;
    const int cy = height / 2;

    if (CalibrationCapturing()) {
        HPEN pen = CreatePen(PS_SOLID, 3, green);
        HGDIOBJ oldPen = SelectObject(dc, pen);
        HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
        MoveToEx(dc, cx - 70, cy, NULL); LineTo(dc, cx - 10, cy);
        MoveToEx(dc, cx + 10, cy, NULL); LineTo(dc, cx + 70, cy);
        MoveToEx(dc, cx, cy - 70, NULL); LineTo(dc, cx, cy - 10);
        MoveToEx(dc, cx, cy + 10, NULL); LineTo(dc, cx, cy + 70);
        Ellipse(dc, cx - 35, cy - 35, cx + 35, cy + 35);
        Ellipse(dc, cx - 3, cy - 3, cx + 4, cy + 4);
        if (calibrationStep == CalibrationStep::ScaleB) {
            // Target marker to the right: the object must end up inside it.
            const int mx = cx + ScaleMarkerOffset(width);
            Ellipse(dc, mx - 40, cy - 40, mx + 40, cy + 40);
            MoveToEx(dc, mx, cy - 80, NULL); LineTo(dc, mx, cy - 45);
            MoveToEx(dc, mx, cy + 45, NULL); LineTo(dc, mx, cy + 80);
        }
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(pen);
    }

    HFONT titleFont = CreateFontW(-46, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    HFONT bodyFont = CreateFontW(-34, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    HGDIOBJ oldFont = SelectObject(dc, titleFont);
    SetBkMode(dc, TRANSPARENT);

    std::wstring title;
    std::wstring body;
    std::wstring footer;
    double yaw = 0.0, pitch = 0.0, roll = 0.0;
    const bool haveOrientation = rokid_device.get_orientation(yaw, pitch, roll);

    switch (calibrationStep) {
    case CalibrationStep::Left:
        title = L"Room calibration  \u2022  step 1 of 4:  LEFT";
        body = L"Turn your head to the spot in the room that should be the LEFT edge of your desktop.\n"
            L"Put the green cross on it, hold still, and press SPACE.";
        footer = L"SPACE / ENTER = capture     ESC = cancel";
        break;
    case CalibrationStep::Right:
        title = L"Room calibration  \u2022  step 2 of 4:  RIGHT";
        body = L"Now turn to the spot that should be the RIGHT edge of your desktop.\n"
            L"Put the green cross on it, hold still, and press SPACE.";
        footer = L"SPACE / ENTER = capture     ESC = cancel";
        if (haveOrientation) {
            double span = yaw - calibrationYawLeft;
            while (span > 3.14159265358979) span -= 2.0 * 3.14159265358979;
            while (span < -3.14159265358979) span += 2.0 * 3.14159265358979;
            footer = std::format(L"Width so far: {:.0f}\u00b0      ", std::abs(span) * 57.29578) + footer;
        }
        break;
    case CalibrationStep::ScaleA:
        title = L"Room calibration  \u2022  step 3 of 4:  SCALE";
        body = L"Look at a small, distinct object roughly straight ahead (a light switch, a picture corner).\n"
            L"Put the green cross exactly on it and press SPACE.";
        footer = L"SPACE / ENTER = capture     ESC = skip scale (keep current)";
        break;
    case CalibrationStep::ScaleB:
        title = L"Room calibration  \u2022  step 4 of 4:  SCALE";
        body = L"Keep watching the same object. Turn your head slowly to the LEFT until the object\n"
            L"sits in the centre of the RIGHT circle, then press SPACE.";
        footer = L"SPACE / ENTER = capture     ESC = skip scale (keep current)";
        break;
    case CalibrationStep::Result:
    default:
        title = L"Room calibration";
        body = calibrationResultText;
        break;
    }
    if (!calibrationHint.empty() && CalibrationCapturing()) {
        body = calibrationHint + L"\n" + body;
    }
    if (!haveOrientation && calibrationStep != CalibrationStep::Result) {
        body = L"Waiting for head tracking... keep the glasses still for a moment.";
    }

    SetTextColor(dc, green);
    RECT titleRect = { 40, cy - 330, width - 40, cy - 260 };
    DrawTextW(dc, title.c_str(), -1, &titleRect, DT_CENTER | DT_SINGLELINE | DT_VCENTER);

    SelectObject(dc, bodyFont);
    SetTextColor(dc, white);
    RECT bodyRect = { 80, cy - 240, width - 80,
        calibrationStep == CalibrationStep::Result ? cy + 200 : cy - 100 };
    DrawTextW(dc, body.c_str(), -1, &bodyRect, DT_CENTER | DT_WORDBREAK);

    RECT footerRect = { 40, cy + 140, width - 40, cy + 200 };
    DrawTextW(dc, footer.c_str(), -1, &footerRect, DT_CENTER | DT_SINGLELINE | DT_VCENTER);

    SelectObject(dc, oldFont);
    DeleteObject(titleFont);
    DeleteObject(bodyFont);
}

//
//  FUNKTION: WndProc(HWND, UINT, WPARAM, LPARAM)
//
//  ZWECK: Verarbeitet Meldungen für das Hauptfenster.
//
//  WM_COMMAND  - Verarbeiten des Anwendungsmenüs
//  WM_PAINT    - Darstellen des Hauptfensters
//  WM_DESTROY  - Ausgeben einer Beendenmeldung und zurückkehren
//
//
LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_COMMAND:
        {
            const int wmId = LOWORD(wParam);
            // Menüauswahl analysieren:
            switch (wmId)
            {
            case ID_TRAY_EXIT:
                // Exit the program
                DestroyWindow(hWnd);
                break;
            case ID_TRAY_ABOUT:
                DialogBox(hInst, MAKEINTRESOURCE(IDD_ABOUTBOX), hWnd, About);
                break;
            case ID_TRAY_SETTINGS:
                ShowTrackingSettingsWindow(hWnd);
                break;
            case ID_TRAY_RECENTER:
                RecenterViewport();
                break;
            case ID_TRAY_CALIBRATE:
                StartCalibration();
                break;
            case ID_TRAY_CLEAR_CALIBRATION:
                ClearCalibration();
                break;
            case ID_TRAY_ROOM_WORLD:
            case ID_TRAY_ROOM_FIT:
                spatialCalibration.set_mode(wmId == ID_TRAY_ROOM_FIT
                    ? SpatialCalibration::Mode::Fit : SpatialCalibration::Mode::World);
                spatialCalibration.save(trackingIniPath);
                LOG(INFO) << "Room mode: " << (wmId == ID_TRAY_ROOM_FIT ? "fit" : "world-locked");
                break;
            case ID_TRAY_MODE_AUTO:
                SetDisplayModeSetting(hWnd, DisplayModeSetting::Auto);
                break;
            case ID_TRAY_MODE_2D:
                SetDisplayModeSetting(hWnd, DisplayModeSetting::Mono);
                break;
            case ID_TRAY_MODE_HALF_SBS:
                SetDisplayModeSetting(hWnd, DisplayModeSetting::HalfSbs);
                break;
            case ID_TRAY_MODE_FULL_SBS:
                SetDisplayModeSetting(hWnd, DisplayModeSetting::FullSbs);
                break;
            case ID_TRAY_SOURCE_ALL:
                SetSourceDisplay(hWnd, L"");
                break;
            default:
                if (wmId > static_cast<int>(ID_TRAY_SOURCE_ALL) && wmId <= static_cast<int>(ID_TRAY_SOURCE_LAST)) {
                    const size_t index = static_cast<size_t>(wmId) - ID_TRAY_SOURCE_ALL - 1;
                    if (index < sourceMenuDisplays.size()) {
                        SetSourceDisplay(hWnd, sourceMenuDisplays[index].devicePath);
                    }
                    break;
                }
                return DefWindowProc(hWnd, message, wParam, lParam);
            }
        }
        break;
    case WM_PAINT:
        if (running) {
            PAINTSTRUCT ps;

            HDC hdc = BeginPaint(hWnd, &ps);

            RECT client;
            GetClientRect(hWnd, &client);
            const LONG eyeWidth = sourceRect.right - sourceRect.left;
            const LONG eyeHeight = sourceRect.bottom - sourceRect.top;

            if (eyeWidth > 0 && eyeHeight > 0 && EnsureEyeBuffer(hdc, eyeWidth, eyeHeight)) {
                const RECT eyeRect = { 0, 0, eyeWidth, eyeHeight };
                if (calibrationStep != CalibrationStep::None) {
                    DrawCalibrationOverlay(eyeDc, eyeWidth, eyeHeight);
                }
                else {
                    PaintDesktopEye(eyeDc, eyeRect);
                }
                PresentEye(hdc, client, eyeWidth, eyeHeight);
            }

            EndPaint(hWnd, &ps);
        }
        break;
    case WM_HOTKEY:
        switch (wParam) {
        case ID_HOTKEY_RECENTER:
            RecenterViewport();
            break;
        case ID_HOTKEY_CALIBRATE:
            if (CalibrationCapturing()) {
                ConfirmCalibrationStep();
            }
            else {
                StartCalibration();
            }
            break;
        case ID_HOTKEY_CAL_SPACE:
        case ID_HOTKEY_CAL_ENTER:
            ConfirmCalibrationStep();
            break;
        case ID_HOTKEY_CAL_ESCAPE:
            CancelCalibration();
            break;
        default:
            break;
        }
        break;
    case WM_DESTROY:
        UnregisterHotKey(hWnd, ID_HOTKEY_RECENTER);
        UnregisterHotKey(hWnd, ID_HOTKEY_CALIBRATE);
        AbortCalibration();
        ReleaseEyeBuffer();
        if (trackingSettingsWindow != NULL) {
            DestroyWindow(trackingSettingsWindow);
        }
        PostQuitMessage(0);
        break;
    case WM_DISPLAYCHANGE:
        // A monitor was added/removed or the glasses switched mode. Changes
        // often arrive in bursts, so re-initialise once things settle,
        // without blocking the message loop. Failures retry a few times
        // (the glasses' USB interface may still be restarting).
        reinitAttempts = 0;
        SetTimer(hWnd, REINIT_TIMER_ID, 700, NULL);
        break;
    case WM_TIMER:
        if (wParam == REINIT_TIMER_ID) {
            KillTimer(hWnd, REINIT_TIMER_ID);
            if (!InitializeRokidWindow(hWnd) && ++reinitAttempts < 10) {
                SetTimer(hWnd, REINIT_TIMER_ID, 2000, NULL);
            }
            break;
        }
        return DefWindowProc(hWnd, message, wParam, lParam);
    case WM_WINDOWPOSCHANGED:
    case WM_SIZE:
        // change size of source rect
        RECT clientRect;
        GetClientRect(hWnd, &clientRect);
        sourceRect.right = sourceRect.left + EyeSourceWidth(clientRect.right - clientRect.left);
        sourceRect.bottom = sourceRect.top + clientRect.bottom - clientRect.top;
        break;
    case WM_MYMESSAGE:
        // Handle taskbar icon events
        switch (lParam)
        {
        case WM_LBUTTONDBLCLK:
            // Restore window on double click
            ShowWindow(hWnd, SW_RESTORE);
            break;
        case WM_RBUTTONDOWN:
        {
            // Show a simple menu on right click
            HMENU hMenu = CreatePopupMenu();
            AppendMenu(hMenu, MF_STRING, ID_TRAY_SETTINGS, L"Tracking settings...");
            AppendMenu(hMenu, MF_STRING, ID_TRAY_RECENTER, L"Recenter\tCtrl+Alt+R");
            const std::wstring calibrateText = calibrateHotkeyLabel.empty()
                ? std::wstring(L"Calibrate to room...")
                : L"Calibrate to room...\t" + calibrateHotkeyLabel;
            AppendMenu(hMenu, MF_STRING, ID_TRAY_CALIBRATE, calibrateText.c_str());
            AppendMenu(hMenu, MF_STRING | (spatialCalibration.is_calibrated() ? 0 : MF_GRAYED),
                ID_TRAY_CLEAR_CALIBRATION, L"Clear room calibration");
            HMENU hRoomMenu = CreatePopupMenu();
            AppendMenu(hRoomMenu, MF_STRING, ID_TRAY_ROOM_WORLD, L"World-locked (desktop stays put in the room)");
            AppendMenu(hRoomMenu, MF_STRING, ID_TRAY_ROOM_FIT, L"Fit desktop between the two spots");
            CheckMenuRadioItem(hRoomMenu, ID_TRAY_ROOM_WORLD, ID_TRAY_ROOM_FIT,
                spatialCalibration.mode() == SpatialCalibration::Mode::Fit ? ID_TRAY_ROOM_FIT : ID_TRAY_ROOM_WORLD,
                MF_BYCOMMAND);
            AppendMenu(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hRoomMenu), L"Room mode");
            HMENU hModeMenu = CreatePopupMenu();
            AppendMenu(hModeMenu, MF_STRING, ID_TRAY_MODE_AUTO, L"Auto (2D or full SBS by resolution)");
            AppendMenu(hModeMenu, MF_STRING, ID_TRAY_MODE_2D, L"2D (1920x1080)");
            AppendMenu(hModeMenu, MF_STRING, ID_TRAY_MODE_HALF_SBS, L"Half SBS (1920x1080)");
            AppendMenu(hModeMenu, MF_STRING, ID_TRAY_MODE_FULL_SBS, L"Full SBS (3840x1080)");
            const UINT checkedMode =
                displayModeSetting == DisplayModeSetting::Mono ? ID_TRAY_MODE_2D :
                displayModeSetting == DisplayModeSetting::HalfSbs ? ID_TRAY_MODE_HALF_SBS :
                displayModeSetting == DisplayModeSetting::FullSbs ? ID_TRAY_MODE_FULL_SBS : ID_TRAY_MODE_AUTO;
            CheckMenuRadioItem(hModeMenu, ID_TRAY_MODE_AUTO, ID_TRAY_MODE_FULL_SBS, checkedMode, MF_BYCOMMAND);
            AppendMenu(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hModeMenu), L"Display mode");

            HMENU hSourceMenu = CreatePopupMenu();
            AppendMenu(hSourceMenu, MF_STRING, ID_TRAY_SOURCE_ALL, L"All displays except the glasses");
            sourceMenuDisplays.clear();
            UINT checkedSource = ID_TRAY_SOURCE_ALL;
            for (const auto& display : EnumerateDisplays()) {
                if (display.isRokid || ID_TRAY_SOURCE_ALL + 1 + sourceMenuDisplays.size() > ID_TRAY_SOURCE_LAST) {
                    continue;
                }
                const UINT id = ID_TRAY_SOURCE_ALL + 1 + static_cast<UINT>(sourceMenuDisplays.size());
                const std::wstring label = std::format(L"{} ({}x{})", display.friendlyName,
                    display.rect.right - display.rect.left, display.rect.bottom - display.rect.top);
                AppendMenu(hSourceMenu, MF_STRING, id, label.c_str());
                if (!sourceDisplaySetting.empty() && display.devicePath == sourceDisplaySetting) {
                    checkedSource = id;
                }
                sourceMenuDisplays.push_back(display);
            }
            CheckMenuRadioItem(hSourceMenu, ID_TRAY_SOURCE_ALL,
                ID_TRAY_SOURCE_ALL + static_cast<UINT>(sourceMenuDisplays.size()), checkedSource, MF_BYCOMMAND);
            AppendMenu(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hSourceMenu), L"Source display");
            AppendMenu(hMenu, MF_SEPARATOR, 0, NULL);
            AppendMenu(hMenu, MF_STRING, ID_TRAY_ABOUT, L"About");
            AppendMenu(hMenu, MF_STRING, ID_TRAY_EXIT, L"Exit");
            POINT pt;
            GetCursorPos(&pt);
            SetForegroundWindow(hWnd);
            TrackPopupMenu(hMenu, TPM_LEFTALIGN | TPM_LEFTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hWnd, NULL);
            DestroyMenu(hMenu);
            break;
        }
        default: {} // nothing
        }
        break;
    default:
        return DefWindowProc(hWnd, message, wParam, lParam);
    }
    return 0;
}

// Meldungshandler für Infofeld.
INT_PTR CALLBACK About(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam) noexcept
{
    UNREFERENCED_PARAMETER(lParam);
   
    switch (message)
    {
    case WM_INITDIALOG:
    {
        return (INT_PTR)TRUE;
    }

    case WM_COMMAND:
        if (LOWORD(wParam) == IDHOMEPAGE) {
            ShellExecute(0, 0, L"https://github-nico-code.github.io/Vardian/", 0, 0, SW_SHOW);
        }
        else if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL)
        {
            EndDialog(hDlg, LOWORD(wParam));
            return (INT_PTR)TRUE;
        }
        break;
    default: {} // nothing
    }
    return (INT_PTR)FALSE;
}

namespace
{
void set_default_control_font(HWND control) noexcept
{
    SendMessageW(control, WM_SETFONT,
        reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
}

HWND create_settings_control(HWND parent, const wchar_t* class_name,
    const wchar_t* text, DWORD style, int x, int y, int width, int height, int id)
{
    HWND control = CreateWindowExW(
        wcscmp(class_name, L"EDIT") == 0 ? WS_EX_CLIENTEDGE : 0,
        class_name, text, WS_CHILD | WS_VISIBLE | style,
        x, y, width, height, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        hInst, nullptr);
    if (control != NULL) {
        set_default_control_font(control);
    }
    return control;
}

void set_double_control(HWND window, int control_id, double value) noexcept
{
    wchar_t text[64]{};
    swprintf_s(text, L"%.6g", value);
    SetDlgItemTextW(window, control_id, text);
}

bool read_double_control(HWND window, int control_id, const wchar_t* display_name,
    double minimum, double maximum, double& value) noexcept
{
    wchar_t text[128]{};
    GetDlgItemTextW(window, control_id, text, static_cast<int>(std::size(text)));

    wchar_t* end = nullptr;
    const double parsed = std::wcstod(text, &end);
    while (end != nullptr && std::iswspace(*end)) {
        ++end;
    }

    if (end == text || (end != nullptr && *end != L'\0') || !std::isfinite(parsed) ||
        parsed < minimum || parsed > maximum) {
        const std::wstring message = std::wstring(display_name) + L" must be between " +
            std::to_wstring(minimum) + L" and " + std::to_wstring(maximum) + L".";
        MessageBoxW(window, message.c_str(), L"Invalid tracking setting", MB_OK | MB_ICONWARNING);
        SetFocus(GetDlgItem(window, control_id));
        return false;
    }

    value = parsed;
    return true;
}

void populate_tracking_settings(HWND window) noexcept
{
    const auto& settings = viewportTracking.settings();
    set_double_control(window, IDC_HORIZONTAL_SENSITIVITY, settings.horizontal_sensitivity);
    set_double_control(window, IDC_VERTICAL_SENSITIVITY, settings.vertical_sensitivity);
    set_double_control(window, IDC_SMOOTHING, settings.smoothing);
    set_double_control(window, IDC_DEAD_ZONE, settings.dead_zone);
    CheckDlgButton(window, IDC_LOCK_VERTICAL,
        settings.lock_vertical ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(window, IDC_INVERT_HORIZONTAL,
        settings.invert_horizontal ? BST_CHECKED : BST_UNCHECKED);
}

bool apply_tracking_settings(HWND window) noexcept
{
    ViewportTrackingSettings settings = viewportTracking.settings();
    if (!read_double_control(window, IDC_HORIZONTAL_SENSITIVITY,
            L"Horizontal sensitivity", 0.0, 10.0, settings.horizontal_sensitivity) ||
        !read_double_control(window, IDC_VERTICAL_SENSITIVITY,
            L"Vertical sensitivity", 0.0, 10.0, settings.vertical_sensitivity) ||
        !read_double_control(window, IDC_SMOOTHING,
            L"Smoothing", 0.01, 1.0, settings.smoothing) ||
        !read_double_control(window, IDC_DEAD_ZONE,
            L"Dead zone", 0.0, 10000.0, settings.dead_zone)) {
        return false;
    }

    settings.lock_vertical = IsDlgButtonChecked(window, IDC_LOCK_VERTICAL) == BST_CHECKED;
    settings.invert_horizontal = IsDlgButtonChecked(window, IDC_INVERT_HORIZONTAL) == BST_CHECKED;
    viewportTracking.set_settings(settings);

    if (!save_viewport_tracking_settings(trackingIniPath, settings)) {
        LOG(WARNING) << "Could not save tracking settings to " << ws2s(trackingIniPath);
        MessageBoxW(window,
            L"The settings are active, but depthtether.ini could not be saved.",
            L"DepthTether", MB_OK | MB_ICONWARNING);
    }
    return true;
}
}

LRESULT CALLBACK TrackingSettingsWndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
    {
        create_settings_control(hWnd, L"STATIC", L"Horizontal sensitivity (0 - 10):",
            SS_LEFT, 16, 18, 220, 20, 0);
        create_settings_control(hWnd, L"EDIT", L"", ES_AUTOHSCROLL,
            250, 15, 120, 24, IDC_HORIZONTAL_SENSITIVITY);

        create_settings_control(hWnd, L"STATIC", L"Vertical sensitivity (0 - 10):",
            SS_LEFT, 16, 52, 220, 20, 0);
        create_settings_control(hWnd, L"EDIT", L"", ES_AUTOHSCROLL,
            250, 49, 120, 24, IDC_VERTICAL_SENSITIVITY);

        create_settings_control(hWnd, L"STATIC", L"Smoothing (0.01 - 1.0):",
            SS_LEFT, 16, 86, 220, 20, 0);
        create_settings_control(hWnd, L"EDIT", L"", ES_AUTOHSCROLL,
            250, 83, 120, 24, IDC_SMOOTHING);

        create_settings_control(hWnd, L"STATIC", L"Dead zone (pixels/second):",
            SS_LEFT, 16, 120, 220, 20, 0);
        create_settings_control(hWnd, L"EDIT", L"", ES_AUTOHSCROLL,
            250, 117, 120, 24, IDC_DEAD_ZONE);

        create_settings_control(hWnd, L"BUTTON", L"Lock vertical movement",
            BS_AUTOCHECKBOX | WS_TABSTOP, 16, 150, 240, 24, IDC_LOCK_VERTICAL);
        create_settings_control(hWnd, L"BUTTON", L"Invert left/right (uncalibrated mode)",
            BS_AUTOCHECKBOX | WS_TABSTOP, 16, 176, 300, 24, IDC_INVERT_HORIZONTAL);

        create_settings_control(hWnd, L"BUTTON", L"Apply",
            BS_DEFPUSHBUTTON | WS_TABSTOP, 16, 215, 80, 28, IDC_APPLY_TRACKING);
        create_settings_control(hWnd, L"BUTTON", L"Recenter",
            BS_PUSHBUTTON | WS_TABSTOP, 104, 215, 80, 28, IDC_RECENTER_TRACKING);
        create_settings_control(hWnd, L"BUTTON", L"Calibrate room",
            BS_PUSHBUTTON | WS_TABSTOP, 192, 215, 100, 28, IDC_CALIBRATE_ROOM);
        create_settings_control(hWnd, L"BUTTON", L"Close",
            BS_PUSHBUTTON | WS_TABSTOP, 300, 215, 70, 28, IDCANCEL);

        populate_tracking_settings(hWnd);
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wParam))
        {
        case IDC_APPLY_TRACKING:
            apply_tracking_settings(hWnd);
            return 0;
        case IDC_RECENTER_TRACKING:
            RecenterViewport();
            return 0;
        case IDC_CALIBRATE_ROOM:
            StartCalibration();
            return 0;
        case IDCANCEL:
            DestroyWindow(hWnd);
            return 0;
        default:
            break;
        }
        break;
    case WM_CLOSE:
        DestroyWindow(hWnd);
        return 0;
    case WM_DESTROY:
        trackingSettingsWindow = NULL;
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hWnd, message, wParam, lParam);
}

void ShowTrackingSettingsWindow(HWND owner)
{
    if (trackingSettingsWindow != NULL) {
        ShowWindow(trackingSettingsWindow, SW_SHOWNORMAL);
        SetForegroundWindow(trackingSettingsWindow);
        return;
    }

    static bool class_registered = false;
    if (!class_registered) {
        WNDCLASSEXW window_class{};
        window_class.cbSize = sizeof(window_class);
        window_class.lpfnWndProc = TrackingSettingsWndProc;
        window_class.hInstance = hInst;
        window_class.hIcon = LoadAppIcon(hInst, false);
        window_class.hIconSm = LoadAppIcon(hInst, true);
        window_class.hCursor = LoadCursor(nullptr, IDC_ARROW);
        window_class.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        window_class.lpszClassName = TRACKING_SETTINGS_WINDOW_CLASS;
        class_registered = RegisterClassExW(&window_class) != 0;
        if (!class_registered && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            LOG(ERROR) << "Could not register tracking settings window: "
                << getErrorCodeDescription(GetLastError());
            return;
        }
        class_registered = true;
    }

    trackingSettingsWindow = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        TRACKING_SETTINGS_WINDOW_CLASS, L"DepthTether tracking settings",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
        CW_USEDEFAULT, CW_USEDEFAULT, 405, 295,
        owner, nullptr, hInst, nullptr);

    if (trackingSettingsWindow == NULL) {
        LOG(ERROR) << "Could not create tracking settings window: "
            << getErrorCodeDescription(GetLastError());
        return;
    }

    ShowWindow(trackingSettingsWindow, SW_SHOWNORMAL);
    SetForegroundWindow(trackingSettingsWindow);
}

void RecenterViewport() noexcept
{
    if (spatialCalibration.is_calibrated() && rokid_device.is_running() && rokid_device.use_fusion()) {
        double yaw = 0.0, pitch = 0.0, roll = 0.0;
        if (rokid_device.get_orientation(yaw, pitch, roll)) {
            // Room mode: the current head direction becomes the desktop
            // centre. The calibrated width is kept.
            spatialCalibration.recenter(yaw, pitch, sourceRect, virtualScreenRectWithoutRokidMax, false);
            spatialCalibration.save(trackingIniPath);
            double discarded_x = 0.0, discarded_y = 0.0, discarded_z = 0.0;
            rokid_device.get_gyro_angles_since_last_call(discarded_x, discarded_y, discarded_z);
            LOG(INFO) << "Room calibration re-anchored to the current head direction.";
            return;
        }
    }

    if (rokid_device.is_running()) {
        double discarded_x = 0.0;
        double discarded_y = 0.0;
        double discarded_z = 0.0;
        rokid_device.get_gyro_angles_since_last_call(discarded_x, discarded_y, discarded_z);
        rokid_device.recenter();
    }

    viewportTracking.recenter();
    LOG(INFO) << "Viewport tracking recentered.";
}

static void RegisterCalibrationKeys(bool enable) noexcept
{
    if (enable) {
        // Plain Space/Enter/Esc are only captured while the overlay is up.
        RegisterHotKey(mainWindow, ID_HOTKEY_CAL_SPACE, MOD_NOREPEAT, VK_SPACE);
        RegisterHotKey(mainWindow, ID_HOTKEY_CAL_ENTER, MOD_NOREPEAT, VK_RETURN);
        RegisterHotKey(mainWindow, ID_HOTKEY_CAL_ESCAPE, MOD_NOREPEAT, VK_ESCAPE);
    }
    else {
        UnregisterHotKey(mainWindow, ID_HOTKEY_CAL_SPACE);
        UnregisterHotKey(mainWindow, ID_HOTKEY_CAL_ENTER);
        UnregisterHotKey(mainWindow, ID_HOTKEY_CAL_ESCAPE);
    }
}

void StartCalibration() noexcept
{
    if (!running || !rokid_device.is_running()) {
        MessageBoxW(NULL, L"Connect the Rokid glasses before calibrating.", L"DepthTether", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (!rokid_device.use_fusion()) {
        MessageBoxW(NULL, L"Room calibration needs 3DoF fusion. Set fusion=true in the [device] section of depthtether.ini.",
            L"DepthTether", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (CalibrationCapturing()) {
        return;
    }
    calibrationHint.clear();
    calibrationStep = CalibrationStep::Left;
    RegisterCalibrationKeys(true);
    LOG(INFO) << "Room calibration started.";
    InvalidateRect(mainWindow, NULL, FALSE);
}

static void ShowCalibrationResult(const std::wstring& text) noexcept
{
    RegisterCalibrationKeys(false);
    calibrationHint.clear();
    calibrationResultText = text;
    calibrationStep = CalibrationStep::Result;
    calibrationResultUntil = GetTickCount64() + 6000;
    InvalidateRect(mainWindow, NULL, FALSE);
}

// Summary of what the calibration means with the current desktop.
static std::wstring DescribeRoomCalibration() noexcept
{
    const RECT& viewport = sourceRect;
    const RECT& desktop = virtualScreenRectWithoutRokidMax;
    const double focal = spatialCalibration.focal_pixels();
    const double pixelsPerDegree = focal / 57.29578;
    std::wstring text;
    if (spatialCalibration.mode() == SpatialCalibration::Mode::World) {
        double desktopDegrees = 0.0, headRange = 0.0;
        spatialCalibration.world_extent(viewport, desktop, desktopDegrees, headRange);
        text = std::format(L"World-locked: the desktop covers {:.0f}\u00b0 of the room; you can turn "
            L"\u00b1{:.0f}\u00b0 from its centre before reaching an edge.", desktopDegrees, headRange);
        const double wanted = spatialCalibration.desktop_width_for_span(viewport);
        const double have = static_cast<double>(desktop.right - desktop.left);
        if (wanted > have + 50.0) {
            text += std::format(L"\nFor its edges to reach your two spots, the desktop would need to be about {:.0f} px wide.",
                wanted);
        }
    }
    else {
        const double travel = static_cast<double>((desktop.right - desktop.left) - (viewport.right - viewport.left));
        const double optical = std::abs(spatialCalibration.span()) * focal;
        const double percent = optical > 0.0 ? 100.0 * travel / optical : 0.0;
        text = std::format(L"Fit: the desktop edges are at your two spots ({:.0f}\u00b0 apart). Content moves at "
            L"{:.0f}% of the room's speed, so it slips; choose Room mode > World-locked to stop that.",
            std::abs(spatialCalibration.span()) * 57.29578, percent);
    }
    text += spatialCalibration.scale_measured()
        ? std::format(L"\nOptical scale (measured): {:.1f} px per degree.", pixelsPerDegree)
        : std::format(L"\nOptical scale (default): {:.1f} px per degree.", pixelsPerDegree);
    return text;
}

void CancelCalibration() noexcept
{
    if (calibrationStep == CalibrationStep::ScaleA || calibrationStep == CalibrationStep::ScaleB) {
        // Left/right are already saved; only the scale measurement is skipped.
        LOG(INFO) << "Scale measurement skipped.";
        ShowCalibrationResult(L"Scale step skipped; the previous scale is kept.\n" + DescribeRoomCalibration());
        return;
    }
    if (calibrationStep == CalibrationStep::Left || calibrationStep == CalibrationStep::Right) {
        RegisterCalibrationKeys(false);
        LOG(INFO) << "Room calibration cancelled.";
    }
    calibrationHint.clear();
    calibrationStep = CalibrationStep::None;
    if (mainWindow != NULL) {
        InvalidateRect(mainWindow, NULL, FALSE);
    }
}

void ConfirmCalibrationStep() noexcept
{
    double yaw = 0.0, pitch = 0.0, roll = 0.0;
    if (!rokid_device.get_orientation(yaw, pitch, roll)) {
        return; // fusion not ready yet; the overlay says so
    }

    if (calibrationStep == CalibrationStep::Left) {
        calibrationYawLeft = yaw;
        calibrationPitchLeft = pitch;
        calibrationStep = CalibrationStep::Right;
        LOG(INFO) << std::format("Calibration left point: yaw {:.2f}, pitch {:.2f} deg",
            yaw * 57.29578, pitch * 57.29578);
    }
    else if (calibrationStep == CalibrationStep::Right) {
        if (spatialCalibration.calibrate(calibrationYawLeft, calibrationPitchLeft, yaw, pitch)) {
            spatialCalibration.save(trackingIniPath);
            LOG(INFO) << std::format("Room calibration left/right done: span {:.1f} deg",
                spatialCalibration.span() * 57.29578);
            calibrationHint.clear();
            calibrationStep = CalibrationStep::ScaleA;
        }
        else {
            LOG(WARNING) << "Room calibration rejected: spots too close together.";
            ShowCalibrationResult(L"The two spots are too close together (at least 5\u00b0 apart is needed).\n"
                L"The previous setting is unchanged. Choose Calibrate to room... to try again.");
            return;
        }
    }
    else if (calibrationStep == CalibrationStep::ScaleA) {
        calibrationYawScaleA = yaw;
        calibrationHint.clear();
        calibrationStep = CalibrationStep::ScaleB;
    }
    else if (calibrationStep == CalibrationStep::ScaleB) {
        double turned = yaw - calibrationYawScaleA;
        while (turned > 3.14159265358979) turned -= 2.0 * 3.14159265358979;
        while (turned < -3.14159265358979) turned += 2.0 * 3.14159265358979;
        // Turning left moves yaw from the right spot towards the left one.
        const bool turnedLeft = (turned < 0.0) == (spatialCalibration.span() > 0.0);
        const double offset = static_cast<double>(ScaleMarkerOffset(sourceRect.right - sourceRect.left));
        if (!turnedLeft || std::abs(turned) < 0.02) {
            calibrationHint = L"That was not a turn to the LEFT. Try again:";
        }
        else if (!spatialCalibration.measure_scale(offset, turned)) {
            calibrationHint = std::format(L"A {:.1f}\u00b0 turn does not fit these glasses. Try again:",
                std::abs(turned) * 57.29578);
        }
        else {
            spatialCalibration.save(trackingIniPath);
            LOG(INFO) << std::format("Optical scale measured: {:.1f} px/deg (turn {:.2f} deg for {:.0f} px)",
                spatialCalibration.focal_pixels() / 57.29578, std::abs(turned) * 57.29578, offset);
            ShowCalibrationResult(DescribeRoomCalibration());
            return;
        }
        LOG(INFO) << std::format("Scale capture rejected: turn {:.2f} deg", turned * 57.29578);
    }
    InvalidateRect(mainWindow, NULL, FALSE);
}

void AbortCalibration() noexcept
{
    if (CalibrationCapturing()) {
        RegisterCalibrationKeys(false);
        LOG(INFO) << "Room calibration aborted.";
    }
    calibrationHint.clear();
    calibrationStep = CalibrationStep::None;
    if (mainWindow != NULL) {
        InvalidateRect(mainWindow, NULL, FALSE);
    }
}

void ClearCalibration() noexcept
{
    AbortCalibration();
    spatialCalibration.clear();
    spatialCalibration.save(trackingIniPath);
    viewportTracking.recenter();
    double discarded_x = 0.0, discarded_y = 0.0, discarded_z = 0.0;
    rokid_device.get_gyro_angles_since_last_call(discarded_x, discarded_y, discarded_z);
    LOG(INFO) << "Room calibration cleared.";
}

static void ApplyOutputMode(HWND hWnd) noexcept
{
    outputMode = ResolveOutputMode();
    RECT clientRect;
    GetClientRect(hWnd, &clientRect);
    sourceRect.right = sourceRect.left + EyeSourceWidth(clientRect.right - clientRect.left);
    sourceRect.bottom = sourceRect.top + clientRect.bottom - clientRect.top;
    LOG(INFO) << std::format("Rokid display mode {}x{}, output {}",
        rokidDisplayWidth, rokidDisplayHeight, OutputModeName(outputMode));
}

void SetDisplayModeSetting(HWND hWnd, DisplayModeSetting setting) noexcept
{
    displayModeSetting = setting;
    const wchar_t* value =
        setting == DisplayModeSetting::Mono ? L"2d" :
        setting == DisplayModeSetting::HalfSbs ? L"half" :
        setting == DisplayModeSetting::FullSbs ? L"full" : L"auto";
    WritePrivateProfileStringW(L"device", L"sbs", value, trackingIniPath.c_str());

    if (running) {
        ApplyOutputMode(hWnd);
        viewportTracking.reset(sourceRect, virtualScreenRectWithoutRokidMax);
        sourceRect = viewportTracking.update(0.0, 0.0, 1.0 / 60.0,
            sourceRect, virtualScreenRectWithoutRokidMax);
        InvalidateRect(hWnd, NULL, FALSE);
    }
}

std::vector<DisplayInfo> EnumerateDisplays()
{
    std::vector<DisplayInfo> result;
    UINT pathCount = 0;
    UINT modeCount = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS) {
        return result;
    }
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) != ERROR_SUCCESS) {
        return result;
    }

    std::unordered_map<std::wstring, RECT> rects;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR hmon, HDC, LPRECT, LPARAM lp) -> BOOL
        {
            MONITORINFOEXW mi{};
            mi.cbSize = sizeof(mi);
            if (GetMonitorInfoW(hmon, &mi)) {
                reinterpret_cast<std::unordered_map<std::wstring, RECT>*>(lp)->emplace(mi.szDevice, mi.rcMonitor);
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&rects));

    for (UINT i = 0; i < pathCount; i++) {
        DISPLAYCONFIG_TARGET_DEVICE_NAME target = {};
        target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        target.header.size = sizeof(target);
        target.header.adapterId = paths[i].targetInfo.adapterId;
        target.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&target.header) != ERROR_SUCCESS) {
            continue;
        }
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source = {};
        source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        source.header.size = sizeof(source);
        source.header.adapterId = paths[i].sourceInfo.adapterId;
        source.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS) {
            continue;
        }
        const auto rect = rects.find(source.viewGdiDeviceName);
        if (rect == rects.end()) {
            continue;
        }
        const bool duplicate = std::any_of(result.begin(), result.end(),
            [&](const DisplayInfo& d) { return d.gdiName == source.viewGdiDeviceName; });
        if (duplicate) {
            continue; // mirrored displays share one desktop area
        }
        DisplayInfo info;
        info.friendlyName = target.monitorFriendlyDeviceName;
        info.devicePath = target.monitorDevicePath;
        info.gdiName = source.viewGdiDeviceName;
        if (info.friendlyName.empty()) {
            info.friendlyName = info.gdiName; // e.g. some virtual display drivers
        }
        info.rect = rect->second;
        info.isRokid = Rokid::is_rokid_monitor_name(target.monitorFriendlyDeviceName);
        result.push_back(info);
    }
    return result;
}

// The desktop area the viewport moves over: the selected display, or the
// bounding box of all displays except the glasses.
static RECT ComputeSourceRect()
{
    RECT all = {};
    bool any = false;
    for (const auto& display : EnumerateDisplays()) {
        if (display.isRokid) {
            continue;
        }
        if (!sourceDisplaySetting.empty() && display.devicePath == sourceDisplaySetting) {
            LOG(INFO) << std::format("Source display: {} ({}x{} at {},{})", ws2s(display.friendlyName),
                display.rect.right - display.rect.left, display.rect.bottom - display.rect.top,
                display.rect.left, display.rect.top);
            return display.rect;
        }
        if (!any) {
            all = display.rect;
            any = true;
        }
        else {
            UnionRect(&all, &all, &display.rect);
        }
    }
    if (!sourceDisplaySetting.empty()) {
        LOG(WARNING) << "Selected source display is not connected; using all displays.";
    }
    if (!any) {
        all = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    }
    LOG(INFO) << std::format("Source: all displays except the glasses ({}x{} at {},{})",
        all.right - all.left, all.bottom - all.top, all.left, all.top);
    return all;
}

void SetSourceDisplay(HWND hWnd, const std::wstring& devicePath) noexcept
{
    sourceDisplaySetting = devicePath;
    WritePrivateProfileStringW(L"device", L"source", devicePath.empty() ? L"all" : devicePath.c_str(),
        trackingIniPath.c_str());
    if (!running) {
        return;
    }
    virtualScreenRectWithoutRokidMax = ComputeSourceRect();

    // Start centred on the new source.
    const LONG width = sourceRect.right - sourceRect.left;
    const LONG height = sourceRect.bottom - sourceRect.top;
    const RECT& src = virtualScreenRectWithoutRokidMax;
    sourceRect.left = src.left + ((src.right - src.left) - width) / 2;
    sourceRect.top = src.top + ((src.bottom - src.top) - height) / 2;
    sourceRect.right = sourceRect.left + width;
    sourceRect.bottom = sourceRect.top + height;
    viewportTracking.reset(sourceRect, virtualScreenRectWithoutRokidMax);
    InvalidateRect(hWnd, NULL, FALSE);
}

struct monitor_struct_typ {
    HMONITOR rokid_handle = NULL;
    LONG left = 0;
    LONG right = 0;
    LONG top = 0;
    LONG bottom = 0;
    bool found = 0;
    DISPLAY_DEVICE device = {};
    std::wstring szDevice = L"";
    DEVMODE DevMode = {};
};

// detaching the monitor is not possible anymore!
static bool get_rokid_monitor_handle(struct monitor_struct_typ& monitor_struct) {
    UINT pathCount = 0;
    UINT modeCount = 0;
    bool rokid_monitor_found = false;
    const LONG retValue = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount);
    if (retValue == 0) {
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) == 0) {
            // enum all monitors => (handle, device name)>
            std::unordered_map<std::wstring, struct monitor_struct_typ> monitors;
            EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR hmon, HDC hdc, LPRECT rc, LPARAM lp)
                {
                    MONITORINFOEX mi = {};
                    mi.cbSize = sizeof(MONITORINFOEX);
                    GetMonitorInfo(hmon, &mi);
                    struct monitor_struct_typ tempMonitor;
                    tempMonitor.rokid_handle = hmon;
                    tempMonitor.szDevice = mi.szDevice;
                    tempMonitor.left = mi.rcMonitor.left;
                    tempMonitor.right = mi.rcMonitor.right;
                    tempMonitor.top = mi.rcMonitor.top;
                    tempMonitor.bottom = mi.rcMonitor.bottom;
                    tempMonitor.found = false;

                    auto monitors = reinterpret_cast<std::unordered_map<std::wstring, struct monitor_struct_typ>*>(lp);
                    monitors->insert(std::pair<std::wstring, struct monitor_struct_typ>(mi.szDevice, tempMonitor));

                    return TRUE;
                }, (LPARAM)&monitors);

            // for each path, get GDI device name and compare with monitor device name
            for (UINT i = 0; i < pathCount; i++)
            {
                DISPLAYCONFIG_TARGET_DEVICE_NAME deviceName = {};
                deviceName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
                deviceName.header.size = sizeof(DISPLAYCONFIG_TARGET_DEVICE_NAME);
                deviceName.header.adapterId = paths.at(i).targetInfo.adapterId;
                deviceName.header.id = paths.at(i).targetInfo.id;
                if (DisplayConfigGetDeviceInfo((DISPLAYCONFIG_DEVICE_INFO_HEADER*)&deviceName))
                    continue;

                std::string the_out;

                the_out += std::string("Monitor Friendly Name : '") + ws2s( std::wstring( deviceName.monitorFriendlyDeviceName )) + "'\n";
                the_out += std::string("Monitor Device Path   : '") + ws2s( std::wstring( deviceName.monitorDevicePath )) + "'\n";

                DISPLAYCONFIG_SOURCE_DEVICE_NAME sourceName = {};
                sourceName.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
                sourceName.header.size = sizeof(DISPLAYCONFIG_SOURCE_DEVICE_NAME);
                sourceName.header.adapterId = paths[i].targetInfo.adapterId;
                sourceName.header.id = paths[i].sourceInfo.id;
                if (DisplayConfigGetDeviceInfo(reinterpret_cast<DISPLAYCONFIG_DEVICE_INFO_HEADER*>( & sourceName)))
                    continue;

                the_out += std::string("GDI Device Name       : '") + ws2s(std::wstring( sourceName.viewGdiDeviceName )) + "'\n";

                // find the monitor with this device name
                auto element = monitors.find(sourceName.viewGdiDeviceName);
                if (element != monitors.end()) {
                    the_out += std::string("Monitor Handle        : '") + std::to_string(reinterpret_cast<unsigned long long>(element->second.rokid_handle)) + "'\n";

                    LOG(INFO) << the_out.c_str();

                    if (Rokid::is_rokid_monitor_name(deviceName.monitorFriendlyDeviceName)) {
                        monitor_struct = element->second;
                        monitor_struct.found = true;

                        rokid_monitor_found = true;
                    }
                }
            }

            if (rokid_monitor_found) {
                // get current setting of Rokid Max
                ZeroMemory(&monitor_struct.DevMode, sizeof(DEVMODE));
                monitor_struct.DevMode.dmSize = sizeof(DEVMODE);
                if (!EnumDisplaySettings(monitor_struct.szDevice.c_str(), ENUM_CURRENT_SETTINGS, &monitor_struct.DevMode)) {
                    // TODO error handling
                }

                // Move the glasses to the right of all other displays, but only
                // if they are not there already: every move causes another
                // WM_DISPLAYCHANGE and with it a full re-initialisation.
                LONG rightmost = LONG_MIN;
                for (const auto& entry : monitors) {
                    if (entry.first != monitor_struct.szDevice) {
                        rightmost = (std::max)(rightmost, entry.second.right);
                    }
                }
                if (rightmost == LONG_MIN) {
                    rightmost = 0;
                }
                if (monitor_struct.DevMode.dmPosition.x != rightmost || monitor_struct.DevMode.dmPosition.y != 0) {
                    DEVMODE tempMode = monitor_struct.DevMode;
                    tempMode.dmPosition.x = rightmost;
                    tempMode.dmPosition.y = 0;
                    tempMode.dmFields |= DM_POSITION;
                    LOG(INFO) << std::format("Moving the glasses' display from ({},{}) to ({},0).",
                        monitor_struct.DevMode.dmPosition.x, monitor_struct.DevMode.dmPosition.y, rightmost);
                    ChangeDisplaySettingsEx(monitor_struct.szDevice.c_str(), &tempMode, NULL, 0, NULL);
                }

                //request the device setting again
                if (!EnumDisplaySettings(monitor_struct.szDevice.c_str(), ENUM_CURRENT_SETTINGS, &monitor_struct.DevMode)) {
                    // TODO error handling
                }
            }
        }
    }

    return rokid_monitor_found;
}

//
// FUNCTION: UpdateRokidWindow()
//
// PURPOSE: Sets the source rectangle and updates the window. Called by a timer.
//
void CALLBACK UpdateRokidWindow(HWND hWnd, UINT /*uMsg*/, UINT_PTR /*idEvent*/, DWORD /*dwTime*/) noexcept
{
    // Get the position of the Rokid Max
    if (rokid_device.is_running()) {
        double gyro_x = 0.0;
        double gyro_y = 0.0;
        double gyro_z = 0.0;

        rokid_device.get_gyro_angles_since_last_call(gyro_x, gyro_y, gyro_z);

        const uint64_t timestamp = get_ns();
        double dt_seconds = 1.0 / 60.0;
        if (lastViewportUpdateTimestamp != 0) {
            dt_seconds = static_cast<double>(timestamp - lastViewportUpdateTimestamp) /
                static_cast<double>(U_1_000_000_000);
        }
        lastViewportUpdateTimestamp = timestamp;

        if (calibrationStep == CalibrationStep::Result && GetTickCount64() >= calibrationResultUntil) {
            calibrationStep = CalibrationStep::None;
        }

        if (calibrationStep != CalibrationStep::None) {
            // Overlay is shown; the viewport stays where it is.
        }
        else {
            bool absolute = false;
            if (spatialCalibration.is_calibrated() && rokid_device.use_fusion()) {
                double yaw = 0.0, pitch = 0.0, roll = 0.0;
                if (rokid_device.get_orientation_predicted(predictionSeconds, yaw, pitch, roll)) {
                    if (!spatialCalibration.is_anchored()) {
                        // New device session: yaw origin changed. Anchor the
                        // current heading to the desktop centre.
                        spatialCalibration.recenter(yaw, pitch, sourceRect,
                            virtualScreenRectWithoutRokidMax, true);
                        LOG(INFO) << "Room calibration anchored to the current heading.";
                    }
                    double target_x = 0.0, target_y = 0.0;
                    spatialCalibration.map(yaw, pitch, sourceRect, virtualScreenRectWithoutRokidMax,
                        target_x, target_y);
                    sourceRect = viewportTracking.update_absolute(target_x, target_y, dt_seconds,
                        sourceRect, virtualScreenRectWithoutRokidMax);
                    absolute = true;
                }
            }
            if (!absolute) {
                sourceRect = viewportTracking.update(gyro_x, gyro_y, dt_seconds,
                    sourceRect, virtualScreenRectWithoutRokidMax);
            }
        }

#if defined(_DEBUG)
        static uint64_t last_debug_timestamp = 0;
        if (timestamp - last_debug_timestamp >= 500000000) {
            const auto& debug = viewportTracking.debug_snapshot();
            LOG(DEBUG) << std::format(
                "Tracking raw yaw/pitch: {:.3f}/{:.3f} px/s, filtered: {:.3f}/{:.3f} px/s, "
                "target: {:.2f}/{:.2f}, current: {:.2f}/{:.2f}",
                debug.raw_yaw, debug.raw_pitch,
                debug.filtered_yaw, debug.filtered_pitch,
                debug.target_x, debug.target_y,
                debug.current_x, debug.current_y);
            last_debug_timestamp = timestamp;
        }
#endif

        // Force redraw.
        InvalidateRect(hWnd, NULL, FALSE);

        // Reclaim topmost status, to prevent unmagnified menus from remaining in view. 
        SetWindowPos(hWnd, HWND_TOPMOST, 0, 0, 0, 0,
            SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
    }
}


bool InitializeRokidWindow(HWND hWnd) {
    std::string the_out;

    if (running) {
        KillTimer(hWnd, timerId);
        timerId = 0;

        if (rokid_device.is_running()) {
            rokid_device.stop();
        }

        if (ReleaseDC(NULL, hdcScreen) != 1) {
            LOG(ERROR) << std::format("ReleaseDC failed with error: {}", getErrorCodeDescription(GetLastError()));
        }

        hdcScreen = NULL;

        // shrink window size to 0x0
        SetWindowPos(hWnd, 0, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SW_SHOWMINIMIZED);

        running = false;
    }

    AbortCalibration();
    spatialCalibration.drop_anchor();

    if (rokid_device.start()) {
        LOG(INFO) << ws2s(rokid_device.model()->name) << " USB device found.";
    }
    else {
        LOG(ERROR) << "Did not find Rokid Max.";
        return false;
    }

    // get all paths and figure out monitor handle for "Rokid Max"
    struct monitor_struct_typ monitor_struct;

    // find Rokid Max and move Rokid Max monitor to most right
    if (get_rokid_monitor_handle(monitor_struct) == false) {
        LOG(ERROR) << "Could not find Rokid Max Monitor handle.";
        return false;
    }

    LOG(INFO) << "Rokid Max Monitor handle found.";

    rokidDisplayWidth = monitor_struct.DevMode.dmPelsWidth;
    rokidDisplayHeight = monitor_struct.DevMode.dmPelsHeight;
    outputMode = ResolveOutputMode();
    {
        const DWORD hz = monitor_struct.DevMode.dmDisplayFrequency > 1
            ? monitor_struct.DevMode.dmDisplayFrequency : 60;
        timerInterval = (std::max)(5u, static_cast<UINT>(1000 / hz));
        LOG(INFO) << std::format("Rokid display mode {}x{} @ {} Hz, output {}, update every {} ms",
            rokidDisplayWidth, rokidDisplayHeight, hz, OutputModeName(outputMode), timerInterval);
    }

    // call update window after creating window and maybe rokid handles
    if (UpdateWindow(hWnd) == false) {
        LOG(ERROR) << "'UpdateWindow' failed.";
        return false;
    }

    LOG(INFO) << "'UpdateWindow' successful.";

    ShowWindow(hWnd, SW_SHOWNORMAL);

    // change source rect size, because show window could be changed
    RECT clientRect;
    GetClientRect(hWnd, &clientRect);
    sourceRect.right = sourceRect.left + EyeSourceWidth(clientRect.right - clientRect.left);
    sourceRect.bottom = sourceRect.top + clientRect.bottom - clientRect.top;

    // Source area the viewport moves over (selected display or all others).
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    virtualScreenRectWithoutRokidMax = ComputeSourceRect();

    the_out = std::string("Main Window Rectangle: ") +
        " virtualScreenRectWithoutRokidMax left, top, width x heigth:  " + std::to_string(virtualScreenRectWithoutRokidMax.left) +
        ", " + std::to_string(virtualScreenRectWithoutRokidMax.top) +
        ", " + std::to_string(virtualScreenRectWithoutRokidMax.right - virtualScreenRectWithoutRokidMax.left) +
        " x " + std::to_string(virtualScreenRectWithoutRokidMax.bottom - virtualScreenRectWithoutRokidMax.top);
    LOG(INFO) << the_out.c_str();

    // prevent Window from being copied
    SetWindowDisplayAffinity(hWnd, WDA_EXCLUDEFROMCAPTURE);

    if (SetWindowPos(hWnd, HWND_TOPMOST, monitor_struct.DevMode.dmPosition.x, monitor_struct.DevMode.dmPosition.y,
        monitor_struct.DevMode.dmPelsWidth,
        monitor_struct.DevMode.dmPelsHeight,
        SWP_SHOWWINDOW | SWP_NOZORDER | SWP_NOACTIVATE) == 0)
    {
        LOG(ERROR) << std::format("Could not SetWindowPos to pos ({},{}) with size ({}, {}).",
            monitor_struct.DevMode.dmPosition.x, monitor_struct.DevMode.dmPosition.y,
            monitor_struct.DevMode.dmPelsWidth, monitor_struct.DevMode.dmPelsHeight);
        return false;
    }

    LOG(INFO) << std::format("SetWindowPos to pos ({},{}) with size ({}, {}).",
        monitor_struct.DevMode.dmPosition.x, monitor_struct.DevMode.dmPosition.y,
        monitor_struct.DevMode.dmPelsWidth, monitor_struct.DevMode.dmPelsHeight);

    viewportTracking.reset(sourceRect, virtualScreenRectWithoutRokidMax);
    sourceRect = viewportTracking.update(0.0, 0.0, 1.0 / 60.0,
        sourceRect, virtualScreenRectWithoutRokidMax);
    lastViewportUpdateTimestamp = 0;

    // Create a timer to update the control. But only if Rokid Max is connected
    timerId = SetTimer(hWnd, 0, timerInterval, UpdateRokidWindow);

    if (timerId == 0) {
        // timer creation failed
        LOG(ERROR) << std::format("Timer creation failed with Erro: {}", getErrorCodeDescription(GetLastError()));
        return false;
    }

    LOG(INFO) << "Timer started.";

    hdcScreen = GetDC(NULL);

    if (hdcScreen == NULL) {
        LOG(ERROR) << "GetDC failed.";
        return false;
    }

    running = true;

    return true;
}

// Function to add taskbar icon
void AddTaskbarIcon(HWND hWnd) noexcept
{
    // Initialize NOTIFYICONDATA structure
    nid.cbSize = sizeof(NOTIFYICONDATA);
    nid.hWnd = hWnd;
    nid.uID = IDI_MYICON;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid.uCallbackMessage = WM_MYMESSAGE;
    nid.hIcon = LoadAppIcon(hInst, true);
    wcscpy_s(nid.szTip, L"Right mouse click for menu.");

    // Add the icon
    Shell_NotifyIcon(NIM_ADD, &nid);
}

// Function to remove taskbar icon
void RemoveTaskbarIcon() noexcept
{
    // Remove the icon
    Shell_NotifyIcon(NIM_DELETE, &nid);
}
