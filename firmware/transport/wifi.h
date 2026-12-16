#ifndef WIFI_H
#define WIFI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WIFI_DEFAULT_IP { 192, 168, 20, 2 }
#define WIFI_NETMASK_ADDR    ESP_IP4TOADDR(255, 255, 255, 0)

#define WIFI_DEFAULT_PASSWORD    "1234567890"
#define WIFI_DEFAULT_SSID        "FES"

#define WIFI_IP_KEY              "wifi_ip"
#define WIFI_PASSWORD_KEY        "wifi_password"
#define WIFI_SSID_KEY            "wifi_ssid"

#define WIFI_CHANNEL             1
#define WIFI_MAX_CONN            1
#define WIFI_PASSWORD_MIN_LENGTH 8
#define WIFI_PASSWORD_MAX_LENGTH 63
#define WIFI_SSID_MAX_LENGTH     32

void wifi_init(void);
bool wifi_set_password(const uint8_t *password, size_t length);
bool wifi_set_ssid(const uint8_t *ssid, size_t length);
bool wifi_set_ip_address(const uint8_t address[4]);

#endif
