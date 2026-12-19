#pragma once
// Minimal JSON reader (enough for glTF). Parses into a tree of Json values.

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace at {

class Json {
public:
    enum class Type : uint8_t { Null, Bool, Number, String, Array, Object };

    static bool parse(std::string_view text, Json& out, std::string* error = nullptr);

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isObject() const { return type_ == Type::Object; }
    bool isArray() const { return type_ == Type::Array; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }

    // Object access: missing keys return a shared null value.
    const Json& operator[](std::string_view key) const;
    bool has(std::string_view key) const;
    // Array access: out of range returns null.
    const Json& operator[](size_t index) const;
    size_t size() const { return type_ == Type::Array ? items_.size() : (type_ == Type::Object ? members_.size() : 0); }
    const std::vector<Json>& items() const { return items_; }
    const std::vector<std::pair<std::string, Json>>& members() const { return members_; }

    double num(double fallback = 0) const { return type_ == Type::Number ? number_ : fallback; }
    int integer(int fallback = 0) const { return type_ == Type::Number ? static_cast<int>(number_) : fallback; }
    float f(float fallback = 0) const { return type_ == Type::Number ? static_cast<float>(number_) : fallback; }
    bool boolean(bool fallback = false) const { return type_ == Type::Bool ? bool_ : fallback; }
    const std::string& str() const { return string_; }

private:
    friend class JsonParser;
    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0;
    std::string string_;
    std::vector<Json> items_;
    std::vector<std::pair<std::string, Json>> members_;
};

} // namespace at
