#ifndef ETHERNET_H
#define ETHERNET_H

#include <stdbool.h>
#include <stdint.h>

#define ETH_IP_KEY "eth_ip"
#define ETH_MDC_GPIO        23
#define ETH_MDIO_GPIO       18
#define ETH_PHY_ADDR        1
#define ETH_PHY_RST_GPIO    16
#define ETH_GATEWAY_ADDR    ESP_IP4TOADDR(0, 0, 0, 0)
#define ETH_NETMASK_ADDR    ESP_IP4TOADDR(255, 255, 255, 0)
#define ETH_DEFAULT_IP      { 192, 168, 10, 2 }

void ethernet_init(void);
bool ethernet_set_ip_address(const uint8_t address[4]);

#endif
