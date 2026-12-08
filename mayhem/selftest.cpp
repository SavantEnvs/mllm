// Known-answer self-test for the code the harnesses fuzz: the V1/V2 parameter-file readers and the
// WordPiece, byte-level BPE (Qwen3) and code-point BPE (BPEUTF8, MiniCPM4) tokenizers; the readers
// both through mmap and through the std::ifstream path (which needs the CPU backend registered). Prints "PASS <name>" / "FAIL <name>" per check;
// mayhem/test.sh counts them. Exit status is non-zero iff any check failed.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include "mllm/mllm.hpp"
#include "mllm/core/schema/ModelFileV1.hpp"
#include "mllm/core/schema/ModelFileV2.hpp"
#include "mllm/preprocessor/tokenizers/WordPiece.hpp"
#include "mllm/models/qwen3/tokenization_qwen3.hpp"
#include "mllm/models/minicpm4/tokenization_minicpm4.hpp"

static int g_failed = 0;
static void check(bool ok, const char* name) {
  printf("%s %s\n", ok ? "PASS" : "FAIL", name);
  fflush(stdout);
  if (!ok) ++g_failed;
}
template <typename T> static void put(std::string& b, T v) { b.append(reinterpret_cast<const char*>(&v), sizeof(v)); }
static void writeFile(const std::string& p, const std::string& b) { std::ofstream(p, std::ios::binary) << b; }

static void testV1(const std::string& dir) {
  // Two params: "w.a" fp32 {1.5, 2.5, -3}, "w.b" fp32 {42}.
  struct P { std::string name; std::vector<float> v; } ps[] = {{"w.a", {1.5f, 2.5f, -3.f}}, {"w.b", {42.f}}};
  std::string desc, data;
  uint64_t desc_size = 0;
  for (auto& p : ps) desc_size += 4 + p.name.size() + 8 + 8 + 4;
  uint64_t off = sizeof(mllm::ModelFileV1Descriptor) + desc_size;
  for (auto& p : ps) {
    put<uint32_t>(desc, p.name.size()); desc += p.name;
    put<uint64_t>(desc, p.v.size() * 4); put<uint64_t>(desc, off); put<int32_t>(desc, 0);
    off += p.v.size() * 4;
    data.append(reinterpret_cast<const char*>(p.v.data()), p.v.size() * 4);
  }
  std::string file;
  put<int32_t>(file, MLLM_MODEL_FILE_V1_MAGIC_NUMBER); put<uint64_t>(file, desc_size);
  file += desc + data;
  writeFile(dir + "/v1.mllm", file);
  auto ps2 = mllm::load(dir + "/v1.mllm", mllm::ModelFileVersion::kV1, mllm::kCPU, false);
  check(ps2->has("w.a") && ps2->pull("w.a").numel() == 3 && ps2->pull("w.a").ptr<float>()[1] == 2.5f
            && ps2->pull("w.b").ptr<float>()[0] == 42.f, "v1_stream_values");
  auto pf = mllm::load(dir + "/v1.mllm", mllm::ModelFileVersion::kV1, mllm::kCPU, true);
  check(pf->has("w.a") && pf->has("w.b") && !pf->has("w.c"), "v1_names");
  auto a = pf->pull("w.a");
  check(a.numel() == 3 && a.dtype() == mllm::kFloat32, "v1_shape_dtype");
  check(a.ptr<float>()[0] == 1.5f && a.ptr<float>()[2] == -3.f, "v1_values_a");
  check(pf->pull("w.b").ptr<float>()[0] == 42.f, "v1_values_b");
}

static void testV2(const std::string& dir) {
  mllm::ModelFileV2Descriptor h{};
  h.magic_number = MLLM_MODEL_FILE_V2_MAGIC_NUMBER; h.version = MLLM_MODEL_FILE_V2_VERSION;
  strcpy(h.model_name, "selftest"); h.num_params = 1; h.params_desc_offset = sizeof(h);
  mllm::ModelFileV2ParamsDescriptor d{};
  float vals[4] = {1.f, 2.f, 3.f, 4.f};
  d.parameter_id = 0; d.parameter_type = 0; d.parameter_size = sizeof(vals);
  d.parameter_offset = sizeof(h) + sizeof(d); d.shape_len = 2; d.shape[0] = 2; d.shape[1] = 2;
  strcpy(d.name, "layer.weight");
  std::string file(reinterpret_cast<const char*>(&h), sizeof(h));
  file.append(reinterpret_cast<const char*>(&d), sizeof(d));
  file.append(reinterpret_cast<const char*>(vals), sizeof(vals));
  writeFile(dir + "/v2.mllm", file);
  {
    auto ps2 = mllm::load(dir + "/v2.mllm", mllm::ModelFileVersion::kV2, mllm::kCPU, false);
    auto t = ps2->has("layer.weight") ? ps2->pull("layer.weight") : mllm::Tensor();
    check(!t.isNil() && t.numel() == 4 && t.ptr<float>()[2] == 3.f, "v2_stream_values");
  }
  auto pf = mllm::load(dir + "/v2.mllm", mllm::ModelFileVersion::kV2, mllm::kCPU, true);
  check(pf->has("layer.weight"), "v2_name");
  auto t = pf->pull("layer.weight");
  auto s = t.shape();
  check(s.size() == 2 && s[0] == 2 && s[1] == 2 && t.numel() == 4, "v2_shape");
  check(t.ptr<float>()[3] == 4.f && t.ptr<float>()[1] == 2.f, "v2_values");
}

static void testWordPiece(const std::string& dir) {
  writeFile(dir + "/wp.json",
            R"({"normalizer":{"lowercase":true},"model":{"unk_token":"[UNK]","vocab":)"
            R"({"[UNK]":0,"hello":1,"world":2,"##s":3,",":4}},"added_tokens":[{"id":5,"content":"[CLS]"}]})");
  mllm::preprocessor::WordPiece wp;
  check(wp.initFromTokenizerJson(dir + "/wp.json"), "wordpiece_init");
  auto toks = wp.tokenize("Hello, Worlds qqq");
  std::string joined;
  for (auto& t : toks) joined += t + "|";
  check(joined == "hello|,|world|##s|[UNK]|", "wordpiece_tokenize");
  check(wp.token2id("world") == 2 && wp.id2token(3) == "##s" && wp.token2id("[CLS]") == 5, "wordpiece_ids");
}

static void testBPE(const std::string& dir) {
  writeFile(dir + "/bpe.json", R"({"model":{"vocab":{"h":0,"i":1,"hi":2,"Ġ":3},"merges":["h i"]},)"
                               R"("added_tokens":[{"id":4,"content":"<|im_start|>"}]})");
  mllm::models::qwen3::Qwen3Tokenizer tok(dir + "/bpe.json");
  auto pieces = tok.tokenize("<|im_start|>hihi");
  check(pieces.size() == 3 && pieces[0] == L"<|im_start|>" && pieces[1] == L"hi" && pieces[2] == L"hi",
        "bpe_tokenize");
  check(tok.detokenize(2) == L"hi" && tok.detokenize(0) == L"h", "bpe_detokenize");
}

static void testBPEUTF8(const std::string& dir) {
  writeFile(dir + "/bpe_utf8.json",
            "{\"model\":{\"vocab\":{\"\xe2\x96\x81\":0,\"h\":1,\"i\":2,\"hi\":3,\"\xe2\x96\x81hi\":4},"
            "\"merges\":[\"h i\",\"\xe2\x96\x81 hi\"]},\"added_tokens\":[{\"id\":5,\"content\":\"<|im_end|>\"}]}");
  mllm::models::minicpm4::MiniCPM4Tokenizer tok(dir + "/bpe_utf8.json");
  auto ids = tok.encode("hi hi<|im_end|>");
  check(ids == std::vector<int64_t>({4, 4, 5}), "bpe_utf8_encode");
  check(tok.decode({4, 4}) == "hi hi", "bpe_utf8_decode");
}

int main(int argc, char** argv) {
  std::string dir = argc > 1 ? argv[1] : "/tmp";
  mllm::initializeContext();
  testV1(dir);
  testV2(dir);
  testWordPiece(dir);
  testBPE(dir);
  testBPEUTF8(dir);
  return g_failed ? 1 : 0;
}
