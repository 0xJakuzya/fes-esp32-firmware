#include "protocol.h"
#include <errno.h>
#include <string.h>
#include "lwip/sockets.h"

static protocol_recv_result_t protocol_receive_bytes(int socket_fd, uint8_t *buffer, size_t *bytes_received, size_t bytes_to_read) {
    int received;

    while (*bytes_received < bytes_to_read) {
        received = recv(socket_fd, buffer + *bytes_received, bytes_to_read - *bytes_received, 0);

        if (received > 0) {
            *bytes_received += (size_t)received;
            continue;
        }

        if (received == 0) {
            return PROTOCOL_RECV_CLOSED;
        }

        if (errno == EINTR) {
            continue;
        }

        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return PROTOCOL_RECV_WAIT;
        }

        return PROTOCOL_RECV_ERROR;
    }
    
    return PROTOCOL_RECV_OK;
}

void protocol_rx_init(protocol_rx_state_t *state) {
    if (state == NULL) {
        return;
    }
    state->header_received = 0;
    state->payload_received = 0;
}

protocol_recv_result_t protocol_receive_frame(int socket_fd, protocol_rx_state_t *state, protocol_frame_t *frame) {
    protocol_recv_result_t read_result;

    if (state == NULL || frame == NULL) {
        return PROTOCOL_RECV_ERROR;
    }

    read_result = protocol_receive_bytes(socket_fd, state->header, &state->header_received, sizeof(state->header));
    
    if (read_result != PROTOCOL_RECV_OK) {
        return read_result;
    }

    frame->msg_type = state->header[0];
    frame->seq_id = state->header[1];
    frame->payload_length = state->header[2];
    
    if (frame->payload_length > PROTOCOL_MAX_PAYLOAD_SIZE) {
        return PROTOCOL_RECV_ERROR;
    }

    if (frame->payload_length == 0) {
        protocol_rx_init(state);
        return PROTOCOL_RECV_OK;
    }
    
    read_result = protocol_receive_bytes(socket_fd, frame->payload, &state->payload_received, frame->payload_length);
    if (read_result != PROTOCOL_RECV_OK) {
        return read_result;
    }

    protocol_rx_init(state);
    return PROTOCOL_RECV_OK;
}

static bool send_all(int socket_fd, const uint8_t *buffer, size_t bytes_to_send)
{
    size_t bytes_sent = 0;
    int sent;

    while (bytes_sent < bytes_to_send) {
        sent = send(socket_fd, buffer + bytes_sent, bytes_to_send - bytes_sent, 0);
        if (sent <= 0) {
            return false;
        }

        bytes_sent += (size_t)sent;
    }

    return true;
}

static bool send_frame(int socket_fd, msg_type_t type, uint8_t seq_id, const uint8_t *payload, uint8_t payload_length)
{
    uint8_t packet[PROTOCOL_HEADER_SIZE + PROTOCOL_MAX_PAYLOAD_SIZE];

    if (payload_length > PROTOCOL_MAX_PAYLOAD_SIZE ||
        (payload_length > 0 && payload == NULL)) {
        return false;
    }
    
    packet[0] = (uint8_t)type;
    packet[1] = seq_id;
    packet[2] = payload_length;
    
    if (payload_length > 0) {
        memcpy(packet + PROTOCOL_HEADER_SIZE, payload, payload_length);
    }
    
    return send_all(socket_fd, packet, PROTOCOL_HEADER_SIZE + payload_length);
}

bool protocol_send_response(int socket, uint8_t seq_id, protocol_response_mode_t mode, const uint8_t *payload, uint8_t payload_length)
{
    uint8_t response[2];
    
    switch (mode) {
    case PROTOCOL_RESPONSE_DATA:
        return send_frame(socket, MSG_TYPE_DATA, seq_id, payload, payload_length);

    case PROTOCOL_RESPONSE_ACK:
        if (payload != NULL || payload_length != 0) {
            return false;
        }

        response[0] = RESULT_OK;
        return send_frame(socket, MSG_TYPE_DATA, seq_id, response, 1);

    case PROTOCOL_RESPONSE_CHANNEL_ACK:
        if (payload == NULL || payload_length != 1) {
            return false;
        }

        response[0] = payload[0];
        response[1] = RESULT_OK;
        return send_frame(socket, MSG_TYPE_DATA, seq_id, response, 2);
    default:
        return false;
    }
}

bool protocol_send_error(int socket, uint8_t seq_id, result_t result)
{
    const uint8_t payload = (uint8_t)result;
    return send_frame(socket, MSG_TYPE_ERROR, seq_id, &payload, sizeof(payload));
}

result_t protocol_parse_request(const protocol_frame_t *frame, request_t *request)
{
    if (frame == NULL || request == NULL) {
        return RESULT_INVALID_LENGTH;
    }

    if (frame->msg_type != MSG_TYPE_COMMAND) {
        return RESULT_INVALID_TYPE;
    }

    if (frame->payload_length == 0) {
        return RESULT_INVALID_LENGTH;
    }
    
    request->seq_id = frame->seq_id;
    request->command_id = frame->payload[0];
    request->payload_length = frame->payload_length - 1;
    
    if (request->payload_length > 0) {
        memcpy(request->payload, frame->payload + 1, request->payload_length);
    }
    
    return RESULT_OK;
}
