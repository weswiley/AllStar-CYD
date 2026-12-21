#pragma once
#include "site_config.h"
#include <esp_http_client.h>

namespace trust {
void configure(esp_http_client_config_t &config);
void inspect(esp_http_client_config_t &config);
const char *pending();
bool changed();
bool accept(Preferences &store);
void decline();
}
