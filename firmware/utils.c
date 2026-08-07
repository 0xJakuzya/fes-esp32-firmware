#include "utils.h"

uint16_t read_u16(const uint8_t *data)
{
    return (uint16_t)(data[0] | ((uint16_t)data[1] << 8));
}

void write_u16(uint8_t *data, uint16_t value)
{
    data[0] = (uint8_t)(value & 0xFF);
    data[1] = (uint8_t)(value >> 8);
}

uint16_t clamp_u16(uint16_t value, uint16_t low, uint16_t high)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

float clamp_f32(float value, float low, float high)
{
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

int16_t float_to_i16(float value)
{
    value = clamp_f32(value, -32768.0f, 32767.0f);
    return (int16_t)(value + (value >= 0.0f ? 0.5f : -0.5f));
}