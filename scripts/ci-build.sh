#!/usr/bin/env bash
# Cross-compiles the client for one target in its toolchain container: scripts/ci-build.sh <target>
#   m68k-amigaos  AmigaOS 3.x, bebbo's m68k-amigaos-gcc, AmiSSL     ppc-morphos   MorphOS, plain http
#   ppc-amigaos   AmigaOS 4.x, ppc-amigaos-gcc, AmiSSL              x86_64-aros   AROS x86_64, plain http (the
#                                                                   container has no C library yet: not in CI)
# Needs Docker and an LHA extractor (lha) on the host. Used by CI and by the release workflow; nothing is run, only
# compiled. The AmiSSL SDK is taken from its GitHub release and checked against its SHA-256.
set -euo pipefail
cd "$(dirname "$0")/.."
target=${1:?usage: scripts/ci-build.sh <target>}
AMISSL_VERSION=5.27
AMISSL_SHA256=5003bef8c5930354d16b0ce7196d71b2811891c42fad38a9238c5ce4098ad42a
case $target in
    m68k-amigaos) image=amigadev/crosstools:m68k-amigaos; tls=1 ;;
    ppc-amigaos)  image=amigadev/crosstools:ppc-amigaos;  tls=1 ;;
    ppc-morphos)  image=amigadev/crosstools:ppc-morphos;  tls=0 ;;
    x86_64-aros)  image=amigadev/crosstools:x86_64-aros;  tls=0 ;;
    *) echo "FAIL unknown target $target" >&2; exit 1 ;;
esac
args=("TARGET=$target")
if [ "$tls" = 1 ]; then
    if [ ! -d build/amissl-sdk ]; then
        mkdir -p build/amissl-sdk
        curl -fsSL -o build/AmiSSL-SDK.lha \
            "https://github.com/jens-maus/amissl/releases/download/$AMISSL_VERSION/AmiSSL-$AMISSL_VERSION-SDK.lha"
        echo "$AMISSL_SHA256  build/AmiSSL-SDK.lha" | sha256sum -c -
        (cd build/amissl-sdk && lha xq ../AmiSSL-SDK.lha >/dev/null)
    fi
    args+=("AMISSL=/work/build/amissl-sdk")
fi
docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp -v "$PWD:/work" -w /work "$image" make "${args[@]}"
ls -l "build/$target"
echo "PASS $target built in $image"
