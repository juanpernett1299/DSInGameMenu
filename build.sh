#!/usr/bin/env bash
# Builds DSInGameMenu for the DSpico and puts the files for the SD card in "_pico" next to this script.
# Requires Git and Docker.
set -euo pipefail

PROJECT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUTPUT="$PROJECT/_pico"
IMAGE=dsingamemenu-build

if ! docker info >/dev/null 2>&1; then
    echo "ERROR: Docker is not running, or this user cannot use it." >&2
    exit 1
fi

# libtwl is a git submodule: fetch it if it is missing.
if [ ! -f "$PROJECT/source/libs/libtwl/Makefile" ]; then
    echo "Fetching submodules..."
    git -C "$PROJECT" submodule update --init --recursive
fi

echo "Preparing the Docker image $IMAGE..."
docker build -q -t "$IMAGE" "$PROJECT/docker" >/dev/null

echo "Building DSInGameMenu..."
docker run --rm -v "$PROJECT:/work" -w /work/source "$IMAGE" make -j"$(nproc)" PICO_PLATFORM=DSPICO

rm -rf "$OUTPUT"
mkdir -p "$OUTPUT/loader"
cp "$PROJECT/source/picoLoader7.bin" "$OUTPUT/picoLoader7.bin"
cp "$PROJECT/source/picoLoader9_DSPICO.bin" "$OUTPUT/picoLoader9.bin"

# Remove all build intermediates, so that only "_pico" is left.
echo "Cleaning up..."
docker run --rm -v "$PROJECT:/work" -w /work/source "$IMAGE" make clean >/dev/null

cat <<EOF

Done. Copy "_pico" to the root of the SD card, then put your own Pico Loader
(picoLoader7.bin and picoLoader9.bin, any fork with API version 3) in _pico/loader/
and the other Pico Loader files (aplist.bin, savelist.bin, patchlist.bin, usrcheat.dat) in _pico/.
EOF
