#include "errors.hpp"

std::string_view kErrorName(ErrorCode code) noexcept {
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
        case ErrorCode::RunInstructionLimit: return "RunInstructionLimit";
        case ErrorCode::RunIoEof: return "RunIoEof";
        case ErrorCode::RunIoFormat: return "RunIoFormat";
        case ErrorCode::CompileSyntax: return "CompileSyntax";
        case ErrorCode::CompileType: return "CompileType";
        case ErrorCode::CompileUndefined: return "CompileUndefined";
        case ErrorCode::CompileBadMain: return "CompileBadMain";
        case ErrorCode::Usage: return "Usage";
    }
    return "Unknown";
}

std::string formatError(const ErrorState& error) {
    return "EyeVM runtime error: " + std::string(kErrorName(error.code)) + "\n  message: " + error.message + "\n";
}
