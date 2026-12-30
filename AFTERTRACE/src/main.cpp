// AFTERTRACE — native Windows LAN party game (no game engine).
// Entry point: window, renderer, fixed-rate simulation loop.
//
// Command-line switches (for testing; players just double-click the exe):
//   --name <name>            player name for this run
//   --host                   host a session immediately
//   --join <ip[:port]>       join a host immediately
//   --autostart <n>          host: start the match once n players are in and ready
//   --ready                  client: mark ready on joining
//   --walk                   hold W during the match
//   --fire                   hold the trigger during the match
//   --scan-at <s>            use Pulse Scan s seconds into the match
//   --clone-at <s>           use Phantom Clone s seconds into the match
//   --grenade-at <s>         throw a Snare Grenade s seconds into the match (if carrying one)
//   --weapons <a> <b>        weapons 0..2 (Pulse Pistol, Scatter Blaster, Rail Shooter)
//   --portable               keep settings, logs and screenshots next to the exe (testing)
//   --record <folder> <n>    save n frames at 15 per second from --shot-at-match on, then exit (page GIF)
//   --promo                  hide the status line, hints and tips (store screenshots)
//   --debug-players          host: show live player positions (testing only)
//   --screenshot <file.png>  save a frame and exit (after --frames n, default 30)
//   --shot-at-match <s>      ...or once the match has run this many seconds
//   --look-yaw <deg>         face this direction at match start (testing)
//   --look-pitch <deg>       look up (+) or down (-) at match start (testing)
//   --test-grenades <n>      host: everyone spawns with n Snare Grenades (testing)
//   --outfit <n>             character outfit 0..10 (also saved in user.cfg)
//   --map <file>             host: map to select in the lobby (e.g. test_arena.map)
//   --preview-anim <n>       lobby preview plays animation n (CharAnim order; testing)

#include "core/Config.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "game/App.h"
#include "platform/Input.h"
#include "platform/Window.h"
#include "render/Renderer.h"

#include <windows.h>
#include <shellapi.h>
#include <timeapi.h>
#include <algorithm>
#include <cwchar>
#include <iterator>
#include <string>

using namespace at;

namespace {

double nowSeconds() {
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) / static_cast<double>(freq.QuadPart);
}

int fail(const wchar_t* what) {
    logf("Fatal: %ls", what);
    MessageBoxW(nullptr, what, L"AFTERTRACE", MB_ICONERROR | MB_OK);
    return 1;
}

std::string narrow(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);  // WIC screenshots

    LaunchOptions options;
    std::wstring autoScreenshot;
    int screenshotFrame = 30;
    bool portable = false;
    std::wstring recordDir;
    int recordFrames = 0;
    float screenshotMatchSeconds = -1;  // if set: take the screenshot this long after the match starts
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        for (int i = 1; argv && i < argc; ++i) {
            std::wstring a = argv[i];
            bool hasNext = i + 1 < argc;
            if (a == L"--screenshot" && hasNext) autoScreenshot = argv[++i];
            else if (a == L"--frames" && hasNext) screenshotFrame = _wtoi(argv[++i]);
            else if (a == L"--name" && hasNext) options.name = narrow(argv[++i]);
            else if (a == L"--host") options.host = true;
            else if (a == L"--practice") options.practice = true;
            else if (a == L"--mute") options.mute = true;
            else if (a == L"--map-view") options.mapView = true;
            else if (a == L"--rounds" && hasNext) options.rounds = _wtoi(argv[++i]);
            else if (a == L"--settings" && hasNext) options.settingsTab = _wtoi(argv[++i]);
            else if (a == L"--bots" && hasNext) options.bots = _wtoi(argv[++i]);
            else if (a == L"--bot-skill" && hasNext) options.botSkill = _wtoi(argv[++i]);
            else if (a == L"--join" && hasNext) options.join = narrow(argv[++i]);
            else if (a == L"--autostart" && hasNext) options.autoStartPlayers = _wtoi(argv[++i]);
            else if (a == L"--ready") options.autoReady = true;
            else if (a == L"--walk") options.autoWalk = true;
            else if (a == L"--fire") options.autoFire = true;
            else if (a == L"--how-to-play" && hasNext) options.howToPage = _wtoi(argv[++i]);
            else if (a == L"--match-seconds" && hasNext) options.matchSeconds = static_cast<float>(_wtof(argv[++i]));
            else if (a == L"--scan-at" && hasNext) options.autoScanAt = static_cast<float>(_wtof(argv[++i]));
            else if (a == L"--test-hits" && hasNext) options.testHitsAt = static_cast<float>(_wtof(argv[++i]));
            else if (a == L"--clone-at" && hasNext) options.autoCloneAt = static_cast<float>(_wtof(argv[++i]));
            else if (a == L"--grenade-at" && hasNext) options.autoGrenadeAt = static_cast<float>(_wtof(argv[++i]));
            else if (a == L"--weapons" && i + 2 < argc) {
                options.loadoutA = _wtoi(argv[++i]);
                options.loadoutB = _wtoi(argv[++i]);
            }
            else if (a == L"--portable") portable = true;
            else if (a == L"--credits") options.credits = true;
            else if (a == L"--record" && i + 2 < argc) {
                recordDir = argv[++i];
                recordFrames = _wtoi(argv[++i]);
            }
            else if (a == L"--promo") options.promo = true;
            else if (a == L"--debug-players") options.debugPlayers = true;
            else if (a == L"--shot-at-match" && hasNext) screenshotMatchSeconds = static_cast<float>(_wtof(argv[++i]));
            else if (a == L"--look-yaw" && hasNext) options.lookYawDeg = static_cast<float>(_wtof(argv[++i]));
            else if (a == L"--look-pitch" && hasNext) options.lookPitchDeg = static_cast<float>(_wtof(argv[++i]));
            else if (a == L"--test-grenades" && hasNext) options.testGrenades = _wtoi(argv[++i]);
            else if (a == L"--outfit" && hasNext) options.outfit = _wtoi(argv[++i]);
            else if (a == L"--preview-anim" && hasNext) options.previewAnim = _wtoi(argv[++i]);
            else if (a == L"--map" && hasNext) {
                for (const wchar_t* c = argv[++i]; *c; ++c) options.map.push_back(static_cast<char>(*c & 0x7F));
            }
        }
        LocalFree(argv);
    }

    const std::wstring base = exeDir();
    const std::wstring user = portable ? base : userDir();
    if (!portable) {  // versions before 1.0.0 kept the settings next to the exe
        CopyFileW((base + L"user.cfg").c_str(), (user + L"user.cfg").c_str(), TRUE);
    }
    // Several copies may run from one folder while testing: give each its own log.
    std::wstring logName = L"aftertrace.log";
    if (!options.name.empty()) logName = L"aftertrace_" + std::wstring(options.name.begin(), options.name.end()) + L".log";
    logInit(user + logName);
    logf("AFTERTRACE %s starting", AT_VERSION_STRING);

    Config config;
    config.load(base + L"assets\\config\\tuning.cfg");

    Input input;
    Window window;
    wchar_t title[160];
    swprintf(title, std::size(title), L"%ls  %hs", kGameTitle, AT_VERSION_STRING);
    if (!window.create(title, config.getInt("render.width", 1600), config.getInt("render.height", 900), &input))
        return fail(L"Could not create the game window.");

    Renderer renderer;
    if (!renderer.init(window.hwnd(), window.width(), window.height(), config.getBool("render.vsync", true)))
        return fail(L"Could not start Direct3D 11. Check that your graphics drivers are up to date.");

    App app;
    if (!app.init(&config, &renderer, &window, &input, base, user, options))
        return fail(L"Could not load game data. Make sure the 'assets' folder is next to AFTERTRACE.exe.");

    timeBeginPeriod(1);
    const double startTime = nowSeconds();
    double previous = startTime;
    double accumulator = 0;
    double fpsTimer = 0;
    int fpsFrames = 0;
    int frameCount = 0;
    int recordedCount = 0;

    while (window.pumpMessages() && !app.quitRequested()) {
        const double tickRate = std::clamp(config.getFloat("sim.tick_rate", 60.0f), 10.0f, 240.0f);
        const double dt = 1.0 / tickRate;
        const double now = nowSeconds();
        const double frameTime = std::min(now - previous, 0.25);  // avoid spiral after a stall
        previous = now;

        if (input.pressed(VK_F5) && !app.inMatch()) {
            config.reload();
            logf("Reloaded tuning values (movement changes apply from the next match)");
        }
        if (window.consumeResized()) renderer.resize(window.width(), window.height());

        app.frame();
        accumulator += frameTime;
        while (accumulator >= dt) {
            app.tick(static_cast<float>(dt));
            accumulator -= dt;
        }

        if (!window.minimized()) {
            app.render(static_cast<float>(accumulator / dt), static_cast<float>(now - startTime));
            ++frameCount;
            if (input.pressed(VK_F12)) {
                SYSTEMTIME t;
                GetLocalTime(&t);
                wchar_t name[64];
                swprintf(name, std::size(name), L"screenshot_%04d%02d%02d_%02d%02d%02d.png", t.wYear, t.wMonth,
                         t.wDay, t.wHour, t.wMinute, t.wSecond);
                renderer.saveScreenshot(user + name);
            }
            const bool autoShotNow =
                !autoScreenshot.empty() && (screenshotMatchSeconds >= 0 ? app.matchSeconds() >= screenshotMatchSeconds
                                                                         : frameCount == screenshotFrame);
            if (autoShotNow) renderer.saveScreenshot(autoScreenshot);
            bool recorded = false;
            if (!recordDir.empty() && app.matchSeconds() >= screenshotMatchSeconds + recordedCount / 15.0f) {
                wchar_t frame[32];
                swprintf(frame, std::size(frame), L"\\f%04d.png", recordedCount);
                renderer.saveScreenshot(recordDir + frame);
                recorded = ++recordedCount >= recordFrames;
            }
            renderer.endFrame();
            if (autoShotNow || recorded) break;
        } else {
            Sleep(10);
        }
        input.endFrame();

        ++fpsFrames;
        fpsTimer += frameTime;
        if (fpsTimer >= 0.5) {
            swprintf(title, std::size(title), L"%ls  %hs  |  %d FPS", kGameTitle, AT_VERSION_STRING,
                     static_cast<int>(fpsFrames / fpsTimer + 0.5));
            window.setTitle(title);
            fpsFrames = 0;
            fpsTimer = 0;
        }
    }

    timeEndPeriod(1);
    app.shutdown();
    renderer.shutdown();
    window.destroy();
    CoUninitialize();
    logf("Clean shutdown");
    return 0;
}
