// Mirror the pinned ml_tcp.c session check without creating a throwaway
// TCP connection. The actual socket belongs to esp_http_client for TLS.
#include "cyd_ml.h"
#include "microlink_internal.h"

bool cyd_peer_ready(microlink_t *client, uint32_t ip, bool request, int *queued) {
    if (ml_wg_mgr_peer_is_up(client, ip)) return true;
    if (request) *queued = ml_wg_mgr_post_request(client, ML_PEER_REQ_HANDSHAKE, ip);
    return false;
}
