// Автономные тесты компилятора Eye. Программы задаются строками в памяти.
#include "ast.hpp"
#include "bytecode.hpp"
#include "byteio.hpp"
#include "codegen.hpp"
#include "compiler.hpp"
#include "emit.hpp"
#include "lexer.hpp"
#include "limits.hpp"
#include "opcodes.hpp"
#include "parser.hpp"
#include "sema.hpp"

#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <sstream>
#include <string>
#include <variant>
#include <vector>

namespace {

int checks_run = 0;
int checks_failed = 0;

void check(bool cond, const char* expr, int line) {
    ++checks_run;
    if (!cond) {
        ++checks_failed;
        std::cerr << "FAIL (line " << line << "): " << expr << "\n";
    }
}

#define CHECK(cond) check(static_cast<bool>(cond), #cond, __LINE__)

using namespace eyevm::compiler;

constexpr const OpcodeInfo& opcodeInfo(Opcode op) {
    return OPCODE_TABLE[static_cast<std::uint8_t>(op)];
}
constexpr bool isKnownOpcode(std::uint8_t byte) {
    return !OPCODE_TABLE[byte].mnemonic.empty();
}
constexpr std::size_t instructionSize(Opcode op) {
    switch (opcodeInfo(op).encoding) {
        case OperandEncoding::None: return 1;
        case OperandEncoding::U32: return 5;
        case OperandEncoding::I64: return 9;
        case OperandEncoding::U32U16: return 7;
    }
    return 0;
}


std::expected<LoadedProgram, CompileError> compileString(const std::string& src) {
    Lexer lexer(src, "<test>");
    auto tokens = lexer.tokenize();
    if (!tokens) {
        return std::unexpected(tokens.error());
    }
    std::vector<CompileError> errors;
    Parser parser(std::move(*tokens), "<test>", false, errors);
    auto program = parser.parseProgram();
    if (!errors.empty()) {
        return std::unexpected(errors.front());
    }
    Sema sema(*program, "<test>", false, errors);
    sema.run();
    if (!errors.empty()) {
        return std::unexpected(errors.front());
    }
    Codegen codegen(*program, "<test>");
    return codegen.run();
}

bool containsByte(const std::vector<std::uint8_t>& code, Opcode op) {
    const auto needle = static_cast<std::uint8_t>(op);
    for (const auto b : code) {
        if (b == needle) {
            return true;
        }
    }
    return false;
}

bool hasStringConst(const LoadedProgram& program, std::string_view s) {
    for (const auto& c : program.constants) {
        if (const auto* str = std::get_if<std::string>(&c)) {
            if (*str == s) {
                return true;
            }
        }
    }
    return false;
}

void expectOk(const std::string& src, const char* label) {
    auto result = compileString(src);
    ++checks_run;
    if (result) {
        return;
    }
    ++checks_failed;
    std::cerr << "FAIL: '" << label << "' must compile, got "
              << kErrorName(result.error().code) << ": " << result.error().message << "\n";
}

void expectError(const std::string& src, ErrorCode expected, const char* label) {
    auto result = compileString(src);
    ++checks_run;
    if (!result && result.error().code == expected) {
        return;
    }
    ++checks_failed;
    std::cerr << "FAIL: '" << label << "' must fail with " << kErrorName(expected) << "\n";
}

std::size_t semanticErrorCount(const std::string& src, bool keep_going) {
    Lexer lexer(src, "<t>");
    auto tokens = lexer.tokenize();
    if (!tokens) {
        return 0;
    }
    std::vector<CompileError> errors;
    Parser parser(std::move(*tokens), "<t>", keep_going, errors);
    auto program = parser.parseProgram();
    if (!errors.empty()) {
        return errors.size();
    }
    Sema sema(*program, "<t>", keep_going, errors);
    sema.run();
    return errors.size();
}

void testOpcodeTable() {
    CHECK(opcodeInfo(Opcode::Call).mnemonic == "CALL");
    CHECK(opcodeInfo(Opcode::Call).encoding == OperandEncoding::U32U16);
    CHECK(instructionSize(Opcode::Call) == 7);
    CHECK(instructionSize(Opcode::PushImm) == 9);
    CHECK(instructionSize(Opcode::Jz) == 5);
    CHECK(!isKnownOpcode(0xFF));
}

void testLexer() {
    Lexer lexer("int a = 67; // c\n/* b */ 'h' \"hi\\n\"", "<t>");
    auto tokens = lexer.tokenize();
    CHECK(tokens.has_value());
    if (!tokens) {
        return;
    }
    CHECK((*tokens)[3].int_value == 67);
    CHECK((*tokens)[5].int_value == 'h');
    CHECK((*tokens)[6].str_value == "hi\n");
    Lexer bad("\"unterminated", "<t>");
    auto failed = bad.tokenize();
    CHECK(!failed.has_value());
    if (!failed) {
        CHECK(failed.error().code == ErrorCode::CompileSyntax);
    }
    Lexer comment("/* no end", "<t>");
    CHECK(!comment.tokenize().has_value());
    Lexer multi("'ab'", "<t>");
    CHECK(!multi.tokenize().has_value());
}

void testFolding() {
    auto image = compileString("func main(): int { return 2 + 3 * 4; }");
    CHECK(image.has_value());
    if (!image) {
        return;
    }
    CHECK(image->code[0] == static_cast<std::uint8_t>(Opcode::PushImm));
    const std::int64_t pushed = std::bit_cast<std::int64_t>(
        readLeU64(std::span<const std::uint8_t>(image->code).subspan(1, 8)));
    CHECK(pushed == 14);
    CHECK(image->code.back() == static_cast<std::uint8_t>(Opcode::Halt));
    CHECK(hasStringConst(*image, "main"));
}

void testWrap() {
    auto image = compileString("func main(): int { return 9223372036854775807 + 1; }");
    CHECK(image.has_value());
    if (!image) {
        return;
    }
    CHECK(image->code[0] == static_cast<std::uint8_t>(Opcode::PushConst));
    bool found = false;
    for (const auto& c : image->constants) {
        if (const auto* v = std::get_if<std::int64_t>(&c)) {
            found |= *v == INT64_MIN;
        }
    }
    CHECK(found);
}

void testGlobals() {
    auto image = compileString("int g = 7; const int N = 5;\n"
                               "func main(): int { g = g + N; return g; }");
    CHECK(image.has_value());
    if (!image) {
        return;
    }
    CHECK(image->globals_init.size() == 1);
    CHECK(image->globals_init[0] == 7);
    CHECK(containsByte(image->code, Opcode::LoadGlobal));
    CHECK(containsByte(image->code, Opcode::StoreGlobal));
}

void testStringPool() {
    auto image = compileString(
        R"EYE(func main(): int { print("dup"); print("dup"); return 0; })EYE");
    CHECK(image.has_value());
    if (!image) {
        return;
    }
    CHECK(image->constants.size() == 2);
    CHECK(containsByte(image->code, Opcode::PrintStr));
}

// Спека 3.8: && и || — полные AND/OR, без короткой схемы.
void testLogicalAreEager() {
    auto image = compileString(R"EYE(
func main(): int {
    bool a = true;
    bool b = false;
    bool c = a && b;
    bool d = a || b;
    bool e = !a;
    print(c); print(d); print(e); print_endl();
    return 0;
}
)EYE");
    CHECK(image.has_value());
    if (!image) {
        return;
    }
    CHECK(containsByte(image->code, Opcode::And));
    CHECK(containsByte(image->code, Opcode::Or));
    CHECK(containsByte(image->code, Opcode::CmpEq));
    CHECK(!containsByte(image->code, Opcode::Jnz));
}

void testArraysObjectsIo() {
    auto image = compileString(R"EYE(
const string S = "hi";
object Point { int x; int y; }
func sum(int a, int b): int { return a + b; }
func noop(): void { return; }
func main(): int {
    print(S);
    array<char, 2> w = {'a', 'b'};
    print(w);
    Point p = {20, 10};
    p.x = sum(p.y, 1);
    print(p.x);
    int n = read_int();
    char c = read_char();
    print(n); print(c); print_endl();
    noop();
    free(w);
    free(p);
    return 0;
}
)EYE");
    CHECK(image.has_value());
    if (!image) {
        return;
    }
    CHECK(image->functions.size() == 3);
    CHECK(hasStringConst(*image, "hi"));
    CHECK(containsByte(image->code, Opcode::NewArray));
    CHECK(containsByte(image->code, Opcode::ArrayLen));
    CHECK(containsByte(image->code, Opcode::PrintChar));
    CHECK(containsByte(image->code, Opcode::Alloc));
    CHECK(containsByte(image->code, Opcode::StoreAt));
    CHECK(containsByte(image->code, Opcode::LoadAt));
    CHECK(containsByte(image->code, Opcode::Call));
    CHECK(containsByte(image->code, Opcode::Pop));
    CHECK(containsByte(image->code, Opcode::ReadInt));
    CHECK(containsByte(image->code, Opcode::ReadChar));
    CHECK(containsByte(image->code, Opcode::Free));
}

void testControlFlowAndRecursion() {
    auto image = compileString(R"EYE(
func fact(int n): int {
    if (n <= 1) { return 1; }
    return n * fact(n - 1);
}
func main(): int {
    int i = 0;
    while (i < 5) {
        if (i == 3) { i = i + 2; } else { i = i + 1; }
    }
    print(fact(10));
    print_endl();
    return i;
}
)EYE");
    CHECK(image.has_value());
    if (!image) {
        return;
    }
    CHECK(image->entry_func == 1);
    CHECK(containsByte(image->code, Opcode::Jz));
    CHECK(containsByte(image->code, Opcode::Jmp));
    CHECK(containsByte(image->code, Opcode::CmpLe));
}

void testSpecProgram() {
    expectOk(R"EYE(
const int N = 5;
object Point {
    int x;
    int y;
}
func sum(int a, int b): int {
    return a + b;
}
func main(): int {
    Point p = {20, 10};
    array<int, N> arr;
    int i = 0;
    while (i < N) {
        arr[i] = sum(p.x, i);
        i = i + 1;
    }
    print(arr[0]);
    print_endl();
    print(p.y);
    print_endl();
    return 0;
}
)EYE", "spec 7.5 program");
}


void testErrors() {
    expectError("func main(): int { return x; }", ErrorCode::CompileUndefined, "undefined");
    expectError("func main(): int { int a = true; return 0; }", ErrorCode::CompileType, "bool->int");
    expectError("func foo(): int { return 0; }", ErrorCode::CompileBadMain, "no main");
    expectError("func main(): int { return 0 }", ErrorCode::CompileSyntax, "no semicolon");
    expectError("const int N = 5; func main(): int { N = 6; return 0; }",
                ErrorCode::CompileType, "assign const");
    expectError("func f(int a): int { return a; } func main(): int { return f(1, 2); }",
                ErrorCode::CompileType, "argc mismatch");
    expectError("func main(): int { return 1 / 0; }", ErrorCode::CompileType, "const div zero");
    expectError("func main(): int { char c = 65; return 0; }", ErrorCode::CompileType, "int->char");
    expectError("func main(): bool { return 0; }", ErrorCode::CompileBadMain, "main returns bool");
    expectError("func main(int a): int { return 0; }", ErrorCode::CompileBadMain, "main with args");
    expectError("func main(): int { int n = 3; array<int, n> a; return 0; }",
                ErrorCode::CompileType, "non-const length");
    expectError("object P { int x; } func main(): int { P p; return 0; }",
                ErrorCode::CompileSyntax, "object without init");
    expectError("object P { int x; int y; } func main(): int { P p = {1}; return 0; }",
                ErrorCode::CompileType, "field count");
    expectError("func main(): int { int h = 1; free(h); return 0; }",
                ErrorCode::CompileType, "free of int");
    expectError("object P { int x; } func main(): int { P p = {1}; return p.z; }",
                ErrorCode::CompileUndefined, "unknown field");
    expectError(R"EYE(func main(): int { string s = "x"; return 0; })EYE",
                ErrorCode::CompileType, "non-const string");
    expectError("array<int, 3> g; func main(): int { return 0; }",
                ErrorCode::CompileType, "global array");
    expectError("func main(): int { if (1) { return 1; } return 0; }",
                ErrorCode::CompileType, "int condition");
    expectOk("func main(): int { char c = 'A'; return c; }", "char->int");
    expectOk("func main(): int { array<int, (2 + 3)> a; return 0; }", "paren length");
    expectOk("func f(): void { } func main(): int { f(); return 0; }", "implicit void return");
    expectOk("func main(): int { int z = 0; int a = 10 / z; print(a); return 0; }", "runtime div0");
    expectOk("func main(): int { array<int, 5> a; int i = 7; print(a[i]); return 0; }",
             "runtime bounds");
}

void testKeepGoing() {
    const std::string src = "func main(): int { int a = true; int b = false; return z; }";
    CHECK(semanticErrorCount(src, true) >= 3);
    CHECK(semanticErrorCount(src, false) == 1);
}

void testCrcAndSerialize() {
    const std::string sample = "123456789";
    const std::vector<std::uint8_t> bytes(sample.begin(), sample.end());
    CHECK(crc32(bytes) == 0xCBF43926u);

    auto image = compileString("func main(): int { return 0; }");
    CHECK(image.has_value());
    if (!image) {
        return;
    }
    auto file = serializeEyeb(*image);
    CHECK(file.has_value());
    if (!file) {
        return;
    }
    const std::span<const std::uint8_t> span(*file);
    CHECK(span.size() > HEADER_SIZE);
    CHECK((*file)[0] == 'E' && (*file)[3] == 'B');
    CHECK(readLeU16(span.subspan(4, 2)) == FORMAT_VERSION_MAJOR);
    CHECK(readLeU16(span.subspan(6, 2)) == FORMAT_VERSION_MINOR);
    CHECK(readLeU32(span.subspan(8, 4)) == image->entry_func);
    CHECK(readLeU32(span.subspan(12, 4)) == image->constants.size());
    CHECK(readLeU32(span.subspan(16, 4)) == image->globals_init.size());
    CHECK(readLeU32(span.subspan(20, 4)) == image->functions.size());
    CHECK(readLeU32(span.subspan(24, 4)) == image->code.size());
    CHECK(readLeU32(span.subspan(28, 4)) == crc32(span.subspan(HEADER_SIZE)));

    auto damaged = *file;
    damaged[HEADER_SIZE] ^= 0xFFu;
    CHECK(crc32(std::span<const std::uint8_t>(damaged).subspan(HEADER_SIZE)) !=
          readLeU32(span.subspan(28, 4)));
}

void testPrintTemps() {
    std::string source = "func echo(array<char, 1> a): int { print(a); print(a); return 0; } "
                         "func plain(): int { return 0; } "
                         "func main(): int { array<char, 1> a = {'X'}; ";
    for (int i = 0; i < 5000; ++i) {
        source += "print(a); ";
    }
    source += "free(a); return 0; }";
    auto image = compileString(source);
    CHECK(image.has_value());
    if (image) {
        CHECK(image->functions.size() == 3);
        if (image->functions.size() == 3) {
            CHECK(image->functions[0].argc == 1);
            CHECK(image->functions[0].nlocals == 2);
            CHECK(image->functions[1].nlocals == 0);
            CHECK(image->functions[image->entry_func].nlocals == 3);
        }
        CHECK(serializeEyeb(*image).has_value());
    }

    // Reserve all user locals first; the extra pair must still obey MAX_LOCALS.
    std::string boundary = "func main(): int { array<char, 1> a = {'X'}; ";
    for (std::uint32_t i = 1; i < MAX_LOCALS - 2; ++i) {
        boundary += "int v" + std::to_string(i) + "; ";
    }
    auto fits = compileString(boundary + "print(a); free(a); return 0; }");
    CHECK(fits.has_value());
    if (fits) {
        CHECK(fits->functions[fits->entry_func].nlocals == MAX_LOCALS);
    }
    auto exceeds = compileString(boundary + "int extra;\n    print(a); free(a); return 0; }");
    CHECK(!exceeds.has_value());
    if (!exceeds) {
        CHECK(exceeds.error().code == ErrorCode::CompileType);
        CHECK(exceeds.error().file == "<test>");
        CHECK(exceeds.error().line == 2);
        CHECK(exceeds.error().column == 11);
        CHECK(exceeds.error().message == "too many locals (including compiler temporaries)");
    }
}

void testCodegenDiagnostic() {
    const std::string literal(MAX_STRING_CONST_SIZE, 'x');
    const std::string prefix = "func main(): int {\n    print(\"";
    const std::string suffix = "\"); return 0; }";
    CHECK(compileString(prefix + literal + suffix).has_value());
    auto oversized = compileString(prefix + literal + "x" + suffix);
    CHECK(!oversized.has_value());
    if (!oversized) {
        CHECK(oversized.error().code == ErrorCode::CompileType);
        CHECK(oversized.error().file == "<test>");
        CHECK(oversized.error().line == 2);
        CHECK(oversized.error().column == 11);
        CHECK(oversized.error().message == "string constant exceeds 1 MiB");
    }
    auto invalid = serializeEyeb(LoadedProgram{});
    CHECK(!invalid.has_value());
    if (!invalid) {
        auto error = std::move(invalid.error());
        error.file = "program.eye";
        CHECK(formatCompileError(error).find("program.eye (source position unavailable)")
              != std::string::npos);
    }
}

void testCompileFile() {
    const auto dir = std::filesystem::temp_directory_path() / "eyecc_unit_test";
    std::filesystem::create_directories(dir);
    const auto src = dir / "prog.eye";
    const auto out = dir / "prog.eyeb";
    {
        std::ofstream f(src, std::ios::binary);
        f << "func main(): int { print(\"ok\"); print_endl(); return 0; }";
    }
    CompileOptions opts;
    CHECK(compileFile(src, out, opts).has_value());
    CHECK(std::filesystem::exists(out));
    auto missing = compileFile(dir / "no_such.eye", out, opts);
    CHECK(!missing.has_value());
    if (!missing) {
        CHECK(missing.error().code == ErrorCode::Usage);
    }
    {
        std::ofstream f(src, std::ios::binary);
        f << "func main(): int { int a = true; int b = false; return z; }";
    }
    opts.keep_going = true;
    std::ostringstream diagnostics;
    auto* previous = std::cerr.rdbuf(diagnostics.rdbuf());
    auto multiple = compileFile(src, out, opts);
    std::cerr.rdbuf(previous);
    CHECK(diagnostics.str().empty());
    CHECK(!multiple.has_value());
    if (!multiple) {
        CHECK(multiple.error().additional.size() >= 2);
        CHECK(!multiple.error().source_line.empty());
        CHECK(formatCompileError(multiple.error()).find("CompileUndefined") != std::string::npos);
    }
    std::filesystem::remove_all(dir);
}

} // namespace

int main() {
    testOpcodeTable();
    testLexer();
    testFolding();
    testWrap();
    testGlobals();
    testStringPool();
    testLogicalAreEager();
    testArraysObjectsIo();
    testControlFlowAndRecursion();
    testSpecProgram();
    testErrors();
    testKeepGoing();
    testCrcAndSerialize();
    testPrintTemps();
    testCodegenDiagnostic();
    testCompileFile();
    std::cout << "test_compiler: " << (checks_run - checks_failed) << "/" << checks_run
              << " checks passed\n";
    return checks_failed == 0 ? 0 : 1;
}
