# Builds the logger, the emulator and the libraries and runs their unit tests in a clean
# Ubuntu 24.04 container. No CAN hardware and no virtual CAN bus are needed.
#   docker build -t canlog .
#   docker run --rm canlog
FROM ubuntu:24.04
RUN apt-get update \
 && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      cmake ninja-build g++ pkg-config libyaml-cpp-dev libzstd-dev libsocketcan-dev \
 && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . .
RUN cmake --preset release && cmake --build build/release
# Tests labelled "vcan" need a virtual CAN bus of the host kernel: run them with ci/run.sh.
CMD ["ctest", "--test-dir", "build/release", "--output-on-failure", "-LE", "vcan"]
