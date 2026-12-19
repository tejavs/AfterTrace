#pragma once
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace at {

// Flat "key = value" tuning file (assets/config/tuning.cfg). Lines starting with # are comments.
// Every balance value in the GDD lives here so it can be changed without rebuilding.
class Config {
public:
    bool load(const std::wstring& path);
    bool reload() { return load(path_); }

    float getFloat(const char* key, float fallback) const;
    int getInt(const char* key, int fallback) const;
    bool getBool(const char* key, bool fallback) const;
    std::string getString(const char* key, const std::string& fallback) const;

    // Writes these keys back into the file, keeping every other line and comment as it was.
    // Keys not yet in the file are appended. Also updates the in-memory values.
    bool saveValues(const std::vector<std::pair<std::string, std::string>>& values);

private:
    std::wstring path_;
    std::unordered_map<std::string, std::string> values_;
};

} // namespace at
