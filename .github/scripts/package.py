"""Usage: package.py VERSION DIST WEB OUT. Fills the web installer and the release files from the compiled firmwares."""
import hashlib
import json
import pathlib
import shutil
import sys

version = sys.argv[1]
dist, web, out = map(pathlib.Path, sys.argv[2:5])
RELEASES = "https://github.com/kouakattak/ha-klereo-local/releases"

(web / "firmware").mkdir(parents=True, exist_ok=True)
out.mkdir(parents=True, exist_ok=True)

# The two S3 boards need different pins, hence one manifest each
for name in ("manifest.json", "manifest-heltec-v4.json"):
    manifest = json.loads((web / name).read_text(encoding="utf-8"))
    manifest["version"] = version
    for build in manifest["builds"]:
        factory = pathlib.PurePosixPath(build["parts"][0]["path"])
        ota = factory.with_name(factory.name.replace(".factory.bin", ".ota.bin"))
        for f in (factory, ota):  # A missing firmware stops the release here
            board, kind = f.name.split(".", 1)
            shutil.copy(dist / f.name, web / f)
            shutil.copy(dist / f.name, out / f"{board}-v{version}.{kind}")
        build["ota"] = {
            "path": str(ota),
            "md5": hashlib.md5((web / ota).read_bytes()).hexdigest(),
            "release_url": RELEASES,
        }
    text = json.dumps(manifest, indent=2, ensure_ascii=False) + "\n"
    (web / name).write_text(text, encoding="utf-8")
    (out / name).write_text(text, encoding="utf-8")

sums = [f"{hashlib.sha256(f.read_bytes()).hexdigest()}  {f.name}" for f in sorted(out.iterdir()) if f.name != "SHA256SUMS.txt"]
(out / "SHA256SUMS.txt").write_text("\n".join(sums) + "\n", encoding="utf-8")
print("\n".join(sums))
