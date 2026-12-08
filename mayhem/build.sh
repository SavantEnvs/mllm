#!/usr/bin/env bash
# mayhem/build.sh — build mllm's runtime (MllmRT sources) with ASan+UBSan, the seven fuzz harnesses
# (+ -standalone reproducers), and, with normal flags, the self-test that mayhem/test.sh runs.
# Offline: the external deps (header-only fmt and stdexec, prebuilt highway, the kleidiai sources) are
# pinned in the image under /opt/toolchains/deps (see mayhem/Dockerfile and mayhem/CMakeLists.txt). Re-runnable.
set -euo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
: "${SANITIZER_FLAGS=-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer}"
: "${DEBUG_FLAGS:=-g -gdwarf-3}"
: "${CC:=clang}" ; : "${CXX:=clang++}" ; : "${LIB_FUZZING_ENGINE:=-fsanitize=fuzzer}"
: "${MAYHEM_JOBS:=$(nproc)}"
: "${COVERAGE_FLAGS=}"
: "${STANDALONE_FUZZ_MAIN:=/opt/mayhem/StandaloneFuzzTargetMain.c}"
export CC CXX
cd "$SRC"

# 1) Sanitized runtime + harnesses. -fsanitize=fuzzer-no-link instruments the project for coverage.
#    UBSan's `alignment` check is relaxed (only that one; ASan and the rest of UBSan stay halting):
#    the .mllm readers walk packed on-disk descriptors with unaligned uint64 loads
#    (ParameterFile.cpp:102), so every valid V1 file trips it; on x86 those loads are benign.
RELAX_FLAGS=""
case " $SANITIZER_FLAGS " in *undefined*) RELAX_FLAGS="-fno-sanitize=alignment" ;; esac
mkdir -p mayhem/build-fuzz
$CC $SANITIZER_FLAGS $DEBUG_FLAGS -c "$STANDALONE_FUZZ_MAIN" -o mayhem/build-fuzz/standalone_main.o
# LeakSanitizer off at build time (SPEC 6.2 item 15), linked into every fuzz and -standalone binary.
$CXX $SANITIZER_FLAGS $DEBUG_FLAGS -c mayhem/lsan_off.cc -o mayhem/build-fuzz/lsan_off.o
cmake -S mayhem -B mayhem/build-fuzz -G Ninja -DCMAKE_BUILD_TYPE=None \
  -DCMAKE_C_FLAGS="-O1 $SANITIZER_FLAGS $RELAX_FLAGS $DEBUG_FLAGS -fsanitize=fuzzer-no-link" \
  -DCMAKE_CXX_FLAGS="-O1 $SANITIZER_FLAGS $RELAX_FLAGS $DEBUG_FLAGS -fsanitize=fuzzer-no-link" \
  -DCMAKE_EXE_LINKER_FLAGS="$SANITIZER_FLAGS $RELAX_FLAGS" \
  -DFUZZ_ENGINE="$LIB_FUZZING_ENGINE" -DSTANDALONE_MAIN="$SRC/mayhem/build-fuzz/standalone_main.o" \
  -DLSAN_OFF_OBJ="$SRC/mayhem/build-fuzz/lsan_off.o" \
  -DMAYHEM_BUILD_FUZZERS=ON
cmake --build mayhem/build-fuzz -j"$MAYHEM_JOBS"
for h in fuzz_params_v1 fuzz_params_v2 fuzz_wordpiece fuzz_bpe fuzz_bpe_utf8 fuzz_params_v1_stream \
         fuzz_params_v2_stream; do
  install -m 0755 "mayhem/build-fuzz/$h" "/mayhem/$h"
  install -m 0755 "mayhem/build-fuzz/$h-standalone" "/mayhem/$h-standalone"
done

# 2) Test suite, normal flags, no sanitizers: upstream's own gtest executables from tests/ (target
#    mllm_gtests; see mayhem/CMakeLists.txt for which and why) plus the known-answer self-test of the
#    fuzzed readers/tokenizers (mllm_selftest).
cmake -S mayhem -B mayhem/build-test -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_FLAGS="$COVERAGE_FLAGS" -DCMAKE_CXX_FLAGS="$COVERAGE_FLAGS" -DMAYHEM_BUILD_FUZZERS=OFF
cmake --build mayhem/build-test -j"$MAYHEM_JOBS" --target mllm_selftest mllm_gtests
