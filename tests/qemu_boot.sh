#!/usr/bin/env bash
# Usage: tests/qemu_boot.sh QEMU_BIN FACTORY_BIN. Boots the firmware on an emulated ESP32-S3 (no radio) and checks its log.
set -euo pipefail

TMP=$(mktemp -d)
trap 'rm -rf "${TMP}"' EXIT
cp "$2" "${TMP}/flash.bin"
truncate -s 8M "${TMP}/flash.bin"

# QEMU never exits by itself: the timeout is the normal end, the log decides
timeout 15s "$1" -nographic -M esp32s3 \
  -drive "file=${TMP}/flash.bin,if=mtd,format=raw" \
  -global driver=timer.esp32s3.timg,property=wdt_disable,value=true \
  -serial mon:stdio > "${TMP}/boot.log" 2>&1 < /dev/null || true
cat "${TMP}/boot.log"

FAILED=0
for BAD in "Guru Meditation Error" "abort() was called" LoadProhibited StoreProhibited "Stack canary watchpoint" "CORRUPT HEAP" "Brownout detector"; do
  if grep -qaF "${BAD}" "${TMP}/boot.log"; then echo "FAIL: ${BAD}"; FAILED=1; fi
done
for WANTED in ESP-IDF ota_0 ota_1 usb_msc "Running through setup()" "SX1262 SPI probe failed" "klereo_local was marked as failed" "[C][wifi:"; do
  if ! grep -qaF "${WANTED}" "${TMP}/boot.log"; then echo "FAIL: missing '${WANTED}'"; FAILED=1; fi
done
[ "${FAILED}" = 0 ] && echo "PASS: clean boot"
exit "${FAILED}"
