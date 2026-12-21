#!/bin/bash
# Builds docs/ds.wasm (drum synth) and docs/flt.wasm (filter types) from the firmware sources.
# Needs clang and wasm-ld; without them it runs in a Debian container.
set -e
cd "$(dirname "$0")/../.."
CC='clang --target=wasm32 -O2 -ffreestanding -fno-builtin -nostdlib -Wl,--no-entry -Wl,--gc-sections -Wl,--strip-all -Wl,-z,stack-size=32768'
DO="$CC -o docs/ds.wasm tools/web/ds_web.c fw/ds.c fw/ds_edit.c fw/ds_play.c && $CC -o docs/flt.wasm tools/web/flt_web.c"
if command -v wasm-ld >/dev/null && clang --print-targets | grep -q wasm32; then bash -c "$DO"
else docker run --rm -v "$PWD":/w -w /w debian:bookworm bash -c "apt-get -qq update >/dev/null && apt-get -qq install -y --no-install-recommends clang lld >/dev/null 2>&1; $DO"; fi
ls -l docs/ds.wasm docs/flt.wasm
