// Mirror the pinned ml_tcp.c session check without creating a throwaway
// TCP connection. The actual socket belongs to esp_http_client for TLS.
#include "cyd_ml.h"
#include "microlink_internal.h"

bool cyd_peer_ready(microlink_t *client, uint32_t ip, bool request, int *queued) {
    if (ml_wg_mgr_peer_is_up(client, ip)) return true;
    if (request) *queued = ml_wg_mgr_post_request(client, ML_PEER_REQ_HANDSHAKE, ip);
    return false;
}

#include "cyd_relay.h"
#include <stdatomic.h>
extern uint16_t cyd_next_region(uint64_t,bool,uint16_t,uint16_t,const uint16_t *,unsigned);
static atomic_uint hub_region, requested, connected_region, announced;
static unsigned announcing;
static atomic_uint peer_path;
void cyd_hub_region(unsigned region,unsigned path) {
    atomic_store(&hub_region,region);
    atomic_store(&peer_path,path);
}
unsigned cyd_peer_path(void) { return atomic_load(&peer_path); }
unsigned cyd_peer_region(void) { return atomic_load(&hub_region); }
unsigned cyd_connected_region(void) { return atomic_load(&connected_region); }
unsigned cyd_requested_region(void) { return atomic_load(&requested); }
void cyd_relay_connected(unsigned region) { atomic_store(&connected_region,region); }
unsigned cyd_advertised_region(void) {
    unsigned region=atomic_load(&connected_region);
    return region ? region : ML_DERP_REGION;
}
void cyd_relay_announced(void) { atomic_store(&announced,announcing); }

// Runs on the map owner. The DERP task alone closes and opens relay sockets.
bool cyd_relay_tick(microlink_t *ml,uint64_t now) {
    static uint64_t sample, retry;
    if (now<sample || !ml->config.priority_peer_ip || !ml->config.enable_derp) return false;
    sample=now+500;
    uint16_t choices[ML_MAX_DERP_REGIONS];
    unsigned count=0;
    for (int i=0;i<ml->derp_region_count && i<ML_MAX_DERP_REGIONS;++i) {
        const ml_derp_region_t *r=&ml->derp_regions[i];
        if (!r->region_id || r->avoid) continue;
        for (int j=0;j<r->node_count;++j) {
            if (!r->nodes[j].stun_only && r->nodes[j].hostname[0]) {
                choices[count++]=r->region_id;
                break;
            }
        }
    }
    unsigned current=cyd_requested_region();
    if (!current) current=ml->derp_home_region ? ml->derp_home_region : ML_DERP_REGION;
    bool up=ml_wg_mgr_peer_is_up(ml,ml->config.priority_peer_ip);
    unsigned next=cyd_next_region(now,up,current,atomic_load(&hub_region),choices,count);
    if (next) {
        atomic_store(&requested,next);
        xEventGroupSetBits(ml->events,ML_EVT_DERP_RECONNECT);
        return false;
    }
    unsigned region=atomic_load(&connected_region);
    if (!region || region==atomic_load(&announced) || now<retry ||
        !(xEventGroupGetBits(ml->events)&ML_EVT_DERP_CONNECTED)) return false;
    announcing=region;
    retry=now+10000;
    return true;
}
