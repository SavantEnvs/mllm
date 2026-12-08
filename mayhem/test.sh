#!/usr/bin/env bash
#
# mayhem/test.sh — RUN this repo's OWN functional test suite (already built by mayhem/build.sh).
# exit 0 = pass. EDIT per repo. PATCH-grade oracle: after an agent patches the source, the grader
# rebuilds (build.sh) then runs this. DELETE this file if the repo has no meaningful tests.
#
# IMPORTANT:
#  * Must assert BEHAVIOR/OUTPUT, not just exit status. The oracle has to check asserted values /
#    golden-output diffs / known-answer results — so a PATCH that "fixes" a bug by making the program
#    exit(0) (or any no-op) FAILS here. Running inputs and checking only "exit 0 / didn't crash" is
#    NOT a functional test (it's trivially reward-hackable) — use the project's real assertion suite.
#  * Do NOT build here — mayhem/build.sh already compiled the test suite (with the project's normal
#    flags). This script only RUNS the pre-built tests and reports counts. If the test runner is
#    missing, that's a build.sh bug — fail loudly rather than silently rebuilding.
#  * REQUIRED OUTPUT — a CTRF (https://ctrf.io) summary so Mayhem/the PATCH grader reads the counts:
#      - writes a CTRF JSON report to ${CTRF_REPORT:-$SRC/ctrf-report.json}, and
#      - prints a one-line `CTRF {...}` marker to stdout (same JSON, compact).
#    Only `results.summary` (with tests/passed/failed/pending/skipped/other) is required.
#    Use the emit_ctrf helper below; it computes tests = passed+failed+skipped and sets the exit
#    code (0 iff failed==0). Map your framework's output to passed/failed/skipped.
set -uo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
: "${MAYHEM_JOBS:=$(nproc)}"   # build parallelism; env-overridable, falls back to nproc (use -j"$MAYHEM_JOBS")
cd "$SRC"

# emit_ctrf <tool> <passed> <failed> [skipped] [pending] [other]
# Writes a CTRF report (file + stdout `CTRF {...}` marker) and returns non-zero iff failed>0.
emit_ctrf() {
  local tool="$1" passed="$2" failed="$3" skipped="${4:-0}" pending="${5:-0}" other="${6:-0}"
  local tests=$(( passed + failed + skipped + pending + other ))
  cat > "${CTRF_REPORT:-$SRC/ctrf-report.json}" <<JSON
{
  "results": {
    "tool": { "name": "$tool" },
    "summary": {
      "tests": $tests,
      "passed": $passed,
      "failed": $failed,
      "pending": $pending,
      "skipped": $skipped,
      "other": $other
    }
  }
}
JSON
  printf 'CTRF {"results":{"tool":{"name":"%s"},"summary":{"tests":%d,"passed":%d,"failed":%d,"pending":%d,"skipped":%d,"other":%d}}}\n' \
    "$tool" "$tests" "$passed" "$failed" "$pending" "$skipped" "$other"
  [ "$failed" -eq 0 ]
}

total_passed=0; total_failed=0; total_skipped=0
work="$(mktemp -d "${TMPDIR:-/tmp}/mllm-test.XXXXXX")"
trap 'rm -rf "$work"' EXIT

# 1) Upstream's own gtest suite (tests/, built by build.sh into mayhem/build-test; tests/ascend and
#    tests/cuda need their SDKs and are not built). Each binary writes a gtest XML report; its counts map
#    to CTRF (skipped = GTEST_SKIP + disabled). A binary that is missing, crashes before writing its
#    report, or exits non-zero with no recorded failure counts as one failed test.
#    Mllm-Test-CPUKernel runs every test except those with no x86 implementation upstream (upstream's
#    own CPUKernelFocused ctest runs none of them either):
#      ElementwiseKernelTest.{Add,Sub,Mul,Div}{,Scalar}Float16, .DivScalarInt8, .DivScalarInt16
#                               ElewiseOps.cpp: NYI "<Op> fp16/int8/int16 not supported on x86 architecture yet"
#      ClipKernelTest           ElewiseOps.cpp: "ClipOp not supported in x86" (NYI), output left unset
#      ReduceKernelTest.MeanFloat32  ReduceOps.cpp: the mean kernels exist only for ARM (#if ARM), x86 is a no-op
#      Conv2DKernelTest         Conv2DOp.cpp: MLLM_ERROR_EXIT "Unsupported architecture" (abort) off ARM
#      CausalMaskOpTest         segfaults in BaseOp::getDevice on the fixture's default-constructed CausalMask
#    Its main() returns 0 regardless of the result, so only the XML is trusted.
GTESTS="Mllm-Test-CPUKernel Mllm-Test-KaiW4A32Pack Mllm-Test-CPUContiguousOp Mllm-Test-Nn-KVHeadStaticCache
  Mllm-Test-Nn-GroupedQueryAttention Mllm-Test-Nn-CausalDepthwiseConv1D Mllm-Test-Nn-ParallelLinear
  Mllm-Test-Nn-GatedDeltaRule Mllm-Test-Dbg Mllm-Test-Print Mllm-Test-SymbolicExpr Mllm-Test-Core-ARGeneration
  Mllm-Test-Core-Qwen35BenchmarkHarness Mllm-Test-Qwen35-Config Mllm-Test-Qwen35-Tokenizer
  Mllm-Test-Qwen35-Multimodal Mllm-Test-MiniCPM5-Config Mllm-Test-MiniCPM5-Tokenizer Mllm-Test-MiniCPM5-Model"
CPUKERNEL_EXCLUDE="-ElementwiseKernelTest.AddFloat16:ElementwiseKernelTest.AddScalarFloat16:ElementwiseKernelTest.SubFloat16:ElementwiseKernelTest.SubScalarFloat16:ElementwiseKernelTest.MulFloat16:ElementwiseKernelTest.MulScalarFloat16:ElementwiseKernelTest.DivFloat16:ElementwiseKernelTest.DivScalarFloat16:ElementwiseKernelTest.DivScalarInt8:ElementwiseKernelTest.DivScalarInt16:ClipKernelTest.*:ReduceKernelTest.MeanFloat32:Conv2DKernelTest.*:CausalMaskOpTest.*"
attr() { grep -o "<testsuites [^>]*" "$2" | grep -o " $1=\"[0-9]*\"" | grep -o '[0-9]*'; }
for b in $GTESTS; do
  bin="$SRC/mayhem/build-test/$b"; xml="$work/$b.xml"
  if [ ! -x "$bin" ]; then echo "FAILED: missing $bin (mayhem/build.sh builds it)" >&2; total_failed=$((total_failed + 1)); continue; fi
  args=(); [ "$b" = Mllm-Test-CPUKernel ] && args=(--gtest_filter="$CPUKERNEL_EXCLUDE")
  (cd "$work" && "$bin" "${args[@]}" --gtest_output="xml:$xml") > "$work/$b.log" 2>&1; rc=$?
  if [ ! -s "$xml" ] || ! grep -q "<testsuites " "$xml"; then
    tail -20 "$work/$b.log"; echo "FAILED: $b exited $rc without a gtest report" >&2
    total_failed=$((total_failed + 1)); continue
  fi
  t=$(attr tests "$xml"); f=$(attr failures "$xml"); e=$(attr errors "$xml"); d=$(attr disabled "$xml")
  k=$(grep -c "<skipped" "$xml" || true)
  p=$(( t - f - e - d - k )); fl=$(( f + e ))
  if [ "$rc" -ne 0 ] && [ "$fl" -eq 0 ]; then fl=1; fi
  [ "$fl" -eq 0 ] || { grep -E "^\[  FAILED  \]|Failure" "$work/$b.log" | head -20; echo "FAILED: $b" >&2; }
  echo "$b: passed=$p failed=$fl skipped=$((d + k))"
  total_passed=$((total_passed + p)); total_failed=$((total_failed + fl)); total_skipped=$((total_skipped + d + k))
done

# 2) Upstream's main()-style tests that check with MLLM_RT_ASSERT (abort on a mismatch): one test each,
#    passed iff it exits 0 (RadixTree must also print its own "ALL CASE PASS!"). They run in the scratch
#    dir (RadixTree writes case*.dot files to the cwd).
for b in Mllm-Test-Engine-RadixTree Mllm-Test-Nn-StaticCacheTest Mllm-Test-AsyncIO-CpuMemDiskAsyncIo; do
  bin="$SRC/mayhem/build-test/$b"
  if [ ! -x "$bin" ]; then echo "FAILED: missing $bin (mayhem/build.sh builds it)" >&2; total_failed=$((total_failed + 1)); continue; fi
  (cd "$work" && "$bin") > "$work/$b.log" 2>&1; rc=$?
  ok=1; [ "$rc" -eq 0 ] || ok=0
  if [ "$b" = Mllm-Test-Engine-RadixTree ] && ! grep -qx "ALL CASE PASS!" "$work/$b.log"; then ok=0; fi
  if [ "$ok" -eq 1 ]; then echo "$b: passed"; total_passed=$((total_passed + 1))
  else tail -20 "$work/$b.log"; echo "FAILED: $b (exit $rc)" >&2; total_failed=$((total_failed + 1)); fi
done

# 3) Known-answer self-test of exactly the code the fuzz targets reach (mayhem/build-test/mllm_selftest):
#    it writes V1 and V2 .mllm files and tokenizer.json files with known contents, loads them through
#    mllm::load (mmap and ifstream paths), WordPiece, the Qwen3 BPE and the MiniCPM4 BPEUTF8 tokenizers,
#    and prints PASS/FAIL per asserted value. Every expected check must report PASS; a missing one fails.
EXPECTED="v1_stream_values v1_names v1_shape_dtype v1_values_a v1_values_b v2_stream_values v2_name v2_shape v2_values wordpiece_init wordpiece_tokenize wordpiece_ids bpe_tokenize bpe_detokenize bpe_utf8_encode bpe_utf8_decode"
runner="$SRC/mayhem/build-test/mllm_selftest"
if [ -x "$runner" ]; then
  mkdir -p "$work/selftest"
  out="$("$runner" "$work/selftest" 2>&1)"; rc=$?
  echo "$out"
  passed=0; failed=0
  for name in $EXPECTED; do
    if grep -qx "PASS $name" <<<"$out" && ! grep -qx "FAIL $name" <<<"$out"; then
      passed=$((passed + 1))
    else
      echo "FAILED: $name" >&2; failed=$((failed + 1))
    fi
  done
  [ "$rc" -eq 0 ] || { [ "$failed" -gt 0 ] || failed=1; }
else
  echo "FAILED: missing $runner (mayhem/build.sh builds it)" >&2; passed=0; failed=1
fi
total_passed=$((total_passed + passed)); total_failed=$((total_failed + failed))

emit_ctrf mllm-gtest+selftest "$total_passed" "$total_failed" "$total_skipped"
