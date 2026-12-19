ARG UBUNTU_IMAGE=ubuntu:22.04
FROM ${UBUNTU_IMAGE} AS build
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install --yes --no-install-recommends \
    build-essential cmake ninja-build pkg-config protobuf-compiler protobuf-compiler-grpc \
    libprotobuf-dev libgrpc++-dev libsqlite3-dev \
    && rm -rf /var/lib/apt/lists/*
RUN printf 'Toolchain compiler: ' && g++ -dumpfullversion -dumpversion && cmake --version | head -n 1
WORKDIR /src
COPY . .
RUN cmake -S . -B /build -G Ninja -DCMAKE_BUILD_TYPE=Release -DEXECFABRIC_BUILD_TESTS=OFF \
    && cmake --build /build --parallel 2 --target execfabric_coordinator_server execfabric_cli execfabric_grpc_benchmark

ARG UBUNTU_IMAGE=ubuntu:22.04
FROM ${UBUNTU_IMAGE} AS runtime
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install --yes --no-install-recommends \
    libgrpc++1 libprotobuf23 libsqlite3-0 \
    && rm -rf /var/lib/apt/lists/* \
    && mkdir -p /var/lib/execfabric \
    && useradd --system --uid 10001 --home-dir /nonexistent --shell /usr/sbin/nologin execfabric \
    && chown execfabric:execfabric /var/lib/execfabric
COPY --from=build /build/execfabric_coordinator_server /app/execfabric_coordinator_server
COPY --from=build /build/execfabric_cli /app/execfabric_cli
COPY --from=build /build/execfabric_grpc_benchmark /app/execfabric_grpc_benchmark
USER 10001:10001
WORKDIR /var/lib/execfabric
ENTRYPOINT ["/app/execfabric_coordinator_server"]
