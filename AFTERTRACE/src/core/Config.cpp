#include "core/Config.h"
#include "core/Log.h"
#include "core/Paths.h"

#include <cstdlib>
#include <fstream>

namespace at {

static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return {};
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool Config::load(const std::wstring& path) {
    path_ = path;
    std::ifstream in(filePath(path));
    if (!in) {
        logf("Config: %ls not found, using defaults", path.substr(path.find_last_of(L"\\/") + 1).c_str());
        return false;
    }
    values_.clear();
    std::string line;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) {
            logf("Config: line %d has no '=', ignored", lineNo);
            continue;
        }
        std::string key = trim(line.substr(0, eq));
        std::string value = trim(line.substr(eq + 1));
        size_t hash = value.find('#');
        if (hash != std::string::npos) value = trim(value.substr(0, hash));
        values_[key] = value;
    }
    logf("Config: loaded %zu values", values_.size());
    return true;
}

float Config::getFloat(const char* key, float fallback) const {
    auto it = values_.find(key);
    return it == values_.end() ? fallback : static_cast<float>(std::atof(it->second.c_str()));
}

int Config::getInt(const char* key, int fallback) const {
    auto it = values_.find(key);
    return it == values_.end() ? fallback : std::atoi(it->second.c_str());
}

bool Config::getBool(const char* key, bool fallback) const {
    auto it = values_.find(key);
    if (it == values_.end()) return fallback;
    const std::string& v = it->second;
    return v == "1" || v == "true" || v == "yes" || v == "on";
}

bool Config::saveValues(const std::vector<std::pair<std::string, std::string>>& values) {
    std::vector<std::string> lines;
    {
        std::ifstream in(filePath(path_));
        std::string line;
        while (std::getline(in, line)) lines.push_back(line);
    }
    std::vector<bool> written(values.size(), false);
    for (std::string& line : lines) {
        std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(line.substr(0, eq));
        for (size_t i = 0; i < values.size(); ++i) {
            if (values[i].first != key) continue;
            size_t hash = line.find('#', eq);
            std::string comment = hash == std::string::npos ? "" : "   " + line.substr(hash);
            line = line.substr(0, eq + 1) + " " + values[i].second + comment;
            written[i] = true;
        }
    }
    for (size_t i = 0; i < values.size(); ++i)
        if (!written[i]) lines.push_back(values[i].first + " = " + values[i].second);

    std::ofstream out(filePath(path_), std::ios::trunc);
    if (!out) return false;
    for (const std::string& line : lines) out << line << "\n";
    for (const auto& kv : values) values_[kv.first] = kv.second;
    return true;
}

std::string Config::getString(const char* key, const std::string& fallback) const {
    auto it = values_.find(key);
    return it == values_.end() ? fallback : it->second;
}

} // namespace at
