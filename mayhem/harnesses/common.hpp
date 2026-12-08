// Shared helpers for the mllm harnesses: every mllm entry point takes a file path, so the fuzz
// input is written to a private scratch file under $TMPDIR (rewritten each input, removed at exit).
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>

namespace mayhem {
inline std::string& scratchPath() {
  static std::string path = [] {
    const char* tmp = getenv("TMPDIR");
    std::string tmpl = std::string(tmp && *tmp ? tmp : "/tmp") + "/mllm-fuzz-XXXXXX";
    int fd = mkstemp(tmpl.data());
    if (fd < 0) { perror("mkstemp"); abort(); }
    close(fd);
    static std::string keep = tmpl;
    atexit([] { unlink(keep.c_str()); });
    return tmpl;
  }();
  return path;
}

inline const std::string& writeScratch(const uint8_t* data, size_t size) {
  const std::string& p = scratchPath();
  FILE* f = fopen(p.c_str(), "wb");
  if (!f) { perror("fopen"); abort(); }
  if (size && fwrite(data, 1, size, f) != size) { perror("fwrite"); abort(); }
  fclose(f);
  return p;
}
}  // namespace mayhem
