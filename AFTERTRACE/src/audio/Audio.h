#pragma once
// Sound effects through XAudio2 (part of Windows 10/11). Sounds are listed in assets/audio/sounds.cfg.
// Without a sound device, or with files missing, every call does nothing and the game runs on.
#include "asset/Wav.h"
#include "core/Math.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

struct IXAudio2;
struct IXAudio2MasteringVoice;
struct IXAudio2SourceVoice;

namespace at {

class Audio {
public:
    ~Audio() { shutdown(); }
    bool init(const std::wstring& folder, bool mute);
    void shutdown();

    // 0..1 each. Master covers everything; effects leaves out the menu sounds ("ui_...").
    void setVolumes(float master, float effects);
    void setListener(Vec3 pos, float yaw) {
        listener_ = pos;
        listenerYaw_ = yaw;
    }

    void play(const char* name, float volume = 1.0f);
    // From a place in the world. `echo`: lower and muffled, so an echo never sounds like something live.
    void playAt(const char* name, Vec3 pos, bool echo = false, float volume = 1.0f);

private:
    struct Sound {
        float volume = 1, jitter = 0;
        bool ui = false;
        std::vector<WavData> variants;
        uint32_t plays = 0;
    };
    struct Voice {
        IXAudio2SourceVoice* voice = nullptr;
        uint64_t started = 0;
    };
    void start(const char* name, float left, float right, bool echo);
    float rand01();

    IXAudio2* engine_ = nullptr;
    IXAudio2MasteringVoice* master_ = nullptr;
    uint32_t channels_ = 2;
    std::vector<Voice> voices_;
    std::unordered_map<std::string, Sound> sounds_;
    float effects_ = 1;
    Vec3 listener_;
    float listenerYaw_ = 0;
    uint64_t counter_ = 0;
    uint32_t rng_ = 1;
};

} // namespace at
