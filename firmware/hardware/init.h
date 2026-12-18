#ifndef FES_INIT_H
#define FES_INIT_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    HARDWARE_ERROR_NONE = 0,
    HARDWARE_ERROR_RESET,
    HARDWARE_ERROR_I2C,
    HARDWARE_ERROR_DAC_1,
    HARDWARE_ERROR_DAC_2,
    HARDWARE_ERROR_TCA,
    HARDWARE_ERROR_INA,
    HARDWARE_ERROR_SPI,
    HARDWARE_ERROR_MCP,
} hardware_error_t;

bool hardware_init(void);
bool hardware_is_ready(void);
bool hardware_check_mcp(void);
hardware_error_t hardware_set_dac_code(uint8_t channel, uint16_t code);
bool hardware_set_outputs(uint8_t changed, uint8_t next_a, uint8_t next_b,
                          const uint16_t *width_us, uint64_t *written_us);
bool hardware_read_current_ua(uint8_t channel, int32_t *current_ua);
void hardware_hold_outputs(void);
void hardware_block_outputs(hardware_error_t error);
bool hardware_prepare_outputs(void);
bool hardware_enable_outputs(void);
bool hardware_refresh_guard(void);
hardware_error_t hardware_last_error(void);

#endif
