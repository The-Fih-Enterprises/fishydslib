#include "client/dc_client.h"
#include "client/dc_components_v2.h"
#include "client/dc_message_payload.h"

int main(void) {
    dc_client_config_t config;
    dc_message_payload_t payload;
    dc_client_config_init(&config);
    if (config.auth_type != DC_HTTP_AUTH_BOT) return 1;
    if (dc_message_payload_init_components_v2(&payload) != DC_OK) return 1;
    dc_message_payload_free(&payload);
    return 0;
}
