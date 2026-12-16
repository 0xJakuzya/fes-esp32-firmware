#include "i2c.h"
#include "utils.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static i2c_master_bus_handle_t s_bus;
static SemaphoreHandle_t s_mutex;

bool i2c_init(gpio_num_t sda, gpio_num_t scl)
{
    if (s_bus != NULL || sda == scl) {
        return false;
    }

    SemaphoreHandle_t mutex = xSemaphoreCreateMutex();

    if (mutex == NULL) {
        return false;
    }

    i2c_master_bus_config_t config = {
        .i2c_port = -1,
        .sda_io_num = sda,
        .scl_io_num = scl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };

    i2c_master_bus_handle_t bus = NULL;

    if (i2c_new_master_bus(&config, &bus) != ESP_OK) {
        vSemaphoreDelete(mutex);
        return false;
    }

    s_mutex = mutex;
    s_bus = bus;
    return true;
}

bool i2c_add_device(uint8_t address, uint32_t frequency_hz, i2c_master_dev_handle_t *out_device)
{
    if (out_device == NULL) {
        return false;
    }

    *out_device = NULL;

    if (s_bus == NULL || !in_range_u32(address, 0x08u, 0x77u) ||
        !in_range_u32(frequency_hz, 1u, 400000u)) {
        return false;
    }

    i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = address,
        .scl_speed_hz = frequency_hz,
    };

    return i2c_master_bus_add_device(s_bus, &config, out_device) == ESP_OK;
}

bool i2c_lock(uint32_t timeout_ms)
{
    if (s_mutex == NULL) {
        return false;
    }

    TickType_t ticks = pdMS_TO_TICKS(timeout_ms);

    if (timeout_ms != 0 && ticks == 0) {
        ticks = 1;
    }

    return xSemaphoreTake(s_mutex, ticks) == pdTRUE;
}

void i2c_unlock(void)
{
    xSemaphoreGive(s_mutex);
}

