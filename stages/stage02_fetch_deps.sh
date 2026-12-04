#!/usr/bin/env bash
# Stage 2: download FEX and DXVK sources into third_party/ (run in a Codespace, needs internet).
# Not tested yet. Versions are set at the top so you can change them in one place.
set -euo pipefail
cd "$(dirname "$0")/.."

FEX_REPO="https://github.com/FEX-Emu/FEX.git"
FEX_REF="${FEX_REF:-main}"          # change to a release tag once we pick one
BOX64_REPO="https://github.com/ptitSeb/box64.git"
BOX64_REF="${BOX64_REF:-main}"       # change to a release tag once we pick one
DXVK_REPO="https://github.com/doitsujin/dxvk.git"
DXVK_REF="${DXVK_REF:-v2.6.2}"      # the Tekken 7 port used 2.6.2 on Adreno 810

fetch() { # name repo ref
  if [ -d "third_party/$1/.git" ]; then
    git -C "third_party/$1" fetch --depth 1 origin "$3"
    git -C "third_party/$1" checkout -q FETCH_HEAD
  else
    git clone --depth 1 --branch "$3" "$2" "third_party/$1"
  fi
  git -C "third_party/$1" submodule update --init --depth 1 --recursive
  echo "$1 at $(git -C third_party/$1 rev-parse --short HEAD)"
}

fetch FEX  "$FEX_REPO"  "$FEX_REF"
fetch dxvk "$DXVK_REPO" "$DXVK_REF"
fetch box64 "$BOX64_REPO" "$BOX64_REF"
echo "STAGE 2 OK"
