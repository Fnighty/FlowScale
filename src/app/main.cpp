// FlowScale entry point.
#include "app/App.h"
#include "core/Engine.h"
#include <cstdio>
#include <cmath>
#include <atomic>
#include <cwchar>
#include "util/Common.h"
#include "util/Log.h"
#include <shellapi.h>
#include <shlobj.h>
#include <winrt/base.h>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")

namespace {
// Fills fs::AppDataDir()/ShaderDir()/ModelsDir() results once.
struct Paths {
    std::wstring appData, shaderDir, modelsDir;
    Paths() {
        wchar_t base[MAX_PATH]{};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, base))) {
            appData = std::wstring(base) + L"\\FlowScale";
            CreateDirectoryW(appData.c_str(), nullptr);
        }
        wchar_t exe[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring dir = exe;
        const size_t slash = dir.find_last_of(L"\\/");
        if (slash != std::wstring::npos) dir.resize(slash);
        shaderDir = dir + L"\\shaders";
        modelsDir = dir + L"\\models";
        CreateDirectoryW(modelsDir.c_str(), nullptr);
    }
};
} // namespace

namespace fs {
static Paths g_paths;
std::wstring AppDataDir() { return g_paths.appData; }
std::wstring ShaderDir()  { return g_paths.shaderDir; }
std::wstring ModelsDir()  { return g_paths.modelsDir; }
std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring out(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n);
    return out;
}
std::string WideToUtf8(const std::wstring& s) {
    if (s.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}
} // namespace fs

namespace {
std::atomic<bool> cliStop{false};
BOOL WINAPI CliControl(DWORD event) {
    if (event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT) {
        cliStop.store(true); return TRUE;
    }
    return FALSE;
}
int RunCli(int argc, wchar_t** argv) {
    if (!AttachConsole(ATTACH_PARENT_PROCESS) && GetLastError() != ERROR_ACCESS_DENIED)
        AllocConsole();
    FILE* stream = nullptr;
    freopen_s(&stream, "CONOUT$", "w", stdout);
    freopen_s(&stream, "CONOUT$", "w", stderr);
    fs::Settings s;
    s.algo = fs::ScaleAlgo::Bilinear;
    s.scaleFactor = 1.0f;
    s.fgQuality = fs::FgQuality::Performance;
    s.casAmount = s.rcasAmount = 0;
    s.fpsCap = 30;
    std::wstring target;
    bool list = false;
    auto& engine = fs::Engine::I();
    try {
        for (int i = 1; i < argc; ++i) {
            std::wstring k = argv[i];
            if (k == L"--help") {
                puts("--list | --target NAME [--algo nearest|bilinear|sharp-bilinear|lanczos3|fs1] [--scale 0.25..6] [--fg off|x2|x3|x4] [--quality performance|balanced|quality] [--cas 0..1] [--rcas 0..1] [--fps-cap 0..1000] [--hud|--no-hud]");
                return 0;
            }
            if (k == L"--list") { list = true; continue; }
            if (k == L"--hud" || k == L"--no-hud") { s.showHud = k == L"--hud"; continue; }
            if (++i >= argc) throw std::runtime_error("Missing argument value");
            std::wstring v = argv[i];
            auto number = [&](float lo, float hi) {
                size_t n = 0; float x = std::stof(v, &n);
                if (n != v.size() || !std::isfinite(x) || x < lo || x > hi) throw std::runtime_error("Invalid numeric value");
                return x;
            };
            if (k == L"--target") target = v;
            else if (k == L"--scale") s.scaleFactor = number(.25f, 6.f);
            else if (k == L"--cas") s.casAmount = number(0,1);
            else if (k == L"--rcas") s.rcasAmount = number(0,1);
            else if (k == L"--fps-cap") { float x = number(0,1000); if (x != int(x)) throw std::runtime_error("FPS cap must be integer"); s.fpsCap = int(x); }
            else if (k == L"--fg") {
                if (v == L"off") s.fgMode = fs::FgMode::Off;
                else if (v == L"x2") s.fgMode = fs::FgMode::X2;
                else if (v == L"x3") s.fgMode = fs::FgMode::X3;
                else if (v == L"x4") s.fgMode = fs::FgMode::X4;
                else throw std::runtime_error("Invalid FG mode");
            } else if (k == L"--quality") {
                if (v == L"performance") s.fgQuality = fs::FgQuality::Performance;
                else if (v == L"balanced") s.fgQuality = fs::FgQuality::Balanced;
                else if (v == L"quality") s.fgQuality = fs::FgQuality::Quality;
                else throw std::runtime_error("Invalid quality");
            } else if (k == L"--algo") {
                if (v == L"nearest") s.algo = fs::ScaleAlgo::Nearest;
                else if (v == L"bilinear") s.algo = fs::ScaleAlgo::Bilinear;
                else if (v == L"sharp-bilinear") s.algo = fs::ScaleAlgo::SharpBilinear;
                else if (v == L"lanczos3") s.algo = fs::ScaleAlgo::Lanczos3;
                else if (v == L"fs1") s.algo = fs::ScaleAlgo::FS1;
                else throw std::runtime_error("Invalid algorithm");
            } else throw std::runtime_error("Unknown option");
        }
        auto windows = fs::Engine::EnumerateTargets();
        if (list) { for (const auto& w : windows) wprintf(L"%ls | %ls\n", w.exe.c_str(), w.title.c_str()); return 0; }
        if (target.empty()) throw std::runtime_error("Specify --target or --list");
        for (const auto& w : windows) {
            if (_wcsicmp(w.exe.c_str(), target.c_str()) == 0 || _wcsicmp(w.exe.c_str(), (target + L".exe").c_str()) == 0) {
                if (s.targetHwnd) throw std::runtime_error("Multiple matching windows; close extras");
                s.targetHwnd = w.hwnd; s.targetExe = w.exe; s.targetTitle = w.title;
            }
        }
        if (!s.targetHwnd) throw std::runtime_error("Target window not found");
        SetConsoleCtrlHandler(CliControl, TRUE);
        if (!RegisterHotKey(nullptr, 1, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'S')) throw std::runtime_error("Could not register Ctrl+Alt+S");
        wprintf(L"Target: %ls | FG: %ls | Quality: %ls\n", s.targetExe.c_str(), fs::Settings::FgModeName(s.fgMode), fs::Settings::FgQualityName(s.fgQuality));
        wprintf(L"Starting in 5 seconds. Focus the target. Ctrl+Alt+S or Ctrl+C stops.\n"); fflush(stdout);
        for (int i=0; i<50 && !cliStop.load(); ++i) Sleep(100);
        if (!cliStop.load()) {
            if (!engine.Start(s.targetHwnd, s)) throw std::runtime_error("Engine start failed; check flowscale.log");
            while (!cliStop.load() && IsWindow(s.targetHwnd) && !engine.TargetClosed() && engine.Running()) {
                MSG msg{};
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    if (msg.message == WM_QUIT || (msg.message == WM_HOTKEY && msg.wParam == 1)) cliStop.store(true);
                    else { TranslateMessage(&msg); DispatchMessageW(&msg); }
                }
                Sleep(20);
            }
        }
        engine.Stop();
        UnregisterHotKey(nullptr, 1);
        SetConsoleCtrlHandler(CliControl, FALSE);
        wprintf(L"Stopped.\n"); return 0;
    } catch (const std::exception& e) {
        engine.Stop(); UnregisterHotKey(nullptr, 1); SetConsoleCtrlHandler(CliControl, FALSE);
        fwprintf(stderr, L"Error: %hs\n", e.what()); return 1;
    }
}
}

int APIENTRY wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    UNREFERENCED_PARAMETER(show);

    // Single instance.
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"FlowScale.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(nullptr, L"FlowScale is already running.", L"FlowScale", MB_ICONINFORMATION);
        return 0;
    }

    // Per-monitor DPI awareness (topmost presenter geometry depends on it).
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // COM/WinRT apartment: MTA. Windows.Graphics.Capture factory activation
    // (RoGetActivationFactory / CreateFreeThreaded) needs an initialized
    // apartment, and MTA keeps the WGC threadpool handler free-threaded.
    try { winrt::init_apartment(winrt::apartment_type::multi_threaded); }
    catch (...) { /* keep going: DDA and the flow pipeline work without WinRT */ }

    fs::Log::OpenFile(fs::AppDataDir() + L"\\flowscale.log");
    LOGI("FlowScale %s starting", FS_VERSION);

    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    int rc = 1;
    if (argv && argc > 1) rc = RunCli(argc, argv);
    else if (argv) { fs::App app; rc = app.Run(inst); }
    if (argv) LocalFree(argv);

    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    return rc;
}
