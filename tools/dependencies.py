Import("env")
from pathlib import Path
import subprocess

# Keep build-machine paths out of assertions and log messages.
env.Append(CCFLAGS=["-ffile-prefix-map=" + Path.home().as_posix() + "=/builder"])


def checkout(name, url, revision):
    path = Path(env.subst("$PROJECT_DIR")) / ".pio" / name
    if not path.exists():
        subprocess.check_call(["git","init","-q",str(path)])
        subprocess.check_call(["git","-C",str(path),"fetch","--depth=1",url,revision])
        subprocess.check_call(["git","-C",str(path),"checkout","--detach","FETCH_HEAD"])
    if subprocess.check_output(["git","-C",str(path),"rev-parse","HEAD"]).decode().strip() != revision:
        raise RuntimeError("Unexpected dependency revision: " + name)
    return path

ml = checkout("microlink","https://github.com/CamM2325/microlink.git","ebfd26ac770422f84492756efc298a11363d0f30") / "components/microlink"
qr = checkout("qrgen","https://github.com/nayuki/QR-Code-generator.git","9a217d443937f60cc56c1458c39a211d7f2d3af5") / "c"
