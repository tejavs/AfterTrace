#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace at::net {

// Little-endian binary writer for network messages (all target PCs are x64 Windows).
class ByteWriter {
public:
    void u8(uint8_t v) { buf_.push_back(v); }
    void i8(int8_t v) { u8(static_cast<uint8_t>(v)); }
    void u16(uint16_t v) { raw(&v, sizeof(v)); }
    void u32(uint32_t v) { raw(&v, sizeof(v)); }
    void f32(float v) { raw(&v, sizeof(v)); }
    void boolean(bool v) { u8(v ? 1 : 0); }
    void str(const std::string& s) {  // max 255 bytes
        size_t n = s.size() > 255 ? 255 : s.size();
        u8(static_cast<uint8_t>(n));
        raw(s.data(), n);
    }
    void raw(const void* p, size_t n) {
        const auto* b = static_cast<const uint8_t*>(p);
        buf_.insert(buf_.end(), b, b + n);
    }
    const std::vector<uint8_t>& data() const { return buf_; }

private:
    std::vector<uint8_t> buf_;
};

// Bounds-checked reader: any read past the end fails and leaves ok() == false.
class ByteReader {
public:
    ByteReader(const void* data, size_t size) : p_(static_cast<const uint8_t*>(data)), n_(size) {}

    bool u8(uint8_t& v) { return raw(&v, 1); }
    bool i8(int8_t& v) { return raw(&v, 1); }
    bool u16(uint16_t& v) { return raw(&v, sizeof(v)); }
    bool u32(uint32_t& v) { return raw(&v, sizeof(v)); }
    bool f32(float& v) { return raw(&v, sizeof(v)); }
    bool boolean(bool& v) {
        uint8_t b = 0;
        if (!u8(b)) return false;
        v = b != 0;
        return true;
    }
    bool str(std::string& s) {
        uint8_t len = 0;
        if (!u8(len) || pos_ + len > n_) return fail();
        s.assign(reinterpret_cast<const char*>(p_ + pos_), len);
        pos_ += len;
        return true;
    }
    bool raw(void* out, size_t n) {
        if (!ok_ || pos_ + n > n_) return fail();
        std::memcpy(out, p_ + pos_, n);
        pos_ += n;
        return true;
    }
    bool ok() const { return ok_; }
    bool atEnd() const { return pos_ == n_; }

private:
    bool fail() { ok_ = false; return false; }
    const uint8_t* p_;
    size_t n_;
    size_t pos_ = 0;
    bool ok_ = true;
};

} // namespace at::net
