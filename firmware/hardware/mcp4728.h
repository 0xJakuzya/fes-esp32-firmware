#ifndef MCP4728_H
#define MCP4728_H

#include <stdbool.h>
#include <stdint.h>
#include "driver/i2c_master.h"

#define MCP4728_OUTPUT_COUNT 4
#define MCP4728_MAX_CODE     4095

typedef struct {
    i2c_master_dev_handle_t device;
    uint8_t address;
    uint16_t codes[MCP4728_OUTPUT_COUNT];
} mcp4728_t;

bool mcp4728_init(mcp4728_t *dac, uint8_t address);
bool mcp4728_set_code(mcp4728_t *dac, uint8_t output, uint16_t code);
bool mcp4728_zero_all(mcp4728_t *dac);

#endif
