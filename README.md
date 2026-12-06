# EyeVM

EyeVM — стековая виртуальная машина с 64-битными словами для байткода языка Eye. Здесь находится автономное ядро `eyevm_runtime`. Оно реализует 47 инструкций, декодирование и строгую валидацию байткода, кадры и рекурсию, глобальные и локальные значения, кучу с массивами и объектами, потоковый ввод-вывод и диагностику. Сквозная интеграция с компилятором, загрузчиком .eyeb и CLI проверяется в общей сборке команды.

| Каталог | Назначение |
|---|---|
| `include/` | Публичный интерфейс VM и общие заголовки программы, ISA и ошибок. |
| `src/` | Цикл исполнения, валидатор, диспетчер, куча, потоки и диагностика. |
| `tests/` | Восемь групп CTest, включая случайные проверки и инъекцию отказов. |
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

Куча освобождается явно. Живые блоки могут разделить свободное пространство. После повторной выдачи того же адреса прежнее владение по нему неразличимо. Бюджет инструкций ограничивает число шагов и может применяться независимо от времени ожидания ввода. Карта исходных строк необязательна.

- [Памятка для команды](docs/team-integration.md) и [контракт интеграции](docs/integration-contract.md).
- [Цикл исполнения, кадры и ISA](docs/interpreter.md), [память](docs/memory.md) и [валидация](docs/bytecode-validation.md).
- [Диагностика](docs/runtime-errors.md), [финальная проверка перед передачей](docs/refactoring-report.md) и [исходное ТЗ](EyeVM_TS_v1_0.md).
