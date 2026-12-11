#include "check.hpp"
#include "errors.hpp"

int main()
{
    struct ExpectedCode {
        ErrorCode code;
        std::uint16_t number;
        std::string_view name;
    };
    constexpr ExpectedCode codes[] = {
        {ErrorCode::Ok, 0, "Ok"},
        {ErrorCode::LoadBadMagic, 100, "LoadBadMagic"},
        {ErrorCode::LoadBadVersion, 101, "LoadBadVersion"},
        {ErrorCode::LoadTruncated, 102, "LoadTruncated"},
        {ErrorCode::LoadBadChecksum, 103, "LoadBadChecksum"},
        {ErrorCode::LoadBadSection, 104, "LoadBadSection"},
        {ErrorCode::LoadBadConst, 105, "LoadBadConst"},
        {ErrorCode::LoadBadFunc, 106, "LoadBadFunc"},
        {ErrorCode::LoadBadEntry, 107, "LoadBadEntry"},
        {ErrorCode::RunBadOpcode, 200, "RunBadOpcode"},
        {ErrorCode::RunStackUnderflow, 201, "RunStackUnderflow"},
        {ErrorCode::RunStackOverflow, 202, "RunStackOverflow"},
        {ErrorCode::RunCallStackOverflow, 203, "RunCallStackOverflow"},
        {ErrorCode::RunBadAddress, 204, "RunBadAddress"},
        {ErrorCode::RunBadPc, 205, "RunBadPc"},
        {ErrorCode::RunDivZero, 206, "RunDivZero"},
        {ErrorCode::RunDivOverflow, 207, "RunDivOverflow"},
        {ErrorCode::RunArrayBounds, 208, "RunArrayBounds"},
        {ErrorCode::RunHeapOom, 209, "RunHeapOom"},
        {ErrorCode::RunDoubleFree, 210, "RunDoubleFree"},
        {ErrorCode::RunInvalidFree, 211, "RunInvalidFree"},
        {ErrorCode::RunBadArgc, 212, "RunBadArgc"},
        {ErrorCode::RunBadLocal, 213, "RunBadLocal"},
        {ErrorCode::RunBadConst, 214, "RunBadConst"},
        {ErrorCode::RunIoEof, 300, "RunIoEof"},
        {ErrorCode::RunIoFormat, 301, "RunIoFormat"},
        {ErrorCode::RunIoWrite, 302, "RunIoWrite"},
        {ErrorCode::RunInstructionLimit, 217, "RunInstructionLimit"},
        {ErrorCode::CompileSyntax, 400, "CompileSyntax"},
        {ErrorCode::CompileType, 401, "CompileType"},
        {ErrorCode::CompileUndefined, 402, "CompileUndefined"},
        {ErrorCode::CompileBadMain, 403, "CompileBadMain"},
        {ErrorCode::Usage, 500, "Usage"},
    };
    for (const auto& test : codes) {
        CHECK(static_cast<std::uint16_t>(test.code) == test.number);
        CHECK(kErrorName(test.code) == test.name);
    }

    const ErrorState sample{ErrorCode::RunArrayBounds, 0x42, "main", 17,
                            "array index 10 out of bounds for length 5"};
    CHECK(formatError(sample) == "EyeVM runtime error: RunArrayBounds (208)\n"
                                 "  at pc=0x00000042, function=main, line=17\n"
                                 "  message: array index 10 out of bounds for length 5");
    auto unknown_line = sample;
    unknown_line.line = 0;
    CHECK(!formatError(unknown_line).contains("line="));
    unknown_line.function.clear();
    CHECK(formatError(unknown_line).contains("function=<unknown>"));
    CHECK(kErrorName(static_cast<ErrorCode>(999)) == "UnknownError");
}
