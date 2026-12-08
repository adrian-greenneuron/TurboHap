# Amazon Linux 2023.12 (multi-architecture release image).
ARG BASE_IMAGE=public.ecr.aws/amazonlinux/amazonlinux:2023@sha256:3e7b0ffe7af430d7af252a12ecb419209afb008e3a3552fab7474ae3e513bbda
FROM ${BASE_IMAGE} AS build
RUN dnf install -y clang22 libomp22-devel lld22 gcc-c++ cmake make python3 && dnf clean all
WORKDIR /src
COPY . .
ARG TURBOHAP_CPU=portable
RUN set -eu; \
    case "$TURBOHAP_CPU" in \
        portable) portable=ON ;; \
        native) portable=OFF ;; \
        *) echo "TURBOHAP_CPU must be portable or native" >&2; exit 2 ;; \
    esac; \
    cmake -S . -B /build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
        -DFINDHAP_PORTABLE_BUILD="$portable" -DCMAKE_INSTALL_PREFIX=/usr/local; \
    cmake --build /build --parallel 2; \
    /build/turbohap-build-info --build-info > /tmp/build-info.json; \
    python3 -c 'import json, sys; d = json.load(open("/tmp/build-info.json")); sys.exit(0 if d["compiler"].startswith("Clang 22.") and d["native_build"] == (sys.argv[1] == "native") else "Unexpected TurboHap compiler or CPU target")' "$TURBOHAP_CPU"; \
    cmake --install /build

FROM ${BASE_IMAGE}
RUN dnf install -y libomp22 libstdc++ python3 && dnf clean all
COPY --from=build /usr/local/ /usr/local/
WORKDIR /work
CMD ["findhap", "--help"]
