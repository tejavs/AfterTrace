#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace at {

// 16-bit PCM mono sound. Every shipped sound is 44.1 kHz (tools/audio/make_sounds.py).
struct WavData {
    uint32_t rate = 0;
    std::vector<int16_t> samples;
};
bool parseWav(const std::string& bytes, WavData& out, std::string& error);
bool loadWav(const std::wstring& path, WavData& out, std::string& error);

} // namespace at
