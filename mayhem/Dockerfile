# syntax=docker/dockerfile:1.7
#
# Commit-image Dockerfile (SMALL form, PREFERRED) — builds ON TOP of the org C/C++ base
# image (ghcr.io/savantenvs/base). The base already provides debian + clang/llvm +
# libFuzzer/afl++ + the identities + the build-contract ENV, so this only adds the
# per-commit build (built on top of the prebuilt base, rather than building the toolchain in-image).
#
# Build (from the repo root):
#   DOCKER_BUILDKIT=1 docker build -f mayhem/Dockerfile \
#       --build-arg COMMIT=$(git rev-parse HEAD) \
#       [--build-arg SOURCE_DATE_EPOCH=$(date +%s)] \
#       -t mytag .

# The org base, pinned to a fixed DATE-tagged base (YYYYMMDD; shared by all integrations
# minted against it). Use the current dated tag; pin by digest in production: ...base@sha256:<digest>.
FROM ghcr.io/savantenvs/base:20261023

ARG COMMIT
ARG REPO_URL
# SOURCE_DATE_EPOCH stays an ARG (available to build.sh); do NOT bake it as an ENV — an
# empty value breaks clang ("must be a non-negative decimal integer") both here and for
# any in-image rebuild. build.sh unsets it when empty.
ARG SOURCE_DATE_EPOCH

# Sanitizer override: the base exports SANITIZER_FLAGS (ASan+UBSan, halting) as the default.
# To change it for a build (e.g. ASan-only, or add MSan): --build-arg SANITIZER_FLAGS="...".
# Declare it WITHOUT a default (no '='): an undefaulted ARG lets the base ENV flow through to
# build.sh when not passed, and an explicit --build-arg overrides it. (An empty default — `=` —
# would instead shadow the base ENV and silently wipe the sanitizers.)
ARG SANITIZER_FLAGS
# Coverage (optional, off by default): instrument the TEST build to measure how much of the project
# the suite exercises — --build-arg COVERAGE_FLAGS="-fprofile-instr-generate -fcoverage-mapping".
# Empty by default (no effect on the normal oracle build); build.sh appends it to the test build only.
ARG COVERAGE_FLAGS=
# Build parallelism (optional). build.sh falls back to nproc when unset: --build-arg MAYHEM_JOBS=8
ARG MAYHEM_JOBS=

# If mayhem/build.sh needs EXTRA apt packages, install them as root before the build
# (re-pin to SOURCE_DATE_EPOCH first for reproducibility — repro-sources-list.sh ships
# in the base):
#   USER root
#   RUN [ -n "$SOURCE_DATE_EPOCH" ] && repro-sources-list.sh || true ; \
#       apt-get update && apt-get install -yq --no-install-recommends <pkgs> \
#    && rm -rf /var/lib/apt/lists/*
#   USER mayhem

# Anything the upstream build would download, or a library apt lacks or ships at the wrong version, is
# built once from pinned source into a static prefix under /opt/toolchains/deps/<name>-<version>/
# (root-owned, world-readable, no .so); build.sh just points at it, e.g. via PKG_CONFIG_PATH
# (SPEC §6.2 item 19). The source stays in $d/src and the build runs out of tree with -gdwarf-3, so
# backtraces show /opt/toolchains/deps/... paths and the harness binary stays DWARF <= 3. Example:
#   USER root
#   ARG JANSSON_VER=2.14.1
#   ARG JANSSON_SHA256=<sha256 of the tarball>
#   RUN d=/opt/toolchains/deps/jansson-${JANSSON_VER} && mkdir -p "$d/src" /tmp/dep-build \
#    && curl -fsSL -o /tmp/dep.tgz \
#         https://github.com/akheron/jansson/releases/download/v${JANSSON_VER}/jansson-${JANSSON_VER}.tar.gz \
#    && echo "${JANSSON_SHA256}  /tmp/dep.tgz" | sha256sum -c - \
#    && tar -xzf /tmp/dep.tgz --strip-components=1 -C "$d/src" && cd /tmp/dep-build \
#    && "$d/src/configure" --prefix="$d" --disable-shared --enable-static CFLAGS="-O2 -g -gdwarf-3" \
#    && make -j"$(nproc)" install \
#    && cd / && rm -rf /tmp/dep-build /tmp/dep.tgz && chmod -R a+rX "$d"
#   USER mayhem

# mllm's runtime needs two header-only libraries the upstream build gets from the network (stdexec via
# CPM) or from git submodules the CI checkout does not populate (fmt). Both are pinned by commit and
# cached here, read-only, so build.sh runs offline (SPEC 6.2 item 19). Header-only: nothing to build.
USER root
ARG FMT_COMMIT=40626af88bd7df9a5fb80be7b25ac85b122d6c21
ARG STDEXEC_COMMIT=9514e7bdf4b5d16d8ee4b5ad0e9c8733c3539f37
RUN set -eux; \
    fetch() { d="/opt/toolchains/deps/$1/src"; mkdir -p "$d"; git -C "$d" init -q; \
      git -C "$d" fetch -q --depth 1 "$2" "$3"; git -C "$d" checkout -q FETCH_HEAD; \
      test "$(git -C "$d" rev-parse HEAD)" = "$3"; rm -rf "$d/.git"; }; \
    fetch fmt-40626af https://github.com/fmtlib/fmt.git "$FMT_COMMIT"; \
    fetch stdexec-nvhpc-25.03.rc1 https://github.com/NVIDIA/stdexec.git "$STDEXEC_COMMIT"; \
    chmod -R a+rX,go-w /opt/toolchains/deps
# The x86 CPU backend (needed by the non-mmap parameter-file targets) adds two more: highway 1.3.0,
# which mllm/backends/cpu/CMakeLists.txt pulls via CPM (built once here, static, uninstrumented,
# -g -gdwarf-3, with the contrib math headers its kernels include), and the kleidiai submodule at the
# commit mllm pins (headers + one pack source, compiled by mayhem/CMakeLists.txt).
ARG HWY_COMMIT=ac0d5d297b13ab1b89f48484fc7911082d76a93f
ARG KAI_COMMIT=84796ece210fbf736c2c51236f4690e0b8812861
RUN set -eux; \
    fetch() { d="/opt/toolchains/deps/$1/src"; mkdir -p "$d"; git -C "$d" init -q; \
      git -C "$d" fetch -q --depth 1 "$2" "$3"; git -C "$d" checkout -q FETCH_HEAD; \
      test "$(git -C "$d" rev-parse HEAD)" = "$3"; rm -rf "$d/.git"; }; \
    fetch highway-1.3.0 https://github.com/google/highway.git "$HWY_COMMIT"; \
    fetch kleidiai-84796ec https://git.gitlab.arm.com/kleidi/kleidiai.git "$KAI_COMMIT"; \
    d=/opt/toolchains/deps/highway-1.3.0; \
    cmake -S "$d/src" -B /tmp/hwy-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_FLAGS="-g -gdwarf-3" -DCMAKE_CXX_FLAGS="-g -gdwarf-3" -DBUILD_SHARED_LIBS=OFF \
      -DHWY_ENABLE_TESTS=OFF -DHWY_ENABLE_EXAMPLES=OFF -DHWY_ENABLE_CONTRIB=ON -DHWY_ENABLE_INSTALL=ON \
      -DCMAKE_INSTALL_PREFIX="$d"; \
    cmake --build /tmp/hwy-build -j"$(nproc)" --target install; rm -rf /tmp/hwy-build; \
    chmod -R a+rX,go-w /opt/toolchains/deps
# googletest at the third_party/googletest submodule commit mllm pins (MLLM_ENABLE_TEST builds it from
# source); mayhem/CMakeLists.txt add_subdirectory()s it into build-test for upstream's tests/ suite.
ARG GTEST_COMMIT=52eb8108c5bdec04579160ae17225d66034bd723
RUN set -eux; d=/opt/toolchains/deps/googletest-52eb810/src; mkdir -p "$d"; git -C "$d" init -q; \
    git -C "$d" fetch -q --depth 1 https://github.com/google/googletest.git "$GTEST_COMMIT"; \
    git -C "$d" checkout -q FETCH_HEAD; test "$(git -C "$d" rev-parse HEAD)" = "$GTEST_COMMIT"; \
    rm -rf "$d/.git"; chmod -R a+rX,go-w /opt/toolchains/deps
USER mayhem

# Source enters from the build CONTEXT (the CI checkout): the FULL repo (incl. .git
# history) is copied to /mayhem as `mayhem`; build.sh builds in place.
USER mayhem
WORKDIR /mayhem
COPY --chown=2000:2000 . /mayhem

# Anything a Dockerfile step materializes into the tree (downloaded fixtures, generated headers,
# vendored deps) MUST be committed or (re)created by build.sh: rlenv's patch grader runs
# `git clean -ffdX` before every graded build, so a gitignored, untracked file is gone by then and
# every honest patch scores zero (SPEC §6.2 item 16; verify-repo.sh checks it).
#
# OPTIONAL compile-cache pre-fill (SPEC §6.2 item 18). Bases minted with /opt/mayhem/ccache/prefill
# run the build under rlenv's pinned ccache, so the patch grader's first (otherwise cold) rebuild is
# warm — this is what keeps large C/C++ targets inside the build time limit. Older bases fall back to
# the plain build; a missing or stale pre-fill only costs a cold cache. Never enable ccache in
# build.sh or via ENV/PATH, and keep the compiler resolving by name (CC=clang) or nothing is cached.
RUN if [ -x /opt/mayhem/ccache/prefill ]; then /opt/mayhem/ccache/prefill bash mayhem/build.sh; \
    else bash mayhem/build.sh; fi

# Run the project's functional tests at build time IF the repo ships them (mayhem/test.sh is
# optional — omit it only when the repo has no tests meaningful for RL). A failing suite fails the
# image build, so the commit image is guaranteed to build AND pass its own tests.
RUN if [ -f mayhem/test.sh ]; then bash mayhem/test.sh; else echo "no mayhem/test.sh — repo ships no functional tests"; fi

LABEL org.opencontainers.image.source="${REPO_URL}" \
      org.opencontainers.image.revision="${COMMIT}" \
      rlenv.tier="commit" \
      rlenv.source_date_epoch="${SOURCE_DATE_EPOCH}" \
      rlenv.user="mayhem"

USER mayhem
WORKDIR /mayhem
