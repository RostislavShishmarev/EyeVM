#!/usr/bin/env bash
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
output="$root/build/benchmarks-results"
baseline=
output_given=false

usage() {
    cat <<'HELP'
Usage: bash benchmarks/run.sh [--output DIRECTORY] [--compare SOURCE]
       bash benchmarks/run.sh DIRECTORY
  --output DIRECTORY   Write CSV files here (default: build/benchmarks-results).
  --compare SOURCE     Also measure a compatible EyeVM source tree using these
                       same workloads. SOURCE must contain include/ and src/.
  -h, --help           Show this help.
CXX selects the compiler for both versions. Existing CSV files in the chosen
output directory are replaced on success. Published CSV files in docs/ are protected.
HELP
}

die() {
    printf 'EyeVM benchmarks: %s\n' "$1" >&2
    exit 2
}

while (( $# )); do
    case "$1" in
        --output|--compare)
            [[ $# -ge 2 && -n "$2" && "$2" != --* ]] || die "$1 requires a path"
            if [[ "$1" == --output ]]; then
                [[ "$output_given" == false ]] || die 'output directory was specified twice'
                output=$2
                output_given=true
            else
                baseline=$2
            fi
            shift 2
            ;;
        -h|--help) usage; exit 0 ;;
        -*) die "unknown option: $1 (see --help)" ;;
        *)
            [[ "$output_given" == false && -n "$1" ]] || die 'output directory was specified twice or is empty'
            output=$1
            output_given=true
            shift
            ;;
    esac
done

if [[ -n "$baseline" ]]; then
    [[ -f "$baseline/include/memory.hpp" && -d "$baseline/src" ]] ||
        die "comparison source is missing or invalid: $baseline (expected include/memory.hpp and src/)"
    baseline=$(cd "$baseline" && pwd -P)
fi

mkdir -p -- "$output"
output=$(cd "$output" && pwd -P)
[[ "$output" != "$(cd "$root/docs" && pwd -P)" ]] ||
    die 'choose an output directory outside docs/ to preserve published measurements'

scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
variants=()

run_version() {
    local variant=$1 source=$2
    local build_dir="$scratch/$variant"
    cmake -S "$source" -B "$build_dir" -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_TESTING=OFF -DBUILD_BENCHMARKS=ON >&2
    cmake --build "$build_dir" --config Release --target heap_bench vm_bench --parallel 2 >&2

    # CMake places executables in a configuration subdirectory for multi-config generators.
    local bin="$build_dir"
    if [[ -d "$build_dir/Release" ]]; then
        bin="$build_dir/Release"
    fi
    if ! "$bin/heap_bench" "$variant" > "$build_dir/heap.csv" 2> "$build_dir/tail-events.csv"; then
        cat "$build_dir/tail-events.csv" >&2
        die "heap benchmark failed for $variant"
    fi
    "$bin/vm_bench" "$variant" > "$build_dir/vm.csv"
    variants+=("$variant")
}

if [[ -n "$baseline" ]]; then
    # Compile a private copy against the current harness, including snapshots
    # that predate benchmark targets. Every translation unit uses the same headers.
    source="$scratch/baseline-source"
    mkdir -p "$source/tests"
    cp -R -- "$baseline/include" "$baseline/src" "$root/benchmarks" "$root/CMakeLists.txt" "$source/"
    cp -- "$root/tests/bytecode_builder.hpp" "$source/tests/"
    if ! grep -Fq 'friend struct HeapProbe;' "$source/include/memory.hpp"; then
        sed -i '/^class Heap {/a\    friend struct HeapProbe;' "$source/include/memory.hpp"
    fi
    run_version baseline "$source"
fi
run_version current "$root"

heap_csv=()
vm_csv=()
events=()
for variant in "${variants[@]}"; do
    heap_csv+=("$scratch/$variant/heap.csv")
    vm_csv+=("$scratch/$variant/vm.csv")
    events+=("$scratch/$variant/tail-events.csv")
done

if [[ -n "$baseline" ]]; then
    awk -F, 'BEGIN { OFS="," }
        FNR==1 { if (NR==1) print $0,"alloc_pct_vs_baseline","free_pct_vs_baseline"; next }
        { key=$2 FS $3; if ($1=="baseline") { a[key]=$31; f[key]=$32 }
          print $0, ($31/a[key]-1)*100, ($32/f[key]-1)*100 }' \
        "${heap_csv[@]}" > "$scratch/allocator-benchmarks.csv"
    awk -F, 'BEGIN { OFS="," }
        FNR==1 { if (NR==1) print $0,"throughput_pct_vs_baseline","throughput_pct_vs_this_legacy_unlimited"; next }
        { key=$2 FS $3 FS $4; control=$1 FS $2;
          if ($1=="baseline") base[key]=$9;
          if ($3==0 && $4==0) legacy[control]=$9;
          print $0, ($9/base[key]-1)*100, ($9/legacy[control]-1)*100 }' \
        "${vm_csv[@]}" > "$scratch/interpreter-benchmarks.csv"
else
    cp -- "${heap_csv[0]}" "$scratch/allocator-benchmarks.csv"
    cp -- "${vm_csv[0]}" "$scratch/interpreter-benchmarks.csv"
fi

{
    printf 'variant,scenario,event_index,words,tail_eligible\n'
    awk -F, 'BEGIN { OFS="," } NF==6 && $6=="0" {print $1,$2,$3,$4,$5}' "${events[@]}"
} > "$scratch/allocator-tail-failures.csv"
{
    printf 'variant,scenario,event_index,words\n'
    awk -F, 'BEGIN { OFS="," } NF==6 && $6=="1" {print $1,$2,$3,$4}' "${events[@]}"
} > "$scratch/allocator-tail-growths.csv"

cp -- "$scratch"/{allocator-benchmarks,interpreter-benchmarks,allocator-tail-failures,allocator-tail-growths}.csv "$output/"
printf 'EyeVM benchmark CSV files: %s\n' "$output"
