// Fuzz the WordPiece tokenizer: input = tokenizer.json bytes, NUL, prompt text (a default prompt is
// used when there is no NUL). initFromTokenizerJson(file) then tokenize/token2id/id2token.
#include <cstring>
#include <exception>
#include "common.hpp"
#include "mllm/preprocessor/tokenizers/WordPiece.hpp"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  const uint8_t* nul = static_cast<const uint8_t*>(memchr(data, 0, size));
  size_t json_len = nul ? size_t(nul - data) : size;
  std::string text = nul ? std::string(reinterpret_cast<const char*>(nul + 1), size - json_len - 1)
                         : std::string("Hello, World! unaffable naïve 你好世界 [CLS] x");
  const std::string& path = mayhem::writeScratch(data, json_len);
  try {
    mllm::preprocessor::WordPiece wp;
    if (!wp.initFromTokenizerJson(path)) return 0;
    for (const auto& tok : wp.tokenize(text)) {
      auto id = wp.token2id(tok);
      (void)wp.id2token(id);
    }
  } catch (const std::exception&) {
    // nlohmann::json / utfcpp report malformed JSON or UTF-8 by throwing; that is their API.
  }
  return 0;
}
