Import("env")
from pathlib import Path
import hashlib
base = Path(env.subst("$PROJECT_DIR")) / ".pio"
ml = base / "microlink/components/microlink"
qr = base / "qrgen/c"
wg = ml / "components/wireguard_lwip/src"
env.Append(CPPPATH=[str(p) for p in [ml/"include",qr]])
lib = env.Clone()
# SCons' C scanner misses forced includes. Include the config digest in
# the compile command so changing the relay also rebuilds ml_coord.c.
config = Path(env.subst("$PROJECT_DIR")) / "include/cyd_ml.h"
signature = hashlib.sha256(config.read_bytes()).hexdigest()[:16]
lib.Append(CPPDEFINES=[("CYD_ML_CONFIG_ID","0x"+signature+"ULL")])
lib.Append(CCFLAGS=["-include","cyd_ml.h"])
lib.Append(CPPPATH=[str(p) for p in [ml/"src",wg,wg/"crypto/refc"]])
lib.Append(CPPDEFINES=[("WIREGUARD_CRYPTO_REFC",1),("LOG_LOCAL_LEVEL",0)])
# MicroLink inserts its interface directly instead of using netif_add().
# Reserve a distinct lwIP index before publishing it so SO_BINDTODEVICE
# cannot alias the station interface. This runs on the TCP/IP thread.
src = (ml/"src/ml_wg_mgr.c").read_text(encoding="utf-8")
anchor = "    ctx->netif->next = netif_list;"
if src.count(anchor) != 1:
    raise RuntimeError("Review MicroLink netif registration")
src = src.replace(anchor, """    for (unsigned i = 1; i < 255; ++i) {
        if (!netif_get_by_index(i)) {
            ctx->netif->num = i - 1;
            break;
        }
    }
""" + anchor)
generated = ml.parents[2]/"cyd_netif"
generated.mkdir(exist_ok=True)
out = generated/"ml_wg_mgr.c"
if not out.exists() or out.read_text(encoding="utf-8") != src:
    out.write_text(src,encoding="utf-8")
env.Append(LIBS=[lib.BuildLibrary("$BUILD_DIR/ml",str(ml/"src"),src_filter="+<*.c> -<ml_wg_mgr.c>")])
env.Append(LIBS=[lib.BuildLibrary("$BUILD_DIR/cyd_netif",str(generated),src_filter="+<ml_wg_mgr.c>")])
env.Append(LIBS=[lib.BuildLibrary("$BUILD_DIR/mlwg",str(wg),src_filter="+<*.c> +<crypto/refc/*.c>")])
env.Append(LIBS=[lib.BuildLibrary("$BUILD_DIR/qrgen",str(qr),src_filter="+<qrcodegen.c>")])
