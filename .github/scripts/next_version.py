"""Usage: next_version.py CURRENT BUMP [CUSTOM]. Prints version= and prerelease= lines."""
import re
import sys

current, bump, custom = (sys.argv[1:] + ["", ""])[:3]


def parse(v):
    m = re.fullmatch(r"(\d+)\.(\d+)\.(\d+)(?:-([0-9A-Za-z.-]+))?", v.strip())
    if not m:
        sys.exit(f"Invalid version: {v!r}")
    return int(m[1]), int(m[2]), int(m[3]), m[4]


major, minor, patch, pre = parse(current)
if bump == "none":
    version = current.strip()
elif bump == "custom":
    version = custom.strip().removeprefix("v")
elif bump == "major":
    version = f"{major + 1}.0.0"
elif bump == "minor":
    version = f"{major}.{minor + 1}.0"
elif bump == "patch":
    version = f"{major}.{minor}.{patch if pre else patch + 1}"
elif bump == "prerelease":
    beta = re.fullmatch(r"beta\.(\d+)", pre or "")
    version = f"{major}.{minor}.{patch if pre else patch + 1}-beta.{int(beta[1]) + 1 if beta else 1}"
else:
    sys.exit(f"Unknown bump: {bump!r}")

prerelease = parse(version)[3] is not None
print(f"version={version}")
print(f"prerelease={str(prerelease).lower()}")
