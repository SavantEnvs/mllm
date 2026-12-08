// Fuzz the V2 .mllm parameter-file reader: mllm::load(path, kV2, kCPU, mmap=true), then walk the
// returned parameter map (names and shapes). Tensor bytes are not dereferenced here: the reader
// does not bound offset/length against the file, and that over-read must surface in mllm code.
#include <cstring>
#include "common.hpp"
#include "mllm/mllm.hpp"
#include "mllm/core/schema/ModelFileV2.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  // ParameterFileIOImpl<kCPU,kV2>::read asserts (abort) that the file starts with a
  // ModelFileV2Descriptor with MLLM_MODEL_FILE_V2_MAGIC_NUMBER and MLLM_MODEL_FILE_V2_VERSION.
  if (size < sizeof(mllm::ModelFileV2Descriptor)) return -1;
  int32_t hdr[2];
  memcpy(hdr, data, sizeof(hdr));
  if (hdr[0] != MLLM_MODEL_FILE_V2_MAGIC_NUMBER || hdr[1] != MLLM_MODEL_FILE_V2_VERSION) return -1;

  const std::string& path = mayhem::writeScratch(data, size);
  auto params = mllm::load(path, mllm::ModelFileVersion::kV2, mllm::kCPU, /*mmap=*/true);
  volatile uint64_t sink = 0;
  for (auto& [name, tensor] : *params) {
    sink += name.size() + tensor.numel();
  }
  (void)sink;
  return 0;
}
