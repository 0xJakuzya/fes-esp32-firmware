#include "nvs.h"
#include "nvs_flash.h"

#define NVS_NAMESPACE "config"

bool nvs_init(void)
{
    esp_err_t err = nvs_flash_init();

    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        err = nvs_flash_erase();
        if (err == ESP_OK) {
            err = nvs_flash_init();
        }
    }
    
    return err == ESP_OK;
}

bool nvs_load_blob(const char *key, void *buf, size_t *size)
{
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &nvs) != ESP_OK) {
        return false;
    }

    esp_err_t err = nvs_get_blob(nvs, key, buf, size);
    nvs_close(nvs);
    return err == ESP_OK;
}

bool nvs_save_blob(const char *key, const void *data, size_t size)
{
    nvs_handle_t nvs;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &nvs) != ESP_OK) {
        return false;
    }

    esp_err_t err = nvs_set_blob(nvs, key, data, size);
    if (err == ESP_OK) {
        err = nvs_commit(nvs);
    }

    nvs_close(nvs);
    return err == ESP_OK;
}
