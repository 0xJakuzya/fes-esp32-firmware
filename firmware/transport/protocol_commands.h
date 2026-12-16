#ifndef PROTOCOL_COMMANDS_H
#define PROTOCOL_COMMANDS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FIRMWARE_VERSION_MAJOR  1
#define FIRMWARE_VERSION_MINOR  0
#define FIRMWARE_VERSION_PATCH  0

#define PROTOCOL_VERSION_MAJOR  3
#define PROTOCOL_VERSION_MINOR  0

#define HEARTBEAT_SET_PAYLOAD_SIZE 2U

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
    SET_WIFI_SSID       = 0x0C,
} command_t;

bool protocol_command_get_info(int socket, uint8_t seq_id);
bool protocol_command_set_wifi_password(int socket, uint8_t seq_id, const uint8_t *password, size_t length);
bool protocol_command_set_wifi_ssid(int socket, uint8_t seq_id, const uint8_t *ssid, size_t length);
bool protocol_command_set_channel_param(int socket, uint8_t seq_id, uint8_t channel, uint16_t current_centi_ma, uint8_t frequency_hz, uint16_t phase_width_us);
bool protocol_command_get_channel_param(int socket, uint8_t seq_id, uint8_t channel);
bool protocol_command_start_channel(int socket, uint8_t seq_id, uint8_t channel);
bool protocol_command_stop_channel(int socket, uint8_t seq_id, uint8_t channel);
bool protocol_command_alarm(int socket, uint8_t seq_id);
bool protocol_command_get_heartbeat(int socket, uint8_t seq_id);
bool protocol_command_set_heartbeat(int socket, uint8_t seq_id, uint16_t timeout_ms);
bool protocol_command_get_impedance(int socket, uint8_t seq_id, uint8_t channel);
bool protocol_command_get_battery(int socket, uint8_t seq_id);

#endif
