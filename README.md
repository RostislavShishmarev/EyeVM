# EyeVM — 1.0.0

Версия обеих CLI (`eyevm`, `eyecc`) — 1.0.0. Версия бинарного формата `.eyeb` — 1.0 (major/minor).

## Компилятор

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

# EyeVM

**Актуальный контракт — [docs/SPECIFICATION.md](docs/SPECIFICATION.md), версия из loader с согласованными решениями архитектора от 11.12.2026.**

EyeVM — стековая виртуальная машина с 64-битными словами для байткода языка Eye. Здесь находится автономное ядро `eyevm_runtime`. Оно реализует 47 инструкций, декодирование и строгую валидацию байткода, кадры и рекурсию, глобальные и локальные значения, кучу с массивами и объектами, потоковый ввод-вывод и диагностику. Эта копия включает загрузчик `.eyeb`, CLI и VM. Компилятор `eyecc` подключается в общей сборке команды.

| Каталог | Назначение |
|---|---|
| `include/` | Публичный интерфейс VM и общие заголовки программы, ISA и ошибок. |
| `src/` | Цикл исполнения, валидатор, диспетчер, куча, потоки и диагностика. |
| `tests/` | Десять групп CTest в полной сборке, включая случайные проверки и инъекцию отказов. |
| `benchmarks/` | Воспроизводимые трассы аллокатора и программы для измерений VM. |
| `docs/` | Контракт команды, архитектура, исторические проверки и CSV. |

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

Чтобы собрать только библиотеку, передайте `-DBUILD_TESTING=OFF`. В потребительском CMake-проекте подключите этот каталог через `add_subdirectory` и свяжите цель через `target_link_libraries(consumer PRIVATE eyevm_runtime)`. Библиотека экспортирует путь `include/` и требование C++23.

## Санитайзеры и покрытие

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

Куча освобождается явно. Живые блоки могут разделить свободное пространство. После повторной выдачи того же адреса прежнее владение по нему неразличимо. Бюджет инструкций ограничивает число шагов и может применяться независимо от времени ожидания ввода. Карта исходных строк необязательна. Строгая валидация может завершить программу до первого вывода.
Для сборки только загрузчика и CLI задайте `-DEYEVM_BUILD_VM=OFF`. Для автономной библиотеки VM
соберите цель `eyevm_runtime`. Для загрузки `.eyeb` подключайте `eyevm_loader` отдельно.

- [Памятка для команды](docs/team-integration.md) и [контракт интеграции](docs/integration-contract.md).
- [Цикл исполнения, кадры и ISA](docs/interpreter.md), [память](docs/memory.md) и [валидация](docs/bytecode-validation.md).
- [Решения архитектора](docs/architect-decisions-2026-12-11.md) и [итоговый отчёт](docs/final-spec-adaptation.md).
- [Диагностика](docs/runtime-errors.md), [финальная проверка перед передачей](docs/refactoring-report.md) и [актуальная спецификация](docs/SPECIFICATION.md).


# EyeVM

**Актуальный контракт — [docs/SPECIFICATION.md](docs/SPECIFICATION.md), версия из loader с согласованными решениями архитектора от 11.12.2026.**

Стековая виртуальная машина с собственным байткодом (`.eyeb`), загрузчиком, интерпретатором и компилятором
языка **Eye**. Язык реализации — C++23, внешних зависимостей нет.

```text
 program.eye ──[ eyecc ]──▶ program.eyeb ──[ eyevm ]──▶ вывод + код возврата
  (исходник)   компилятор    (байткод)      загрузчик + интерпретатор
```

Актуальная спецификация (архитектура, формат `.eyeb`, система команд, ошибки, язык Eye, принятые решения)
находится в одном файле: **[docs/SPECIFICATION.md](docs/SPECIFICATION.md)**. В этом README — только то, что нужно,
чтобы собрать проект и начать работать.

## Быстрый старт

Нужны: Linux, GCC 13+ (или другой компилятор с C++23 и `std::expected`), CMake 3.25+.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure

build/eyevm --help
```

С проверкой памяти и неопределённого поведения (рекомендуется перед каждым Pull Request):

```bash
cmake -S . -B build-asan -DEYEVM_SANITIZE=ON
cmake --build build-asan && ctest --test-dir build-asan --output-on-failure
```

## Где что лежит

| Файл | Что это |
|---|---|
| `CMakeLists.txt` | сборка; сама подхватывает интерпретатор и компилятор, когда их файлы появляются в репозитории |
| `include/errors.hpp` | **общий:** коды ошибок `ErrorCode`, `ErrorState` |
| `include/bytecode.hpp` | **общий:** формат `.eyeb` в коде — лимиты, `Constant`, `FunctionMeta`, CRC32, чтение/запись little-endian |
| `include/opcodes.hpp` | **общий:** таблица всех опкодов с размерами и видом операндов |
| `include/loader.hpp` | интерфейс загрузчика: `loader::load`, `LoadedProgram`, `LoadError` |
| `src/loader.cpp` | **загрузчик**: проверка файла `.eyeb` и структуры кода |
| `tools/eyevm.cpp` | **CLI** `eyevm` (`run`, `check`, `--version`, `--help`) |
| `tests/loader_tests.cpp` | тесты загрузчика (построитель `.eyeb` внутри) |
| `tests/cli_tests.sh` | тесты команд и кодов возврата `eyevm` |
| `docs/SPECIFICATION.md` | вся документация |

Файлы остальных частей (`src/vm.cpp`, `src/interpreter.cpp`, `src/memory.cpp`, `src/io.cpp`, `src/errors.cpp`,
`src/compiler/*`, `tools/eyecc.cpp`) появятся при слиянии веток; их места описаны в
[части 1 спецификации](docs/SPECIFICATION.md#16-структура-репозитория).

## Команда и ветки

| Роль | Что делает | Ветка |
|---|---|---|
| Разработчик 1 (Максим) | компилятор + CLI `eyecc` | `compiler` |
| Разработчик 2 (Наташа) | загрузчик + CLI `eyevm` + документация и ISA | `loader` |
| Разработчик 3 (Лисов) | интерпретатор + память + ввод-вывод + модуль ошибок | `interpreter` |
| Техлид (Ростислав) | слияние всего, координация | `develop` |
| Выручарь (Громов) | универсальная помощь, итоговое тестирование | — |

Выручарь помогает кому угодно (в том числе техлиду), пишет автоматические тесты и тестирует вручную.
Разработчики тестируют свои части сами; к Выручарю обращаются с проблемой либо с более-менее готовой
и протестированной версией для глубоких тестов.

## Сроки

| Дата | Контрольная точка |
|---|---|
| 09.12 | желательно минимальная рабочая общая версия; план-минимум — три части хоть как-то работают отдельно |
| 13.12 | **обязательно** минимальная рабочая общая версия |
| 16.12 | правки и дополнения хотя бы до оценки «E» |

В каждую точку команда встречается (кто-то может удалённо) и вместе выполняет слияние под руководством техлида.

## Git

- Никаких загрузок по одному файлу через интерфейс GitHub.
- Работаем только в своей ветке; слияние — через Pull Request в `develop` после одобрения техлида или уполномоченного.
- Последний коммит перед слиянием приводит `.gitignore` к последней версии среди всех веток.
- Один коммит — одно логическое изменение; сообщение осмысленное, на английском.
- В репозиторий попадают только исходники, `CMakeLists.txt`, документация `.md`, тесты и примеры.
- По окончании работы (например, дня) отправляем код на GitHub.

```bash
git clone <ссылка из плашки Code на GitHub>
git checkout <ветка>
git pull

git add <файл>            # или: git add *
git status                # обязательно проверить, все ли файлы на месте
git commit -m "Add CRC check to the loader"
git push origin <ветка>
```

## Код

- C++23, GCC 13+; флаги `-Wall -Wextra -Wpedantic -Werror`; внешних библиотек нет.
- Публичные функции возвращают значение или `std::expected<T, Error>`; исключения — крайняя мера.
- Защита заголовков — `#ifndef`.
- Имена: `snake_case` — переменные, `PascalCase` — типы, `UPPER_SNAKE_CASE` — константы, функции — `camelCase`
  (см. [п. 1.8 спецификации](docs/SPECIFICATION.md#18-соглашения-по-c23); в общих заголовках допустим префикс `k`).
- Обращения к членам класса — через `this`.

## Тесты

Частные тесты пишет каждый разработчик для своей части (загрузчик: корректные и повреждённые файлы; интерпретатор:
каждый опкод, стек, вызовы, кучу, ошибки; компилятор: разбор и генерация кода). Общие тесты пишет Выручарь:

```text
examples/*.eye ─{eyecc}─▶ .eyeb ─{eyevm}─▶ ожидаемый stdout / код возврата
```

Уже есть: `tests/loader_tests.cpp` (в том числе сравнение загрузчика с независимой эталонной проверкой на 30 000
случайных программах и устойчивость к мусору) и `tests/cli_tests.sh` (команды и коды возврата `eyevm`).
