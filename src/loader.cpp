// Загрузчик .eyeb (ТЗ, разд. 6-7).
//
// Принцип: файлу не доверяем. Любое число из заголовка сначала сравнивается с
// лимитами и с реальным размером файла, и только потом по нему выделяется память
// или вычисляется смещение. Смещения нигде не складываются "вслепую": читалка
// (Reader) каждый раз сравнивает запрошенный размер с оставшимся.

#include "loader.hpp"

#include "opcodes.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <numeric>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

namespace {

using eyeb::ConstTag;

// Минимальные размеры элементов (нужны для проверки "файл достаточно велик")
constexpr std::uint64_t MIN_CONST_SIZE = 8;  // tag+reserved (4) + int64 (8) или u32 len (4)

// Последовательное безопасное чтение из буфера.
class Reader {
public:
    explicit Reader(std::span<const std::byte> bytes) noexcept : buf(bytes) {}

    [[nodiscard]] std::size_t remaining() const noexcept { return this->buf.size() - this->pos; }

    [[nodiscard]] std::optional<std::span<const std::byte>> take(std::size_t count) noexcept {
        if (count > this->remaining()) {
            return std::nullopt;
        }
        const auto chunk = this->buf.subspan(this->pos, count);
        this->pos += count;
        return chunk;
    }

    template <std::integral T>
    [[nodiscard]] std::optional<T> read() noexcept {
        const auto chunk = this->take(sizeof(T));
        if (!chunk) {
            return std::nullopt;
        }
        return eyeb::readLe<T>(chunk->first<sizeof(T)>());
    }

private:
    std::span<const std::byte> buf;
    std::size_t pos{0};
};

[[nodiscard]] std::unexpected<LoadError> fail(ErrorCode code, std::string message,
                                              std::string context = {}) {
    return std::unexpected(LoadError{code, std::move(message), std::move(context)});
}

[[nodiscard]] std::string hex32(std::uint32_t value) {
    char text[11];
    std::snprintf(text, sizeof text, "0x%08X", static_cast<unsigned>(value));
    return text;
}

// Чтение поля заголовка по смещению; вызывать только при size >= HEADER_SIZE.
template <std::integral T>
[[nodiscard]] T headerField(std::span<const std::byte> bytes, std::size_t offset) noexcept {
    return eyeb::readLe<T>(bytes.subspan(offset, sizeof(T)).first<sizeof(T)>());
}

// ---------------------------------------------------------------------------
// Проверка структуры кода (docs/SPECIFICATION.md, п. 2.6)
//
// Загрузчик проверяет то, без чего код нельзя безопасно разобрать на инструкции, и ссылки, для которых
// в ТЗ нет кода ошибки времени исполнения (индекс глобальной, func_id). Всё остальное (индексы
// констант и локальных, argc в CALL, адреса кучи, стек) проверяет VM при исполнении.
// ---------------------------------------------------------------------------

[[nodiscard]] std::uint32_t readU32(std::span<const std::uint8_t> bytes) noexcept {
    return eyeb::readLe<std::uint32_t>(std::as_bytes(bytes).first<sizeof(std::uint32_t)>());
}

[[nodiscard]] std::string hexPc(std::uint32_t pc) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", static_cast<unsigned>(pc));
    return text;
}

[[nodiscard]] std::string functionLabel(const LoadedProgram& program, std::uint32_t id) {
    return "function #" + std::to_string(id) + " (" +
           std::string(program.constants[program.functions[id].name_const].asStringView()) + ")";
}

[[nodiscard]] std::optional<LoadError> codeError(std::string message, std::string context) {
    return LoadError{ErrorCode::LoadBadSection, std::move(message), std::move(context)};
}

[[nodiscard]] std::optional<LoadError> validateCode(const LoadedProgram& program) {
    if (program.functions.empty()) {
        return codeError("code segment has no functions", "code");
    }

    const std::span<const std::uint8_t> code(program.code);
    const auto code_size = static_cast<std::uint32_t>(code.size());
    const std::size_t func_count = program.functions.size();

    // Тела функций идут подряд с PC = 0. Порядок записей в таблице функций может быть любым,
    // поэтому сначала упорядочиваем функции по физическому положению.
    std::vector<std::uint32_t> order(func_count);
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [&](std::uint32_t a, std::uint32_t b) {
        return program.functions[a].entry_pc < program.functions[b].entry_pc;
    });

    if (program.functions[order.front()].entry_pc != 0) {
        return codeError("code segment starts at pc 0, but the first function begins at " +
                             hexPc(program.functions[order.front()].entry_pc) +
                             ": function bodies must start at pc 0 and follow one another without gaps",
                         "code");
    }

    std::vector<bool> is_instruction_start(code_size, false);
    std::vector<std::pair<std::uint32_t, std::uint32_t>> jumps;  // (pc инструкции, цель)

    for (std::size_t k = 0; k < order.size(); ++k) {
        const std::uint32_t id = order[k];
        const std::uint32_t begin = program.functions[id].entry_pc;
        const bool is_last = (k + 1 == order.size());
        const std::uint32_t end = is_last ? code_size : program.functions[order[k + 1]].entry_pc;
        const std::string label = functionLabel(program, id);

        if (end == begin) {
            return codeError("two functions start at the same pc " + hexPc(begin) + " (" +
                                 functionLabel(program, order[k + 1]) + ")",
                             label);
        }

        jumps.clear();
        Opcode last = Opcode::Nop;
        std::uint32_t pc = begin;
        while (pc < end) {
            const OpcodeInfo* info = findOpcode(code[pc]);
            if (info == nullptr) {
                return codeError("unknown opcode 0x" + hexPc(code[pc]).substr(8) + " at pc " + hexPc(pc), label);
            }
            const auto size = static_cast<std::uint32_t>(instructionSize(*info));
            if (size > end - pc) {
                return codeError(std::string(info->name) + " at pc " + hexPc(pc) + " needs " +
                                     std::to_string(size) + " bytes, but the function ends after " +
                                     std::to_string(end - pc),
                                 label);
            }
            is_instruction_start[pc] = true;

            const auto operands = code.subspan(pc + 1, info->operand_bytes);
            if (info->operands == OperandKind::GlobalIndex) {
                if (readU32(operands) >= program.globals_init.size()) {
                    return codeError(std::string(info->name) + " at pc " + hexPc(pc) + ": global index " +
                                         std::to_string(readU32(operands)) + " is out of range (" +
                                         std::to_string(program.globals_init.size()) + " globals)",
                                     label);
                }
            } else if (info->operands == OperandKind::Call) {
                if (readU32(operands) >= func_count) {
                    return codeError("CALL at pc " + hexPc(pc) + ": func_id " +
                                         std::to_string(readU32(operands)) + " is out of range (" +
                                         std::to_string(func_count) + " functions)",
                                     label);
                }
            } else if (info->operands == OperandKind::JumpTarget) {
                jumps.emplace_back(pc, readU32(operands));
            }

            last = info->code;
            pc += size;
        }

        // Функция не должна "проваливаться" в следующую
        if (last != Opcode::Ret && last != Opcode::Halt && last != Opcode::Jmp) {
            return codeError("the last instruction must be RET, HALT or JMP, otherwise execution would fall "
                             "through into the next function",
                             label);
        }

        // Обычные переходы остаются внутри функции и попадают в начало инструкции
        for (const auto& [jump_pc, target] : jumps) {
            if (target < begin || target >= end) {
                return codeError("jump at pc " + hexPc(jump_pc) + " leaves the function: target " + hexPc(target) +
                                     " is outside [" + hexPc(begin) + ", " + hexPc(end) + ")",
                                 label);
            }
            if (!is_instruction_start[target]) {
                return codeError("jump at pc " + hexPc(jump_pc) + ": target " + hexPc(target) +
                                     " is not the start of an instruction",
                                 label);
            }
        }
    }
    return std::nullopt;
}

}  // namespace

namespace loader {

std::expected<LoadedProgram, LoadError> loadFromMemory(std::span<const std::byte> bytes) {
    using namespace eyeb;

    // 1. Размер файла
    if (bytes.size() > MAX_FILE_SIZE) {
        return fail(ErrorCode::LoadBadSection,
                    "file is too large: " + std::to_string(bytes.size()) + " bytes (limit " +
                        std::to_string(MAX_FILE_SIZE) + ")",
                    "file");
    }
    if (bytes.size() < HEADER_SIZE) {
        return fail(ErrorCode::LoadTruncated,
                    "file is shorter than the " + std::to_string(HEADER_SIZE) +
                        "-byte header: " + std::to_string(bytes.size()) + " bytes",
                    "header");
    }

    // 2-3. Заголовок и сигнатура
    const bool magic_ok = std::equal(MAGIC.begin(), MAGIC.end(), bytes.begin(),
                                     [](char expected, std::byte actual) {
                                         return static_cast<unsigned char>(expected) ==
                                                std::to_integer<unsigned char>(actual);
                                     });
    if (!magic_ok) {
        return fail(ErrorCode::LoadBadMagic, "wrong signature, expected \"EYEB\"", "header.magic");
    }

    FileHeader header;
    header.version_major = headerField<std::uint16_t>(bytes, OFF_VERSION_MAJOR);
    header.version_minor = headerField<std::uint16_t>(bytes, OFF_VERSION_MINOR);
    header.entry_func = headerField<std::uint32_t>(bytes, OFF_ENTRY_FUNC);
    header.const_count = headerField<std::uint32_t>(bytes, OFF_CONST_COUNT);
    header.global_count = headerField<std::uint32_t>(bytes, OFF_GLOBAL_COUNT);
    header.func_count = headerField<std::uint32_t>(bytes, OFF_FUNC_COUNT);
    header.code_size = headerField<std::uint32_t>(bytes, OFF_CODE_SIZE);
    header.checksum = headerField<std::uint32_t>(bytes, OFF_CHECKSUM);

    // 4. Версия: major должен совпадать, minor файла не должен быть новее загрузчика
    if (header.version_major != FORMAT_VERSION_MAJOR || header.version_minor > FORMAT_VERSION_MINOR) {
        return fail(ErrorCode::LoadBadVersion,
                    "unsupported format version " + std::to_string(header.version_major) + "." +
                        std::to_string(header.version_minor) + " (this loader supports " +
                        std::to_string(FORMAT_VERSION_MAJOR) + "." +
                        std::to_string(FORMAT_VERSION_MINOR) + ")",
                    "header.version");
    }

    // 5. Лимиты
    const auto over_limit = [](const char* field, std::uint32_t value, std::uint32_t limit) {
        return fail(ErrorCode::LoadBadSection,
                    std::string(field) + " = " + std::to_string(value) + " exceeds the limit " +
                        std::to_string(limit),
                    std::string("header.") + field);
    };
    if (header.const_count > MAX_CONST_COUNT) {
        return over_limit("const_count", header.const_count, MAX_CONST_COUNT);
    }
    if (header.global_count > MAX_GLOBAL_COUNT) {
        return over_limit("global_count", header.global_count, MAX_GLOBAL_COUNT);
    }
    if (header.func_count > MAX_FUNC_COUNT) {
        return over_limit("func_count", header.func_count, MAX_FUNC_COUNT);
    }
    if (header.code_size > MAX_CODE_SIZE) {
        return over_limit("code_size", header.code_size, MAX_CODE_SIZE);
    }

    // Файл должен быть не меньше суммы минимальных размеров заявленных секций.
    // Это защищает от выделения памяти под числа из заголовка, которым нет опоры в файле.
    // Все слагаемые ограничены лимитами выше, переполнения uint64 быть не может.
    const std::uint64_t payload_size = bytes.size() - HEADER_SIZE;
    const std::uint64_t min_payload = std::uint64_t{header.const_count} * MIN_CONST_SIZE +
                                      std::uint64_t{header.global_count} * GLOBAL_CELL_SIZE +
                                      std::uint64_t{header.func_count} * FUNC_ENTRY_SIZE +
                                      std::uint64_t{header.code_size};
    if (min_payload > payload_size) {
        return fail(ErrorCode::LoadTruncated,
                    "file is too short for the declared sections: need at least " +
                        std::to_string(min_payload) + " bytes after the header, found " +
                        std::to_string(payload_size),
                    "header");
    }

    // 6. CRC32 всего, что идёт после заголовка
    const auto payload = bytes.subspan(HEADER_SIZE);
    const std::uint32_t actual_crc = crc32(payload);
    if (actual_crc != header.checksum) {
        return fail(ErrorCode::LoadBadChecksum,
                    "checksum mismatch: header says " + hex32(header.checksum) + ", computed " +
                        hex32(actual_crc),
                    "header.checksum");
    }

    Reader reader(payload);

    // 7. Пул констант
    std::vector<Constant> constants;
    constants.reserve(header.const_count);
    for (std::uint32_t i = 0; i < header.const_count; ++i) {
        const std::string context = "constant #" + std::to_string(i);

        const auto tag = reader.read<std::uint8_t>();
        const auto reserved = reader.take(3);
        if (!tag || !reserved) {
            return fail(ErrorCode::LoadBadConst, "unexpected end of file", context);
        }
        if (std::any_of(reserved->begin(), reserved->end(),
                        [](std::byte b) { return b != std::byte{0}; })) {
            return fail(ErrorCode::LoadBadConst, "reserved bytes must be zero", context);
        }

        Constant constant;
        if (*tag == std::to_underlying(ConstTag::Int64)) {
            const auto value = reader.read<std::int64_t>();
            if (!value) {
                return fail(ErrorCode::LoadBadConst, "unexpected end of file in int64 payload",
                            context);
            }
            constant.value = *value;
        } else if (*tag == std::to_underlying(ConstTag::String)) {
            const auto length = reader.read<std::uint32_t>();
            if (!length) {
                return fail(ErrorCode::LoadBadConst, "unexpected end of file in string length",
                            context);
            }
            if (*length > MAX_STRING_LEN) {
                return fail(ErrorCode::LoadBadConst,
                            "string length " + std::to_string(*length) + " exceeds the limit " +
                                std::to_string(MAX_STRING_LEN),
                            context);
            }
            const auto chunk = reader.take(*length);
            if (!chunk) {
                return fail(ErrorCode::LoadBadConst,
                            "string length " + std::to_string(*length) +
                                " exceeds the remaining file size",
                            context);
            }
            constant.value = std::string(reinterpret_cast<const char*>(chunk->data()), chunk->size());
        } else {
            return fail(ErrorCode::LoadBadConst,
                        "unknown constant tag " + std::to_string(static_cast<unsigned>(*tag)),
                        context);
        }
        constants.push_back(std::move(constant));
    }

    // 8. Инициализация глобальных переменных
    std::vector<std::int64_t> globals;
    globals.reserve(header.global_count);
    for (std::uint32_t i = 0; i < header.global_count; ++i) {
        const auto value = reader.read<std::int64_t>();
        if (!value) {
            return fail(ErrorCode::LoadBadSection,
                        "global initialization section runs past the end of file",
                        "global #" + std::to_string(i));
        }
        globals.push_back(*value);
    }

    // 9. Таблица функций
    std::vector<FunctionMeta> functions;
    functions.reserve(header.func_count);
    for (std::uint32_t i = 0; i < header.func_count; ++i) {
        const std::string context = "function #" + std::to_string(i);

        const auto entry_pc = reader.read<std::uint32_t>();
        const auto argc = reader.read<std::uint16_t>();
        const auto nlocals = reader.read<std::uint16_t>();
        const auto name_const = reader.read<std::uint32_t>();
        if (!entry_pc || !argc || !nlocals || !name_const) {
            return fail(ErrorCode::LoadBadFunc, "function table runs past the end of file", context);
        }
        if (*entry_pc >= header.code_size) {
            return fail(ErrorCode::LoadBadFunc,
                        "entry_pc " + std::to_string(*entry_pc) + " is outside the code segment (size " +
                            std::to_string(header.code_size) + ")",
                        context);
        }
        if (*argc > MAX_ARGC) {
            return fail(ErrorCode::LoadBadFunc,
                        "argc " + std::to_string(*argc) + " exceeds the limit " +
                            std::to_string(MAX_ARGC),
                        context);
        }
        if (*nlocals > MAX_NLOCALS) {
            return fail(ErrorCode::LoadBadFunc,
                        "nlocals " + std::to_string(*nlocals) + " exceeds the limit " +
                            std::to_string(MAX_NLOCALS),
                        context);
        }
        if (*name_const >= constants.size()) {
            return fail(ErrorCode::LoadBadFunc,
                        "name_const " + std::to_string(*name_const) + " is not a valid constant index",
                        context);
        }
        if (!constants[*name_const].isString()) {
            return fail(ErrorCode::LoadBadFunc,
                        "name_const " + std::to_string(*name_const) + " is not a string constant",
                        context);
        }
        functions.push_back(FunctionMeta{*entry_pc, *argc, *nlocals, *name_const});
    }

    // 10. Кодовый сегмент; после него файл обязан закончиться
    const auto code_bytes = reader.take(header.code_size);
    if (!code_bytes) {
        return fail(ErrorCode::LoadBadSection, "code segment runs past the end of file", "code");
    }
    if (reader.remaining() != 0) {
        return fail(ErrorCode::LoadBadSection,
                    std::to_string(reader.remaining()) + " unexpected bytes after the code segment",
                    "code");
    }
    std::vector<std::uint8_t> code(code_bytes->size());
    std::transform(code_bytes->begin(), code_bytes->end(), code.begin(),
                   [](std::byte b) { return std::to_integer<std::uint8_t>(b); });

    // Точка входа: существующая функция без аргументов
    if (header.entry_func >= functions.size()) {
        return fail(ErrorCode::LoadBadEntry,
                    "entry_func " + std::to_string(header.entry_func) + " is not a valid function index (" +
                        std::to_string(functions.size()) + " functions)",
                    "header.entry_func");
    }
    if (functions[header.entry_func].argc != 0) {
        return fail(ErrorCode::LoadBadEntry, "the entry function must take no arguments",
                    "function #" + std::to_string(header.entry_func));
    }

    // 11. Готовая программа
    LoadedProgram program;
    program.code = std::move(code);
    program.constants = std::move(constants);
    program.functions = std::move(functions);
    program.globals_init = std::move(globals);
    program.entry_func = header.entry_func;

    // 12. Структура кода
    if (auto error = validateCode(program)) {
        return std::unexpected(std::move(*error));
    }
    return program;
}

std::expected<LoadedProgram, LoadError> load(const std::filesystem::path& file) {
    const std::string name = file.string();

    // 1. Открыть файл, проверить размер
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) {
        return fail(ErrorCode::LoadIo,
                    ec ? "cannot access file: " + ec.message() : "not a regular file", name);
    }
    const std::uintmax_t size = std::filesystem::file_size(file, ec);
    if (ec) {
        return fail(ErrorCode::LoadIo, "cannot get file size: " + ec.message(), name);
    }
    if (size > eyeb::MAX_FILE_SIZE) {
        return fail(ErrorCode::LoadBadSection,
                    "file is too large: " + std::to_string(size) + " bytes (limit " +
                        std::to_string(eyeb::MAX_FILE_SIZE) + ")",
                    name);
    }

    std::ifstream stream(file, std::ios::binary);
    if (!stream) {
        return fail(ErrorCode::LoadIo, "cannot open file for reading", name);
    }
    std::vector<std::byte> buffer(static_cast<std::size_t>(size));
    stream.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
    if (static_cast<std::size_t>(stream.gcount()) != buffer.size()) {
        return fail(ErrorCode::LoadIo, "failed to read the whole file", name);
    }

    auto program = loadFromMemory(buffer);
    if (!program) {
        // Добавляем имя файла к контексту: так видно, какой файл виноват.
        program.error().context = name + ": " + program.error().context;
    }
    return program;
}

std::string formatLoadError(const LoadError& error) {
    std::string text = "EyeVM load error: " + std::string(errorName(error.code)) + " (" +
                       std::to_string(errorNumber(error.code)) + ")\n";
    if (!error.context.empty()) {
        text += "  at: " + error.context + "\n";
    }
    text += "  message: " + error.message + "\n";
    return text;
}

}  // namespace loader