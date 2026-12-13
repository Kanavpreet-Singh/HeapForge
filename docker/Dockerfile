# Linux x86-64 toolchain used for local development on non-Linux hosts.
FROM ubuntu:24.04
RUN apt-get update && apt-get install -y --no-install-recommends \
        g++ clang cmake ninja-build gdb git ca-certificates time \
        libgtest-dev libgmock-dev libbenchmark-dev \
        libjemalloc-dev libmimalloc-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
RUN apt-get update && apt-get install -y --no-install-recommends python3 && rm -rf /var/lib/apt/lists/*
