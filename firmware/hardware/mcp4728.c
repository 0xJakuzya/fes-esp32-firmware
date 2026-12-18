#include "mcp4728.h"
#include <stddef.h>
#include <string.h>
#include "i2c.h"

#define MCP4728_I2C_HZ       400000
#define MCP4728_TIMEOUT_MS   20
#define MCP4728_READ_SIZE    24

#define MCP4728_MULTI_WRITE  0x40
#define MCP4728_CONFIG_BITS  0x90  // Internal reference, gain x2, 1 mV per code.

static bool mcp4728_matches_code(const mcp4728_t *dac, const uint8_t *data,
                                uint8_t output, uint16_t code) {
    size_t reg = (size_t)output * 6;
    return ((data[reg] >> 4) & 0x03) == output &&
        (data[reg] & 0x07) == (dac->address & 0x07) &&
        data[reg + 1] == (MCP4728_CONFIG_BITS | (code >> 8)) &&
        data[reg + 2] == (uint8_t)code;
}

static bool mcp4728_verify_locked(const mcp4728_t *dac, const uint16_t *codes) {
    uint8_t data[MCP4728_READ_SIZE];

    if (i2c_master_receive(dac->device, data, sizeof(data), MCP4728_TIMEOUT_MS) != ESP_OK) {
        return false;
    }

    for (uint8_t output = 0; output < MCP4728_OUTPUT_COUNT; ++output) {
        size_t reg = (size_t)output * 6;
        size_t eeprom = reg + 3;

        if (!mcp4728_matches_code(dac, data, output, codes[output])) {
            return false;
        }

        if ((data[eeprom + 1] & 0x0F) != 0 ||
            data[eeprom + 2] != 0) {
            return false;
        }
    }

    return true;
}

bool mcp4728_zero_all(mcp4728_t *dac) {
    if (dac == NULL || dac->device == NULL) {
        return false;
    }

    uint8_t data[MCP4728_OUTPUT_COUNT * 3];

    for (uint8_t output = 0; output < MCP4728_OUTPUT_COUNT; ++output) {
        size_t pos = (size_t)output * 3;
        data[pos]     = MCP4728_MULTI_WRITE | (output << 1);
        data[pos + 1] = MCP4728_CONFIG_BITS;
        data[pos + 2] = 0;
    }

    if (!i2c_lock(MCP4728_TIMEOUT_MS)) {
        return false;
    }

    const uint16_t zero[MCP4728_OUTPUT_COUNT] = {0};
    bool ok = i2c_master_transmit(dac->device, data, sizeof(data), MCP4728_TIMEOUT_MS) == ESP_OK &&
        mcp4728_verify_locked(dac, zero);
    if (ok) {
        memset(dac->codes, 0, sizeof(dac->codes));
    }

    i2c_unlock();
    return ok;
}

bool mcp4728_init(mcp4728_t *dac, uint8_t address)
{
    if (dac == NULL || dac->device != NULL ||
        address < 0x60 || address > 0x67) {
        return false;
    }

    i2c_master_dev_handle_t device = NULL;

    if (!i2c_add_device(address, MCP4728_I2C_HZ, &device)) {
        return false;
    }

    dac->device = device;
    dac->address = address;

    if (!mcp4728_zero_all(dac)) {
        i2c_master_bus_rm_device(device);
        dac->device = NULL;
        dac->address = 0;
        return false;
    }

    return true;
}

bool mcp4728_set_code(mcp4728_t *dac, uint8_t output, uint16_t code)
{
    if (dac == NULL || dac->device == NULL || output >= MCP4728_OUTPUT_COUNT || code > MCP4728_MAX_CODE) {
        return false;
    }

    uint8_t data[3] = {
        (uint8_t)(MCP4728_MULTI_WRITE | (output << 1)),
        (uint8_t)(MCP4728_CONFIG_BITS | (code >> 8)),
        (uint8_t)code,
    };

    if (!i2c_lock(MCP4728_TIMEOUT_MS)) {
        return false;
    }

    uint16_t expected[MCP4728_OUTPUT_COUNT];
    memcpy(expected, dac->codes, sizeof(expected));
    expected[output] = code;
    bool ok = i2c_master_transmit(dac->device, data, sizeof(data), MCP4728_TIMEOUT_MS) == ESP_OK &&
        mcp4728_verify_locked(dac, expected);
    if (ok) {
        dac->codes[output] = code;
    }
    i2c_unlock();
    return ok;
}
