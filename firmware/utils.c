#include "utils.h"

/** Читает uint16 из двух байт little-endian. */
uint16_t read_u16(const uint8_t *data) {
    return (uint16_t)(data[0] | ((uint16_t)data[1] << 8));
}

/** Записывает uint16 в два байта little-endian. */
void write_u16(uint8_t *data, uint16_t value) {
    data[0] = (uint8_t)(value & 0xFF);
    data[1] = (uint8_t)(value >> 8);
}

/** Читает uint16 из двух байт big-endian. */
uint16_t read_u16_be(const uint8_t *data) {
    return (uint16_t)(((uint16_t)data[0] << 8) | data[1]);
}

/** Записывает uint16 в два байта big-endian. */
void write_u16_be(uint8_t *data, uint16_t value) {
    data[0] = (uint8_t)(value >> 8);
    data[1] = (uint8_t)value;
}

bool in_range_u32(uint32_t value, uint32_t min, uint32_t max) {
    return value >= min && value <= max;
}
