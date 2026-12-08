// Fuzz the code-point BPE tokenizer (BPEUTF8::initFromSentencePieceJson, BPEUTF8::_bpe) through the
// two model tokenizers built on it: MiniCPM4 (special-token Trie, "▁" normalization) and SmolLM3
// (llama.cpp unicode_regex_split GPT-2 pre-tokenizer, byte<->unicode mapping). Input = tokenizer.json
// bytes, NUL, prompt text (a default prompt when there is no NUL).
#include <cstring>
#include <exception>
#include "common.hpp"
#include "mllm/models/minicpm4/tokenization_minicpm4.hpp"
#include "mllm/models/smollm3_3B/tokenization_smollm3.hpp"

template <typename Tok>
static void run(const std::string& path, const std::string& text) {
  Tok tok(path);
  auto tokens = tok.tokenize(text);
  auto ids = tok.encode(text);
  (void)tok.decode(ids);
  (void)tok.detokenize(tokens);
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  const uint8_t* nul = static_cast<const uint8_t*>(memchr(data, 0, size));
  size_t json_len = nul ? size_t(nul - data) : size;
  std::string text = nul ? std::string(reinterpret_cast<const char*>(nul + 1), size - json_len - 1)
                         : std::string("<|im_start|>user\nHello, World! 123 你好 don't<|im_end|>");
  const std::string& path = mayhem::writeScratch(data, json_len);
  // nlohmann::json and utfcpp report malformed JSON or UTF-8 by throwing; that is their API.
  try { run<mllm::models::minicpm4::MiniCPM4Tokenizer>(path, text); } catch (const std::exception&) {}
  try { run<mllm::models::smollm3::SmolLM3Tokenizer>(path, text); } catch (const std::exception&) {}
  return 0;
}
