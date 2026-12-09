#ifndef EYEVM_BYTECODE_HPP
#define EYEVM_BYTECODE_HPP


#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace eyeb {

inline constexpr std::array<char, 4> MAGIC{'E', 'Y', 'E', 'B'};
inline constexpr std::uint16_t FORMAT_VERSION_MAJOR = 1;
inline constexpr std::uint16_t FORMAT_VERSION_MINOR = 0;

inline constexpr std::size_t HEADER_SIZE = 32;
inline constexpr std::size_t FUNC_ENTRY_SIZE = 12;
inline constexpr std::size_t GLOBAL_CELL_SIZE = 8;

// Смещения полей заголовка
inline constexpr std::size_t OFF_MAGIC = 0;
inline constexpr std::size_t OFF_VERSION_MAJOR = 4;
inline constexpr std::size_t OFF_VERSION_MINOR = 6;
inline constexpr std::size_t OFF_ENTRY_FUNC = 8;
inline constexpr std::size_t OFF_CONST_COUNT = 12;
inline constexpr std::size_t OFF_GLOBAL_COUNT = 16;
inline constexpr std::size_t OFF_FUNC_COUNT = 20;
inline constexpr std::size_t OFF_CODE_SIZE = 24;
inline constexpr std::size_t OFF_CHECKSUM = 28;

.
inline constexpr std::uint32_t MAX_CONST_COUNT = 670'000; 
inline constexpr std::uint32_t MAX_CODE_SIZE = 128u * 1024u * 1024u; 
inline constexpr std::uint32_t MAX_GLOBAL_COUNT = 1'000'000;
inline constexpr std::uint32_t MAX_FUNC_COUNT = 65'536;
inline constexpr std::uint32_t MAX_STRING_LEN = 1u * 1024u * 1024u; 
inline constexpr std::uint16_t MAX_ARGC = 6'700; 
inline constexpr std::uint16_t MAX_NLOCALS = 6'700;
inline constexpr std::uint64_t MAX_FILE_SIZE = 512ull * 1024ull * 1024ull;

enum class ConstTag : std::uint8_t {
    Int64 = 0x01,
    String = 0x02,
};


struct FileHeader {
    std::uint16_t version_major{};
    std::uint16_t version_minor{};
    std::uint32_t entry_func{};
    std::uint32_t const_count{};
    std::uint32_t global_count{};
    std::uint32_t func_count{};
    std::uint32_t code_size{};
    std::uint32_t checksum{};
};



namespace detail {
 constexpr std::array<std::uint32_t, 256> makeCrcTable() noexcept {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t i = 0; i < 256; ++i) {
        std::uint32_t c = i;
        for (int bit = 0; bit < 8; ++bit) {
            c = (c & 1u) != 0u ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
        table[i] = c;
    }
    return table;
}
inline constexpr std::array<std::uint32_t, 256> CRC_TABLE = makeCrcTable();
} 

inline std::uint32_t crc32(std::span<const std::byte> data) noexcept {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const std::byte b : data) {
        crc = detail::CRC_TABLE[(crc ^ std::to_integer<std::uint32_t>(b)) & 0xFFu] ^ (crc >> 8);
    }
    return crc ^ 0xFFFFFFFFu;
}


template <std::integral T>
T readLe(std::span<const std::byte, sizeof(T)> bytes) noexcept {
    std::array<std::byte, sizeof(T)> raw{};
    std::copy(bytes.begin(), bytes.end(), raw.begin());
    T value = std::bit_cast<T>(raw);
    if constexpr (std::endian::native == std::endian::big) {
        value = std::byteswap(value);
    }
    return value;
}

template <std::integral T>
void writeLe(std::vector<std::byte>& out, T value) {
    if constexpr (std::endian::native == std::endian::big) {
        value = std::byteswap(value);
    }
    const auto raw = std::bit_cast<std::array<std::byte, sizeof(T)>>(value);
    out.insert(out.end(), raw.begin(), raw.end());
}

} 

struct Constant {
    std::variant<std::int64_t, std::string> value{std::int64_t{0}};

    bool isInt() const noexcept {
        return std::holds_alternative<std::int64_t>(this->value);
    }
    bool isString() const noexcept {
        return std::holds_alternative<std::string>(this->value);
    }
    eyeb::ConstTag tag() const noexcept {
        return this->isInt() ? eyeb::ConstTag::Int64 : eyeb::ConstTag::String;
    }
    
    std::int64_t asInt() const noexcept {
        const auto* number = std::get_if<std::int64_t>(&this->value);
        return number != nullptr ? *number : 0;
    }
    
    std::string_view asStringView() const noexcept {
        const auto* text = std::get_if<std::string>(&this->value);
        return text != nullptr ? std::string_view(*text) : std::string_view{};
    }
};


struct FunctionMeta {
    std::uint32_t entry_pc{};
    std::uint16_t argc{};
    std::uint16_t nlocals{};
    std::uint32_t name_const{};
};

#endif 
