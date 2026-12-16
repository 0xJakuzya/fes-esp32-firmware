#include "battery.h"
#include "init.h"
#include "nvs.h"
#include "stimulation.h"
#include "tcp.h"
#include "wifi.h"
#include "esp_netif.h"
#include "esp_event.h"

void app_main(void) {   
    stimulation_init();
    (void)nvs_init();
    (void)esp_netif_init();
    (void)esp_event_loop_create_default();
    wifi_init();
    (void)hardware_init();
    (void)battery_init(ADC_CHANNEL_7);
    tcp_server_start();
}
