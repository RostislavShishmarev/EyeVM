#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <random>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "bytecode.hpp"
#include "loader.hpp"
#include "opcodes.hpp"

namespace eyeb {

inline constexpr std::array<char, 4> MAGIC{'E', 'Y', 'E', 'B'};
inline constexpr std::uint16_t FORMAT_VERSION_MAJOR = 1;
inline constexpr std::uint16_t FORMAT_VERSION_MINOR = 0;

inline constexpr std::size_t HEADER_SIZE = 32;
inline constexpr std::size_t FUNC_ENTRY_SIZE = 12;
inline constexpr std::size_t GLOBAL_CELL_SIZE = 8;

inline constexpr std::size_t OFF_MAGIC = 0;
inline constexpr std::size_t OFF_VERSION_MAJOR = 4;
inline constexpr std::size_t OFF_VERSION_MINOR = 6;
inline constexpr std::size_t OFF_ENTRY_FUNC = 8;
inline constexpr std::size_t OFF_CONST_COUNT = 12;
inline constexpr std::size_t OFF_GLOBAL_COUNT = 16;
inline constexpr std::size_t OFF_FUNC_COUNT = 20;
inline constexpr std::size_t OFF_CODE_SIZE = 24;
inline constexpr std::size_t OFF_CHECKSUM = 28;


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

namespace testutil {

inline bool isInt(const Constant& c) { return std::holds_alternative<std::int64_t>(c); }
inline bool isString(const Constant& c) { return std::holds_alternative<std::string>(c); }
inline std::int64_t asInt(const Constant& c) {
    const auto* v = std::get_if<std::int64_t>(&c);
    return v != nullptr ? *v : 0;
}
inline std::string_view asStringView(const Constant& c) {
    const auto* v = std::get_if<std::string>(&c);
    return v != nullptr ? std::string_view(*v) : std::string_view{};
}
inline eyeb::ConstTag tagOf(const Constant& c) { return isInt(c) ? eyeb::ConstTag::Int64 : eyeb::ConstTag::String; }

}

enum class OperandKind { None, Imm64, JumpTarget, Call, GlobalIndex, OtherU32 };

struct TestOp {
    Opcode code{};
    std::uint8_t operand_bytes{};
    OperandKind operands{};
};

inline std::uint8_t operandBytesOf(OperandEncoding e) {
    switch (e) {
        case OperandEncoding::None: return 0;
        case OperandEncoding::U32: return 4;
        case OperandEncoding::I64: return 8;
        case OperandEncoding::U32U16: return 6;
    }
    return 0;
}

inline const TestOp* findOpcode(std::uint8_t raw) {
    static const std::array<TestOp, 256> table = [] {
        std::array<TestOp, 256> t{};
        for (std::size_t i = 0; i < 256; ++i) {
            const OpcodeInfo& info = OPCODE_TABLE[i];
            const auto code = static_cast<Opcode>(i);
            OperandKind kind = OperandKind::None;
            if (code == Opcode::Jmp || code == Opcode::Jz || code == Opcode::Jnz) {
                kind = OperandKind::JumpTarget;
            } else if (code == Opcode::Call) {
                kind = OperandKind::Call;
            } else if (code == Opcode::LoadGlobal || code == Opcode::StoreGlobal) {
                kind = OperandKind::GlobalIndex;
            } else if (info.encoding == OperandEncoding::I64) {
                kind = OperandKind::Imm64;
            } else if (info.encoding != OperandEncoding::None) {
                kind = OperandKind::OtherU32;
            }
            t[i] = TestOp{code, operandBytesOf(info.encoding), kind};
        }
        return t;
    }();
    return OPCODE_TABLE[raw].mnemonic.empty() ? nullptr : &table[raw];
}

inline std::size_t instructionSize(const TestOp& op) { return 1 + op.operand_bytes; }

inline const std::vector<Opcode>& allOpcodes() {
    static const std::vector<Opcode> list = [] {
        std::vector<Opcode> v;
        for (std::size_t i = 0; i < 256; ++i) {
            if (!OPCODE_TABLE[i].mnemonic.empty()) {
                v.push_back(static_cast<Opcode>(i));
            }
        }
        return v;
    }();
    return list;
}

namespace testutil {

struct FuncSpec {
    std::uint32_t entry_pc{};
    std::uint16_t argc{};
    std::uint16_t nlocals{};
    std::uint32_t name_const{};
};

struct ImageSpec {
    std::vector<Constant> constants;
    std::vector<std::int64_t> globals;
    std::vector<FuncSpec> functions;
    std::vector<std::uint8_t> code;
    std::uint32_t entry_func{0};
};

struct Code {
    std::vector<std::uint8_t> bytes;

    Code& op(Opcode code) {
        this->bytes.push_back(static_cast<std::uint8_t>(code));
        return *this;
    }
    Code& u16(std::uint16_t v) {
        for (int i = 0; i < 2; ++i) this->bytes.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        return *this;
    }
    Code& u32(std::uint32_t v) {
        for (int i = 0; i < 4; ++i) this->bytes.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        return *this;
    }
    Code& i64(std::int64_t v) {
        const auto u = static_cast<std::uint64_t>(v);
        for (int i = 0; i < 8; ++i) this->bytes.push_back(static_cast<std::uint8_t>(u >> (8 * i)));
        return *this;
    }
    std::uint32_t pc() const { return static_cast<std::uint32_t>(this->bytes.size()); }
};

struct Layout {
    std::size_t constants{};
    std::size_t globals{};
    std::size_t functions{};
    std::size_t code{};
};

inline Constant makeInt(std::int64_t value) {
    Constant c;
    c = value;
    return c;
}

inline Constant makeStr(std::string value) {
    Constant c;
    c = std::move(value);
    return c;
}

inline ImageSpec sampleSpec() {
    ImageSpec spec;
    spec.constants = {makeStr("main"),
                      makeStr("add"),
                      makeInt(42),
                      makeInt(std::numeric_limits<std::int64_t>::min()),
                      makeStr("привет"),
                      makeInt(-7)};
    spec.globals = {5, -9, std::numeric_limits<std::int64_t>::max()};

    // main @0: PUSH_CONST 2; PRINT_INT; PUSH_IMM 0; RET
    spec.code = {0x10, 0x02, 0x00, 0x00, 0x00,  // PUSH_CONST 2
                 0x80,                          // PRINT_INT
                 0x11, 0, 0, 0, 0, 0, 0, 0, 0,  // PUSH_IMM 0
                 0x61,                          // RET
                 // add @16: LOAD_LOCAL 0; LOAD_LOCAL 1; ADD; RET
                 0x22, 0x00, 0x00, 0x00, 0x00,  //
                 0x22, 0x01, 0x00, 0x00, 0x00,  //
                 0x30,                          //
                 0x61};
    spec.functions = {FuncSpec{0, 0, 2, 0}, FuncSpec{16, 2, 1, 1}};
    spec.entry_func = 0;
    return spec;
}

inline void putU32(std::vector<std::byte>& img, std::size_t offset, std::uint32_t value) {
    std::vector<std::byte> tmp;
    eyeb::writeLe(tmp, value);
    for (std::size_t i = 0; i < tmp.size(); ++i) {
        img[offset + i] = tmp[i];
    }
}

inline void putU16(std::vector<std::byte>& img, std::size_t offset, std::uint16_t value) {
    std::vector<std::byte> tmp;
    eyeb::writeLe(tmp, value);
    for (std::size_t i = 0; i < tmp.size(); ++i) {
        img[offset + i] = tmp[i];
    }
}

inline void fixChecksum(std::vector<std::byte>& img) {
    const std::uint32_t crc = eyeb::crc32(std::span<const std::byte>(img).subspan(eyeb::HEADER_SIZE));
    putU32(img, eyeb::OFF_CHECKSUM, crc);
}

inline std::vector<std::byte> buildImage(const ImageSpec& spec, Layout* layout = nullptr) {
    using namespace eyeb;
    std::vector<std::byte> img;

    for (const char ch : MAGIC) {
        img.push_back(static_cast<std::byte>(ch));
    }
    writeLe<std::uint16_t>(img, FORMAT_VERSION_MAJOR);
    writeLe<std::uint16_t>(img, FORMAT_VERSION_MINOR);
    writeLe<std::uint32_t>(img, spec.entry_func);
    writeLe<std::uint32_t>(img, static_cast<std::uint32_t>(spec.constants.size()));
    writeLe<std::uint32_t>(img, static_cast<std::uint32_t>(spec.globals.size()));
    writeLe<std::uint32_t>(img, static_cast<std::uint32_t>(spec.functions.size()));
    writeLe<std::uint32_t>(img, static_cast<std::uint32_t>(spec.code.size()));
    writeLe<std::uint32_t>(img, 0);

    Layout lay;
    lay.constants = img.size();
    for (const Constant& c : spec.constants) {
        img.push_back(static_cast<std::byte>(tagOf(c)));
        img.insert(img.end(), 3, std::byte{0});
        if (isInt(c)) {
            writeLe<std::int64_t>(img, asInt(c));
        } else {
            const std::string_view text = asStringView(c);
            writeLe<std::uint32_t>(img, static_cast<std::uint32_t>(text.size()));
            for (const char ch : text) {
                img.push_back(static_cast<std::byte>(ch));
            }
        }
    }
    lay.globals = img.size();
    for (const std::int64_t g : spec.globals) {
        writeLe<std::int64_t>(img, g);
    }
    lay.functions = img.size();
    for (const FuncSpec& f : spec.functions) {
        writeLe<std::uint32_t>(img, f.entry_pc);
        writeLe<std::uint16_t>(img, f.argc);
        writeLe<std::uint16_t>(img, f.nlocals);
        writeLe<std::uint32_t>(img, f.name_const);
    }
    lay.code = img.size();
    for (const std::uint8_t b : spec.code) {
        img.push_back(static_cast<std::byte>(b));
    }

    fixChecksum(img);
    if (layout != nullptr) {
        *layout = lay;
    }
    return img;
}

}

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        ++g_checks;                                                                  \
        if (!(cond)) {                                                               \
            ++g_failures;                                                            \
            std::cerr << __FILE__ << ":" << __LINE__ << ": CHECK failed: " #cond "\n"; \
        }                                                                            \
    } while (false)

#define CHECK_LOAD_ERR(image, want)                                                       \
    do {                                                                                  \
        ++g_checks;                                                                       \
        const auto result_ = loader::loadFromMemory(image);                               \
        if (result_.has_value()) {                                                        \
            ++g_failures;                                                                 \
            std::cerr << __FILE__ << ":" << __LINE__ << ": expected " #want ", got success\n"; \
        } else if (result_.error().code != (want)) {                                      \
            ++g_failures;                                                                 \
            std::cerr << __FILE__ << ":" << __LINE__ << ": expected " #want ", got "      \
                      << kErrorName(result_.error().code) << " (" << result_.error().message \
                      << ")\n";                                                           \
        }                                                                                 \
    } while (false)

using testutil::buildImage;
using testutil::fixChecksum;
using testutil::Layout;
using testutil::putU16;
using testutil::putU32;
using testutil::sampleSpec;

std::vector<std::byte> goodImage(Layout* layout = nullptr) {
    return buildImage(sampleSpec(), layout);
}

bool isLoadError(ErrorCode code) {
    const auto n = static_cast<std::uint16_t>(code);
    return n >= 100 && n <= 199;
}


void testCrcAndEndian() {
    const std::string check = "123456789";
    const std::vector<std::byte> bytes = [&] {
        std::vector<std::byte> v;
        for (const char c : check) {
            v.push_back(static_cast<std::byte>(c));
        }
        return v;
    }();
    CHECK(eyeb::crc32(bytes) == 0xCBF43926u);
    CHECK(eyeb::crc32({}) == 0u);

    std::vector<std::byte> out;
    eyeb::writeLe<std::uint16_t>(out, 0x0102);
    eyeb::writeLe<std::uint32_t>(out, 0x0A0B0C0Du);
    CHECK(out.size() == 6);
    CHECK(out[0] == std::byte{0x02} && out[1] == std::byte{0x01});
    CHECK(out[2] == std::byte{0x0D} && out[5] == std::byte{0x0A});
    CHECK(eyeb::readLe<std::uint32_t>(std::span<const std::byte>(out).subspan(2).first<4>()) == 0x0A0B0C0Du);
}

void testValidImage() {
    const auto image = goodImage();
    const auto result = loader::loadFromMemory(image);
    CHECK(result.has_value());
    if (!result) {
        std::cerr << loader::formatLoadError(result.error());
        return;
    }
    const LoadedProgram& p = *result;
    CHECK(p.entry_func == 0);
    CHECK(p.constants.size() == 6);
    CHECK(testutil::isString(p.constants[0]) && testutil::asStringView(p.constants[0]) == "main");
    CHECK(testutil::isInt(p.constants[2]) && testutil::asInt(p.constants[2]) == 42);
    CHECK(testutil::asInt(p.constants[3]) == std::numeric_limits<std::int64_t>::min());
    CHECK(testutil::asStringView(p.constants[4]) == "привет");
    CHECK(testutil::asInt(p.constants[5]) == -7);
    CHECK(p.globals_init.size() == 3);
    CHECK(p.globals_init[1] == -9);
    CHECK(p.globals_init[2] == std::numeric_limits<std::int64_t>::max());
    CHECK(p.functions.size() == 2);
    CHECK(p.functions[1].entry_pc == 16 && p.functions[1].argc == 2 && p.functions[1].nlocals == 1);
    CHECK(p.functions[1].name_const == 1);
    CHECK(p.code.size() == sampleSpec().code.size());
    CHECK(p.code == sampleSpec().code);
}

void testEmptyProgramParts() {
    testutil::ImageSpec spec;
    spec.constants = {testutil::makeStr("main")};
    spec.functions = {testutil::FuncSpec{0, 0, 0, 0}};
    spec.code = {0x01};
    const auto result = loader::loadFromMemory(buildImage(spec));
    CHECK(result.has_value());
    spec.constants.push_back(testutil::makeStr(""));
    CHECK(loader::loadFromMemory(buildImage(spec)).has_value());
}

void testHeaderErrors() {
    auto image = goodImage();
    CHECK_LOAD_ERR(std::span<const std::byte>{}, ErrorCode::LoadTruncated);
    CHECK_LOAD_ERR(std::span<const std::byte>(image).first(31), ErrorCode::LoadTruncated);

    auto bad_magic = image;
    bad_magic[0] = std::byte{'X'};
    CHECK_LOAD_ERR(bad_magic, ErrorCode::LoadBadMagic);

    auto bad_major = image;
    putU16(bad_major, eyeb::OFF_VERSION_MAJOR, 2);
    CHECK_LOAD_ERR(bad_major, ErrorCode::LoadBadVersion);

    auto bad_minor = image;
    putU16(bad_minor, eyeb::OFF_VERSION_MINOR, eyeb::FORMAT_VERSION_MINOR + 1);
    CHECK_LOAD_ERR(bad_minor, ErrorCode::LoadBadVersion);

    const std::vector<std::byte> header_only(image.begin(), image.begin() + eyeb::HEADER_SIZE);
    CHECK_LOAD_ERR(header_only, ErrorCode::LoadTruncated);
}

void testLimits() {
    const auto image = goodImage();

    auto a = image;
    putU32(a, eyeb::OFF_CONST_COUNT, eyeb::MAX_CONST_COUNT + 1);
    CHECK_LOAD_ERR(a, ErrorCode::LoadBadSection);

    auto b = image;
    putU32(b, eyeb::OFF_GLOBAL_COUNT, eyeb::MAX_GLOBAL_COUNT + 1);
    CHECK_LOAD_ERR(b, ErrorCode::LoadBadSection);

    auto c = image;
    putU32(c, eyeb::OFF_FUNC_COUNT, eyeb::MAX_FUNC_COUNT + 1);
    CHECK_LOAD_ERR(c, ErrorCode::LoadBadSection);

    auto d = image;
    putU32(d, eyeb::OFF_CODE_SIZE, eyeb::MAX_CODE_SIZE + 1);
    CHECK_LOAD_ERR(d, ErrorCode::LoadBadSection);

    auto e = image;
    putU32(e, eyeb::OFF_CONST_COUNT, eyeb::MAX_CONST_COUNT);
    putU32(e, eyeb::OFF_GLOBAL_COUNT, eyeb::MAX_GLOBAL_COUNT);
    putU32(e, eyeb::OFF_FUNC_COUNT, eyeb::MAX_FUNC_COUNT);
    putU32(e, eyeb::OFF_CODE_SIZE, eyeb::MAX_CODE_SIZE);
    CHECK_LOAD_ERR(e, ErrorCode::LoadTruncated);

    auto f = image;
    putU32(f, eyeb::OFF_CONST_COUNT, 0xFFFFFFFFu);
    putU32(f, eyeb::OFF_CODE_SIZE, 0xFFFFFFFFu);
    CHECK_LOAD_ERR(f, ErrorCode::LoadBadSection);
}

void testChecksum() {
    const auto image = goodImage();

    auto flipped_code = image;
    flipped_code.back() ^= std::byte{0x01};
    CHECK_LOAD_ERR(flipped_code, ErrorCode::LoadBadChecksum);

    auto flipped_crc = image;
    flipped_crc[eyeb::OFF_CHECKSUM] ^= std::byte{0x01};
    CHECK_LOAD_ERR(flipped_crc, ErrorCode::LoadBadChecksum);

    auto cut = std::vector<std::byte>(image.begin(), image.end() - 1);
    const auto result = loader::loadFromMemory(cut);
    CHECK(!result.has_value() && isLoadError(result.error().code));
}

void testConstantErrors() {
    Layout lay;
    const auto image = goodImage(&lay);
    const std::size_t first = lay.constants;

    auto bad_tag = image;
    bad_tag[first] = std::byte{0x03};
    fixChecksum(bad_tag);
    CHECK_LOAD_ERR(bad_tag, ErrorCode::LoadBadConst);

    auto zero_tag = image;
    zero_tag[first] = std::byte{0x00};
    fixChecksum(zero_tag);
    CHECK_LOAD_ERR(zero_tag, ErrorCode::LoadBadConst);

    auto bad_reserved = image;
    bad_reserved[first + 2] = std::byte{0x01};
    fixChecksum(bad_reserved);
    CHECK_LOAD_ERR(bad_reserved, ErrorCode::LoadBadConst);

    auto huge_len = image;
    putU32(huge_len, first + 4, 0xFFFFFFFFu);
    fixChecksum(huge_len);
    CHECK_LOAD_ERR(huge_len, ErrorCode::LoadBadConst);

    auto len_past_eof = image;
    putU32(len_past_eof, first + 4, 100000);
    fixChecksum(len_past_eof);
    CHECK_LOAD_ERR(len_past_eof, ErrorCode::LoadBadConst);

    auto len_at_limit_plus_one = image;
    putU32(len_at_limit_plus_one, first + 4, eyeb::MAX_STRING_LEN + 1);
    fixChecksum(len_at_limit_plus_one);
    CHECK_LOAD_ERR(len_at_limit_plus_one, ErrorCode::LoadBadConst);
}

void testFunctionErrors() {
    Layout lay;
    const auto image = goodImage(&lay);
    const std::size_t f0 = lay.functions;
    const auto code_size = static_cast<std::uint32_t>(sampleSpec().code.size());

    auto pc_at_end = image;
    putU32(pc_at_end, f0 + 0, code_size);
    fixChecksum(pc_at_end);
    CHECK_LOAD_ERR(pc_at_end, ErrorCode::LoadBadFunc);

    const std::size_t f1 = f0 + eyeb::FUNC_ENTRY_SIZE;
    auto argc_at_limit = image;
    putU16(argc_at_limit, f1 + 4, eyeb::MAX_ARGC);
    fixChecksum(argc_at_limit);
    CHECK(loader::loadFromMemory(argc_at_limit).has_value());

    auto nlocals_at_limit = image;
    putU16(nlocals_at_limit, f0 + 6, eyeb::MAX_NLOCALS);
    fixChecksum(nlocals_at_limit);
    CHECK(loader::loadFromMemory(nlocals_at_limit).has_value());

    auto argc_too_big = image;
    putU16(argc_too_big, f1 + 4, eyeb::MAX_ARGC + 1);
    fixChecksum(argc_too_big);
    CHECK_LOAD_ERR(argc_too_big, ErrorCode::LoadBadFunc);

    auto nlocals_too_big = image;
    putU16(nlocals_too_big, f0 + 6, eyeb::MAX_NLOCALS + 1);
    fixChecksum(nlocals_too_big);
    CHECK_LOAD_ERR(nlocals_too_big, ErrorCode::LoadBadFunc);

    auto name_out_of_range = image;
    putU32(name_out_of_range, f0 + 8, 999);
    fixChecksum(name_out_of_range);
    CHECK_LOAD_ERR(name_out_of_range, ErrorCode::LoadBadFunc);

    auto name_is_int = image;
    putU32(name_is_int, f0 + 8, 2);
    fixChecksum(name_is_int);
    CHECK_LOAD_ERR(name_is_int, ErrorCode::LoadBadFunc);

    auto invalid_names = sampleSpec();
    invalid_names.constants[0] = testutil::makeStr("start");
    CHECK_LOAD_ERR(buildImage(invalid_names), ErrorCode::LoadBadEntry);
    invalid_names.constants[0] = testutil::makeStr("");
    CHECK_LOAD_ERR(buildImage(invalid_names), ErrorCode::LoadBadFunc);
    invalid_names.constants[0] = testutil::makeStr("main");
    invalid_names.constants[1] = testutil::makeStr("");
    CHECK_LOAD_ERR(buildImage(invalid_names), ErrorCode::LoadBadFunc);
    invalid_names.constants[1] = testutil::makeStr("helper");
    CHECK(loader::loadFromMemory(buildImage(invalid_names)).has_value());
}

void testEntryErrors() {
    auto spec = sampleSpec();

    spec.entry_func = 2;
    CHECK_LOAD_ERR(buildImage(spec), ErrorCode::LoadBadEntry);

    spec.entry_func = 1;
    CHECK_LOAD_ERR(buildImage(spec), ErrorCode::LoadBadEntry);

    spec.entry_func = 0;
    spec.functions.clear();
    CHECK_LOAD_ERR(buildImage(spec), ErrorCode::LoadBadEntry);
}

void testSectionSizes() {
    Layout lay;
    const auto image = goodImage(&lay);

    auto trailing = image;
    trailing.push_back(std::byte{0});
    fixChecksum(trailing);
    CHECK_LOAD_ERR(trailing, ErrorCode::LoadBadSection);

    auto code_smaller = image;
    putU32(code_smaller, eyeb::OFF_CODE_SIZE, static_cast<std::uint32_t>(sampleSpec().code.size() - 1));
    fixChecksum(code_smaller);
    CHECK_LOAD_ERR(code_smaller, ErrorCode::LoadBadSection);

    auto code_larger = image;
    putU32(code_larger, eyeb::OFF_CODE_SIZE, static_cast<std::uint32_t>(sampleSpec().code.size() + 1));
    fixChecksum(code_larger);
    CHECK_LOAD_ERR(code_larger, ErrorCode::LoadBadSection);
}

using testutil::Code;
using testutil::FuncSpec;
using testutil::ImageSpec;
using testutil::makeStr;

ImageSpec singleFunction(const Code& code, std::size_t globals = 0) {
    ImageSpec spec;
    spec.constants = {makeStr("main")};
    spec.globals.assign(globals, 0);
    spec.functions = {FuncSpec{0, 0, 0, 0}};
    spec.code = code.bytes;
    return spec;
}

bool accepts(const ImageSpec& spec) {
    return loader::loadFromMemory(buildImage(spec)).has_value();
}

#define CHECK_SPEC_ERR(spec, want) CHECK_LOAD_ERR(buildImage(spec), want)

void testStructureAccepted() {
    CHECK(accepts(singleFunction(Code().op(Opcode::Halt))));
    CHECK(accepts(singleFunction(Code().op(Opcode::Nop).op(Opcode::Ret))));
    CHECK(accepts(singleFunction(Code().op(Opcode::Nop).op(Opcode::Jmp).u32(0))));
    {
        Code d;
        d.op(Opcode::PushImm).i64(0);
        d.op(Opcode::Jz).u32(19);
        d.op(Opcode::Jmp).u32(0);
        d.op(Opcode::Ret);
        CHECK(d.pc() == 20);
        CHECK(accepts(singleFunction(d)));
    }

    CHECK(accepts(singleFunction(Code().op(Opcode::Call).u32(0).u16(0).op(Opcode::Halt))));
    CHECK(accepts(singleFunction(Code().op(Opcode::LoadGlobal).u32(0).op(Opcode::Pop).op(Opcode::Halt), 1)));

    {
        Code helper;
        helper.op(Opcode::PushImm).i64(0).op(Opcode::Ret);
        Code body;
        body.op(Opcode::PushImm).i64(7).op(Opcode::Ret);
        ImageSpec spec;
        spec.constants = {makeStr("main"), makeStr("helper")};
        spec.code = helper.bytes;
        spec.code.insert(spec.code.end(), body.bytes.begin(), body.bytes.end());
        spec.functions = {FuncSpec{helper.pc(), 0, 0, 0}, FuncSpec{0, 0, 0, 1}};
        spec.entry_func = 0;
        const auto result = loader::loadFromMemory(buildImage(spec));
        CHECK(result.has_value());
        if (result) {
            CHECK(result->functions[0].entry_pc == helper.pc());
        }
    }

    CHECK(accepts(singleFunction(Code()
                                     .op(Opcode::PushConst).u32(999)
                                     .op(Opcode::LoadLocal).u32(999)
                                     .op(Opcode::PrintStr).u32(999)
                                     .op(Opcode::Halt))));
}

void testStructureErrors() {
    {
        ImageSpec spec = singleFunction(Code().op(Opcode::Halt));
        spec.code = {0xFF};
        CHECK_SPEC_ERR(spec, ErrorCode::LoadBadSection);
        spec.code = {0x02};
        CHECK_SPEC_ERR(spec, ErrorCode::LoadBadSection);
    }

    CHECK_SPEC_ERR(singleFunction(Code().op(Opcode::PushImm).u16(0)), ErrorCode::LoadBadSection);
    CHECK_SPEC_ERR(singleFunction(Code().op(Opcode::Call).u32(0)), ErrorCode::LoadBadSection);

    {
        ImageSpec spec;
        spec.constants = {makeStr("main"), makeStr("tail")};
        Code c;
        c.op(Opcode::PushImm).i64(1).op(Opcode::Halt).op(Opcode::Halt);
        spec.code = c.bytes;
        spec.functions = {FuncSpec{0, 0, 0, 0}, FuncSpec{5, 0, 0, 1}};
        const auto result = loader::loadFromMemory(buildImage(spec));
        CHECK(!result.has_value() && result.error().code == ErrorCode::LoadBadSection);
        if (!result) {
            CHECK(result.error().context.find("function #0") != std::string::npos);
        }
    }

    {
        ImageSpec spec = singleFunction(Code().op(Opcode::Nop).op(Opcode::Halt));
        spec.functions[0].entry_pc = 1;
        CHECK_SPEC_ERR(spec, ErrorCode::LoadBadSection);
    }

    {
        ImageSpec spec = singleFunction(Code().op(Opcode::Halt).op(Opcode::Halt));
        spec.constants.push_back(makeStr("twin"));
        spec.functions.push_back(FuncSpec{0, 0, 0, 1});
        const auto result = loader::loadFromMemory(buildImage(spec));
        CHECK(!result.has_value() && result.error().code == ErrorCode::LoadBadSection);
        if (!result) {
            CHECK(result.error().message.find("same pc") != std::string::npos);
        }
    }

    CHECK_SPEC_ERR(singleFunction(Code().op(Opcode::PushImm).i64(1).op(Opcode::Pop)), ErrorCode::LoadBadSection);
    CHECK_SPEC_ERR(singleFunction(Code().op(Opcode::PushImm).i64(0).op(Opcode::Jz).u32(0)), ErrorCode::LoadBadSection);
    {
        ImageSpec spec;
        spec.constants = {makeStr("main"), makeStr("next")};
        Code c;
        c.op(Opcode::Nop);
        c.op(Opcode::Halt);
        spec.code = c.bytes;
        spec.functions = {FuncSpec{0, 0, 0, 0}, FuncSpec{1, 0, 0, 1}};
        CHECK_SPEC_ERR(spec, ErrorCode::LoadBadSection);
    }

    {
        ImageSpec spec;
        spec.constants = {makeStr("main"), makeStr("other")};
        Code c;
        c.op(Opcode::Nop).op(Opcode::Jmp).u32(6);
        c.op(Opcode::Halt);
        spec.code = c.bytes;
        spec.functions = {FuncSpec{0, 0, 0, 0}, FuncSpec{6, 0, 0, 1}};
        CHECK_SPEC_ERR(spec, ErrorCode::LoadBadSection);
    }
    CHECK_SPEC_ERR(singleFunction(Code().op(Opcode::Jmp).u32(1000)), ErrorCode::LoadBadSection);
    CHECK_SPEC_ERR(singleFunction(Code().op(Opcode::Jmp).u32(6)), ErrorCode::LoadBadSection);
    CHECK_SPEC_ERR(singleFunction(Code().op(Opcode::PushImm).i64(0).op(Opcode::Jmp).u32(3).op(Opcode::Halt)),
                   ErrorCode::LoadBadSection);

    CHECK_SPEC_ERR(singleFunction(Code().op(Opcode::Call).u32(5).u16(0).op(Opcode::Halt)), ErrorCode::LoadBadSection);
    CHECK_SPEC_ERR(singleFunction(Code().op(Opcode::LoadGlobal).u32(1).op(Opcode::Pop).op(Opcode::Halt), 1),
                   ErrorCode::LoadBadSection);
    CHECK_SPEC_ERR(singleFunction(Code().op(Opcode::StoreGlobal).u32(0).op(Opcode::Halt), 0), ErrorCode::LoadBadSection);
}

bool referenceAccepts(const ImageSpec& spec) {
    const std::size_t n = spec.code.size();
    if (spec.functions.empty() || n == 0) {
        return false;
    }
    std::vector<std::size_t> starts;
    for (const FuncSpec& f : spec.functions) {
        if (f.entry_pc >= n) {
            return false;
        }
        starts.push_back(f.entry_pc);
    }
    std::sort(starts.begin(), starts.end());
    if (starts.front() != 0 || std::adjacent_find(starts.begin(), starts.end()) != starts.end()) {
        return false;
    }
    starts.push_back(n);

    const auto u32at = [&](std::size_t off) {
        return static_cast<std::uint32_t>(spec.code[off]) | (static_cast<std::uint32_t>(spec.code[off + 1]) << 8) |
               (static_cast<std::uint32_t>(spec.code[off + 2]) << 16) |
               (static_cast<std::uint32_t>(spec.code[off + 3]) << 24);
    };

    for (std::size_t k = 0; k + 1 < starts.size(); ++k) {
        std::set<std::size_t> boundaries;
        std::vector<std::size_t> targets;
        Opcode last = Opcode::Nop;
        std::size_t pc = starts[k];
        while (pc < starts[k + 1]) {
            const TestOp* info = findOpcode(spec.code[pc]);
            if (info == nullptr || pc + 1 + info->operand_bytes > starts[k + 1]) {
                return false;
            }
            boundaries.insert(pc);
            if (info->operands == OperandKind::GlobalIndex && u32at(pc + 1) >= spec.globals.size()) {
                return false;
            }
            if (info->operands == OperandKind::Call && u32at(pc + 1) >= spec.functions.size()) {
                return false;
            }
            if (info->operands == OperandKind::JumpTarget) {
                targets.push_back(u32at(pc + 1));
            }
            last = info->code;
            pc += 1 + info->operand_bytes;
        }
        if (last != Opcode::Ret && last != Opcode::Halt && last != Opcode::Jmp) {
            return false;
        }
        for (const std::size_t t : targets) {
            if (boundaries.count(t) == 0) {
                return false;
            }
        }
    }
    return true;
}

void testStructureDifferential() {
    std::mt19937 rng(2024);
    int accepted = 0;
    int rejected = 0;

    for (int round = 0; round < 30000; ++round) {
        const std::uint32_t func_count = 1 + rng() % 3;
        const std::uint32_t globals = 2;
        std::vector<Code> bodies(func_count);
        std::vector<std::uint32_t> bases(func_count);

        std::uint32_t base = 0;
        for (std::uint32_t f = 0; f < func_count; ++f) {
            bases[f] = base;
            const std::uint32_t n = 1 + rng() % 6;
            std::vector<Opcode> ops;
            for (std::uint32_t i = 0; i < n; ++i) {
                ops.push_back(allOpcodes()[rng() % allOpcodes().size()]);
            }
            if (rng() % 5 != 0) {
                static constexpr Opcode TERMINATORS[] = {Opcode::Ret, Opcode::Halt, Opcode::Jmp};
                ops.back() = TERMINATORS[rng() % 3];
            }
            std::vector<std::uint32_t> local_starts;
            std::uint32_t offset = 0;
            for (const Opcode o : ops) {
                local_starts.push_back(base + offset);
                offset += static_cast<std::uint32_t>(instructionSize(*findOpcode(static_cast<std::uint8_t>(o))));
            }
            for (const Opcode o : ops) {
                const TestOp* info = findOpcode(static_cast<std::uint8_t>(o));
                bodies[f].op(o);
                switch (info->operands) {
                    case OperandKind::None: break;
                    case OperandKind::Imm64: bodies[f].i64(static_cast<std::int64_t>(rng() % 100)); break;
                    case OperandKind::JumpTarget:
                        bodies[f].u32(rng() % 10 < 8 ? local_starts[rng() % local_starts.size()]
                                                     : static_cast<std::uint32_t>(rng() % (offset + base + 6)));
                        break;
                    case OperandKind::Call:
                        bodies[f].u32(rng() % 10 < 8 ? rng() % func_count : rng() % 6).u16(0);
                        break;
                    case OperandKind::GlobalIndex:
                        bodies[f].u32(rng() % 10 < 8 ? rng() % globals : rng() % 5);
                        break;
                    case OperandKind::OtherU32: bodies[f].u32(rng() % 4); break;
                }
            }
            base += bodies[f].pc();
        }

        ImageSpec spec;
        spec.globals.assign(globals, 0);
        for (std::uint32_t f = 0; f < func_count; ++f) {
            spec.constants.push_back(makeStr("f" + std::to_string(f)));
            spec.code.insert(spec.code.end(), bodies[f].bytes.begin(), bodies[f].bytes.end());
            spec.functions.push_back(FuncSpec{bases[f], 0, 0, f});
        }
        std::shuffle(spec.functions.begin(), spec.functions.end(), rng);
        spec.constants[spec.functions.front().name_const] = makeStr("main");

        switch (rng() % 10) {
            case 0: spec.code[rng() % spec.code.size()] = static_cast<std::uint8_t>(rng()); break;
            case 1: spec.functions[rng() % func_count].entry_pc += 1; break;
            case 2: spec.functions[0].entry_pc = static_cast<std::uint32_t>(rng() % spec.code.size()); break;
            default: break;
        }

        const bool expected = referenceAccepts(spec);
        const auto result = loader::loadFromMemory(buildImage(spec));
        if (result.has_value() != expected) {
            CHECK(false);
            std::cerr << "  расхождение в раунде " << round << ": загрузчик "
                      << (result.has_value() ? "принял" : "отверг") << ", эталон " << (expected ? "принял" : "отверг");
            if (!result) {
                std::cerr << " (" << result.error().message << ")";
            }
            std::cerr << "\n";
            return;
        }
        (expected ? accepted : rejected)++;
    }
    CHECK(accepted > 500);
    CHECK(rejected > 500);
    std::cout << "дифференциальный тест структуры: принято " << accepted << ", отвергнуто " << rejected << "\n";
}

void testFiles() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "eyevm_loader_tests";
    fs::create_directories(dir);

    const auto image = goodImage();
    const fs::path good = dir / "good.eyeb";
    {
        std::ofstream out(good, std::ios::binary);
        out.write(reinterpret_cast<const char*>(image.data()), static_cast<std::streamsize>(image.size()));
    }
    const auto from_file = loader::load(good);
    CHECK(from_file.has_value());
    if (from_file) {
        CHECK(from_file->code == sampleSpec().code);
        CHECK(from_file->constants.size() == 6);
    }

    const auto missing = loader::load(dir / "no_such_file.eyeb");
    CHECK(!missing.has_value() && missing.error().code == ErrorCode::LoadTruncated);

    const auto directory = loader::load(dir);
    CHECK(!directory.has_value() && directory.error().code == ErrorCode::LoadTruncated);

    const fs::path empty = dir / "empty.eyeb";
    { std::ofstream out(empty, std::ios::binary); }
    const auto empty_result = loader::load(empty);
    CHECK(!empty_result.has_value() && empty_result.error().code == ErrorCode::LoadTruncated);

    fs::remove_all(dir);
}

void testErrorFormat() {
    auto image = goodImage();
    image[1] = std::byte{'Q'};
    const auto result = loader::loadFromMemory(image);
    CHECK(!result.has_value());
    if (!result) {
        const std::string text = loader::formatLoadError(result.error());
        CHECK(text.find("LoadBadMagic (100)") != std::string::npos);
        CHECK(text.find("message:") != std::string::npos);
        CHECK(!text.empty() && text.back() == '\n');
    }
}

void testRobustness() {
    const auto image = goodImage();

    for (std::size_t len = 0; len < image.size(); ++len) {
        const auto result = loader::loadFromMemory(std::span<const std::byte>(image).first(len));
        CHECK(!result.has_value());
    }

    for (std::size_t pos = eyeb::HEADER_SIZE; pos < image.size(); ++pos) {
        auto copy = image;
        copy[pos] ^= std::byte{0x5A};
        CHECK(!loader::loadFromMemory(copy).has_value());
    }

    for (std::size_t pos = 0; pos < eyeb::HEADER_SIZE; ++pos) {
        for (const unsigned mask : {0x01u, 0x80u, 0xFFu}) {
            auto copy = image;
            copy[pos] ^= static_cast<std::byte>(mask);
            (void)loader::loadFromMemory(copy);
        }
    }

    std::mt19937 rng(12345);
    int accepted = 0;
    for (int round = 0; round < 20000; ++round) {
        auto copy = image;
        const int edits = 1 + static_cast<int>(rng() % 4);
        for (int k = 0; k < edits; ++k) {
            const std::size_t pos = eyeb::HEADER_SIZE + rng() % (copy.size() - eyeb::HEADER_SIZE);
            copy[pos] = static_cast<std::byte>(rng() & 0xFF);
        }
        fixChecksum(copy);
        const auto result = loader::loadFromMemory(copy);
        if (result.has_value()) {
            ++accepted;
            CHECK(result->entry_func < result->functions.size());
            for (const FunctionMeta& fn : result->functions) {
                CHECK(fn.entry_pc < result->code.size());
                CHECK(fn.name_const < result->constants.size());
            }
        }
    }
    CHECK(accepted >= 0);

    for (int round = 0; round < 5000; ++round) {
        std::vector<std::byte> junk(eyeb::HEADER_SIZE + rng() % 200);
        for (auto& b : junk) {
            b = static_cast<std::byte>(rng() & 0xFF);
        }
        for (std::size_t i = 0; i < 4; ++i) {
            junk[i] = static_cast<std::byte>(eyeb::MAGIC[i]);
        }
        putU16(junk, eyeb::OFF_VERSION_MAJOR, eyeb::FORMAT_VERSION_MAJOR);
        putU16(junk, eyeb::OFF_VERSION_MINOR, 0);
        fixChecksum(junk);
        (void)loader::loadFromMemory(junk);
    }
}

}

namespace {

bool writeFile(const std::filesystem::path& path, const std::vector<std::byte>& bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(out);
}

int writeSamples(const std::filesystem::path& dir) {
    const auto good = testutil::buildImage(testutil::sampleSpec());

    auto bad_magic = good;
    bad_magic[0] = std::byte{'X'};

    auto bad_checksum = good;
    bad_checksum.back() ^= std::byte{0xFF};

    const std::vector<std::byte> truncated(good.begin(), good.begin() + 20);

    bool ok = true;
    ok = writeFile(dir / "good.eyeb", good) && ok;
    ok = writeFile(dir / "bad_magic.eyeb", bad_magic) && ok;
    ok = writeFile(dir / "bad_checksum.eyeb", bad_checksum) && ok;
    ok = writeFile(dir / "truncated.eyeb", truncated) && ok;
    const auto writeProgram = [&](const char* name, const testutil::Code& code) {
        testutil::ImageSpec spec;
        spec.constants = {std::string("main")};
        spec.functions = {{0, 0, 0, 0}};
        spec.code = code.bytes;
        ok = writeFile(dir / name, testutil::buildImage(spec)) && ok;
    };
    using testutil::Code;
    writeProgram("return42.eyeb", Code{}.op(Opcode::PushImm).i64(42).op(Opcode::Ret));
    writeProgram("return_negative.eyeb", Code{}.op(Opcode::PushImm).i64(-1).op(Opcode::Ret));
    writeProgram("return256.eyeb", Code{}.op(Opcode::PushImm).i64(256).op(Opcode::Ret));
    writeProgram("halt.eyeb", Code{}.op(Opcode::Halt));
    writeProgram("negative_alloc.eyeb", Code{}.op(Opcode::PushImm).i64(-1).op(Opcode::Alloc).op(Opcode::Halt));
    writeProgram("negative_array.eyeb", Code{}.op(Opcode::PushImm).i64(-1).op(Opcode::NewArray).op(Opcode::Halt));
    writeProgram("heap_oom.eyeb", Code{}.op(Opcode::PushImm).i64(std::numeric_limits<std::int64_t>::max()).op(Opcode::Alloc).op(Opcode::Halt));
    writeProgram("read_int.eyeb", Code{}.op(Opcode::ReadInt).op(Opcode::PrintInt).op(Opcode::Halt));
    writeProgram("print42.eyeb", Code{}.op(Opcode::PushImm).i64(42).op(Opcode::PrintInt).op(Opcode::Halt));
    writeProgram("print_then_divzero.eyeb", Code{}.op(Opcode::PushImm).i64(42).op(Opcode::PrintInt)
                                             .op(Opcode::PushImm).i64(1).op(Opcode::PushImm).i64(0)
                                             .op(Opcode::Div).op(Opcode::Halt));
    return ok ? 0 : 1;
}

}

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--write-samples") {
        return writeSamples(argv[2]);
    }
    if (argc != 1) {
        std::cerr << "usage: loader_tests [--write-samples <dir>]\n";
        return 2;
    }

    testCrcAndEndian();
    testValidImage();
    testEmptyProgramParts();
    testHeaderErrors();
    testLimits();
    testChecksum();
    testConstantErrors();
    testFunctionErrors();
    testEntryErrors();
    testSectionSizes();
    testStructureAccepted();
    testStructureErrors();
    testStructureDifferential();
    testFiles();
    testErrorFormat();
    testRobustness();

    std::cout << g_checks << " checks, " << g_failures << " failures\n";
    return g_failures == 0 ? 0 : 1;
}
