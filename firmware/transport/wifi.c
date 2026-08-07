#include "wifi.h"
#include "nvs.h"
#include <string.h>
#include "esp_netif.h"
#include "esp_wifi.h"

void wifi_init(void)
{
    uint8_t ip[4] = WIFI_DEFAULT_IP;
    char password[WIFI_PASSWORD_MAX_LENGTH + 1] = WIFI_DEFAULT_PASSWORD;
    uint8_t saved_password[WIFI_PASSWORD_MAX_LENGTH];
    size_t ip_size = sizeof(ip);
    size_t password_length = sizeof(saved_password);

    nvs_load_blob(WIFI_IP_KEY, ip, &ip_size);

    if (nvs_load_blob(WIFI_PASSWORD_KEY, saved_password, &password_length) &&
        password_length >= WIFI_PASSWORD_MIN_LENGTH &&
        password_length <= WIFI_PASSWORD_MAX_LENGTH) {
        memcpy(password, saved_password, password_length);
        password[password_length] = '\0';
    }

    esp_netif_t *netif = esp_netif_create_default_wifi_ap();
    esp_netif_ip_info_t ip_info = {
        .ip = {.addr = ESP_IP4TOADDR(ip[0], ip[1], ip[2], ip[3])},
        .gw = {.addr = ESP_IP4TOADDR(ip[0], ip[1], ip[2], ip[3])},
        .netmask = {.addr = WIFI_NETMASK_ADDR}
    };

    esp_netif_dhcps_stop(netif);
    esp_netif_set_ip_info(netif, &ip_info);
    esp_netif_dhcps_start(netif);
    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    esp_wifi_init(&init_cfg);

    wifi_config_t config = {
        .ap = {
            .ssid = WIFI_SSID,
            .ssid_len = strlen(WIFI_SSID),
            .channel = WIFI_CHANNEL,
            .max_connection = WIFI_MAX_CONN,
            .authmode = WIFI_AUTH_WPA2_WPA3_PSK,
        },
    };

    memcpy(config.ap.password, password, strlen(password) + 1);
    esp_wifi_set_mode(WIFI_MODE_AP);
    esp_wifi_set_config(WIFI_IF_AP, &config);
    esp_wifi_start();
}

bool wifi_set_password(const uint8_t *password, size_t length)
{
    if (!password || length < WIFI_PASSWORD_MIN_LENGTH ||
        length > WIFI_PASSWORD_MAX_LENGTH || memchr(password, '\0', length) != NULL) {
        return false;
    }
    return nvs_save_blob(WIFI_PASSWORD_KEY, password, length);
}

bool wifi_set_ip_address(const uint8_t address[4])
{
    if (!address) {
        return false;
    }
    return nvs_save_blob(WIFI_IP_KEY, address, 4);
}
