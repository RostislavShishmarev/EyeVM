#ifndef EYEVM_ERRORS_HPP
#define EYEVM_ERRORS_HPP

#include <cstdint>
#include <string>
#include <string_view>

enum class ErrorCode : std::uint16_t {
    Ok = 0,
    LoadBadMagic = 100,
    LoadBadVersion = 101,
    LoadTruncated = 102,
    LoadBadChecksum = 103,
    LoadBadSection = 104,
    LoadBadConst = 105,
    LoadBadFunc = 106,
    LoadBadEntry = 107,
    RunBadOpcode = 200,
    RunStackUnderflow = 201,
    RunStackOverflow = 202,
    RunCallStackOverflow = 203,
    RunBadAddress = 204,
    RunBadPc = 205,
    RunDivZero = 206,
    RunDivOverflow = 207,
    RunArrayBounds = 208,
    RunHeapOom = 209,
    RunDoubleFree = 210,
    RunInvalidFree = 211,
    RunBadArgc = 212,
    RunBadLocal = 213,
    RunBadConst = 214,
    RunIoEof = 215,
    RunIoFormat = 216,
    RunInstructionLimit = 217, // Optional runtime extension.
    CompileSyntax = 400,
    CompileType = 401,
    CompileUndefined = 402,
    CompileBadMain = 403,
    Usage = 500,
};

struct ErrorState {
    ErrorCode code{};
    std::uint32_t pc{};
    std::string function;
    std::uint32_t line{};
    std::string message;
};

std::string_view kErrorName(ErrorCode code) noexcept;
std::string formatError(const ErrorState& error);

#endif
