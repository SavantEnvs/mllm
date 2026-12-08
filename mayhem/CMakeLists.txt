# Mayhem build of mllm's runtime (the MllmRT sources, exactly as mllm/CMakeLists.txt globs them) as a
# static, sanitizer-instrumented library, plus the fuzz harnesses and the test runner.
# Upstream's top-level CMakeLists.txt cannot configure offline (CPM bootstraps stdexec -> rapids-cmake
# from the network, and the CPU backend pulls highway via CPM plus the kleidiai/tvm-ffi submodules),
# so this project builds the same runtime sources (and the x86 CPU backend, below) against pinned
# in-image copies of the deps they need (fmt, stdexec, highway, kleidiai) under /opt/toolchains/deps.
cmake_minimum_required(VERSION 3.21)
project(mllm_mayhem C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(MLLM_ROOT ${CMAKE_CURRENT_LIST_DIR}/..)
set(MLLM_DEPS /opt/toolchains/deps CACHE PATH "pinned header-only deps")
set(FMT_INC ${MLLM_DEPS}/fmt-40626af/src/include)
set(STDEXEC_INC ${MLLM_DEPS}/stdexec-nvhpc-25.03.rc1/src/include)
set(FUZZ_ENGINE "" CACHE STRING "libFuzzer link flag")
set(STANDALONE_MAIN "" CACHE FILEPATH "run-once driver object")
option(MAYHEM_BUILD_FUZZERS "build the fuzz harnesses" ON)

set(R ${MLLM_ROOT}/mllm)
file(GLOB_RECURSE RT_SRC ${R}/core/*.cpp ${R}/utils/*.cpp ${R}/engine/*.cpp ${R}/nn/*.cpp
     ${R}/models/*.cpp ${R}/compile/*.cpp ${R}/preprocessor/*.cpp)
file(GLOB WENET_SRC ${MLLM_ROOT}/third_party/wenet_audio/*.cc)
add_library(MllmRTStatic STATIC ${MLLM_ROOT}/third_party/xxHash/src/xxhash.c ${R}/mllm.cpp ${R}/backends/base/Backend.cpp ${R}/backends/base/Allocator.cpp
            ${R}/backends/base/PluginSystem.cpp ${RT_SRC} ${WENET_SRC})
target_include_directories(MllmRTStatic PUBLIC ${MLLM_ROOT} ${MLLM_ROOT}/third_party ${MLLM_ROOT}/third_party/json
  ${MLLM_ROOT}/third_party/half/include ${MLLM_ROOT}/third_party/xxHash/include ${MLLM_ROOT}/third_party/utfcpp/include
  ${MLLM_ROOT}/third_party/stb/include ${FMT_INC} ${STDEXEC_INC})
target_compile_definitions(MllmRTStatic PUBLIC FMT_HEADER_ONLY MLLM_KERNEL_USE_THREADS=1
  MLLM_KERNEL_USE_THREADS_VENDOR_MLLM=1 MLLM_GIT_COMMIT_HASH=mayhem)
target_compile_options(MllmRTStatic PUBLIC -Wno-c++26-extensions -w)
target_link_libraries(MllmRTStatic PUBLIC pthread dl)

# mllm's x86 CPU backend (MllmCPUBackend: ops, x86 + common highway kernels, allocator, dispatcher),
# exactly as mllm/backends/cpu/CMakeLists.txt globs it for a non-ARM host. initializeContext() needs it
# to register kCPU, which the non-mmap (ifstream) parameter-file path allocates its tensors through.
# Highway (CPM-fetched upstream) and the kleidiai submodule (headers + its one x86 pack source) are
# pinned in the image under /opt/toolchains/deps.
set(HWY_PREFIX ${MLLM_DEPS}/highway-1.3.0)
set(KAI_SRC ${MLLM_DEPS}/kleidiai-84796ec/src)
set(C ${R}/backends/cpu)
file(GLOB_RECURSE CPU_SRC ${C}/ops/*.cpp ${C}/kernels/x86/*.cpp ${C}/kernels/common/*.cpp)
add_library(MllmCPUBackendStatic STATIC ${CPU_SRC} ${C}/CPUAllocator.cpp ${C}/CPUBackend.cpp ${C}/CPUDispatcher.cpp
            ${KAI_SRC}/kai/ukernels/matmul/pack/kai_rhs_pack_nxk_qsi4c32p_qsu4c32s1s0.c)
target_include_directories(MllmCPUBackendStatic PRIVATE ${KAI_SRC} ${KAI_SRC}/kai/ukernels/matmul/pack
  PUBLIC ${HWY_PREFIX}/include)
target_link_libraries(MllmCPUBackendStatic PUBLIC MllmRTStatic ${HWY_PREFIX}/lib/libhwy_contrib.a
  ${HWY_PREFIX}/lib/libhwy.a)
# Upstream compiles the x86 backend with -march=native (MLLM_CPU_BACKEND_COMPILE_OPTIONS); its kernels
# need at least AVX2/FMA/F16C (ggml/vec_dot.hpp has no SSE-only path), so pin the portable x86-64-v3.
target_compile_options(MllmCPUBackendStatic PRIVATE -march=x86-64-v3)

set(LSAN_OFF_OBJ "" CACHE FILEPATH "lsan_off.cc object compiled by build.sh")

foreach(h fuzz_params_v1 fuzz_params_v2 fuzz_wordpiece fuzz_bpe fuzz_bpe_utf8 fuzz_params_v1_stream
        fuzz_params_v2_stream)
  if(MAYHEM_BUILD_FUZZERS)
    add_executable(${h} ${CMAKE_CURRENT_LIST_DIR}/harnesses/${h}.cpp ${LSAN_OFF_OBJ})
    target_link_libraries(${h} PRIVATE MllmRTStatic ${FUZZ_ENGINE})
    target_link_options(${h} PRIVATE ${FUZZ_ENGINE})
    add_executable(${h}-standalone ${CMAKE_CURRENT_LIST_DIR}/harnesses/${h}.cpp ${STANDALONE_MAIN}
                   ${LSAN_OFF_OBJ})
    target_link_libraries(${h}-standalone PRIVATE MllmRTStatic)
    if(h MATCHES "_stream$")
      target_link_libraries(${h} PRIVATE MllmCPUBackendStatic)
      target_link_libraries(${h}-standalone PRIVATE MllmCPUBackendStatic)
    endif()
  endif()
endforeach()

if(NOT MAYHEM_BUILD_FUZZERS)
  add_executable(mllm_selftest ${CMAKE_CURRENT_LIST_DIR}/selftest.cpp)
  target_link_libraries(mllm_selftest PRIVATE MllmRTStatic MllmCPUBackendStatic)

  # Upstream's own gtest suite (tests/, what MLLM_ENABLE_TEST=ON builds), minus tests/ascend and
  # tests/cuda (no SDK). googletest is the third_party/googletest submodule commit, pinned in the image.
  # Each executable uses the same source, gtest/gtest_main choice and compile definitions as its
  # tests/**/CMakeLists.txt, linked against the static MllmRT / x86 CPU backend built above.
  # Three upstream main() programs that check results with MLLM_RT_ASSERT (abort on mismatch) are built
  # too: engine RadixTree, nn StaticCache, async_io CpuMemDiskAsyncIo. The other main() programs assert
  # nothing (they print, benchmark or load a user-given file): core LoadParams, nn FooNet, engine
  # PerfMem/AsyncModule/PrefixCache/Service/RandomStates, compile/ir TraceFooNet/ProgramLowering, plugin
  # HostTest. They are demos, not tests, and are not built.
  set(GTEST_SRC ${MLLM_DEPS}/googletest-52eb810/src)
  set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  add_subdirectory(${GTEST_SRC} ${CMAKE_BINARY_DIR}/googletest EXCLUDE_FROM_ALL)
  set(T ${MLLM_ROOT}/tests)
  add_custom_target(mllm_gtests)
  function(mllm_gtest name src gt)
    add_executable(${name} ${T}/${src})
    target_link_libraries(${name} PRIVATE ${gt} MllmRTStatic MllmCPUBackendStatic)
    target_include_directories(${name} PRIVATE ${MLLM_ROOT}/third_party/dlpack/include ${ARGN})
    target_compile_options(${name} PRIVATE -march=x86-64-v3)
    add_dependencies(mllm_gtests ${name})
  endfunction()
  mllm_gtest(Mllm-Test-CPUKernel cpu/KernelTest.cpp gtest)
  mllm_gtest(Mllm-Test-KaiW4A32Pack cpu/KaiW4A32PackTest.cpp gtest_main ${MLLM_DEPS}/kleidiai-84796ec/src
             ${MLLM_DEPS}/kleidiai-84796ec/src/kai/ukernels/matmul/pack)
  mllm_gtest(Mllm-Test-CPUContiguousOp cpu/ContiguousOpTest.cpp gtest_main)
  mllm_gtest(Mllm-Test-Nn-KVHeadStaticCache nn/KVHeadStaticCacheTest.cpp gtest_main)
  mllm_gtest(Mllm-Test-Nn-GroupedQueryAttention nn/GroupedQueryAttentionTest.cpp gtest_main)
  mllm_gtest(Mllm-Test-Nn-CausalDepthwiseConv1D nn/CausalDepthwiseConv1DTest.cpp gtest_main)
  mllm_gtest(Mllm-Test-Nn-ParallelLinear nn/ParallelLinearTest.cpp gtest_main)
  mllm_gtest(Mllm-Test-Nn-GatedDeltaRule nn/GatedDeltaRuleTest.cpp gtest_main)
  mllm_gtest(Mllm-Test-Dbg utils/DbgTest.cpp gtest_main)
  mllm_gtest(Mllm-Test-Print utils/PrintTest.cpp gtest_main)
  mllm_gtest(Mllm-Test-SymbolicExpr compile/symbolic_expr/SymbolicExprTest.cpp gtest_main)
  mllm_gtest(Mllm-Test-Core-ARGeneration core/ARGenerationTest.cpp gtest)
  mllm_gtest(Mllm-Test-Core-Qwen35BenchmarkHarness core/Qwen35BenchmarkHarnessTest.cpp gtest
             ${MLLM_ROOT}/examples/qwen3_5)
  mllm_gtest(Mllm-Test-Qwen35-Config models/qwen3_5/Qwen35ConfigTest.cpp gtest_main)
  target_compile_definitions(Mllm-Test-Qwen35-Config PRIVATE QWEN35_EXAMPLE_DIR="${MLLM_ROOT}/examples/qwen3_5")
  mllm_gtest(Mllm-Test-Qwen35-Tokenizer models/qwen3_5/Qwen35TokenizerTest.cpp gtest_main)
  mllm_gtest(Mllm-Test-Qwen35-Multimodal models/qwen3_5/Qwen35MultimodalTest.cpp gtest_main)
  mllm_gtest(Mllm-Test-MiniCPM5-Config models/minicpm5/MiniCPM5ConfigTest.cpp gtest_main)
  target_compile_definitions(Mllm-Test-MiniCPM5-Config PRIVATE MINICPM5_EXAMPLE_DIR="${MLLM_ROOT}/examples/minicpm5")
  mllm_gtest(Mllm-Test-MiniCPM5-Tokenizer models/minicpm5/MiniCPM5TokenizerTest.cpp gtest_main)
  mllm_gtest(Mllm-Test-MiniCPM5-Model models/minicpm5/MiniCPM5ModelTest.cpp gtest_main)
  target_compile_definitions(Mllm-Test-MiniCPM5-Model PRIVATE MINICPM5_EXAMPLE_DIR="${MLLM_ROOT}/examples/minicpm5")
  mllm_gtest(Mllm-Test-Engine-RadixTree engine/RadixTreeTest.cpp "")
  mllm_gtest(Mllm-Test-Nn-StaticCacheTest nn/StaticCacheTest.cpp "")
  mllm_gtest(Mllm-Test-AsyncIO-CpuMemDiskAsyncIo async_io/CpuMemDiskAsyncIoTest.cpp "")
endif()
