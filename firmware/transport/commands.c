#include "commands.h"
#include "battery.h"
#include "ethernet.h"
#include "heartbeat.h"
#include "impedance.h"
#include "ina237_experiment.h"
#include "stimulation.h"
#include "utils.h"
#include "wifi.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define NETWORK_RESTART_DELAY_MS 300
#define DEVICE_INFO_PAYLOAD_SIZE  6

typedef bool (*channel_operation_t)(uint8_t channel);

// GET_INFO
static bool get_info(int socket, uint8_t seq_id)
{
    uint8_t payload[DEVICE_INFO_PAYLOAD_SIZE] = {
        PROTOCOL_VERSION_MAJOR,
        PROTOCOL_VERSION_MINOR,
        FIRMWARE_VERSION_MAJOR,
        FIRMWARE_VERSION_MINOR,
        FIRMWARE_VERSION_PATCH,
        FES_CHANNEL_COUNT,
    };
    return protocol_send_response(socket, seq_id, payload, sizeof(payload));
}
// SET_WIFI_PASSWORD
static bool set_wifi_password(int socket, uint8_t seq_id, const request_t *request)
{
    if (!wifi_set_password(request->payload, request->payload_length)) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_PARAM);
    }
    return protocol_send_ack(socket, seq_id);
}
// SET_CHANNEL_PARAM
static bool set_channel_param(int socket, uint8_t seq_id, const request_t *request)
{
    if (request->payload_length != 6) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_LENGTH);
    }

    uint8_t  channel      = request->payload[0];
    uint16_t intensity    = read_u16(&request->payload[1]);
    uint8_t  frequency_hz = request->payload[3];
    uint16_t pulse_width  = read_u16(&request->payload[4]);

    if (channel >= FES_CHANNEL_COUNT) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_PARAM);
    }

    if (!stimulation_set_param(channel, INTENSITY, intensity) ||
        !stimulation_set_param(channel, FREQUENCY, frequency_hz) ||
        !stimulation_set_param(channel, PULSE_WIDTH, pulse_width)) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_PARAM);
    }

    return protocol_send_channel_ack(socket, seq_id, channel);
}
// GET_CHANNEL_PARAM
static bool get_channel_param(int socket, uint8_t seq_id, const request_t *request)
{
    if (request->payload_length != 1) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_LENGTH);
    }

    channel_state_t state;
    uint8_t channel = request->payload[0];
    uint8_t payload[7];

    if (channel >= FES_CHANNEL_COUNT) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_PARAM);
    }

    if (!stimulation_get_channel(channel, &state)) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_PARAM);
    }

    payload[0] = channel;
    payload[1] = (uint8_t)state.status;
    write_u16(&payload[2], state.intensity);
    payload[4] = state.frequency_hz;
    write_u16(&payload[5], state.pulse_width_us);

    return protocol_send_response(socket, seq_id, payload, sizeof(payload));
}

static bool run_channel_operation(int socket, uint8_t seq_id, const request_t *request,
                                  channel_operation_t operation)
{
    if (request->payload_length != 1) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_LENGTH);
    }

    const uint8_t channel = request->payload[0];
    if (channel >= FES_CHANNEL_COUNT) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_PARAM);
    }

    if (!operation(channel)) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_PARAM);
    }

    return protocol_send_channel_ack(socket, seq_id, channel);
}

static bool alarm(int socket, uint8_t seq_id, const request_t *request)
{
    if (request->payload_length != 0) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_LENGTH);
    }

    stimulation_stop_all();
    return protocol_send_ack(socket, seq_id);
}

static bool get_impedance(int socket, uint8_t seq_id, const request_t *request)
{
    if (request->payload_length != 1) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_LENGTH);
    }

    uint8_t  channel = request->payload[0];
    uint16_t impedance;

    if (channel >= FES_CHANNEL_COUNT) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_PARAM);
    }

    if (!impedance_measure(channel, &impedance)) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_PARAM);
    }

    uint8_t payload[3];
    payload[0] = channel;
    write_u16(&payload[1], impedance);

    return protocol_send_response(socket, seq_id, payload, sizeof(payload));
}

static bool get_battery(int socket, uint8_t seq_id, const request_t *request)
{
    if (request->payload_length != 0) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_LENGTH);
    }

    battery_state_t battery;
    if (!battery_read(&battery)) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_PARAM);
    }

    uint8_t payload[4];
    write_u16(payload, battery.voltage_mv);
    payload[2] = battery.charge_percent;
    payload[3] = battery.charger_connected ? 1U : 0U;
    return protocol_send_response(socket, seq_id, payload, sizeof(payload));
}

static bool set_ip_address(int socket, uint8_t seq_id, const request_t *request)
{
    if (request->payload_length != 5) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_LENGTH);
    }

    const uint8_t interface = request->payload[0];
    const uint8_t *address = &request->payload[1];

    if (address[0] == 0 || address[0] >= 224 || address[0] == 127 ||
        address[3] == 0 || address[3] == 255) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_PARAM);
    }

    if (stimulation_is_busy()) {
        return protocol_send_error(socket, seq_id, RESULT_BUSY);
    }

    bool changed;
    if (interface == NETWORK_INTERFACE_WIFI) {
        changed = wifi_set_ip_address(address);
    } else if (interface == NETWORK_INTERFACE_ETHERNET) {
        changed = ethernet_set_ip_address(address);
    } else {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_PARAM);
    }

    if (!changed) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_PARAM);
    }
    bool ack_sent = protocol_send_ack(socket, seq_id);
    vTaskDelay(pdMS_TO_TICKS(NETWORK_RESTART_DELAY_MS));
    esp_restart();
    return ack_sent;
}

static bool get_impedance_raw(int socket, uint8_t seq_id, const request_t *request)
{
    if (request->payload_length != 1) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_LENGTH);
    }

    if (request->payload[0] >= FES_CHANNEL_COUNT) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_PARAM);
    }

    impedance_raw_t raw;

    if (!impedance_read_raw(request->payload[0], &raw)) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_PARAM);
    }

    uint8_t payload[14];
    write_u16(&payload[0],  raw.mfg_id);
    write_u16(&payload[2],  (uint16_t)raw.vshunt_raw);
    write_u16(&payload[4],  (uint16_t)raw.avg_ua);
    write_u16(&payload[6],  (uint16_t)raw.min_ua);
    write_u16(&payload[8],  (uint16_t)raw.max_ua);
    write_u16(&payload[10], raw.ohms);
    payload[12] = raw.valid;
    payload[13] = raw.total;

    return protocol_send_response(socket, seq_id, payload, sizeof(payload));
}

static bool run_ina237_test(int socket, uint8_t seq_id, const request_t *request)
{
    if (request->payload_length != 0) {
        return protocol_send_error(socket, seq_id, RESULT_INVALID_LENGTH);
    }
    if (!ina237_experiment_start()) {
        return protocol_send_error(socket, seq_id, RESULT_BUSY);
    }
    return protocol_send_ack(socket, seq_id);
}

bool command_handler(int socket, const request_t *request)
{
    switch (request->command_id) {
    case GET_INFO:          return get_info(socket, request->seq_id);
    case SET_WIFI_PASSWORD: return set_wifi_password(socket, request->seq_id, request);
    case SET_CHANNEL_PARAM: return set_channel_param(socket, request->seq_id, request);
    case GET_CHANNEL_PARAM: return get_channel_param(socket, request->seq_id, request);
    case START_CHANNEL:     return run_channel_operation(socket, request->seq_id, request,
                                                          stimulation_start_channel);
    case STOP_CHANNEL:      return run_channel_operation(socket, request->seq_id, request,
                                                          stimulation_stop_channel);
    case ALARM:             return alarm(socket, request->seq_id, request);
    case GET_HEARTBEAT:     return heartbeat_get_command(socket, request->seq_id, request);
    case SET_HEARTBEAT:     return heartbeat_set_command(socket, request->seq_id, request);
    case GET_IMPEDANCE:     return get_impedance(socket, request->seq_id, request);
    case GET_BATTERY:       return get_battery(socket, request->seq_id, request);

    case SET_IP_ADDRESS:    return set_ip_address(socket, request->seq_id, request);
    case GET_IMPEDANCE_RAW: return get_impedance_raw(socket, request->seq_id, request);
    case RUN_INA237_TEST:   return run_ina237_test(socket, request->seq_id, request);

    default:
        return protocol_send_error(socket, request->seq_id, RESULT_UNKNOWN_CMD);
    }
}
