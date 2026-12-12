// Little-endian чтение/запись (спека 2.1, 3.1).
#ifndef EYEVM_COMPILER_BYTEIO_HPP
#define EYEVM_COMPILER_BYTEIO_HPP

#include <bit>
#include <cstdint>
#include <span>
#include <vector>

namespace eyevm::compiler {

inline void appendU16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
}

inline void appendU32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>((v >> (8u * i)) & 0xFFu));
    }
}

inline void appendU64(std::vector<std::uint8_t>& out, std::uint64_t v) {
    for (unsigned i = 0; i < 8; ++i) {
        out.push_back(static_cast<std::uint8_t>((v >> (8u * i)) & 0xFFu));
    }
}

inline void appendI64(std::vector<std::uint8_t>& out, std::int64_t v) {
    appendU64(out, std::bit_cast<std::uint64_t>(v));
}

// Вызывающий гарантирует достаточный размер span.
inline std::uint16_t readLeU16(std::span<const std::uint8_t> b) {
    return static_cast<std::uint16_t>(static_cast<std::uint32_t>(b[0]) |
                                      (static_cast<std::uint32_t>(b[1]) << 8));
}

inline std::uint32_t readLeU32(std::span<const std::uint8_t> b) {
    std::uint32_t v = 0;
    for (unsigned i = 0; i < 4; ++i) {
        v |= static_cast<std::uint32_t>(b[i]) << (8u * i);
    }
    return v;
}

inline std::uint64_t readLeU64(std::span<const std::uint8_t> b) {
    std::uint64_t v = 0;
    for (unsigned i = 0; i < 8; ++i) {
        v |= static_cast<std::uint64_t>(b[i]) << (8u * i);
    }
    return v;
}

} // namespace eyevm::compiler

#endif // EYEVM_COMPILER_BYTEIO_HPP
