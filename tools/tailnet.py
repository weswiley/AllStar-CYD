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
def replace_once(text, marker, change):
    if text.count(marker)!=1:
        raise RuntimeError("Review pinned MicroLink hook: "+marker)
    return text.replace(marker,change)

def generate(name,text):
    path=generated/name
    anchor='#include "microlink_internal.h"'
    text=replace_once(text,anchor,anchor+'\n#include "cyd_relay.h"')
    if not path.exists() or path.read_text(encoding="utf8")!=text:
        path.write_text(text,encoding="utf8")

anchor="static void wg_publish_session_state(microlink_t *ml) {"
src=replace_once(src,anchor,anchor+"""
    unsigned region=0, path=0;
    for (int i=0;i<ml->peer_count;++i)
        if (ml->peers[i].active && ml->peers[i].vpn_ip==ml->config.priority_peer_ip) {
            region=ml->peers[i].derp_region;
            path=ml->peers[i].has_direct_path ? 2 : 1;
        }
    cyd_hub_region(region,path);""")
generate("ml_wg_mgr.c",src)
coord=(ml/"src/ml_coord.c").read_text(encoding="utf8")
coord=replace_once(coord,'"PreferredDERP", ML_DERP_REGION','"PreferredDERP", cyd_advertised_region()')
anchor="/* Check control plane watchdog (120s) */"
coord=replace_once(coord,anchor,"""if (cyd_relay_tick(ml,now) && do_send_endpoint_update(ml,&noise)==0)
                    cyd_relay_announced();
                """+anchor)
# Allow a hostinfo refresh even when UDP STUN is unavailable.
coord=replace_once(coord,"if (ml->stun_public_ip == 0 && !ml->stun_has_ipv6) {",
    "if (!cyd_requested_region() && ml->stun_public_ip == 0 && !ml->stun_has_ipv6) {")
generate("ml_coord.c",coord)
derp=(ml/"src/ml_derp.c").read_text(encoding="utf8")
anchor="uint16_t derp_region_used = ml->derp_home_region ? ml->derp_home_region : ML_DERP_REGION;"
derp=replace_once(derp,anchor,"""uint16_t derp_region_used = cyd_requested_region();
    if (!derp_region_used) derp_region_used = ml->derp_home_region ? ml->derp_home_region : ML_DERP_REGION;""")
derp=replace_once(derp,"ml->derp_region_count > 0 && ml->derp_home_region > 0","ml->derp_region_count > 0 && derp_region_used > 0")
derp=replace_once(derp,"ml->derp_regions[i].region_id == ml->derp_home_region","ml->derp_regions[i].region_id == derp_region_used")
anchor="xEventGroupSetBits(ml->events, ML_EVT_DERP_CONNECTED);"
generate("ml_derp.c",replace_once(derp,anchor,"cyd_relay_connected(derp_region_used);\n    "+anchor))
env.Append(LIBS=[lib.BuildLibrary("$BUILD_DIR/ml",str(ml/"src"),src_filter="+<*.c> -<ml_wg_mgr.c> -<ml_derp.c> -<ml_coord.c>")])
env.Append(LIBS=[lib.BuildLibrary("$BUILD_DIR/cyd_netif",str(generated),src_filter="+<ml_wg_mgr.c> +<ml_coord.c> +<ml_derp.c>")])
env.Append(LIBS=[lib.BuildLibrary("$BUILD_DIR/mlwg",str(wg),src_filter="+<*.c> +<crypto/refc/*.c>")])
env.Append(LIBS=[lib.BuildLibrary("$BUILD_DIR/qrgen",str(qr),src_filter="+<qrcodegen.c>")])
