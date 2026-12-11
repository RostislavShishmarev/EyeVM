# EyeVM

EyeVM — стековая виртуальная машина с 64-битными словами и собственным байткодом `.eyeb`. Проект включает компилятор
языка **Eye** (`eyecc`), загрузчик и проверку байткода, интерпретатор на 47 инструкций, память с кучей,
ввод-вывод, диагностику и CLI `eyevm`. Язык реализации — C++23, внешних зависимостей нет.

```text
 program.eye ──[ eyecc ]──▶ program.eyeb ──[ eyevm ]──▶ вывод + код возврата
  (исходник)   компилятор    (байткод)      загрузчик + интерпретатор
```

Техническая документация (архитектура, формат `.eyeb`, система команд, ошибки, язык Eye, проектные решения)
находится в одном файле: **[docs/SPECIFICATION.md](docs/SPECIFICATION.md)**.

## Состав проекта

| Часть | Что делает | Где лежит |
|---|---|---|
| Компилятор | `.eye` → `.eyeb`, CLI `eyecc` | `src/compiler/`, `tools/eyecc.cpp` |
| Загрузчик | чтение и проверка `.eyeb`, включая структуру кода | `src/loader.cpp`, `include/loader.hpp` |
| Интерпретатор | цикл исполнения, кадры, валидация | `src/vm.cpp`, `src/interpreter.cpp`, `src/validation.cpp` |
| Память | глобальные ячейки, стек, куча | `src/memory.cpp` |
| Ввод-вывод | `print*`, `read_*` | `src/io.cpp` |
| Ошибки | коды и диагностика | `src/errors.cpp`, `include/errors.hpp` |
| CLI `eyevm` | `run`, `check`, `--version`, `--help` | `tools/eyevm.cpp` |

Общие заголовки, единые для всех частей: `include/errors.hpp` (коды ошибок), `include/bytecode.hpp`
(`Constant`, `FunctionMeta`, `LoadedProgram`), `include/opcodes.hpp` (таблица опкодов).

| Каталог | Назначение |
|---|---|
| `include/` | Публичный интерфейс VM и общие заголовки программы, ISA и ошибок. |
| `src/` | Загрузчик, цикл исполнения, валидатор, куча, потоки и диагностика. |
| `tools/` | CLI-утилиты `eyevm` и `eyecc`. |
| `tests/` | Тесты загрузчика и CLI, группы CTest интерпретатора, случайные проверки и инъекция отказов. |
| `benchmarks/` | Воспроизводимые трассы аллокатора и программы для измерений VM. |
| `docs/` | Спецификация и материалы по интерпретатору. |

## Сборка и тесты

Нужны CMake 3.25+, GCC или Clang со стандартной библиотекой C++23 с `std::expected` и `std::format`. Проект использует `-Wall -Wextra -Wpedantic -Werror`. Для библиотеки и тестов достаточно стандартной библиотеки. Команды запускаются из корня проекта.

```bash
cmake -S . -B build/debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build/debug
ctest --test-dir build/debug --output-on-failure

cmake -S . -B build/release -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
```

Запуск CLI после сборки (путь зависит от каталога сборки):

```bash
build/debug/eyevm --help
build/debug/eyevm check program.eyeb      # только проверить, что файл загружается
build/debug/eyevm run   program.eyeb      # выполнить; код возврата = значение, возвращённое main
```

Модуль ошибок (`kErrorName`, `formatError`) находится в `src/errors.cpp`. Пока этого файла в репозитории нет,
CMake подключает запасной вариант `tests/errors_stub.cpp`, чтобы загрузчик и CLI собирались отдельно.

Чтобы собрать только библиотеку, передайте `-DBUILD_TESTING=OFF`. В потребительском CMake-проекте подключите этот каталог через `add_subdirectory` и свяжите цель через `target_link_libraries(consumer PRIVATE eyevm_runtime)`. Библиотека экспортирует путь `include/` и требование C++23.

## Санитайзеры и покрытие

Санитайзеры можно включить и параметром `-DEYEVM_SANITIZE=ON`; ниже вариант с явными флагами и остановкой на первой ошибке.

```bash
cmake -S . -B build/sanitizers -DCMAKE_BUILD_TYPE=Debug \
  '-DCMAKE_CXX_FLAGS=-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all'
cmake --build build/sanitizers
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 \
UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
ctest --test-dir build/sanitizers --output-on-failure
```

```bash
cmake -S . -B build/coverage -DCMAKE_BUILD_TYPE=Debug '-DCMAKE_CXX_FLAGS=--coverage'
cmake --build build/coverage
ctest --test-dir build/coverage --output-on-failure
gcovr --root . --filter src/ --filter include/ --txt-summary build/coverage
```

Для покрытия используйте GCC и gcovr. В отчёт входят исключительные рёбра. [Покрытие](docs/coverage-analysis.md)

## Бенчмарки

```bash
bash benchmarks/run.sh
bash benchmarks/run.sh --help
bash benchmarks/run.sh --compare /path/to/compatible-eyevm --output build/benchmark-comparison
```

Обычный запуск собирает текущую Release-версию и пишет четыре CSV в `build/benchmarks-results/`. Для сравнения передайте путь к совместимому дереву исходников. Скрипту нужны Bash, CMake и обычные утилиты Linux. Исторические CSV в `docs/` сохранены отдельно. Цели можно собрать и напрямую:

```bash
cmake -S . -B build/benchmarks -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_TESTING=OFF -DBUILD_BENCHMARKS=ON
cmake --build build/benchmarks --target vm_bench heap_bench
```

[Трассы, повторения и метрики](docs/allocator-benchmarks.md) · [Нагрузки интерпретатора](docs/interpreter-benchmarks.md)

## Интерфейс и ограничения

Создайте `EyeVM` из владеющего `LoadedProgram` и вызовите `run()`. `ExitStatus` предоставляет внутренний `ErrorCode` и полный 64-битный результат main. `lastError()` даёт PC, имя функции, строку при наличии данных и сообщение. `stackView()` заимствует содержимое стека. Перегрузки конструктора принимают `VmLimits` и `IoContext`.

Куча освобождается явно. Живые блоки могут разделить свободное пространство. После повторной выдачи того же адреса прежнее владение по нему неразличимо. Бюджет инструкций ограничивает число шагов и может применяться независимо от времени ожидания ввода. Карта исходных строк необязательна.

- [Памятка для команды](docs/team-integration.md) и [контракт интеграции](docs/integration-contract.md).
- [Спецификация EyeVM](docs/SPECIFICATION.md): архитектура, формат `.eyeb`, система команд, ошибки, язык Eye.
- [Цикл исполнения, кадры и ISA](docs/interpreter.md), [память](docs/memory.md) и [валидация](docs/bytecode-validation.md).
- [Диагностика](docs/runtime-errors.md) и [финальная проверка перед передачей](docs/refactoring-report.md).

## Команда

| Роль | Что делает | Ветка |
|---|---|---|
| Разработчик 1 (Максим) | компилятор + CLI `eyecc` | `compiler` |
| Разработчик 2 (Наташа) | загрузчик + CLI `eyevm` + документация и ISA | `loader` |
| Разработчик 3 (Лисов) | интерпретатор + память + ввод-вывод + модуль ошибок | `interpreter` |
| Техлид (Ростислав) | слияние всего, координация | `develop` |
| Тестер (Громов) | общие и интеграционные тесты, ручное тестирование | — |

Разработчики тестируют свои части сами; Тестер проверяет собранный проект целиком.

## Соглашения по коду

- C++23, GCC 13+; флаги `-Wall -Wextra -Wpedantic -Werror`; внешних библиотек нет.
- Публичные функции возвращают значение или `std::expected<T, Error>`; исключения — крайняя мера.
- Защита заголовков — `#ifndef`.
- Имена: `snake_case` — переменные, `PascalCase` — типы, `UPPER_SNAKE_CASE` — константы, `lowerCamelCase` — функции
  и методы; в общих заголовках допускается префикс `k` (`kErrorName`).
- Обращения к членам класса — через `this`.

## Тесты

Частные тесты пишет каждый разработчик для своей части (загрузчик: корректные и повреждённые файлы; интерпретатор:
каждый опкод, стек, вызовы, куча, ошибки; компилятор: разбор и генерация кода). Общие тесты пишет Тестер:

```text
examples/*.eye ─{eyecc}─▶ .eyeb ─{eyevm}─▶ ожидаемый stdout / код возврата
```

Тесты загрузчика: `tests/loader_tests.cpp` (корректные и повреждённые файлы, структура кода, сравнение с независимой
эталонной проверкой на 30 000 случайных программ, устойчивость к мусору) и `tests/cli_tests.sh` (команды и коды
возврата `eyevm`).
