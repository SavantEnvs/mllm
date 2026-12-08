// Fuzz the byte-level BPE tokenizer through the Qwen3 tokenizer (BPE::initFromSentencePieceJson,
// the special-token Trie, the Qwen3 pre-tokenizer regex and BPE merges). Input = tokenizer.json
// bytes, NUL, prompt text (a default prompt when there is no NUL).
#include <cstring>
#include <exception>
#include "common.hpp"
#include "mllm/models/qwen3/tokenization_qwen3.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  const uint8_t* nul = static_cast<const uint8_t*>(memchr(data, 0, size));
  size_t json_len = nul ? size_t(nul - data) : size;
  std::string text = nul ? std::string(reinterpret_cast<const char*>(nul + 1), size - json_len - 1)
                         : std::string("<|im_start|>user\nHello, World! 123 你好 don't<|im_end|>");
  const std::string& path = mayhem::writeScratch(data, json_len);
  try {
    mllm::models::qwen3::Qwen3Tokenizer tok(path);
    auto pieces = tok.tokenize(text);
    for (int64_t i = 0; i < 8; ++i) (void)tok.detokenize(i);
    (void)pieces;
  } catch (const std::exception&) {
    // nlohmann::json / utfcpp report malformed JSON or UTF-8 by throwing; that is their API.
  }
  return 0;
}
