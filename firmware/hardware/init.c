#include "init.h"

#include <stddef.h>
#include "driver/gpio.h"
#include "i2c.h"
#include "ina237.h"
#include "mcp23s17.h"
#include "mcp4728.h"
#include "tca9548a.h"

#define DAC_1_ADDRESS 0x60
#define DAC_2_ADDRESS 0x61
#define MCP_SPI_TIMEOUT_US 10000u

typedef struct {
    gpio_num_t stim_en;
    gpio_num_t i2c_sda;
    gpio_num_t i2c_scl;
    gpio_num_t spi_sck;
    gpio_num_t spi_mosi;
    gpio_num_t spi_miso;
    gpio_num_t spi_cs;
} hardware_gpio_t;

static const hardware_gpio_t s_board = {
    .stim_en = GPIO_NUM_2,
    .i2c_sda = GPIO_NUM_14,
    .i2c_scl = GPIO_NUM_15,
    .spi_sck = GPIO_NUM_12,
    .spi_mosi = GPIO_NUM_4,
    .spi_miso = GPIO_NUM_39,
    .spi_cs = GPIO_NUM_17,
};

static mcp4728_t s_dac_1;
static mcp4728_t s_dac_2;
static tca9548a_t s_tca;
static ina237_t s_ina;
static mcp23s17_t s_mcp;
static spi_device_handle_t s_spi;
static bool s_attempted;
static bool s_ready;
static hardware_error_t s_error = HARDWARE_ERROR_NONE;

static bool hardware_fail(hardware_error_t error)
{
    hardware_block_outputs(error);
    return false;
}

bool hardware_init(void)
{
    if (s_attempted) {
        return false;
    }
    s_attempted = true;

    if (!mcp23s17_guard_init(s_board.stim_en, MCP_SPI_TIMEOUT_US)) {
        return hardware_fail(HARDWARE_ERROR_RESET);
    }
    if (!i2c_init(s_board.i2c_sda, s_board.i2c_scl)) {
        return hardware_fail(HARDWARE_ERROR_I2C);
    }
    if (!mcp4728_init(&s_dac_1, DAC_1_ADDRESS)) {
        return hardware_fail(HARDWARE_ERROR_DAC_1);
    }
    if (!mcp4728_init(&s_dac_2, DAC_2_ADDRESS)) {
        return hardware_fail(HARDWARE_ERROR_DAC_2);
    }
    if (!tca9548a_init(&s_tca)) {
        return hardware_fail(HARDWARE_ERROR_TCA);
    }
    if (!ina237_init(&s_ina, &s_tca)) {
        return hardware_fail(HARDWARE_ERROR_INA);
    }
    if (!mcp23s17_spi_open(
            s_board.spi_sck, s_board.spi_mosi, s_board.spi_miso,
            s_board.spi_cs, &s_spi)) {
        return hardware_fail(HARDWARE_ERROR_SPI);
    }

    if (!mcp23s17_reset_release() || !mcp23s17_init(&s_mcp, s_spi) ||
        !mcp23s17_check(&s_mcp)) {
        return hardware_fail(HARDWARE_ERROR_MCP);
    }

    s_error = HARDWARE_ERROR_NONE;
    s_ready = true;
    return true;
}

bool hardware_is_ready(void)
{
    return s_ready && s_error == HARDWARE_ERROR_NONE &&
        s_mcp.ready && s_ina.ready && !mcp23s17_faulted();
}

bool hardware_check_mcp(void)
{
    if (!hardware_is_ready()) {
        return false;
    }

    if (!mcp23s17_check(&s_mcp)) {
        return hardware_fail(HARDWARE_ERROR_MCP);
    }
    return true;
}

hardware_error_t hardware_set_dac_code(uint8_t channel, uint16_t code)
{
    const bool first_dac = channel < MCP4728_OUTPUT_COUNT;
    const mcp4728_t *dac = first_dac ? &s_dac_1 : &s_dac_2;
    uint8_t output = (uint8_t)(channel % MCP4728_OUTPUT_COUNT);

    if (channel >= 2 * MCP4728_OUTPUT_COUNT || !mcp4728_set_code(dac, output, code)) {
        return first_dac ? HARDWARE_ERROR_DAC_1 : HARDWARE_ERROR_DAC_2;
    }
    return HARDWARE_ERROR_NONE;
}

bool hardware_set_outputs(uint8_t changed, uint8_t push, uint8_t pull)
{
    if (!hardware_is_ready()) {
        return false;
    }

    if (!mcp23s17_set_outputs(&s_mcp, changed, push, pull)) {
        return hardware_fail(HARDWARE_ERROR_MCP);
    }

    return hardware_is_ready();
}

bool hardware_read_current_ua(uint8_t channel, int32_t *current_ua)
{
    if (channel >= INA237_CHANNEL_COUNT || current_ua == NULL ||
        !hardware_is_ready()) {
        return false;
    }

    int32_t sample;
    if (!ina237_read_current_ua(&s_ina, channel, &sample)) {
        return hardware_fail(HARDWARE_ERROR_INA);
    }

    *current_ua = sample;
    return true;
}

void hardware_block_outputs(hardware_error_t error)
{
    mcp23s17_reset_hold(&s_mcp);
    s_ready = false;
    if (s_error == HARDWARE_ERROR_NONE) {
        s_error = error;
    }

    if (s_dac_1.device != NULL && !mcp4728_zero_all(&s_dac_1) &&
        s_error == HARDWARE_ERROR_NONE) {
        s_error = HARDWARE_ERROR_DAC_1;
    }
    if (s_dac_2.device != NULL && !mcp4728_zero_all(&s_dac_2) &&
        s_error == HARDWARE_ERROR_NONE) {
        s_error = HARDWARE_ERROR_DAC_2;
    }
}

bool hardware_rearm_outputs(void)
{
    if (!s_attempted || s_ready || s_error != HARDWARE_ERROR_NONE ||
        mcp23s17_faulted() || s_spi == NULL ||
        s_dac_1.device == NULL || s_dac_2.device == NULL ||
        s_tca.device == NULL || !s_ina.ready) {
        return false;
    }

    if (!mcp4728_zero_all(&s_dac_1)) {
        return hardware_fail(HARDWARE_ERROR_DAC_1);
    }
    if (!mcp4728_zero_all(&s_dac_2)) {
        return hardware_fail(HARDWARE_ERROR_DAC_2);
    }

    if (!mcp23s17_reset_release() || !mcp23s17_init(&s_mcp, s_spi) ||
        !mcp23s17_check(&s_mcp)) {
        return hardware_fail(HARDWARE_ERROR_MCP);
    }

    s_ready = true;
    return hardware_is_ready();
}

hardware_error_t hardware_last_error(void)
{
    if (mcp23s17_faulted()) {
        return HARDWARE_ERROR_MCP;
    }
    return s_error;
}
