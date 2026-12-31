#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
: "${HL_SMALL_MODEL:?Set HL_SMALL_MODEL to the existing 46,931,900-byte HLM4 model}"
hash=$(shasum -a 256 "$HL_SMALL_MODEL"|cut -d' ' -f1)
test "$hash" = 2cd37d2a14bca699582f6a942c5bf5c4135e4dd12758f64557656013dd59f1d8
mkdir -p Resources
cp "$HL_SMALL_MODEL" Resources/base.hlm
: "${HL_RANK_DIR:?Set HL_RANK_DIR to the directory containing compatible long.hlr and short.hlr}"
for t in long short; do cp "$HL_RANK_DIR/$t.hlr" "Resources/$t.hlr"; done
