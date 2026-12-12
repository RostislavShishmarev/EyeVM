// Тесты соответствия спецификации EyeVM + граничные случаи.
// Каждый тест помечен пунктом спеки. Внешние файлы не используются.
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

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <iostream>
#include <span>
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


std::expected<LoadedProgram, CompileError> compileSource(const std::string& src) {
    Lexer lexer(src, "<spec>");
    auto tokens = lexer.tokenize();
    if (!tokens) {
        return std::unexpected(tokens.error());
    }
    std::vector<CompileError> errors;
    Parser parser(std::move(*tokens), "<spec>", false, errors);
    auto program = parser.parseProgram();
    if (!errors.empty()) {
        return std::unexpected(errors.front());
    }
    Sema sema(*program, "<spec>", false, errors);
    sema.run();
    if (!errors.empty()) {
        return std::unexpected(errors.front());
    }
    Codegen codegen(*program);
    return codegen.run();
}

void expectOk(const std::string& src, const char* label) {
    auto result = compileSource(src);
    ++checks_run;
    if (result) {
        return;
    }
    ++checks_failed;
    std::cerr << "FAIL: '" << label << "' must compile; got "
              << kErrorName(result.error().code) << ": " << result.error().message << "\n";
}

void expectCode(const std::string& src, ErrorCode expected, const char* label) {
    auto result = compileSource(src);
    ++checks_run;
    if (!result && result.error().code == expected) {
        return;
    }
    ++checks_failed;
    std::cerr << "FAIL: '" << label << "' must give " << kErrorName(expected) << "\n";
}

bool containsOp(const std::vector<std::uint8_t>& code, Opcode op) {
    const auto needle = static_cast<std::uint8_t>(op);
    return std::find(code.begin(), code.end(), needle) != code.end();
}

bool hasStringConst(const LoadedProgram& p, std::string_view s) {
    for (const auto& c : p.constants) {
        if (const auto* str = std::get_if<std::string>(&c)) {
            if (*str == s) {
                return true;
            }
        }
    }
    return false;
}

bool hasIntConst(const LoadedProgram& p, std::int64_t v) {
    for (const auto& c : p.constants) {
        if (const auto* n = std::get_if<std::int64_t>(&c)) {
            if (*n == v) {
                return true;
            }
        }
    }
    return false;
}

// Спека 3.8: !a  ->  PUSH_IMM 0 ; CMP_EQ
bool hasLogicalNotPattern(const std::vector<std::uint8_t>& code) {
    const auto push_imm = static_cast<std::uint8_t>(Opcode::PushImm);
    const auto cmp_eq = static_cast<std::uint8_t>(Opcode::CmpEq);
    for (std::size_t i = 0; i + 10 <= code.size(); ++i) {
        if (code[i] != push_imm) {
            continue;
        }
        bool zero = true;
        for (std::size_t k = 1; k <= 8; ++k) {
            if (code[i + k] != 0) {
                zero = false;
                break;
            }
        }
        if (zero && code[i + 9] == cmp_eq) {
            return true;
        }
    }
    return false;
}

// Спека 2.1-2.5: независимая разборка файла по таблицам спеки.
bool checkEyebLayout(const LoadedProgram& program, const std::vector<std::uint8_t>& file) {
    if (file.size() < HEADER_SIZE) {
        return false;
    }
    const std::span<const std::uint8_t> s(file);
    if (s[0] != 'E' || s[1] != 'Y' || s[2] != 'E' || s[3] != 'B') return false;
    if (readLeU16(s.subspan(4, 2)) != FORMAT_VERSION_MAJOR) return false;
    if (readLeU16(s.subspan(6, 2)) != FORMAT_VERSION_MINOR) return false;
    if (readLeU32(s.subspan(8, 4)) != program.entry_func) return false;
    if (readLeU32(s.subspan(12, 4)) != program.constants.size()) return false;
    if (readLeU32(s.subspan(16, 4)) != program.globals_init.size()) return false;
    if (readLeU32(s.subspan(20, 4)) != program.functions.size()) return false;
    if (readLeU32(s.subspan(24, 4)) != program.code.size()) return false;
    if (readLeU32(s.subspan(28, 4)) != crc32(s.subspan(HEADER_SIZE))) return false;

    std::size_t off = HEADER_SIZE;
    for (const auto& c : program.constants) {
        if (off + 4 > file.size()) return false;
        const bool is_int = std::holds_alternative<std::int64_t>(c);
        if (file[off] != (is_int ? 1u : 2u)) return false;
        if (file[off + 1] != 0 || file[off + 2] != 0 || file[off + 3] != 0) return false;
        off += 4;
        if (is_int) {
            if (off + 8 > file.size()) return false;
            const auto stored = std::bit_cast<std::int64_t>(readLeU64(s.subspan(off, 8)));
            if (stored != std::get<std::int64_t>(c)) return false;
            off += 8;
        } else {
            const auto& str = std::get<std::string>(c);
            if (off + 4 > file.size()) return false;
            if (readLeU32(s.subspan(off, 4)) != str.size()) return false;
            off += 4;
            if (off + str.size() > file.size()) return false;
            for (std::size_t i = 0; i < str.size(); ++i) {
                if (file[off + i] != static_cast<std::uint8_t>(str[i])) return false;
            }
            off += str.size();
        }
    }
    for (const std::int64_t g : program.globals_init) {
        if (off + 8 > file.size()) return false;
        if (std::bit_cast<std::int64_t>(readLeU64(s.subspan(off, 8))) != g) return false;
        off += 8;
    }
    for (const auto& f : program.functions) {
        if (off + 12 > file.size()) return false;
        if (readLeU32(s.subspan(off, 4)) != f.entry_pc) return false;
        if (readLeU16(s.subspan(off + 4, 2)) != f.argc) return false;
        if (readLeU16(s.subspan(off + 6, 2)) != f.nlocals) return false;
        if (readLeU32(s.subspan(off + 8, 4)) != f.name_const) return false;
        if (f.name_const >= program.constants.size()) return false;
        if (!std::holds_alternative<std::string>(program.constants[f.name_const])) return false;
        off += 12;
    }
    if (off + program.code.size() != file.size()) return false;
    for (std::size_t i = 0; i < program.code.size(); ++i) {
        if (file[off + i] != program.code[i]) return false;
    }
    return true;
}

// Спека 2.6: структурная корректность кода.
bool checkCodeStructure(const LoadedProgram& program) {
    if (program.functions.empty() || program.code.empty()) return false;
    std::vector<std::uint32_t> starts;
    for (const auto& f : program.functions) {
        starts.push_back(f.entry_pc);
    }
    std::sort(starts.begin(), starts.end());
    if (starts.front() != 0) return false;
    for (std::size_t i = 1; i < starts.size(); ++i) {
        if (starts[i] == starts[i - 1]) return false;
    }
    const std::span<const std::uint8_t> code(program.code);
    for (std::size_t i = 0; i < starts.size(); ++i) {
        const std::uint32_t begin = starts[i];
        const std::uint32_t end = (i + 1 < starts.size())
                                      ? starts[i + 1]
                                      : static_cast<std::uint32_t>(program.code.size());
        if (begin >= end) return false;
        std::vector<std::uint32_t> insn;
        std::vector<std::uint32_t> jumps;
        std::uint8_t last = 0;
        std::uint32_t pc = begin;
        while (pc < end) {
            insn.push_back(pc);
            const std::uint8_t byte = program.code[pc];
            if (!isKnownOpcode(byte)) return false;
            const auto op = static_cast<Opcode>(byte);
            const std::size_t size = instructionSize(op);
            if (static_cast<std::size_t>(end - pc) < size) return false;
            if (op == Opcode::Jmp || op == Opcode::Jz || op == Opcode::Jnz) {
                jumps.push_back(readLeU32(code.subspan(pc + 1, 4)));
            }
            if (op == Opcode::Call &&
                readLeU32(code.subspan(pc + 1, 4)) >= program.functions.size()) {
                return false;
            }
            if ((op == Opcode::LoadGlobal || op == Opcode::StoreGlobal) &&
                readLeU32(code.subspan(pc + 1, 4)) >= program.globals_init.size()) {
                return false;
            }
            last = byte;
            pc += static_cast<std::uint32_t>(size);
        }
        if (last != static_cast<std::uint8_t>(Opcode::Ret) &&
            last != static_cast<std::uint8_t>(Opcode::Halt) &&
            last != static_cast<std::uint8_t>(Opcode::Jmp)) {
            return false;
        }
        for (const std::uint32_t target : jumps) {
            if (target < begin || target >= end) return false;
            if (std::find(insn.begin(), insn.end(), target) == insn.end()) return false;
        }
    }
    return true;
}

std::string manyParams(std::size_t n) {
    std::string s = "func f(";
    for (std::size_t i = 0; i < n; ++i) {
        if (i != 0) s += ", ";
        s += "int p" + std::to_string(i);
    }
    s += "): int { return 0; }\nfunc main(): int { return 0; }\n";
    return s;
}

std::string manyLocals(std::size_t n) {
    std::string s = "func main(): int {\n";
    for (std::size_t i = 0; i < n; ++i) {
        s += "int v" + std::to_string(i) + " = 0;\n";
    }
    s += "return 0;\n}\n";
    return s;
}

std::string manyGlobals(std::size_t n) {
    std::string s;
    for (std::size_t i = 0; i < n; ++i) {
        s += "int g" + std::to_string(i) + " = " + std::to_string(i) + ";\n";
    }
    s += "func main(): int { return g0; }\n";
    return s;
}

std::string manyFunctions(std::size_t n) {
    std::string s;
    for (std::size_t i = 0; i < n; ++i) {
        s += "func f" + std::to_string(i) + "(): int { return " + std::to_string(i) + "; }\n";
    }
    s += "func main(): int { return f0(); }\n";
    return s;
}

// --- 3.1: таблица опкодов ---
void testIsaTable() {
    CHECK(OPCODE_TABLE.size() == 256);
    std::size_t known = 0;
    for (const auto& info : OPCODE_TABLE) {
        if (!info.mnemonic.empty()) {
            ++known;
        }
    }
    CHECK(known == 47);
    CHECK(!isKnownOpcode(0x02));
    CHECK(!isKnownOpcode(0x0F));
    CHECK(!isKnownOpcode(0xFF));
    CHECK(instructionSize(Opcode::Nop) == 1);
    CHECK(instructionSize(Opcode::PushImm) == 9);
    CHECK(instructionSize(Opcode::PushConst) == 5);
    CHECK(instructionSize(Opcode::Jz) == 5);
    CHECK(instructionSize(Opcode::Call) == 7);
    CHECK(instructionSize(Opcode::PrintStr) == 5);
    CHECK(opcodeInfo(Opcode::Call).encoding == OperandEncoding::U32U16);
    CHECK(opcodeInfo(Opcode::Call).mnemonic == "CALL");
}

// --- 2.1-2.5: раскладка файла ---
void testFileLayout() {
    const std::string sample = "123456789";
    const std::vector<std::uint8_t> probe(sample.begin(), sample.end());
    CHECK(crc32(probe) == 0xCBF43926u);

    auto program = compileSource(R"EYE(
int g = 7;
const string S = "hi";
func add(int a, int b): int { return a + b; }
func main(): int { print(S); print(add(g, 1)); print_endl(); return 0; }
)EYE");
    CHECK(program.has_value());
    if (!program) return;
    auto file = serializeEyeb(*program);
    CHECK(file.has_value());
    if (!file) return;
    CHECK(checkEyebLayout(*program, *file));
    CHECK(checkCodeStructure(*program));
    CHECK(program->globals_init.size() == 1);
    CHECK(program->globals_init[0] == 7);
    CHECK(program->functions.size() == 2);
    CHECK(program->functions[0].argc == 2);
    CHECK(program->entry_func == 1);
    CHECK(hasStringConst(*program, "add"));
    CHECK(hasStringConst(*program, "main"));

    auto damaged = *file;
    damaged[HEADER_SIZE] ^= 0xFFu;
    CHECK(crc32(std::span<const std::uint8_t>(damaged).subspan(HEADER_SIZE)) !=
          readLeU32(std::span<const std::uint8_t>(*file).subspan(28, 4)));
}

// --- 2.6: структура кода на программе с циклом, ветвлением, вызовом ---
void testCodeStructure() {
    auto program = compileSource(R"EYE(
const int N = 5;
object Point { int x; int y; }
func sum(int a, int b): int { return a + b; }
func main(): int {
    Point p = {20, 10};
    array<int, N> arr;
    int i = 0;
    while (i < N) {
        arr[i] = sum(p.x, i);
        i = i + 1;
    }
    if (arr[0] == 20) { print(arr[0]); } else { print(p.y); }
    print_endl();
    free(arr);
    free(p);
    return 0;
}
)EYE");
    CHECK(program.has_value());
    if (!program) return;
    CHECK(checkCodeStructure(*program));
    auto file = serializeEyeb(*program);
    CHECK(file.has_value());
    if (file) {
        CHECK(checkEyebLayout(*program, *file));
    }
}

// --- 3.8 / 8.3 №2: полное вычисление логических операций ---
void testEagerLogical() {
    auto program = compileSource(R"EYE(
func main(): int {
    bool a = true;
    bool b = false;
    print(a && b);
    print(a || b);
    print(!a);
    print_endl();
    return 0;
}
)EYE");
    CHECK(program.has_value());
    if (!program) return;
    CHECK(containsOp(program->code, Opcode::And));
    CHECK(containsOp(program->code, Opcode::Or));
    CHECK(hasLogicalNotPattern(program->code));
    CHECK(!containsOp(program->code, Opcode::Jnz));
    CHECK(checkCodeStructure(*program));
}

// --- 3.3: арифметика констант ---
void testConstArithmetic() {
    auto wrapped = compileSource("func main(): int { return 9223372036854775807 + 1; }");
    CHECK(wrapped.has_value());
    if (wrapped) {
        CHECK(hasIntConst(*wrapped, INT64_MIN));
    }
    auto min_mod = compileSource("func main(): int { return (-9223372036854775807 - 1) % -1; }");
    CHECK(min_mod.has_value());
    if (min_mod) {
        CHECK(min_mod->code[0] == static_cast<std::uint8_t>(Opcode::PushImm));
    }
    expectCode("func main(): int { return 1 / 0; }", ErrorCode::CompileType, "const div zero");
    expectCode("func main(): int { return 1 % 0; }", ErrorCode::CompileType, "const mod zero");
    expectCode("func main(): int { return (-9223372036854775807 - 1) / -1; }",
               ErrorCode::CompileType, "const INT64_MIN / -1");
    expectOk("func main(): int { return -9223372036854775807 - 1; }", "INT64_MIN literal");
    expectOk("func main(): int { char c = '\\0'; return c; }", "nul escape");
    expectOk("func main(): int { char c = '\\n'; return c; }", "newline escape");
}

// --- 7.3 / 8.3 №5: ';' после '}' запрещена ---
void testNoSemicolonAfterBrace() {
    expectCode("func main(): int { return 0; };", ErrorCode::CompileSyntax, "func };");
    expectCode("object P { int x; };\nfunc main(): int { return 0; }",
               ErrorCode::CompileSyntax, "object };");
    expectCode("func main(): int { if (true) { return 1; }; return 0; }",
               ErrorCode::CompileSyntax, "if };");
    expectCode("func main(): int { if (true) { return 1; } else { return 2; }; return 0; }",
               ErrorCode::CompileSyntax, "else };");
    expectCode("func main(): int { while (false) { return 1; }; return 0; }",
               ErrorCode::CompileSyntax, "while };");
    expectCode("func main(): int { { return 0; }; }", ErrorCode::CompileSyntax, "block };");
    expectCode("func main(): int { ; return 0; }", ErrorCode::CompileSyntax, "empty statement");
    expectCode(";\nfunc main(): int { return 0; }", ErrorCode::CompileSyntax, "top-level ;");
    expectCode("func main(): int { return 0;; }", ErrorCode::CompileSyntax, "double ;");

    expectOk("func main(): int { return 0; }", "func without ;");
    expectOk("object P { int x; }\nfunc main(): int { P p = {1}; free(p); return 0; }",
             "object without ;");
    expectOk("func main(): int { if (true) { return 1; } return 0; }", "if without ;");
    expectOk("func main(): int { while (false) { return 1; } return 0; }", "while without ;");
}

// --- 7.2: ключевые слова ---
void testKeywords() {
    expectCode("func int(): int { return 0; } func main(): int { return 0; }",
               ErrorCode::CompileSyntax, "type name as function");
    expectCode("func main(): int { int func = 1; return 0; }",
               ErrorCode::CompileSyntax, "func as variable");
    expectCode("func main(): int { int array = 1; return 0; }",
               ErrorCode::CompileSyntax, "array as variable");
    expectCode("func main(): int { int print = 1; return 0; }",
               ErrorCode::CompileSyntax, "print as variable");
    expectCode("func free(): int { return 0; } func main(): int { return 0; }",
               ErrorCode::CompileSyntax, "free as function");
}

// --- 7.4: типы ---
void testTypeRules() {
    expectCode("func main(): int { int a = true; return 0; }", ErrorCode::CompileType, "bool->int");
    expectCode("func main(): int { bool b = 1; return 0; }", ErrorCode::CompileType, "int->bool");
    expectCode("func main(): int { char c = 65; return 0; }", ErrorCode::CompileType, "int->char");
    expectOk("func main(): int { char c = 'A'; return c; }", "char->int");
    expectOk("func main(): int { char c = 'A'; return c + 1; }", "char arithmetic");
    expectCode("func main(): int { if (1) { return 1; } return 0; }",
               ErrorCode::CompileType, "int condition");
    expectCode("func main(): int { while (0) { return 1; } return 0; }",
               ErrorCode::CompileType, "int while condition");
    expectCode("func main(): int { bool b = true && 1; return 0; }",
               ErrorCode::CompileType, "int in logical");
    expectCode("func main(): int { bool b = !1; return 0; }", ErrorCode::CompileType, "! on int");
    expectCode("func main(): bool { return true; }", ErrorCode::CompileBadMain, "main bool");
    expectCode("func main(int a): int { return 0; }", ErrorCode::CompileBadMain, "main argc");
    expectCode("func foo(): int { return 0; }", ErrorCode::CompileBadMain, "no main");
}

// --- 7.3: массивы, объекты, free ---
void testHeapConstructs() {
    expectOk("func main(): int { array<int, 0> a; free(a); return 0; }", "zero-length array");
    expectOk("object E { }\nfunc main(): int { E e = {}; free(e); return 0; }", "empty object");
    expectOk("func main(): int { array<int, (2 + 3)> a; free(a); return 0; }", "const length expr");
    expectCode("func main(): int { array<int, -1> a; return 0; }",
               ErrorCode::CompileType, "negative length");
    expectCode("func main(): int { int n = 3; array<int, n> a; return 0; }",
               ErrorCode::CompileType, "non-const length");
    expectCode("func main(): int { int h = 1; free(h); return 0; }",
               ErrorCode::CompileType, "free of int");
    expectCode("object P { int x; } func main(): int { P p; return 0; }",
               ErrorCode::CompileSyntax, "object without init");
    expectCode("object P { int x; int y; } func main(): int { P p = {1}; return 0; }",
               ErrorCode::CompileType, "too few fields");
    expectCode("object P { int x; } func main(): int { P p = {1, 2}; return 0; }",
               ErrorCode::CompileType, "too many fields");
    expectCode("object P { int x; } func main(): int { P p = {true}; return 0; }",
               ErrorCode::CompileType, "wrong field type");
    expectCode("object P { int x; } func main(): int { P p = {1}; return p.z; }",
               ErrorCode::CompileUndefined, "unknown field");
    expectCode("object P { int x; int x; } func main(): int { return 0; }",
               ErrorCode::CompileType, "duplicate field");
    expectCode("func main(): int { int a = 1; a[0] = 2; return 0; }",
               ErrorCode::CompileType, "index of non-array");
    expectCode("func main(): int { int a = 1; return a.x; }",
               ErrorCode::CompileType, "field of non-object");
    expectCode("func main(): int { array<int, 2> a = {1}; return 0; }",
               ErrorCode::CompileType, "array init count");

    auto arr = compileSource(
        "func main(): int { array<int, 3> a = {1,2,3}; print(a[1]); free(a); return 0; }");
    CHECK(arr.has_value());
    if (arr) {
        CHECK(containsOp(arr->code, Opcode::NewArray));
        CHECK(containsOp(arr->code, Opcode::StoreElem));
        CHECK(containsOp(arr->code, Opcode::LoadElem));
        CHECK(containsOp(arr->code, Opcode::Free));
    }
    auto obj = compileSource(
        "object P { int x; int y; } func main(): int { P p = {1,2}; p.x = p.y; free(p); return 0; }");
    CHECK(obj.has_value());
    if (obj) {
        CHECK(containsOp(obj->code, Opcode::Alloc));
        CHECK(containsOp(obj->code, Opcode::StoreAt));
        CHECK(containsOp(obj->code, Opcode::LoadAt));
    }
}

// --- 7.3: print ---
void testPrintForms() {
    auto program = compileSource(R"EYE(
const string S = "hi";
func main(): int {
    print(1);
    print(true);
    print('c');
    print(S);
    array<char, 2> w = {'a', 'b'};
    print(w);
    print_endl();
    free(w);
    return 0;
}
)EYE");
    CHECK(program.has_value());
    if (!program) return;
    CHECK(containsOp(program->code, Opcode::PrintInt));
    CHECK(containsOp(program->code, Opcode::PrintBool));
    CHECK(containsOp(program->code, Opcode::PrintChar));
    CHECK(containsOp(program->code, Opcode::PrintStr));
    CHECK(containsOp(program->code, Opcode::PrintEndl));
    CHECK(containsOp(program->code, Opcode::ArrayLen));
    expectCode("func main(): int { array<int, 2> a = {1,2}; print(a); return 0; }",
               ErrorCode::CompileType, "print array<int,N>");
    expectCode("func main(): int { string s = \"x\"; return 0; }",
               ErrorCode::CompileType, "non-const string");
    expectCode("const string S = \"x\"; func f(string s): int { return 0; }"
               "func main(): int { return 0; }",
               ErrorCode::CompileType, "string parameter");
}

// --- 7.4: область видимости и объявления ---
void testScoping() {
    expectOk("func main(): int { int a = 1; { int a = 2; print(a); } return a; }", "shadowing");
    expectCode("func main(): int { int a = 1; int a = 2; return 0; }",
               ErrorCode::CompileType, "redefinition");
    expectCode("func main(): int { return x; }", ErrorCode::CompileUndefined, "undeclared");
    expectCode("func main(): int { return a; int a = 1; }",
               ErrorCode::CompileUndefined, "use before declaration");
    expectCode("const int A = B; const int B = 1; func main(): int { return A; }",
               ErrorCode::CompileUndefined, "forward const reference");
    expectCode("const int N = 5; func main(): int { N = 6; return 0; }",
               ErrorCode::CompileType, "assign to const");
    expectCode("func main(): int { const array<int,2> a = {1,2}; a[0] = 3; return 0; }",
               ErrorCode::CompileType, "mutate through const");
    expectCode("func f(): int { return 0; } func f(): int { return 1; }"
               "func main(): int { return 0; }",
               ErrorCode::CompileType, "duplicate function");
    expectCode("func f(int a, int a): int { return a; } func main(): int { return 0; }",
               ErrorCode::CompileType, "duplicate parameter");
    expectCode("func f(int a): int { return a; } func main(): int { return f(1,2); }",
               ErrorCode::CompileType, "argc mismatch");
    expectCode("func f(int a): int { return a; } func main(): int { return f(true); }",
               ErrorCode::CompileType, "argument type");
    expectCode("func main(): int { return nope(1); }",
               ErrorCode::CompileUndefined, "unknown function");
    expectCode("func f(): void { } func main(): int { int a = f(); return 0; }",
               ErrorCode::CompileType, "void as value");
    expectCode("func f(): void { return 1; } func main(): int { f(); return 0; }",
               ErrorCode::CompileType, "void returns value");
    expectCode("func f(): int { return; } func main(): int { return f(); }",
               ErrorCode::CompileType, "non-void empty return");
    expectOk("func f(): void { } func main(): int { f(); return 0; }", "void call statement");
    expectCode("func f(): int { } func main(): int { return f(); }",
               ErrorCode::CompileType, "missing non-void return");
}

// Программа из спеки 7.5: компилируем и проверяем структуру байткода.
void testSpecProgramDetailed() {
    const std::string src = R"EYE(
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
)EYE";

    auto program = compileSource(src);
    CHECK(program.has_value());
    if (!program) {
        return;
    }

    // Две функции: sum и main, точка входа — main (объявлен вторым).
    CHECK(program->functions.size() == 2);
    CHECK(program->entry_func == 1);

    const auto& sum = program->functions[0];
    CHECK(sum.argc == 2);
    CHECK(sum.nlocals == 0);
    CHECK(std::holds_alternative<std::string>(program->constants[sum.name_const]));
    CHECK(std::get<std::string>(program->constants[sum.name_const]) == "sum");

    const auto& main_fn = program->functions[1];
    CHECK(main_fn.argc == 0);
    CHECK(main_fn.nlocals == 3); // p, arr, i
    CHECK(std::get<std::string>(program->constants[main_fn.name_const]) == "main");

    // N — const: слот глобальных не занимает.
    CHECK(program->globals_init.empty());

    // Пул констант — только имена функций.
    CHECK(program->constants.size() == 2);

    // Тела функций идут подряд с PC=0.
    CHECK(sum.entry_pc == 0);
    CHECK(main_fn.entry_pc > 0);
    CHECK(main_fn.entry_pc < program->code.size());

    // Все требуемые опкоды присутствуют (таблица 3.8).
    const auto has = [&](Opcode op) { return containsOp(program->code, op); };
    CHECK(has(Opcode::Alloc));       // Point p = {...}
    CHECK(has(Opcode::StoreAt));     // запись type_id и полей
    CHECK(has(Opcode::LoadAt));      // p.x, p.y
    CHECK(has(Opcode::NewArray));    // array<int, N> arr
    CHECK(has(Opcode::StoreElem));   // arr[i] = ...
    CHECK(has(Opcode::LoadElem));    // print(arr[0])
    CHECK(has(Opcode::Call));        // sum(p.x, i)
    CHECK(has(Opcode::Ret));         // оба return
    CHECK(has(Opcode::CmpLt));       // i < N
    CHECK(has(Opcode::Jz));          // while (...)
    CHECK(has(Opcode::Jmp));         // цикл обратно
    CHECK(has(Opcode::PrintInt));    // print(arr[0]), print(p.y)
    CHECK(has(Opcode::PrintEndl));
    CHECK(has(Opcode::Halt));        // после main
    CHECK(has(Opcode::Add));         // a+b в sum и i+1 в цикле

    // Логических операций в программе нет — и в коде их быть не должно.
    CHECK(!has(Opcode::Jnz));
    CHECK(!has(Opcode::Or));
    CHECK(!has(Opcode::And));

    // Пп. 2.6 и 2.1–2.5: структура кода и раскладка файла.
    CHECK(checkCodeStructure(*program));
    auto file = serializeEyeb(*program);
    CHECK(file.has_value());
    if (file) {
        CHECK(checkEyebLayout(*program, *file));
        CHECK((*file)[0] == 'E' && (*file)[3] == 'B');
        CHECK(readLeU32(std::span<const std::uint8_t>(*file).subspan(28, 4)) ==
              crc32(std::span<const std::uint8_t>(*file).subspan(HEADER_SIZE)));
        // Новый эталон: sum и main не имеют недостижимого PUSH_IMM 0; RET.
        CHECK(file->size() == 324);
        CHECK(readLeU32(std::span<const std::uint8_t>(*file).subspan(24, 4)) == 245);
    }
}

// --- 2.8: лимиты (границы) ---
void testLimits() {
    CHECK(MAX_ARGUMENTS == 6700);
    CHECK(MAX_LOCALS == 6700);
    CHECK(MAX_FUNC_COUNT == 65536);
    CHECK(MAX_STRING_CONST_SIZE == 1024u * 1024u);

    expectOk(manyParams(6700), "argc == 6700");
    expectCode(manyParams(6701), ErrorCode::CompileType, "argc == 6701");
    expectOk(manyLocals(6700), "nlocals == 6700");
    expectCode(manyLocals(6701), ErrorCode::CompileType, "nlocals == 6701");

    const std::string max_string(MAX_STRING_CONST_SIZE, 'a');
    expectOk("func main(): int { print(\"" + max_string + "\"); return 0; }", "string == 1 MiB");
    expectCode("func main(): int { print(\"" + max_string + "a\"); return 0; }",
               ErrorCode::CompileType, "string > 1 MiB");

    auto globals = compileSource(manyGlobals(500));
    CHECK(globals.has_value());
    if (globals) {
        CHECK(globals->globals_init.size() == 500);
        CHECK(globals->globals_init[499] == 499);
        CHECK(checkCodeStructure(*globals));
    }
    auto funcs = compileSource(manyFunctions(200));
    CHECK(funcs.has_value());
    if (funcs) {
        CHECK(funcs->functions.size() == 201);
        CHECK(checkCodeStructure(*funcs));
        auto file = serializeEyeb(*funcs);
        CHECK(file.has_value());
        if (file) {
            CHECK(checkEyebLayout(*funcs, *file));
        }
    }
}

// --- граничные случаи лексера и парсера ---
void testEdgeCases() {
    expectCode("", ErrorCode::CompileBadMain, "empty source");
    expectCode("// only a comment\n/* and a block */\n", ErrorCode::CompileBadMain, "comments only");
    expectCode("func main(): int { }", ErrorCode::CompileType, "empty main body");
    expectOk("func main(): int { { { } } return 0; }", "nested empty blocks");

    expectCode("func main(): int { return \"unterminated; }",
               ErrorCode::CompileSyntax, "unterminated string");
    expectCode("/* unclosed\nfunc main(): int { return 0; }",
               ErrorCode::CompileSyntax, "unterminated comment");
    expectCode("func main(): int { char c = ''; return 0; }",
               ErrorCode::CompileSyntax, "empty char");
    expectCode("func main(): int { char c = 'ab'; return 0; }",
               ErrorCode::CompileSyntax, "multi-char");
    expectCode("func main(): int { char c = '\\q'; return 0; }",
               ErrorCode::CompileSyntax, "unknown escape");
    expectCode("func main(): int { return 1 @ 2; }", ErrorCode::CompileSyntax, "bad symbol");
    expectCode("func main(): int { return 123abc; }", ErrorCode::CompileSyntax, "bad number");
    expectCode("func f(int a): int { return a; } func main(): int { return f(1,); }",
               ErrorCode::CompileSyntax, "trailing comma in call");
    expectCode("func main(): int { print_endl(1); return 0; }",
               ErrorCode::CompileSyntax, "print_endl with argument");
    expectCode("func main(): int { return read_int(1); }",
               ErrorCode::CompileSyntax, "read_int with argument");
    expectCode("func main(): int { 1 + 2; return 0; }",
               ErrorCode::CompileSyntax, "non-call expression statement");

    const std::string long_name(1000, 'a');
    expectOk("func main(): int { int " + long_name + " = 1; return " + long_name + "; }",
             "long identifier");

    std::string moderate(50, '(');
    moderate += "1";
    moderate.append(50, ')');
    expectOk("func main(): int { return " + moderate + "; }", "50 nested parens");

    // Требует патча MAX_PARSE_DEPTH: без него компилятор падает по стеку.
    std::string deep(5000, '(');
    deep += "1";
    deep.append(5000, ')');
    expectCode("func main(): int { return " + deep + "; }",
               ErrorCode::CompileSyntax, "5000 nested parens");
    std::string unary(5000, '-');
    expectCode("func main(): int { return " + unary + "1; }",
               ErrorCode::CompileSyntax, "5000 unary minus");
    std::string chain = "1";
    for (int i = 0; i < 255; ++i) chain += "+1";
    expectOk("func main(): int { return " + chain + "; }", "256-node expression depth");
    chain += "+1";
    expectCode("func main(): int { return " + chain + "; }",
               ErrorCode::CompileSyntax, "257-node expression depth");
    for (int i = 0; i < 5000; ++i) chain += "+1";
    expectCode("func main(): int { return " + chain + "; }",
               ErrorCode::CompileSyntax, "long left-associated expression");
    std::string array_type;
    for (int i = 0; i < 1000; ++i) array_type += "array<";
    array_type += "int";
    for (int i = 0; i < 1000; ++i) array_type += ",1>";
    expectCode("func main(): int { " + array_type + " a; return 0; }",
               ErrorCode::CompileSyntax, "deep array type");
    expectCode("func main(): int { array<int," + std::string(1000, '-') + "1> a; return 0; }",
               ErrorCode::CompileSyntax, "deep array size unary expression");
    std::string postfix = "a";
    for (int i = 0; i < 1000; ++i) postfix += "[0]";
    expectCode("func main(): int { return " + postfix + "; }",
               ErrorCode::CompileSyntax, "deep indexing chain");
    postfix = "a";
    for (int i = 0; i < 1000; ++i) postfix += ".x";
    expectCode("func main(): int { return " + postfix + "; }",
               ErrorCode::CompileSyntax, "deep field chain");
    std::string conditional = "func main(): int { if (false) {}";
    for (int i = 0; i < 1000; ++i) conditional += " else if (false) {}";
    expectCode(conditional + " return 0; }", ErrorCode::CompileSyntax, "deep else-if chain");
    expectCode("func f(): string { return \"x\"; } func main(): int { return 0; }",
               ErrorCode::CompileType, "unsupported string return");
    expectCode("func f(): string {} func main(): int { return 0; }",
               ErrorCode::CompileType, "unsupported string return without return statement");
    expectCode("func main(): string {}", ErrorCode::CompileBadMain, "main must return int");

}

// --- keep_going ---
void testKeepGoing() {
    const std::string src = "func main(): int { int a = true; int b = false; return z; }";
    Lexer lexer(src, "<spec>");
    auto tokens = lexer.tokenize();
    CHECK(tokens.has_value());
    if (!tokens) return;
    std::vector<CompileError> many;
    Parser parser(std::move(*tokens), "<spec>", true, many);
    auto program = parser.parseProgram();
    CHECK(many.empty());
    Sema sema(*program, "<spec>", true, many);
    sema.run();
    CHECK(many.size() >= 3);
}

void testDevelopSerializerContract() {
    LoadedProgram p;
    p.constants.emplace_back(std::in_place_type<std::string>, "main");
    p.functions.push_back(FunctionMeta{0, 0, 0, 0});
    p.code = {static_cast<std::uint8_t>(Opcode::Halt)};
    CHECK(serializeEyeb(p).has_value());
    p.constants[0] = std::string("start");
    auto bad_main = serializeEyeb(p);
    CHECK(!bad_main && bad_main.error().code == ErrorCode::CompileBadMain);
    p.constants[0] = std::string("main");
    p.constants.emplace_back(std::in_place_type<std::string>, "");
    p.functions.push_back(FunctionMeta{1, 0, 0, 1});
    p.code.push_back(static_cast<std::uint8_t>(Opcode::Halt));
    CHECK(!serializeEyeb(p));
    p.constants[1] = std::string("helper");
    CHECK(serializeEyeb(p).has_value());
    p.functions.pop_back();
    p.code = {static_cast<std::uint8_t>(Opcode::Halt),
              static_cast<std::uint8_t>(Opcode::PushConst), 0, 0, 0, 0,
              static_cast<std::uint8_t>(Opcode::Halt)};
    CHECK(!serializeEyeb(p)); // strict validation also examines unreachable instructions
    p.constants.emplace_back(std::in_place_type<std::int64_t>, 42);
    p.code[2] = 2;
    CHECK(serializeEyeb(p).has_value());
    p.code[1] = static_cast<std::uint8_t>(Opcode::LoadLocal);
    CHECK(!serializeEyeb(p));
    p.code = {static_cast<std::uint8_t>(Opcode::Call), 0, 0, 0, 0, 1, 0,
              static_cast<std::uint8_t>(Opcode::Halt)};
    CHECK(!serializeEyeb(p)); // argc mismatch
}

} // namespace

int main() {
    testDevelopSerializerContract();
    testIsaTable();
    testFileLayout();
    testCodeStructure();
    testSpecProgramDetailed();
    testEagerLogical();
    testConstArithmetic();
    testNoSemicolonAfterBrace();
    testKeywords();
    testTypeRules();
    testHeapConstructs();
    testPrintForms();
    testScoping();
    testLimits();
    testEdgeCases();
    testKeepGoing();
    std::cout << "spec_tests: " << (checks_run - checks_failed) << "/" << checks_run
              << " checks passed\n";
    return checks_failed == 0 ? 0 : 1;
}
