# EyeVM — ветка `compiler`

Компилятор языка **Eye** (`.eye` → `.eyeb`) и CLI-утилита `eyecc`.
Часть проекта **EyeVM** — стековой виртуальной машины с собственным байткодом.

> **Область ответственности этой ветки** — только компилятор и `eyecc`.
> Загрузчик (`.eyeb` → память), интерпретатор и утилита `eyevm` реализуются
> в ветках `loader` и `interpreter` и в данной ветке **отсутствуют**.

## Конвейер компиляции

source.eye
│
▼
lexer (include/lexer.hpp, src/compiler/lexer.cpp) — токены
│
▼
parser (include/parser.hpp, src/compiler/parser.cpp) — AST
│
▼
sema (include/sema.hpp, src/compiler/sema.cpp) — типы, области видимости, свёртка констант
│
▼
codegen (include/codegen.hpp, src/compiler/codegen.cpp) — байткод, пул констант, метаданные функций
│
▼
emit (include/emit.hpp, src/compiler/emit.cpp) — сериализация .eyeb + CRC-32


Драйвер, объединяющий все этапы, — `compileFile` (`include/compiler.hpp`,
`src/compiler/compiler.cpp`).

## Требования

- ОС: Linux
- Компилятор с полноценным C++23: **GCC ≥ 13** или **Clang ≥ 17** (libstdc++ ≥ 13)
- **CMake ≥ 3.25**
- Внешние зависимости: только стандартная библиотека (по ТЗ)

## Сборка

```bash
cmake -S . -B build
cmake --build build -j

## Тесты

ctest --test-dir build --timeout 120 --output-on-failure

## Флаги

-o <file> — выходной файл (по умолчанию — имя входа с расширением .eyeb);
--keep-going — собирать несколько диагностик, а не останавливаться на первой;
--no-debug — не добавлять фрагмент исходника и каретку в сообщение об ошибке.
