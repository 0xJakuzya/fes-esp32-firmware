#include "ethernet.h"
#include "nvs.h"
#include "esp_eth.h"
#include "esp_eth_mac_esp.h"
#include "esp_eth_netif_glue.h"
#include "esp_eth_phy.h"
#include "esp_netif.h"

void ethernet_init(void) 
{
    uint8_t ip[4] = ETH_DEFAULT_IP;
    size_t ip_size = sizeof(ip);

    nvs_load_blob(ETH_IP_KEY, ip, &ip_size);

    esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_ETH();
    esp_netif_t *netif = esp_netif_new(&netif_cfg);
    if (!netif) return;

    esp_netif_ip_info_t ip_info = {
        .ip = {.addr = ESP_IP4TOADDR(ip[0], ip[1], ip[2], ip[3])},
        .gw = {.addr = ETH_GATEWAY_ADDR}, .netmask = {.addr = ETH_NETMASK_ADDR}
    };

    esp_netif_dhcpc_stop(netif);
    esp_err_t err = esp_netif_set_ip_info(netif, &ip_info);
    if (err != ESP_OK) return;

    eth_esp32_emac_config_t emac_cfg = ETH_ESP32_EMAC_DEFAULT_CONFIG();
    emac_cfg.smi_gpio.mdc_num = ETH_MDC_GPIO;
    emac_cfg.smi_gpio.mdio_num = ETH_MDIO_GPIO;

    eth_mac_config_t mac_cfg = ETH_MAC_DEFAULT_CONFIG();
    eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();

    phy_cfg.phy_addr = ETH_PHY_ADDR;
    phy_cfg.reset_gpio_num = ETH_PHY_RST_GPIO;

    esp_eth_mac_t *mac = esp_eth_mac_new_esp32(&emac_cfg, &mac_cfg);
    esp_eth_phy_t *phy = esp_eth_phy_new_lan87xx(&phy_cfg);
    if (!mac || !phy) return;

    esp_eth_config_t eth_cfg = ETH_DEFAULT_CONFIG(mac, phy);
    esp_eth_handle_t eth_handle = NULL;

    err = esp_eth_driver_install(&eth_cfg, &eth_handle);
    if (err != ESP_OK) return;

    esp_eth_netif_glue_handle_t glue = esp_eth_new_netif_glue(eth_handle);
    if (!glue) return;

    err = esp_netif_attach(netif, glue);
    if (err != ESP_OK) return;

    err = esp_eth_start(eth_handle);
    if (err != ESP_OK) return;
}

bool ethernet_set_ip_address(const uint8_t address[4]) 
{
    if (!address) return false;
    return nvs_save_blob(ETH_IP_KEY, address, 4);
}
