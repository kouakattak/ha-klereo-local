#!/usr/bin/env bash
# Usage: site.sh TAG ASSETS WEB. Adds the firmwares and manifests of a release to the install page.
set -euo pipefail
tag=$1 assets=$2 web=$3

(cd "${assets}" && sha256sum --check --strict SHA256SUMS.txt)
mkdir -p "${web}/firmware"
for f in "${assets}"/*.bin; do
  name=$(basename "${f}")
  cp "${f}" "${web}/firmware/${name/-${tag}/}"
done
cp "${assets}"/manifest*.json "${web}/"

# Every file named by a manifest must be there, with the right checksum
python3 - "${web}" <<'PY'
import hashlib, json, pathlib, sys
web = pathlib.Path(sys.argv[1])
for m in sorted(web.glob("manifest*.json")):
    for b in json.loads(m.read_text(encoding="utf-8"))["builds"]:
        for part in b["parts"]:
            assert (web / part["path"]).stat().st_size > 0
        if hashlib.md5((web / b["ota"]["path"]).read_bytes()).hexdigest() != b["ota"]["md5"]:
            sys.exit(f"{m.name}: wrong checksum for {b['ota']['path']}")
PY
