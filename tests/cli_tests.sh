#!/usr/bin/env bash
# Проверка CLI eyevm: коды возврата и сообщения.
# Запуск: tests/cli_tests.sh <путь к eyevm> <путь к loader_tests>
set -u

EYEVM="$1"
LOADER_TESTS="$2"
dir="$(mktemp -d)"
trap 'rm -rf "$dir"' EXIT
"$LOADER_TESTS" --write-samples "$dir" || { echo "loader_tests --write-samples failed"; exit 1; }

failed=0

# expect <ожидаемый код> <описание> <команда...>
expect() {
    local want="$1" desc="$2"
    shift 2
    "$@" >"$dir/stdout" 2>"$dir/stderr"
    local got=$?
    if [ "$got" -ne "$want" ]; then
        echo "FAIL: $desc (exit code $got, expected $want)"
        failed=1
    else
        echo "ok:   $desc"
    fi
}

# expect_text <файл: stdout|stderr> <подстрока> <описание>  (после expect)
expect_text() {
    if grep -qF -- "$2" "$dir/$1"; then
        echo "ok:   $3"
    else
        echo "FAIL: $3 (no '$2' in $1)"
        failed=1
    fi
}

expect 0 "--version" "$EYEVM" --version
expect_text stdout "eyevm" "--version prints the name"
expect 0 "--help" "$EYEVM" --help
expect_text stdout "Usage" "--help prints usage"

expect 4 "no arguments" "$EYEVM"
expect 4 "unknown command" "$EYEVM" frobnicate
expect_text stderr "Usage (500)" "usage error is reported with its code"
expect 4 "run without a file" "$EYEVM" run
expect 4 "check with extra argument" "$EYEVM" check "$dir/good.eyeb" extra

expect 0 "check: valid file" "$EYEVM" check "$dir/good.eyeb"
expect_text stdout "entry function: main" "check prints the entry function"
expect 2 "check: wrong signature" "$EYEVM" check "$dir/bad_magic.eyeb"
expect_text stderr "LoadBadMagic (100)" "wrong signature is reported"
expect 2 "check: wrong checksum" "$EYEVM" check "$dir/bad_checksum.eyeb"
expect_text stderr "LoadBadChecksum (103)" "wrong checksum is reported"
expect 2 "check: truncated file" "$EYEVM" check "$dir/truncated.eyeb"
expect 2 "check: missing file" "$EYEVM" check "$dir/does_not_exist.eyeb"
expect_text stderr "LoadIo (108)" "missing file is reported"
expect 2 "run: broken file is rejected before execution" "$EYEVM" run "$dir/bad_magic.eyeb"

exit $failed
