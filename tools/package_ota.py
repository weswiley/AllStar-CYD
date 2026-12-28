"""Package a tagged application after tools/package_web.py. Never include NVS."""
import hashlib
import json
from pathlib import Path
import re
import shutil
import sys

root = Path(__file__).resolve().parents[1]
site = root / "docs"
out = root / ".pio/ota"
manifest = json.loads((site / "manifest.json").read_text())
version = manifest["version"]
if (not re.fullmatch(r"(?:0|[1-9][0-9]{0,2})(?:\.(?:0|[1-9][0-9]{0,2})){2}", version)
        or sys.argv[1:] != ["v" + version]
        or f'current[]="{version}"' not in (root / "src/updates.h").read_text()):
    raise SystemExit("Release tag, device and USB versions must match")
image = (site / "firmware.bin").read_bytes()
digest = hashlib.sha256(image).hexdigest()
if (not 1024 <= len(image) <= 0x640000 or image[0] != 233
        or int.from_bytes(image[12:14], "little") != 23
        or f"AllStar-CYD Community {version}".encode() not in image
        or digest != manifest["firmware.bin"]["sha256"]):
    raise SystemExit("Wrong image, size, version or checksum")
out.mkdir(exist_ok=True)
(out / "AllStar-CYD-C5.bin").write_bytes(image)
(out / "ota.txt").write_bytes(f"AllStar-CYD-NM-CYD-C5-16M {version} {len(image)} {digest}\n".encode("ascii"))
shutil.copyfile(site / "notices.txt", out / "notices.txt")
print("OTA package verified", version, len(image))
