#ifndef COMMANDS_H
#define COMMANDS_H

#include <stdbool.h>
#include <stdint.h>
#include "protocol.h"

// 1.0.0
#define FIRMWARE_VERSION_MAJOR  1
#define FIRMWARE_VERSION_MINOR  0
#define FIRMWARE_VERSION_PATCH  0

// 1.0
#define PROTOCOL_VERSION_MAJOR  1
#define PROTOCOL_VERSION_MINOR  0

typedef enum {
    GET_INFO            = 0x00,
    SET_WIFI_PASSWORD   = 0x01,
    SET_CHANNEL_PARAM   = 0x02,
    GET_CHANNEL_PARAM   = 0x03,
    START_CHANNEL       = 0x04,
    STOP_CHANNEL        = 0x05,
    ALARM               = 0x06,
    GET_HEARTBEAT       = 0x07,
    SET_HEARTBEAT       = 0x08,
    GET_IMPEDANCE       = 0x09,
    GET_BATTERY         = 0x0A,
    SET_IP_ADDRESS      = 0x0B,
    GET_IMPEDANCE_RAW   = 0xF0, // сырые значения имппеданса (проверка ina237)
    RUN_INA237_TEST     = 0xF1, // тестирование замера силы тока (проверка ina237)
} command_t;

typedef enum {
    NETWORK_INTERFACE_WIFI = 0,
    NETWORK_INTERFACE_ETHERNET = 1,
} network_interface_t;

bool command_handler(int socket, const request_t *request);

#endif
