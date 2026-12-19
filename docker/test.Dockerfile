FROM ubuntu:22.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install --yes --no-install-recommends \
    build-essential cmake ninja-build pkg-config protobuf-compiler protobuf-compiler-grpc \
    libprotobuf-dev libgrpc++-dev libsqlite3-dev libgtest-dev python3 \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . .
ARG EXECFABRIC_ENABLE_TSAN=OFF
RUN cmake -S . -B /build -G Ninja -DCMAKE_BUILD_TYPE=Debug \
    -DEXECFABRIC_BUILD_TESTS=ON -DEXECFABRIC_ENABLE_TSAN=${EXECFABRIC_ENABLE_TSAN} \
    -DCMAKE_GTEST_DISCOVER_TESTS_DISCOVERY_MODE=PRE_TEST \
    && cmake --build /build --parallel 2
CMD ["ctest", "--test-dir", "/build", "--output-on-failure"]
