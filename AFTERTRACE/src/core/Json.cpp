#include "core/Json.h"

#include <cstdlib>
#include <cstring>

namespace at {

namespace {
const Json kNull;
}

class JsonParser {
public:
    JsonParser(std::string_view s) : s_(s) {}

    bool parseValue(Json& out, int depth) {
        if (depth > 256) return fail("nesting too deep");
        skipWs();
        if (pos_ >= s_.size()) return fail("unexpected end");
        char c = s_[pos_];
        if (c == '{') return parseObject(out, depth);
        if (c == '[') return parseArray(out, depth);
        if (c == '"') {
            out.type_ = Json::Type::String;
            return parseString(out.string_);
        }
        if (c == 't' && s_.substr(pos_, 4) == "true") {
            pos_ += 4;
            out.type_ = Json::Type::Bool;
            out.bool_ = true;
            return true;
        }
        if (c == 'f' && s_.substr(pos_, 5) == "false") {
            pos_ += 5;
            out.type_ = Json::Type::Bool;
            out.bool_ = false;
            return true;
        }
        if (c == 'n' && s_.substr(pos_, 4) == "null") {
            pos_ += 4;
            out.type_ = Json::Type::Null;
            return true;
        }
        return parseNumber(out);
    }

    bool atEnd() {
        skipWs();
        return pos_ == s_.size();
    }
    std::string error;

private:
    bool fail(const char* what) {
        if (error.empty()) error = std::string(what) + " at byte " + std::to_string(pos_);
        return false;
    }
    void skipWs() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\n' || s_[pos_] == '\r' || s_[pos_] == '\t')) ++pos_;
    }
    bool parseObject(Json& out, int depth) {
        out.type_ = Json::Type::Object;
        ++pos_;
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            return true;
        }
        for (;;) {
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != '"') return fail("expected key");
            std::string key;
            if (!parseString(key)) return false;
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != ':') return fail("expected ':'");
            ++pos_;
            out.members_.emplace_back(std::move(key), Json{});
            if (!parseValue(out.members_.back().second, depth + 1)) return false;
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < s_.size() && s_[pos_] == '}') {
                ++pos_;
                return true;
            }
            return fail("expected ',' or '}'");
        }
    }
    bool parseArray(Json& out, int depth) {
        out.type_ = Json::Type::Array;
        ++pos_;
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            return true;
        }
        for (;;) {
            out.items_.emplace_back();
            if (!parseValue(out.items_.back(), depth + 1)) return false;
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < s_.size() && s_[pos_] == ']') {
                ++pos_;
                return true;
            }
            return fail("expected ',' or ']'");
        }
    }
    static void appendUtf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) out += static_cast<char>(cp);
        else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    bool hex4(uint32_t& v) {
        if (pos_ + 4 > s_.size()) return fail("bad \\u escape");
        v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else return fail("bad hex digit");
        }
        return true;
    }
    bool parseString(std::string& out) {
        ++pos_;  // opening quote
        for (;;) {
            if (pos_ >= s_.size()) return fail("unterminated string");
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (pos_ >= s_.size()) return fail("bad escape");
            char e = s_[pos_++];
            switch (e) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                uint32_t cp;
                if (!hex4(cp)) return false;
                if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 6 <= s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                    pos_ += 2;
                    uint32_t lo;
                    if (!hex4(lo)) return false;
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                }
                appendUtf8(out, cp);
                break;
            }
            default: return fail("bad escape");
            }
        }
    }
    bool parseNumber(Json& out) {
        size_t start = pos_;
        while (pos_ < s_.size() && std::strchr("+-0123456789.eE", s_[pos_]) && s_[pos_] != '\0') ++pos_;
        if (pos_ == start) return fail("unexpected character");
        std::string tmp(s_.substr(start, pos_ - start));
        char* end = nullptr;
        out.number_ = std::strtod(tmp.c_str(), &end);
        if (end != tmp.c_str() + tmp.size()) return fail("bad number");
        out.type_ = Json::Type::Number;
        return true;
    }

    std::string_view s_;
    size_t pos_ = 0;
};

bool Json::parse(std::string_view text, Json& out, std::string* error) {
    out = Json{};
    JsonParser p(text);
    bool ok = p.parseValue(out, 0) && p.atEnd();
    if (!ok && error) *error = p.error.empty() ? "trailing data" : p.error;
    return ok;
}

const Json& Json::operator[](std::string_view key) const {
    if (type_ == Type::Object)
        for (const auto& m : members_)
            if (m.first == key) return m.second;
    return kNull;
}

bool Json::has(std::string_view key) const {
    if (type_ == Type::Object)
        for (const auto& m : members_)
            if (m.first == key) return true;
    return false;
}

const Json& Json::operator[](size_t index) const {
    if (type_ == Type::Array && index < items_.size()) return items_[index];
    return kNull;
}

} // namespace at
