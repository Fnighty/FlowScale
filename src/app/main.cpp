
 // FlowScale entry point.
#include "app/App.h"
#include "core/Engine.h"
#include <cstdio>
#include <cmath>
#include <atomic>
#include <cwchar>
#include <stdexcept>
#include <string>
#include "util/Common.h"
#include "util/Log.h"
#include <shellapi.h>
#include <shlobj.h>
#include <winrt/base.h>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")

namespace {

struct Paths {
    std::wstring appData, shaderDir, modelsDir;

    Paths() {
        wchar_t base[MAX_PATH]{};

        if (SUCCEEDED(SHGetFolderPathW(
                nullptr, CSIDL_LOCAL_APPDATA,
                nullptr, 0, base))) {

            appData = std::wstring(base) + L"\\FlowScale";
            CreateDirectoryW(appData.c_str(), nullptr);
        }

        wchar_t exe[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);

        std::wstring dir = exe;
        const size_t slash = dir.find_last_of(L"\\/");

        if (slash != std::wstring::npos)
            dir.resize(slash);

        shaderDir = dir + L"\\shaders";
        modelsDir = dir + L"\\models";

        CreateDirectoryW(modelsDir.c_str(), nullptr);
    }
};

} // namespace

namespace fs {

static Paths g_paths;

std::wstring AppDataDir() {
    return g_paths.appData;
}

std::wstring ShaderDir() {
    return g_paths.shaderDir;
}

std::wstring ModelsDir() {
    return g_paths.modelsDir;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty())
        return {};

    const int n = MultiByteToWideChar(
        CP_UTF8, 0, s.data(),
        int(s.size()), nullptr, 0);

    std::wstring out(size_t(n), L'\0');

    MultiByteToWideChar(
        CP_UTF8, 0, s.data(),
        int(s.size()), out.data(), n);

    return out;
}

std::string WideToUtf8(const std::wstring& s) {
    if (s.empty())
        return {};

    const int n = WideCharToMultiByte(
        CP_UTF8, 0, s.data(), int(s.size()),
        nullptr, 0, nullptr, nullptr);

    std::string out(size_t(n), '\0');

    WideCharToMultiByte(
        CP_UTF8, 0, s.data(), int(s.size()),
        out.data(), n, nullptr, nullptr);

    return out;
}

} // namespace fs

namespace {

std::atomic<bool> cliStop{false};

BOOL WINAPI CliControl(DWORD event) {
    if (event == CTRL_C_EVENT ||
        event == CTRL_BREAK_EVENT) {

        cliStop.store(true);
        return TRUE;
    }

    return FALSE;
}

// Returns the visible client area of a window.
long long WindowArea(HWND hwnd) {
    if (!IsWindow(hwnd) ||
        !IsWindowVisible(hwnd) ||
        IsIconic(hwnd)) {
        return 0;
    }

    RECT r{};

    if (!GetClientRect(hwnd, &r))
        return 0;

    const long width = r.right - r.left;
    const long height = r.bottom - r.top;

    // Ignore small auxiliary windows.
    if (width < 100 || height < 100)
        return 0;

    return static_cast<long long>(width) * height;
}

// Prints window information for capture diagnostics.
void PrintWindowInfo(HWND hwnd) {
    RECT wr{};
    RECT cr{};

    GetWindowRect(hwnd, &wr);
    GetClientRect(hwnd, &cr);

    wchar_t title[1024]{};
    wchar_t className[256]{};

    GetWindowTextW(hwnd, title, 1024);
    GetClassNameW(hwnd, className, 256);

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);

    wprintf(
        L"HWND: %llu\n",
        static_cast<unsigned long long>(
            reinterpret_cast<UINT_PTR>(hwnd)));

    wprintf(L"PID: %lu\n", pid);
    wprintf(L"Title: %ls\n", title);
    wprintf(L"Class: %ls\n", className);

    wprintf(
        L"Window size: %ldx%ld\n",
        wr.right - wr.left,
        wr.bottom - wr.top);

    wprintf(
        L"Client size: %ldx%ld\n",
        cr.right - cr.left,
        cr.bottom - cr.top);

    wprintf(
        L"Visible: %ls | Minimized: %ls\n",
        IsWindowVisible(hwnd) ? L"Yes" : L"No",
        IsIconic(hwnd) ? L"Yes" : L"No");

    fflush(stdout);
}

int RunCli(int argc, wchar_t** argv) {

    if (!AttachConsole(ATTACH_PARENT_PROCESS) &&
        GetLastError() != ERROR_ACCESS_DENIED) {

        AllocConsole();
    }

    FILE* stream = nullptr;

    freopen_s(&stream, "CONOUT$", "w", stdout);
    freopen_s(&stream, "CONOUT$", "w", stderr);

    cliStop.store(false);

    fs::Settings s;

    s.algo = fs::ScaleAlgo::Bilinear;
    s.scaleFactor = 1.0f;
    s.fgMode = fs::FgMode::Off;
    s.fgQuality = fs::FgQuality::Performance;
    s.casAmount = 0;
    s.rcasAmount = 0;
    s.fpsCap = 30;

    std::wstring target;
    HWND explicitHwnd = nullptr;
    bool list = false;

    auto& engine = fs::Engine::I();

    try {

        // ----------------------------------------
        // Parse command-line arguments
        // ----------------------------------------

        for (int i = 1; i < argc; ++i) {

            std::wstring k = argv[i];

            if (k == L"--help") {

                wprintf(
                    L"FlowScale CLI\n\n"
                    L"Usage:\n"
                    L"  --list\n"
                    L"  --target NAME [options]\n"
                    L"  --hwnd HANDLE [options]\n\n"
                    L"Options:\n"
                    L"  --algo nearest|bilinear|"
                    L"sharp-bilinear|lanczos3|fs1\n"
                    L"  --scale 0.25..6\n"
                    L"  --fg off|x2|x3|x4\n"
                    L"  --quality performance|balanced|quality\n"
                    L"  --cas 0..1\n"
                    L"  --rcas 0..1\n"
                    L"  --fps-cap 0..1000\n"
                    L"  --hud\n"
                    L"  --no-hud\n"
                    L"  --help\n\n"
                    L"Stop: Ctrl+Alt+S or Ctrl+C\n");

                return 0;
            }

            if (k == L"--list") {
                list = true;
                continue;
            }

            if (k == L"--hud" || k == L"--no-hud") {
                s.showHud = k == L"--hud";
                continue;
            }

            if (++i >= argc)
                throw std::runtime_error(
                    "Missing argument value");

            std::wstring v = argv[i];

            auto number = [&](float lo, float hi) {

                size_t n = 0;
                float x = std::stof(v, &n);

                if (n != v.size() ||
                    !std::isfinite(x) ||
                    x < lo || x > hi) {

                    throw std::runtime_error(
                        "Invalid numeric value");
                }

                return x;
            };

            if (k == L"--target") {

                target = v;

            } else if (k == L"--hwnd") {

                size_t n = 0;

                if (v.empty() || v.front() == L'-')
                    throw std::runtime_error("Invalid HWND");

                auto value = std::stoull(v, &n, 0);

                if (n != v.size() ||
                    value == 0 ||
                    value != static_cast<UINT_PTR>(value)) {

                    throw std::runtime_error("Invalid HWND");
                }

                explicitHwnd = reinterpret_cast<HWND>(
                    static_cast<UINT_PTR>(value));

            } else if (k == L"--scale") {

                s.scaleFactor = number(.25f, 6.f);

            } else if (k == L"--cas") {

                s.casAmount = number(0, 1);

            } else if (k == L"--rcas") {

                s.rcasAmount = number(0, 1);

            } else if (k == L"--fps-cap") {

                float x = number(0, 1000);

                if (x != int(x))
                    throw std::runtime_error(
                        "FPS cap must be integer");

                s.fpsCap = int(x);

            } else if (k == L"--fg") {

                if (v == L"off")
                    s.fgMode = fs::FgMode::Off;

                else if (v == L"x2")
                    s.fgMode = fs::FgMode::X2;

                else if (v == L"x3")
                    s.fgMode = fs::FgMode::X3;

                else if (v == L"x4")
                    s.fgMode = fs::FgMode::X4;

                else
                    throw std::runtime_error(
                        "Invalid FG mode");

            } else if (k == L"--quality") {

                if (v == L"performance")
                    s.fgQuality = fs::FgQuality::Performance;

                else if (v == L"balanced")
                    s.fgQuality = fs::FgQuality::Balanced;

                else if (v == L"quality")
                    s.fgQuality = fs::FgQuality::Quality;

                else
                    throw std::runtime_error(
                        "Invalid quality");

            } else if (k == L"--algo") {

                if (v == L"nearest")
                    s.algo = fs::ScaleAlgo::Nearest;

                else if (v == L"bilinear")
                    s.algo = fs::ScaleAlgo::Bilinear;

                else if (v == L"sharp-bilinear")
                    s.algo = fs::ScaleAlgo::SharpBilinear;

                else if (v == L"lanczos3")
                    s.algo = fs::ScaleAlgo::Lanczos3;

                else if (v == L"fs1")
                    s.algo = fs::ScaleAlgo::FS1;

                else
                    throw std::runtime_error(
                        "Invalid algorithm");

            } else {

                throw std::runtime_error("Unknown option");
            }
        }

        // ----------------------------------------
        // Enumerate available windows
        // ----------------------------------------

        auto windows = fs::Engine::EnumerateTargets();

        if (list) {

            wprintf(L"\nAvailable windows:\n\n");

            for (const auto& w : windows) {

                RECT r{};
                GetWindowRect(w.hwnd, &r);

                wprintf(
                    L"HWND=%llu | %ldx%ld | "
                    L"Minimized=%ls | %ls | %ls\n",

                    static_cast<unsigned long long>(
                        reinterpret_cast<UINT_PTR>(w.hwnd)),

                    r.right - r.left,
                    r.bottom - r.top,

                    IsIconic(w.hwnd) ? L"Yes" : L"No",

                    w.exe.c_str(),
                    w.title.c_str()
                );
            }

            fflush(stdout);
            return 0;
        }

        // ----------------------------------------
        // Explicit HWND selection
        // ----------------------------------------

        if (explicitHwnd) {

            if (!IsWindow(explicitHwnd))
                throw std::runtime_error(
                    "Invalid window handle");

            s.targetHwnd = explicitHwnd;

            wchar_t title[1024]{};

            GetWindowTextW(
                explicitHwnd, title, 1024);

            s.targetTitle = title;
            s.targetExe = L"Explicit HWND";

            for (const auto& w : windows) {

                if (w.hwnd == explicitHwnd) {
                    s.targetExe = w.exe;
                    break;
                }
            }

        } else {

            // ------------------------------------
            // Automatic largest-window selection
            // ------------------------------------

            if (target.empty())
                throw std::runtime_error(
                    "Specify --target, --hwnd or --list");

            long long bestArea = 0;

            for (const auto& w : windows) {

                bool matches =
                    _wcsicmp(
                        w.exe.c_str(),
                        target.c_str()) == 0 ||

                    _wcsicmp(
                        w.exe.c_str(),
                        (target + L".exe").c_str()) == 0;

                if (!matches)
                    continue;

                long long area = WindowArea(w.hwnd);

                if (area <= 0)
                    continue;

                if (area > bestArea) {

                    bestArea = area;

                    s.targetHwnd = w.hwnd;
                    s.targetExe = w.exe;
                    s.targetTitle = w.title;
                }
            }
        }

        // ----------------------------------------
        // Validate selected window
        // ----------------------------------------

        if (!s.targetHwnd)
            throw std::runtime_error(
                "Target window not found");

        if (!IsWindow(s.targetHwnd))
            throw std::runtime_error(
                "Target window is invalid");

        if (IsIconic(s.targetHwnd))
            throw std::runtime_error(
                "Target window is minimized");

        if (!IsWindowVisible(s.targetHwnd))
            throw std::runtime_error(
                "Target window is not visible");

        RECT selectedRect{};

        if (!GetWindowRect(
                s.targetHwnd, &selectedRect)) {

            throw std::runtime_error(
                "Cannot read target dimensions");
        }

        wprintf(L"\nSelected target:\n");
        wprintf(L"--------------------------------\n");

        PrintWindowInfo(s.targetHwnd);

        wprintf(L"--------------------------------\n");

        LOGI(
            "CLI selected HWND=%llu, window=%ldx%ld, title=%ls",

            static_cast<unsigned long long>(
                reinterpret_cast<UINT_PTR>(s.targetHwnd)),

            selectedRect.right - selectedRect.left,
            selectedRect.bottom - selectedRect.top,
            s.targetTitle.c_str()
        );

        // ----------------------------------------
        // Register stop controls
        // ----------------------------------------

        SetConsoleCtrlHandler(CliControl, TRUE);

        if (!RegisterHotKey(
                nullptr,
                1,
                MOD_CONTROL | MOD_ALT | MOD_NOREPEAT,
                'S')) {

            throw std::runtime_error(
                "Could not register Ctrl+Alt+S");
        }

        wprintf(
            L"Target: %ls | FG: %ls | Quality: %ls\n",

            s.targetExe.c_str(),
            fs::Settings::FgModeName(s.fgMode),
            fs::Settings::FgQualityName(s.fgQuality)
        );

        wprintf(
            L"Starting in 5 seconds. Focus the target.\n"
            L"Ctrl+Alt+S or Ctrl+C stops.\n");

        fflush(stdout);

        for (int i = 0; i < 50 && !cliStop.load(); ++i)
            Sleep(100);

        // ----------------------------------------
        // Start capture engine
        // ----------------------------------------

        if (!cliStop.load()) {

            if (!IsWindow(s.targetHwnd))
                throw std::runtime_error(
                    "Target closed before capture");

            if (IsIconic(s.targetHwnd))
                throw std::runtime_error(
                    "Target minimized before capture");

            wprintf(L"\nWindow before capture:\n");
            PrintWindowInfo(s.targetHwnd);

            RECT captureRect{};

            if (!GetWindowRect(
                    s.targetHwnd, &captureRect)) {

                throw std::runtime_error(
                    "Cannot read capture dimensions");
            }

            LOGI(
                "CLI before capture HWND=%llu, window=%ldx%ld",

                static_cast<unsigned long long>(
                    reinterpret_cast<UINT_PTR>(s.targetHwnd)),

                captureRect.right - captureRect.left,
                captureRect.bottom - captureRect.top
            );

            if (!engine.Start(s.targetHwnd, s))
                throw std::runtime_error(
                    "Engine start failed; check flowscale.log");

            while (!cliStop.load() &&
                   IsWindow(s.targetHwnd) &&
                   !engine.TargetClosed() &&
                   engine.Running()) {

                MSG msg{};

                while (PeekMessageW(
                        &msg, nullptr, 0, 0, PM_REMOVE)) {

                    if (msg.message == WM_QUIT ||
                        (msg.message == WM_HOTKEY &&
                         msg.wParam == 1)) {

                        cliStop.store(true);

                    } else {

                        TranslateMessage(&msg);
                        DispatchMessageW(&msg);
                    }
                }

                Sleep(20);
            }
        }

        engine.Stop();

        UnregisterHotKey(nullptr, 1);
        SetConsoleCtrlHandler(CliControl, FALSE);

        wprintf(L"Stopped.\n");

        return 0;

    } catch (const std::exception& e) {

        engine.Stop();

        UnregisterHotKey(nullptr, 1);
        SetConsoleCtrlHandler(CliControl, FALSE);

        fwprintf(stderr, L"Error: %hs\n", e.what());

        return 1;
    }
}

} // namespace

int APIENTRY wWinMain(
    HINSTANCE inst,
    HINSTANCE,
    PWSTR,
    int show) {

    UNREFERENCED_PARAMETER(show);

    // Single instance.
    HANDLE mutex = CreateMutexW(
        nullptr,
        TRUE,
        L"FlowScale.SingleInstance");

    if (GetLastError() == ERROR_ALREADY_EXISTS) {

        if (mutex)
            CloseHandle(mutex);

        MessageBoxW(
            nullptr,
            L"FlowScale is already running.",
            L"FlowScale",
            MB_ICONINFORMATION);

        return 0;
    }

    // Per-monitor DPI awareness.
    SetProcessDpiAwarenessContext(
        DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // COM/WinRT apartment: MTA.
    try {

        winrt::init_apartment(
            winrt::apartment_type::multi_threaded);

    } catch (...) {
        // DDA and flow pipeline can work without WinRT.
    }

    fs::Log::OpenFile(
        fs::AppDataDir() + L"\\flowscale.log");

    LOGI("FlowScale %s starting", FS_VERSION);

    int argc = 0;

    wchar_t** argv = CommandLineToArgvW(
        GetCommandLineW(), &argc);

    int rc = 1;

    if (argv && argc > 1) {

        rc = RunCli(argc, argv);

    } else if (argv) {

        fs::App app;
        rc = app.Run(inst);
    }

    if (argv)
        LocalFree(argv);

    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }

    return rc;
}
