#include "battery.h"
#include "log.h"
#include "ethernet.h"
#include "nvs.h"
#include "stimulation.h"
#include "tcp.h"
#include "wifi.h"
#include "esp_netif.h"
#include "esp_event.h"

void app_main(void)
{
    nvs_init();
    esp_netif_init();
    esp_event_loop_create_default();
    wifi_init();
    ethernet_init();
    battery_init();
    stimulation_init();
    log_start();
    tcp_server_start();
}
