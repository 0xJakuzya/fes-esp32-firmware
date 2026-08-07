#ifndef UTILS_H
#define UTILS_H

#include <stdint.h>

uint16_t read_u16(const uint8_t *data);
void     write_u16(uint8_t *data, uint16_t value);
uint16_t clamp_u16(uint16_t value, uint16_t low, uint16_t high);
float    clamp_f32(float value, float low, float high);
int16_t  float_to_i16(float value);

#endif
