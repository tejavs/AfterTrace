#include "asset/Wav.h"
#include "core/Paths.h"

#include <cstring>
#include <fstream>
#include <iterator>

namespace at {

bool parseWav(const std::string& b, WavData& out, std::string& error) {
    auto u16 = [&](size_t at) { uint16_t v; std::memcpy(&v, b.data() + at, 2); return v; };
    auto u32 = [&](size_t at) { uint32_t v; std::memcpy(&v, b.data() + at, 4); return v; };
    if (b.size() < 12 || b.compare(0, 4, "RIFF") != 0 || b.compare(8, 4, "WAVE") != 0) {
        error = "not a WAV file";
        return false;
    }
    WavData w;
    for (size_t at = 12; at + 8 <= b.size();) {
        const std::string id = b.substr(at, 4);
        const size_t size = u32(at + 4);
        at += 8;
        if (size > b.size() - at) {
            error = "cut off";
            return false;
        }
        if (id == "fmt " && size >= 16) {
            if (u16(at) != 1 || u16(at + 2) != 1 || u16(at + 14) != 16) {
                error = "must be 16-bit PCM mono";
                return false;
            }
            w.rate = u32(at + 4);
        } else if (id == "data") {
            w.samples.resize(size / 2);
            if (!w.samples.empty()) std::memcpy(w.samples.data(), b.data() + at, w.samples.size() * 2);
        }
        at += size + (size & 1);
    }
    if (w.rate == 0 || w.samples.empty()) {
        error = "no sound data";
        return false;
    }
    out = std::move(w);
    return true;
}

bool loadWav(const std::wstring& path, WavData& out, std::string& error) {
    std::ifstream in(filePath(path), std::ios::binary);
    if (!in) {
        error = "cannot read file";
        return false;
    }
    return parseWav(std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()), out, error);
}

} // namespace at
