#!/usr/bin/env bash
# Usage: tests/run.sh [release|sanitize]. Builds and runs every C++ test, then checks the Python syntax.
set -euo pipefail
cd "$(dirname "$0")/.."

OUT=$(mktemp -d)
trap 'rm -rf "${OUT}"' EXIT
SRC=esphome/components/klereo_local
FLAGS=(-std=c++17 -Wall -Wextra -Werror -I "${SRC}")
case "${1:-release}" in
  release) FLAGS+=(-O2) ;;
  sanitize) FLAGS+=(-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all) ;;
  *) echo "Unknown mode: $1" >&2; exit 2 ;;
esac

run() {  # run NAME SOURCES...
  local name=$1; shift
  g++ "${FLAGS[@]}" "$@" "tests/${name}.cpp" -o "${OUT}/${name}" && "${OUT}/${name}"
}

run test_klink_codec "${SRC}/klink_codec.cpp" > "${OUT}/1.log" 2>&1 & P1=$!
run test_hub_emulator -I tests/esphome_mock "${SRC}"/*.cpp > "${OUT}/2.log" 2>&1 & P2=$!
run test_sx1262_spi -I tests/esphome_mock "${SRC}/klink_codec.cpp" "${SRC}/sx1262_fsk.cpp" > "${OUT}/3.log" 2>&1 & P3=$!

FAILED=0
for P in "${P1}" "${P2}" "${P3}"; do wait "${P}" || FAILED=1; done
cat "${OUT}"/{1,2,3}.log
PYTHONPYCACHEPREFIX="${OUT}" python3 -m py_compile "${SRC}"/*.py tools/*.py .github/scripts/*.py
exit "${FAILED}"
