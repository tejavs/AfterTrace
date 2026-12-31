// Entry point of the browser version: the page's animation frame drives the same loop as main.cpp.
// Page address options for testing: ?auto (straight into a match), &bots=7, &skill=2, &scale=0.5 (3D resolution), &mute
#include "core/Config.h"
#include "core/Log.h"
#include "core/Paths.h"
#include "game/App.h"
#include "platform/Input.h"
#include "platform/Window.h"
#include "render/Renderer.h"
#include "web/PlatformWeb.h"

#include <emscripten.h>

#include <algorithm>
#include <vector>

using namespace at;

EM_JS(int, urlOption, (const char* name, int fallback), {
    const v = new URLSearchParams(location.search).get(UTF8ToString(name));
    return v === null ? fallback : !v ? 1 : parseInt(v);
});
EM_JS(double, urlNumber, (const char* name, double fallback), {
    const v = parseFloat(new URLSearchParams(location.search).get(UTF8ToString(name)));
    return isNaN(v) ? fallback : v;
});
EM_JS(void, reportStats, (double fps, double cpuAvg, double cpuWorst, double longest, int inMatch, int w, int h), {
    window.gameStats = {fps, cpuAvg, cpuWorst, longestFrame: longest, inMatch: !!inMatch, width: w, height: h,
                        memoryMB: Math.round(HEAP8.length / 1048576)};
});
EM_JS(int, packsArrived, (), { return window.packCount || 0; });
EM_JS(void, reportReady, (), { if (window.gameReady) window.gameReady(); });

namespace {

Config config;
Input input;
Window window;
Renderer renderer;
App* app = nullptr;
double previous = 0, accumulator = 0, startTime = 0;
bool first = true;
std::vector<double> cpu, gaps;
double statsAt = 0;

void frame() {
    const double begin = emscripten_get_now();
    const double now = begin / 1000.0, dt = 1.0 / 60.0;
    const double gap = now - previous;
    const double frameTime = std::min(gap, 0.25);
    previous = now;
    window.pumpMessages();
    if (window.consumeResized()) renderer.resize(window.width(), window.height());
    if (static int seen = 0; seen != packsArrived()) {
        seen = packsArrived();
        app->filesArrived();
    }
    app->frame();
    accumulator += frameTime;
    while (accumulator >= dt) {
        app->tick(static_cast<float>(dt));
        accumulator -= dt;
    }
    app->render(static_cast<float>(accumulator / dt), static_cast<float>(now - startTime));
    renderer.endFrame();
    input.endFrame();
    if (first) {
        first = false;
        reportReady();
    }
    cpu.push_back(emscripten_get_now() - begin);
    gaps.push_back(gap * 1000.0);
    if (now - statsAt >= 1.0) {
        double sum = 0, worst = 0, longest = 0;
        for (double c : cpu) sum += c, worst = std::max(worst, c);
        for (double g : gaps) longest = std::max(longest, g);
        reportStats(static_cast<double>(cpu.size()) / (now - statsAt), sum / static_cast<double>(cpu.size()), worst, longest,
                    app->inMatch(), window.width(), window.height());
        cpu.clear();
        gaps.clear();
        statsAt = now;
    }
}

} // namespace

int main() {
    loadUserFiles();
    logf("AFTERTRACE %s web starting", AT_VERSION_STRING);
    config.load(L"/assets/config/tuning.cfg");
    window.create(L"", 0, 0, &input);
    if (!renderer.init(nullptr, window.width(), window.height(), true)) {
        EM_ASM({ if (window.gameFailed) window.gameFailed('Your browser could not start WebGL 2.'); });
        return 1;
    }
    renderer.setRenderScale(static_cast<float>(urlNumber("scale", 1.0)));
    LaunchOptions options;
    options.mute = urlOption("mute", 0) != 0;
    options.autoWalk = urlOption("walk", 0) != 0;
    options.autoFire = urlOption("fire", 0) != 0;
    options.debugPlayers = urlOption("debug", 0) != 0;
    options.bots = urlOption("bots", -1);
    options.botSkill = urlOption("skill", -1);
    options.matchSeconds = static_cast<float>(urlNumber("seconds", -1));
    if (urlOption("auto", 0)) {
        options.practice = true;
        options.autoStartPlayers = 2;
    }
    app = new App;
    if (!app->init(&config, &renderer, &window, &input, L"/", L"/user/", options)) {
        EM_ASM({ if (window.gameFailed) window.gameFailed('The game data could not be loaded.'); });
        return 1;
    }
    startTime = previous = statsAt = emscripten_get_now() / 1000.0;
    emscripten_set_main_loop(frame, 0, 0);
    return 0;
}
