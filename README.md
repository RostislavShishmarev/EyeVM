# EyeVM — ветка `compiler`

Компилятор языка Eye (`.eye` -> `.eyeb`) и CLI `eyecc`.
Часть проекта EyeVM по ТЗ; загрузчик (`eyevm`) и интерпретатор — соседние ветки.

## Сборка (Linux, GCC >= 13 или Clang >= 17 с libstdc++ >= 13, CMake >= 3.25)

    cmake -S . -B build
    cmake --build build
    ctest --test-dir build --output-on-failure

## Использование

    ./build/eyecc examples/hello.eye -o hello.eyeb
    ./build/eyecc --help
    ./build/eyecc --version

Коды возврата: 0 — успех, 3 — ошибка компиляции, 4 — ошибка использования CLI.
Флаги: `--keep-going` (несколько диагностик), `--no-debug` (без фрагментов исходника).

## Структура
- `include/` — публичные заголовки (compiler.hpp; общие errors/bytecode/opcodes)
- `src/compiler/` — lexer, parser, ast, sema, codegen, emit, драйвер
- `tools/eyecc.cpp` — CLI
- `tests/`, `examples/` — тесты и примеры
- `docs/compiler.md` — решения и контракты для слияния

## Git (ТЗ, раздел 20)
Работаем только в ветке `compiler`; коммиты — по логическим блокам,
сообщения на английском; слияние в `develop` через Pull Request после
одобрения техлида; `.gitignore` перед слиянием — самая свежая версия.