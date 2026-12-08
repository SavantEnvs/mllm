// Fuzz the V2 .mllm parameter-file reader's non-mmap path: mllm::load(path, kV2, kCPU, mmap=false),
// which reads the descriptors through std::ifstream and copies each tensor's bytes into a freshly
// allocated CPU tensor. Then walk the returned parameter map (names and shapes).
#include <cstring>
#include "common.hpp"
#include "mllm/backends/cpu/CPUBackend.hpp"
#include "mllm/mllm.hpp"
#include "mllm/core/schema/ModelFileV2.hpp"

// The non-mmap path allocates every tensor through the kCPU allocator, so the host backend has to be
// registered first, once, exactly as mllm's own initializeContext() does it.
extern "C" int LLVMFuzzerInitialize(int*, char***) {
  mllm::initializeContext();
  return 0;
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  // ParameterFileIOImpl<kCPU,kV2>::read asserts (abort) that the file starts with a
  // ModelFileV2Descriptor with MLLM_MODEL_FILE_V2_MAGIC_NUMBER and MLLM_MODEL_FILE_V2_VERSION.
  if (size < sizeof(mllm::ModelFileV2Descriptor)) return -1;
  int32_t hdr[2];
  memcpy(hdr, data, sizeof(hdr));
  if (hdr[0] != MLLM_MODEL_FILE_V2_MAGIC_NUMBER || hdr[1] != MLLM_MODEL_FILE_V2_VERSION) return -1;

  const std::string& path = mayhem::writeScratch(data, size);
  auto params = mllm::load(path, mllm::ModelFileVersion::kV2, mllm::kCPU, /*mmap=*/false);
  volatile uint64_t sink = 0;
  for (auto& [name, tensor] : *params) {
    sink += name.size() + tensor.numel();
  }
  (void)sink;
  return 0;
}
