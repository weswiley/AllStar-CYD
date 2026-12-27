"""Build the static site using only this checkout's four release files."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess

root=Path(__file__).resolve().parents[1]
os.chdir(root)
out=root/"docs"
out.mkdir(exist_ok=True)
build=root/".pio/build/nm-cyd-c5"
core=Path(os.getenv("PLATFORMIO_CORE_DIR",str(Path.home()/".platformio")))
boot=core/"packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin"
manifest={"version":"0.18.0"}
for f in (build/"bootloader.bin",build/"partitions.bin",boot,build/"firmware.bin"):
    data=f.read_bytes()
    if Path.home().as_posix().encode() in data or str(Path.home()).encode() in data:
        raise ValueError("Local home directory embedded in " + f.name)
    if f.name in ("firmware.bin","bootloader.bin"):
        assert data[0]==0xe9 and int.from_bytes(data[12:14],"little")==23
    if f.name=="firmware.bin":
        assert b"AllStar-CYD Community 0.18.0" in data and b"Use Tailscale" in data
    manifest[f.name]={"sha256":hashlib.sha256(data).hexdigest(),"md5":hashlib.md5(data).hexdigest()}
    (out/f.name).write_bytes(data)
(out/"manifest.json").write_text(json.dumps(manifest,indent=2))
for f in ("index.html","style.css"):
    shutil.copyfile("web/"+f,out/f)
subprocess.run(["node","web/build.cjs"],check=True)
licenses=[".pio/microlink/LICENSE",".pio/microlink/components/microlink/components/wireguard_lwip/LICENSE",
".pio/microlink/components/microlink/components/wireguard_lwip/src/crypto/refc/x25519-license.txt",
".pio/libdeps/nm-cyd-c5/Adafruit GFX Library/license.txt",
".pio/libdeps/nm-cyd-c5/Adafruit ST7735 and ST7789 Library/README.txt",
".pio/libdeps/nm-cyd-c5/Adafruit BusIO/LICENSE",
"node_modules/esptool-js/LICENSE","node_modules/atob-lite/LICENSE.md","node_modules/pako/LICENSE"]
parts=[Path(".pio/qrgen/c/qrcodegen.c").read_text(encoding="utf8").split("*/")[0]+"*/"]
for f in licenses:
    parts.append(f+"\n"+Path(f).read_text(encoding="utf8",errors="replace"))
(out/"notices.txt").write_text("\n\n".join(parts),encoding="utf8")
(out/".nojekyll").touch()

