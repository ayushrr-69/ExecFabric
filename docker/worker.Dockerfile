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
    && cmake --build /build --parallel 2 --target execfabric_worker execfabric_cli

ARG UBUNTU_IMAGE=ubuntu:22.04
FROM ${UBUNTU_IMAGE} AS runtime
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install --yes --no-install-recommends \
    libgrpc++1 libprotobuf23 \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --system --uid 10001 --home-dir /nonexistent --shell /usr/sbin/nologin execfabric \
    && rm -rf /var/lib/apt/lists/*
COPY --from=build /build/execfabric_worker /app/execfabric_worker
COPY --from=build /build/execfabric_cli /app/execfabric_cli
USER 10001:10001
ENTRYPOINT ["/app/execfabric_worker"]
