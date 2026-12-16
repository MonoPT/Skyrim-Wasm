#pragma once

#include <cstdint>
#include <cstring>
#include <span>

namespace skyrim_wasm {

// AE 1.6.1170.0 Address Library ID for TESForm::LookupByID (CommonLibSSE-NG REL::ID(14617)).
inline constexpr std::uint64_t kAeIdLookupFormById = 14617;
inline constexpr std::uint8_t kFormTypeGlobal = 9;
inline constexpr std::size_t kTesFormTypeOffset = 0x1A;
inline constexpr std::size_t kTesGlobalValueOffset = 0x34;

// Parses Address Library format 2 (delta-encoded stream) and resolves target_id to its RVA.
inline bool LookupAddressLibraryOffset(std::span<const std::uint8_t> data,
                                       std::uint64_t target_id, std::uint64_t &out_rva) noexcept {
    std::size_t pos = 0;
    auto read_bytes = [&](void *dst, std::size_t n) noexcept -> bool {
        if (pos + n > data.size()) {
            return false;
        }
        std::memcpy(dst, data.data() + pos, n);
        pos += n;
        return true;
    };

    std::uint32_t format = 0;
    std::uint32_t ver[4]{};
    std::uint32_t name_len = 0;
    if (!read_bytes(&format, 4) || !read_bytes(ver, 16) || !read_bytes(&name_len, 4)) {
        return false;
    }
    if (format != 2 || name_len > 256 || pos + name_len + 8 > data.size()) {
        return false;
    }
    pos += name_len;

    std::uint32_t ptr_size = 0;
    std::uint32_t count = 0;
    if (!read_bytes(&ptr_size, 4) || !read_bytes(&count, 4) || ptr_size == 0) {
        return false;
    }

    auto read_delta = [&](std::uint8_t code, std::uint64_t prev,
                          std::uint64_t &out) noexcept -> bool {
        switch (code) {
        case 0:
            return read_bytes(&out, 8);
        case 1:
            out = prev + 1;
            return true;
        case 2: {
            std::uint8_t v = 0;
            if (!read_bytes(&v, 1)) {
                return false;
            }
            out = prev + v;
            return true;
        }
        case 3: {
            std::uint8_t v = 0;
            if (!read_bytes(&v, 1)) {
                return false;
            }
            out = prev - v;
            return true;
        }
        case 4: {
            std::uint16_t v = 0;
            if (!read_bytes(&v, 2)) {
                return false;
            }
            out = prev + v;
            return true;
        }
        case 5: {
            std::uint16_t v = 0;
            if (!read_bytes(&v, 2)) {
                return false;
            }
            out = prev - v;
            return true;
        }
        case 6: {
            std::uint16_t v = 0;
            if (!read_bytes(&v, 2)) {
                return false;
            }
            out = v;
            return true;
        }
        case 7: {
            std::uint32_t v = 0;
            if (!read_bytes(&v, 4)) {
                return false;
            }
            out = v;
            return true;
        }
        default:
            return false;
        }
    };

    std::uint64_t prev_id = 0;
    std::uint64_t prev_off = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        std::uint8_t tag = 0;
        if (!read_bytes(&tag, 1)) {
            return false;
        }
        const std::uint8_t lo = tag & 0x0f;
        const std::uint8_t hi = (tag >> 4) & 0x0f;
        if (!read_delta(lo, prev_id, prev_id)) {
            return false;
        }
        const bool scaled = (hi & 0x08) != 0;
        const std::uint64_t prev_scaled = scaled ? (prev_off / ptr_size) : prev_off;
        std::uint64_t val = 0;
        if (!read_delta(hi & 0x07, prev_scaled, val)) {
            return false;
        }
        prev_off = scaled ? (val * ptr_size) : val;
        if (prev_id == target_id) {
            out_rva = prev_off;
            return true;
        }
    }
    return false;
}

} // namespace skyrim_wasm
