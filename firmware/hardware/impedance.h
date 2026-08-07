#ifndef IMPEDANCE_H
#define IMPEDANCE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint16_t mfg_id;      
    int16_t  vshunt_raw;  
    int16_t  avg_ua;       
    int16_t  min_ua;       
    int16_t  max_ua;
    uint16_t ohms;
    uint8_t  valid;
    uint8_t  total;
} impedance_raw_t;

typedef struct {
    float   total_current;   
    float   min_current;   
    float   max_current;    
    int16_t last_vshunt;  
    int     valid;         
    bool    i2c_ok;        
} sweep_t;

#define IMPEDANCE_SUPPLY_VOLTAGE    40.0f
#define IMPEDANCE_PWM_DUTY          0.025f
#define IMPEDANCE_PWM_IN1           4095  
#define IMPEDANCE_PWM_IN2           100   

#define IMPEDANCE_SETTLE_MS         100
#define IMPEDANCE_SAMPLE_COUNT      200
#define IMPEDANCE_SAMPLE_DELAY_MS   5
#define IMPEDANCE_MIN_VALID         20

#define IMPEDANCE_CURRENT_MIN_A     0.0001f
#define IMPEDANCE_CURRENT_MAX_A     0.075f
#define IMPEDANCE_OPEN_CIRCUIT_A    0.00035f

#define IMPEDANCE_MAX_OHMS          65535


bool impedance_measure(uint8_t channel, uint16_t *ohms_out);
bool impedance_read_raw(uint8_t channel, impedance_raw_t *out);

#endif
