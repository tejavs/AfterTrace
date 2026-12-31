#include "audio/Audio.h"

#include "audio/Mix.h"
#include "core/Log.h"
#include "core/Paths.h"

#include <windows.h>
#include <xaudio2.h>

#include <fstream>
#include <sstream>

namespace at {

namespace {
constexpr size_t kVoices = 32;         // sounds at the same time; the oldest one gives way
constexpr uint32_t kRate = 44100;
constexpr float kEchoPitch = 0.82f;
constexpr float kEchoCutoffHz = 2600.0f;
}

bool Audio::init(const std::wstring& folder, bool mute) {
    std::ifstream list(filePath(folder + L"sounds.cfg"));
    std::string line;
    size_t files = 0;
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
            if (!loadWav(folder + std::wstring(file.begin(), file.end()), w, error) || w.rate != kRate) {
                logf("Audio: %s: %s", file.c_str(), error.empty() ? "must be 44.1 kHz" : error.c_str());
                continue;
            }
            s.variants.push_back(std::move(w));
            ++files;
        }
        if (!s.variants.empty()) sounds_[name] = std::move(s);
    }
    if (mute) {
        logf("Audio: muted (--mute)");
        return false;
    }
    if (FAILED(XAudio2Create(&engine_, 0, XAUDIO2_DEFAULT_PROCESSOR)) || FAILED(engine_->CreateMasteringVoice(&master_))) {
        logf("Audio: no sound device, playing without sound");
        shutdown();
        return false;
    }
    XAUDIO2_VOICE_DETAILS details{};
    master_->GetVoiceDetails(&details);
    channels_ = details.InputChannels;

    WAVEFORMATEX fmt{};
    fmt.wFormatTag = WAVE_FORMAT_PCM;
    fmt.nChannels = 1;
    fmt.nSamplesPerSec = kRate;
    fmt.wBitsPerSample = 16;
    fmt.nBlockAlign = 2;
    fmt.nAvgBytesPerSec = kRate * 2;
    for (size_t i = 0; i < kVoices; ++i) {
        Voice v;
        if (FAILED(engine_->CreateSourceVoice(&v.voice, &fmt, XAUDIO2_VOICE_USEFILTER, 2.0f))) break;
        voices_.push_back(v);
    }
    rng_ = GetTickCount() | 1u;
    logf("Audio: %zu sounds (%zu files), %u output channels", sounds_.size(), files, channels_);
    return !voices_.empty();
}

void Audio::shutdown() {
    uint32_t total = 0;
    std::string used;
    for (const auto& [name, s] : sounds_)
        if (s.plays) {
            total += s.plays;
            used += " " + name + ":" + std::to_string(s.plays);
        }
    if (total) logf("Audio: played %u sounds:%s", total, used.c_str());
    // Voices first: they still read the sample memory.
    for (Voice& v : voices_) v.voice->DestroyVoice();
    voices_.clear();
    if (master_) master_->DestroyVoice();
    master_ = nullptr;
    if (engine_) engine_->Release();
    engine_ = nullptr;
    sounds_.clear();
}

void Audio::setVolumes(float master, float effects) {
    effects_ = effects;
    if (master_) master_->SetVolume(master);
}

float Audio::rand01() {
    rng_ = rng_ * 1664525u + 1013904223u;
    return static_cast<float>(rng_ >> 8) / 16777216.0f;
}

void Audio::play(const char* name, float volume) { start(name, volume * 0.7071f, volume * 0.7071f, false); }

void Audio::playAt(const char* name, Vec3 pos, bool echo, float volume) {
    const StereoGain g = positionalGain(listener_, listenerYaw_, pos);
    if (g.left + g.right <= 0.001f) return;
    start(name, g.left * volume, g.right * volume, echo);
}

void Audio::start(const char* name, float left, float right, bool echo) {
    const auto it = sounds_.find(name);
    if (it == sounds_.end()) return;
    Sound& s = it->second;
    ++s.plays;
    if (voices_.empty()) return;

    Voice* pick = nullptr;
    for (Voice& v : voices_) {
        XAUDIO2_VOICE_STATE st;
        v.voice->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        if (st.BuffersQueued == 0) {
            pick = &v;
            break;
        }
        if (!pick || v.started < pick->started) pick = &v;
    }
    pick->voice->Stop();
    pick->voice->FlushSourceBuffers();
    pick->started = ++counter_;

    const WavData& w = s.variants[static_cast<size_t>(rand01() * static_cast<float>(s.variants.size())) % s.variants.size()];
    const float gain = s.volume * (s.ui ? 1.0f : effects_);
    float matrix[XAUDIO2_MAX_AUDIO_CHANNELS] = {};
    if (channels_ == 1) {
        matrix[0] = (left + right) * 0.7071f * gain;
    } else {
        matrix[0] = left * gain;
        matrix[1] = right * gain;
    }
    pick->voice->SetOutputMatrix(master_, 1, channels_, matrix);
    pick->voice->SetFrequencyRatio((echo ? kEchoPitch : 1.0f) * (1.0f + (rand01() * 2.0f - 1.0f) * s.jitter));
    XAUDIO2_FILTER_PARAMETERS filter{LowPassFilter, 1.0f, 1.0f};  // wide open
    if (echo) filter.Frequency = 2.0f * std::sin(3.14159265f * kEchoCutoffHz / static_cast<float>(kRate));
    pick->voice->SetFilterParameters(&filter);

    XAUDIO2_BUFFER buf{};
    buf.Flags = XAUDIO2_END_OF_STREAM;
    buf.AudioBytes = static_cast<UINT32>(w.samples.size() * 2);
    buf.pAudioData = reinterpret_cast<const BYTE*>(w.samples.data());
    if (SUCCEEDED(pick->voice->SubmitSourceBuffer(&buf))) pick->voice->Start();
}

} // namespace at
