#ifndef UTILS_H
#define UTILS_H

#include <stdbool.h>
#include <stdint.h>

uint16_t read_u16(const uint8_t *data);
void     write_u16(uint8_t *data, uint16_t value);
uint16_t read_u16_be(const uint8_t *data);
void     write_u16_be(uint8_t *data, uint16_t value);
bool     in_range_u32(uint32_t value, uint32_t min, uint32_t max);

#endif
