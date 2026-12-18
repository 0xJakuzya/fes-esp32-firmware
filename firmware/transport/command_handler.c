#include "command_handler.h"
#include <string.h>
#include "protocol_commands.h"
#include "heartbeat.h"
#include "stimulation.h"
#include "utils.h"
#include "wifi.h"

/** Проверяет команду, длину и параметры до продления heartbeat. */
static result_t command_validator(const request_t *request) {
    const uint8_t *payload = request->payload;

    switch (request->command_id) {
        case GET_INFO:
        case ALARM:
        case GET_HEARTBEAT:
        case GET_BATTERY:
            return request->payload_length == 0 ? RESULT_OK : RESULT_INVALID_LENGTH;

        case SET_WIFI_PASSWORD:
            if (request->payload_length < WIFI_PASSWORD_MIN_LENGTH ||
                request->payload_length > WIFI_PASSWORD_MAX_LENGTH) {
                return RESULT_INVALID_LENGTH;
            }
            return memchr(payload, '\0', request->payload_length) == NULL
                ? RESULT_OK : RESULT_INVALID_PARAM;

        case SET_WIFI_SSID:
            return request->payload_length > 0 && request->payload_length <= WIFI_SSID_MAX_LENGTH
                ? RESULT_OK : RESULT_INVALID_LENGTH;

        case SET_CHANNEL_PARAM:
            if (request->payload_length != 6) {
                return RESULT_INVALID_LENGTH;
            }
            break;

        case GET_CHANNEL_PARAM:
        case START_CHANNEL:
        case STOP_CHANNEL:
        case GET_IMPEDANCE:
            if (request->payload_length != 1) {
                return RESULT_INVALID_LENGTH;
            }
            break;

        case SET_HEARTBEAT:
            if (request->payload_length != HEARTBEAT_SET_PAYLOAD_SIZE) {
                return RESULT_INVALID_LENGTH;
            }
            return in_range_u32(read_u16(payload), HEARTBEAT_MIN_TIMEOUT_MS,
                                HEARTBEAT_MAX_TIMEOUT_MS)
                ? RESULT_OK : RESULT_INVALID_PARAM;

        default:
            return RESULT_UNKNOWN_CMD;
    }
    if ((request->command_id == START_CHANNEL || request->command_id == STOP_CHANNEL ||
         request->command_id == SET_CHANNEL_PARAM) && payload[0] == FES_ALL_CHANNELS) {
        return RESULT_OK;
    }
    return payload[0] < FES_CHANNEL_COUNT ? RESULT_OK : RESULT_INVALID_PARAM;
}

bool command_handler(int socket, const request_t *request) {
    if (request == NULL) {
        return false;
    }

    result_t result = command_validator(request);

    if (result != RESULT_OK) {
        return protocol_send_error(socket, request->seq_id, result);
    }

    if (!heartbeat_feed()) {
        return false;
    }

    switch (request->command_id) {
        case GET_INFO:
            return protocol_command_get_info(socket, request->seq_id);
        case SET_WIFI_PASSWORD:
            return protocol_command_set_wifi_password(socket, request->seq_id,
                                                      request->payload, request->payload_length);
        case SET_CHANNEL_PARAM:
            return protocol_command_set_channel_param(
                socket, request->seq_id, request->payload[0],
                read_u16(&request->payload[1]), request->payload[3],
                read_u16(&request->payload[4]));
        case GET_CHANNEL_PARAM:
            return protocol_command_get_channel_param(socket, request->seq_id, request->payload[0]);
        case START_CHANNEL:
            return protocol_command_start_channel(socket, request->seq_id, request->payload[0]);
        case STOP_CHANNEL:
            return protocol_command_stop_channel(socket, request->seq_id, request->payload[0]);
        case ALARM:
            return protocol_command_alarm(socket, request->seq_id);
        case GET_HEARTBEAT:
            return protocol_command_get_heartbeat(socket, request->seq_id);
        case SET_HEARTBEAT:
            return protocol_command_set_heartbeat(socket, request->seq_id, read_u16(request->payload));
        case GET_IMPEDANCE:
            return protocol_command_get_impedance(socket, request->seq_id, request->payload[0]);
        case GET_BATTERY:
            return protocol_command_get_battery(socket, request->seq_id);
        case SET_WIFI_SSID:
            return protocol_command_set_wifi_ssid(socket, request->seq_id,
                                                  request->payload, request->payload_length);
        default:
            return protocol_send_error(socket, request->seq_id, RESULT_UNKNOWN_CMD);
    }
}
