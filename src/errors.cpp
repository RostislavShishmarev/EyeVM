#include "errors.hpp"

#include <format>

std::string_view kErrorName(const ErrorCode code) noexcept
{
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
    case ErrorCode::RunIoEof: return "RunIoEof";
    case ErrorCode::RunIoFormat: return "RunIoFormat";
    case ErrorCode::RunIoWrite: return "RunIoWrite";
    case ErrorCode::RunInstructionLimit: return "RunInstructionLimit";
    case ErrorCode::CompileSyntax: return "CompileSyntax";
    case ErrorCode::CompileType: return "CompileType";
    case ErrorCode::CompileUndefined: return "CompileUndefined";
    case ErrorCode::CompileBadMain: return "CompileBadMain";
    case ErrorCode::Usage: return "Usage";
    }
    return "UnknownError";
}

std::string formatError(const ErrorState& error)
{
    const std::string_view function = error.function;
    const std::string_view message =
        error.message.empty() ? "detailed diagnostic unavailable" : std::string_view(error.message);
    auto text = std::format("EyeVM runtime error: {} ({})\n  at pc=0x{:08x}, function={}",
                            kErrorName(error.code), static_cast<std::uint16_t>(error.code), error.pc,
                            function.empty() ? "<unknown>" : function);
    if (error.line != 0) {
        text += std::format(", line={}", error.line);
    }
    text += std::format("\n  message: {}", message);
    return text;
}
