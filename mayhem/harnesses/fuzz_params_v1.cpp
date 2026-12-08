// Fuzz the V1 .mllm parameter-file reader: mllm::load(path, kV1, kCPU, mmap=true), the same call
// tools/mllm-params-inspector makes, then walk the returned parameter map (names and shapes). Tensor
// bytes are not dereferenced here: the reader does not bound offset/length against the file, and
// that over-read must surface in mllm code.
#include <cstring>
#include "common.hpp"
#include "mllm/mllm.hpp"
#include "mllm/core/schema/ModelFileV1.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  // ParameterFileIOImpl<kCPU,kV1>::read asserts (abort) that the file starts with a
  // ModelFileV1Descriptor whose magic is MLLM_MODEL_FILE_V1_MAGIC_NUMBER: that is its contract.
  if (size < sizeof(mllm::ModelFileV1Descriptor)) return -1;
  int32_t magic;
  memcpy(&magic, data, sizeof(magic));
  if (magic != MLLM_MODEL_FILE_V1_MAGIC_NUMBER) return -1;

  const std::string& path = mayhem::writeScratch(data, size);
  auto params = mllm::load(path, mllm::ModelFileVersion::kV1, mllm::kCPU, /*mmap=*/true);
  volatile uint64_t sink = 0;
  for (auto& [name, tensor] : *params) {
    sink += name.size() + tensor.numel();
  }
  (void)sink;
  return 0;
}
