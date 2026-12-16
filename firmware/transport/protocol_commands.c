#include "protocol_commands.h"
#include "protocol.h"
#include "battery.h"
#include "init.h"
#include "heartbeat.h"
#include "stimulation.h"
#include "utils.h"
#include "wifi.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define NETWORK_RESTART_DELAY_MS 300

bool protocol_command_set_wifi_password(int socket, uint8_t seq_id, const uint8_t *password, size_t length) {
    if (stimulation_is_busy()) {
        return protocol_send_error(socket, seq_id, RESULT_BUSY);
    }
    if (!wifi_set_password(password, length)) {
        return protocol_send_error(socket, seq_id, RESULT_OPERATION_FAILED);
    }
    return protocol_send_response(socket, seq_id, PROTOCOL_RESPONSE_ACK, NULL, 0);
}

bool protocol_command_get_info(int socket, uint8_t seq_id) {
    uint8_t payload[] = {
        PROTOCOL_VERSION_MAJOR,
        PROTOCOL_VERSION_MINOR,
        FIRMWARE_VERSION_MAJOR,
        FIRMWARE_VERSION_MINOR,
        FIRMWARE_VERSION_PATCH,
        FES_CHANNEL_COUNT,
    };
    return protocol_send_response(socket, seq_id, PROTOCOL_RESPONSE_DATA, payload, sizeof(payload));
}

bool protocol_command_set_wifi_ssid(int socket, uint8_t seq_id, const uint8_t *ssid, size_t length) {
    if (stimulation_is_busy()) {
        return protocol_send_error(socket, seq_id, RESULT_BUSY);
    }

    if (!wifi_set_ssid(ssid, length)) {
        return protocol_send_error(socket, seq_id, RESULT_OPERATION_FAILED);
    }
    if (!protocol_send_response(socket, seq_id, PROTOCOL_RESPONSE_ACK, NULL, 0)) {
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(NETWORK_RESTART_DELAY_MS));
    esp_restart();
    return false;
}

bool protocol_command_set_channel_param(int socket, uint8_t seq_id, uint8_t channel, uint16_t current_centi_ma, uint8_t frequency_hz, uint16_t phase_width_us) {
    const channel_params_t params = {
        .current_centi_ma = current_centi_ma,
        .frequency_hz = frequency_hz,
        .phase_width_us = phase_width_us,
    };
    if (!stimulation_set_channel_params(channel, &params)) {
        result_t reason = RESULT_INVALID_PARAM;
        if (hardware_last_error() != HARDWARE_ERROR_NONE) {
            reason = RESULT_FAULT;
        }
        return protocol_send_error(socket, seq_id, reason);
    }
    return protocol_send_response(socket, seq_id, PROTOCOL_RESPONSE_CHANNEL_ACK, &channel, 1);
}

bool protocol_command_get_channel_param(int socket, uint8_t seq_id, uint8_t channel) {
    channel_state_t state;
    uint8_t payload[7];

    if (!stimulation_get_channel(channel, &state)) {
        return protocol_send_error(socket, seq_id, RESULT_OPERATION_FAILED);
    }

    payload[0] = channel;
    payload[1] = (uint8_t)state.status;
    write_u16(&payload[2], state.params.current_centi_ma);
    payload[4] = state.params.frequency_hz;
    write_u16(&payload[5], state.params.phase_width_us);
    return protocol_send_response(socket, seq_id, PROTOCOL_RESPONSE_DATA, payload, sizeof(payload));
}

bool protocol_command_start_channel(int socket, uint8_t seq_id, uint8_t channel) {
    if (!stimulation_start_channel(channel)) {
        result_t reason = RESULT_NOT_READY;
        if (hardware_last_error() != HARDWARE_ERROR_NONE) {
            reason = RESULT_FAULT;
        } else {
            channel_state_t state;
            if (stimulation_get_channel(channel, &state) && state.status == CH_RUNNING) {
                reason = RESULT_BUSY;
            }
        }
        return protocol_send_error(socket, seq_id, reason);
    }
    return protocol_send_response(socket, seq_id, PROTOCOL_RESPONSE_CHANNEL_ACK, &channel, 1);
}

bool protocol_command_stop_channel(int socket, uint8_t seq_id, uint8_t channel) {
    if (!stimulation_stop_channel(channel)) {
        return protocol_send_error(socket, seq_id, RESULT_OPERATION_FAILED);
    }
    return protocol_send_response(socket, seq_id, PROTOCOL_RESPONSE_CHANNEL_ACK, &channel, 1);
}

bool protocol_command_get_heartbeat(int socket, uint8_t seq_id) {
    return protocol_send_response(socket, seq_id, PROTOCOL_RESPONSE_ACK, NULL, 0);
}

bool protocol_command_set_heartbeat(int socket, uint8_t seq_id, uint16_t timeout_ms) {
    heartbeat_set_timeout(timeout_ms);
    return protocol_send_response(socket, seq_id, PROTOCOL_RESPONSE_ACK, NULL, 0);
}

bool protocol_command_alarm(int socket, uint8_t seq_id) {
    stimulation_stop_all();
    return protocol_send_response(socket, seq_id, PROTOCOL_RESPONSE_ACK, NULL, 0);
}

bool protocol_command_get_impedance(int socket, uint8_t seq_id, uint8_t channel) {
    (void)channel;
    return protocol_send_error(socket, seq_id, RESULT_UNSUPPORTED);
}

bool protocol_command_get_battery(int socket, uint8_t seq_id) {
    if (!battery_is_ready()) {
        return protocol_send_error(socket, seq_id, RESULT_NOT_READY);
    }

    battery_state_t battery;
    if (!battery_read(&battery)) {
        return protocol_send_error(socket, seq_id, RESULT_OPERATION_FAILED);
    }

    return protocol_send_response(socket, seq_id, PROTOCOL_RESPONSE_DATA,
                                  &battery.charge_percent, 1);
}
