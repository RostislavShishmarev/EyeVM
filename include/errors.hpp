#ifndef EYEVM_ERRORS_HPP
#define EYEVM_ERRORS_HPP


#include <cstdint>
#include <string>
#include <string_view>

enum class ErrorCode : std::uint16_t {
    Ok = 0,

    // 100-199: загрузка
    LoadBadMagic = 100,
    LoadBadVersion = 101,
    LoadTruncated = 102,
    LoadBadChecksum = 103,
    LoadBadSection = 104,
    LoadBadConst = 105,
    LoadBadFunc = 106,
    LoadBadEntry = 107,
    LoadIo = 108,

    // 200-299: исполнение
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
    RunInstructionLimit = 217,

    // 400-499: компиляция
    CompileSyntax = 400,
    CompileType = 401,
    CompileUndefined = 402,
    CompileBadMain = 403,

    Usage = 500,
};

constexpr std::uint16_t errorNumber(ErrorCode code) noexcept {
    return static_cast<std::uint16_t>(code);
}

constexpr std::string_view errorName(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::Ok: return "Ok";
        case ErrorCode::LoadBadMagic: return "LoadBadMagic";
        case ErrorCode::LoadBadVersion: return "LoadBadVersion";
        case ErrorCode::LoadTruncated: return "LoadTruncated";
        case ErrorCode::LoadBadChecksum: return "LoadBadChecksum";
        case ErrorCode::LoadBadSection: return "LoadBadSection";
        case ErrorCode::LoadBadConst: return "LoadBadConst";
        case ErrorCode::LoadBadFunc: return "LoadBadFunc";
        case ErrorCode::LoadBadEntry: return "LoadBadEntry";
        case ErrorCode::LoadIo: return "LoadIo";
        case ErrorCode::RunBadOpcode: return "RunBadOpcode";
        case ErrorCode::RunStackUnderflow: return "RunStackUnderflow";
        case ErrorCode::RunStackOverflow: return "RunStackOverflow";
        case ErrorCode::RunCallStackOverflow: return "RunCallStackOverflow";
        case ErrorCode::RunBadAddress: return "RunBadAddress";
        case ErrorCode::RunBadPc: return "RunBadPc";
        case ErrorCode::RunDivZero: return "RunDivZero";
        case ErrorCode::RunDivOverflow: return "RunDivOverflow";
        case ErrorCode::RunArrayBounds: return "RunArrayBounds";
        case ErrorCode::RunHeapOom: return "RunHeapOom";
        case ErrorCode::RunDoubleFree: return "RunDoubleFree";
        case ErrorCode::RunInvalidFree: return "RunInvalidFree";
        case ErrorCode::RunBadArgc: return "RunBadArgc";
        case ErrorCode::RunBadLocal: return "RunBadLocal";
        case ErrorCode::RunBadConst: return "RunBadConst";
        case ErrorCode::RunIoEof: return "RunIoEof";
        case ErrorCode::RunIoFormat: return "RunIoFormat";
        case ErrorCode::RunInstructionLimit: return "RunInstructionLimit";
        case ErrorCode::CompileSyntax: return "CompileSyntax";
        case ErrorCode::CompileType: return "CompileType";
        case ErrorCode::CompileUndefined: return "CompileUndefined";
        case ErrorCode::CompileBadMain: return "CompileBadMain";
        case ErrorCode::Usage: return "Usage";
    }
    return "Unknown";
}


struct ErrorState {
    ErrorCode code{};
    std::uint32_t pc{};
    std::string function;
    std::uint32_t line{};
    std::string message;
};


std::string formatError(const ErrorState& e);

#endif
