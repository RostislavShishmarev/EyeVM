#!/usr/bin/env bash
# Проверка CLI eyevm: коды возврата и сообщения.
# Запуск: tests/cli_tests.sh <eyevm> <loader_tests> [ON|OFF] [test_allocation]
set -u

EYEVM="$1"
LOADER_TESTS="$2"
dir="$(mktemp -d)"
trap 'rm -rf "$dir"' EXIT
"$LOADER_TESTS" --write-samples "$dir" || { echo "loader_tests --write-samples failed"; exit 1; }

failed=0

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
# Informational output must not silently succeed when stdout is unwritable.
if [ -c /dev/full ]; then
    for command in --help -h --version check; do
        args=("$command")
        if [ "$command" = check ]; then args+=("$dir/good.eyeb"); fi
        "$EYEVM" "${args[@]}" >/dev/full 2>"$dir/stderr"
        got=$?
        if [ "$got" -ne 1 ]; then
            echo "FAIL: $command: output failure exit $got, expected 1"
            failed=1
        fi
        expect_text stderr "RunIoWrite (302)" "$command: output failure is reported"
    done
fi
expect 2 "check: wrong signature" "$EYEVM" check "$dir/bad_magic.eyeb"
expect_text stderr "LoadBadMagic (100)" "wrong signature is reported"
expect 2 "check: wrong checksum" "$EYEVM" check "$dir/bad_checksum.eyeb"
expect_text stderr "LoadBadChecksum (103)" "wrong checksum is reported"
expect 2 "check: truncated file" "$EYEVM" check "$dir/truncated.eyeb"
expect 2 "check: missing file" "$EYEVM" check "$dir/does_not_exist.eyeb"
expect_text stderr "LoadTruncated (102)" "missing file is reported"
expect 2 "run: broken file is rejected before execution" "$EYEVM" run "$dir/bad_magic.eyeb"

# Only run VM-specific checks in the integrated build.
if [ "${3:-OFF}" = ON ]; then
    expect 0 "run: valid program" "$EYEVM" run "$dir/good.eyeb"
    expect_text stdout "42" "run prints the expected value"
    expect 42 "run: main returns 42" "$EYEVM" run "$dir/return42.eyeb"
    expect 255 "run: main returns -1" "$EYEVM" run "$dir/return_negative.eyeb"
    expect 0 "run: main returns 256" "$EYEVM" run "$dir/return256.eyeb"
    expect 0 "run: HALT" "$EYEVM" run "$dir/halt.eyeb"
    expect 1 "run: negative ALLOC" "$EYEVM" run "$dir/negative_alloc.eyeb"
    expect_text stderr "RunBadAddress (204)" "negative ALLOC has code 204"
    expect_text stderr "at pc=0x00000009, function=main" "runtime diagnostic includes PC and function"
    expect 1 "run: negative NEW_ARRAY" "$EYEVM" run "$dir/negative_array.eyeb"
    expect_text stderr "RunArrayBounds (208)" "negative NEW_ARRAY has code 208"
    expect 1 "run: oversized ALLOC" "$EYEVM" run "$dir/heap_oom.eyeb"
    expect_text stderr "RunHeapOom (209)" "oversized ALLOC has code 209"
    expect 1 "run: input EOF" "$EYEVM" run "$dir/read_int.eyeb" </dev/null
    expect_text stderr "RunIoEof (300)" "EOF has code 300"
    expect 1 "run: invalid input" "$EYEVM" run "$dir/read_int.eyeb" <<< "invalid"
    expect_text stderr "RunIoFormat (301)" "invalid input has code 301"
    expect 0 "run: valid input" "$EYEVM" run "$dir/read_int.eyeb" <<< "-42"
    expect_text stdout "-42" "valid signed input is printed"
fi

if [ -n "${4:-}" ]; then
    expect 0 "loader: controlled OOM in both library entry points" "$4" --loader-oom "$dir/good.eyeb"
    expect 1 "CLI: controlled OOM before load" "$4" --cli-oom "$dir/good.eyeb"
    expect_text stderr "not enough memory to complete the command" "CLI OOM fallback"
    expect 1 "CLI: controlled OOM during load" "$4" --cli-load-oom "$dir/good.eyeb"
    expect_text stderr "not enough memory to load the program" "loader OOM fallback"
    expect 1 "CLI: sync() fails after successful write" "$4" --cli-flush "$dir/print42.eyeb"
    expect_text stderr "RunIoWrite (302)" "sync failure uses code 302"
    expect 1 "CLI: an earlier VM error precedes sync() failure" "$4" --cli-flush "$dir/print_then_divzero.eyeb"
    expect_text stderr "RunDivZero (206)" "sync failure preserves the original VM error"
    if grep -qF "RunIoWrite" "$dir/stderr"; then
        echo "FAIL: sync() failure reported instead of the primary VM error"
        failed=1
    fi
fi

exit $failed
