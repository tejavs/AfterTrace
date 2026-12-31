// audio/Audio.h on the browser's Web Audio.
#include "audio/Audio.h"

#include "audio/Mix.h"
#include "core/Log.h"
#include "core/Paths.h"

#include <emscripten.h>

#include <fstream>
#include <sstream>

namespace at {

EM_JS(int, waInit, (), {
    const AC = window.AudioContext || window.webkitAudioContext;
    if (!AC) return 0;
    const ctx = new AC({latencyHint: 'interactive'});
    const master = ctx.createGain();
    master.connect(ctx.destination);
    Module.wa = {ctx, master, sounds: [], live: 0};
    // Browsers allow sound only after the player clicks or presses a key.
    for (const e of ['pointerdown', 'keydown', 'touchend'])
        window.addEventListener(e, () => { if (ctx.state !== 'running') ctx.resume(); }, true);
    return 1;
});
EM_JS(int, waLoad, (const int16_t* pcm, int n, int rate), {
    const wa = Module.wa;
    const b = wa.ctx.createBuffer(1, n, rate);
    const d = b.getChannelData(0);
    for (let i = 0, p = pcm >> 1; i < n; ++i) d[i] = HEAP16[p + i] / 32768;
    return wa.sounds.push(b) - 1;
});
EM_JS(void, waVolume, (float v), { if (Module.wa) Module.wa.master.gain.value = v; });
EM_JS(void, waPlay, (int id, float left, float right, float rate, float cutoff), {
    const wa = Module.wa;
    if (!wa || wa.ctx.state !== 'running' || wa.live >= 32) return;
    const c = wa.ctx, src = c.createBufferSource(), merge = c.createChannelMerger(2);
    src.buffer = wa.sounds[id];
    src.playbackRate.value = rate;
    let out = src;
    if (cutoff > 0) {
        const f = c.createBiquadFilter();
        f.type = 'lowpass';
        f.frequency.value = cutoff;
        out = src.connect(f);
    }
    [left, right].forEach((g, i) => {
        const n = c.createGain();
        n.gain.value = g;
        out.connect(n).connect(merge, 0, i);
    });
    merge.connect(wa.master);
    ++wa.live;
    src.onended = () => { --wa.live; merge.disconnect(); };
    src.start();
});

bool Audio::init(const std::wstring& folder, bool mute) {
    if (mute || !waInit()) return false;
    std::ifstream list(filePath(folder + L"sounds.cfg"));
    std::string line;
    while (std::getline(list, line)) {
        const size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
        std::string name, file;
        std::istringstream(line.substr(0, eq)) >> name;
        std::istringstream rest(line.substr(eq + 1));
        Sound s;
        rest >> s.volume >> s.jitter;
        s.ui = name.rfind("ui_", 0) == 0;
        while (rest >> file) {
            WavData w;
            std::string error;
            if (!loadWav(folder + std::wstring(file.begin(), file.end()), w, error)) {
                logf("Audio: %s: %s", file.c_str(), error.c_str());
                continue;
            }
            // The browser keeps the samples; `rate` holds the browser's number for this sound.
            WavData ref;
            ref.rate = static_cast<uint32_t>(waLoad(w.samples.data(), static_cast<int>(w.samples.size()), static_cast<int>(w.rate)));
            s.variants.push_back(ref);
        }
        if (!s.variants.empty()) sounds_[name] = std::move(s);
    }
    logf("Audio: %zu sounds", sounds_.size());
    return true;
}

void Audio::shutdown() {}

void Audio::setVolumes(float master, float effects) {
    effects_ = effects;
    waVolume(master);
}

float Audio::rand01() {
    rng_ = rng_ * 1664525u + 1013904223u;
    return static_cast<float>(rng_ >> 8) / 16777216.0f;
}

void Audio::play(const char* name, float volume) { start(name, volume * 0.7071f, volume * 0.7071f, false); }

void Audio::playAt(const char* name, Vec3 pos, bool echo, float volume) {
    const StereoGain g = positionalGain(listener_, listenerYaw_, pos);
    if (g.left + g.right > 0.001f) start(name, g.left * volume, g.right * volume, echo);
}

void Audio::start(const char* name, float left, float right, bool echo) {
    const auto it = sounds_.find(name);
    if (it == sounds_.end()) return;
    Sound& s = it->second;
    ++s.plays;
    const WavData& w = s.variants[static_cast<size_t>(rand01() * static_cast<float>(s.variants.size())) % s.variants.size()];
    const float gain = s.volume * (s.ui ? 1.0f : effects_);
    waPlay(static_cast<int>(w.rate), left * gain, right * gain, (echo ? 0.82f : 1.0f) * (1.0f + (rand01() * 2.0f - 1.0f) * s.jitter),
           echo ? 2600.0f : 0.0f);
}

} // namespace at
