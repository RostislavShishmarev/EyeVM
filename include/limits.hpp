// Зеркало констант формата и лимитов загрузчика (спека 2.2, 2.8).
// По спеке они живут в src/loader.cpp; здесь копия, чтобы ветка compiler
// собиралась автономно. При слиянии сверить значения с loader.cpp и bytecode.hpp.
#ifndef EYEVM_COMPILER_LIMITS_HPP
#define EYEVM_COMPILER_LIMITS_HPP

#include "bytecode.hpp"

#include <cstdint>

namespace eyevm::compiler {

inline constexpr std::uint16_t FORMAT_VERSION_MAJOR = 1;
inline constexpr std::uint16_t FORMAT_VERSION_MINOR = 0;

inline constexpr std::uint32_t HEADER_SIZE = 32;
inline constexpr std::uint32_t FUNC_RECORD_SIZE = 12;

inline constexpr std::uint8_t CONST_TAG_INT = 0x01;
inline constexpr std::uint8_t CONST_TAG_STRING = 0x02;

inline constexpr std::uint32_t MAX_CONST_COUNT = 670'000;
inline constexpr std::uint32_t MAX_CODE_SIZE = 128u * 1024u * 1024u;
inline constexpr std::uint32_t MAX_FUNC_COUNT = 65'536;
inline constexpr std::uint32_t MAX_GLOBAL_COUNT = 1'000'000;
inline constexpr std::uint32_t MAX_ARGC = ::MAX_ARGUMENTS;
inline constexpr std::uint32_t MAX_LOCALS = ::MAX_LOCALS;
inline constexpr std::uint32_t MAX_STRING_CONST_SIZE = 1u * 1024u * 1024u;

inline constexpr std::int64_t MAX_ARRAY_LENGTH = 1'000'000;

} // namespace eyevm::compiler

#endif // EYEVM_COMPILER_LIMITS_HPP