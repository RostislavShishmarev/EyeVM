#ifndef EYEVM_COMPILER_SOURCE_HPP
#define EYEVM_COMPILER_SOURCE_HPP

#include <cstdint>

namespace eyevm::compiler {

struct SourceLoc {
    std::uint32_t line{1};
    std::uint32_t column{1};
};

} // namespace eyevm::compiler

#endif // EYEVM_COMPILER_SOURCE_HPP