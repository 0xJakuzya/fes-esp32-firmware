#include "protocol.h"
#include <errno.h>
#include <string.h>
#include "lwip/sockets.h"

static protocol_recv_result_t recv_all(int socket_fd, uint8_t *buffer, size_t bytes_to_read)
{
    size_t bytes_received = 0;
    int received;

    while (bytes_received < bytes_to_read) {
        received = recv(socket_fd, buffer + bytes_received, bytes_to_read - bytes_received, 0);
        if (received > 0) { bytes_received += (size_t)received; continue; }
        if (received == 0) return PROTOCOL_RECV_CLOSED;
        if ((errno == EAGAIN || errno == EWOULDBLOCK) && bytes_received == 0) return PROTOCOL_RECV_WAIT;
        return PROTOCOL_RECV_ERROR;
    }
    return PROTOCOL_RECV_OK;
}

// передает весь буфер в tcp-сокет.
static bool send_all(int socket_fd, const uint8_t *buffer, size_t bytes_to_send)
{
    size_t bytes_sent = 0;
    int sent;

    while (bytes_sent < bytes_to_send) {
        sent = send(socket_fd, buffer + bytes_sent, bytes_to_send - bytes_sent, 0);
        if (sent <= 0) return false;
        bytes_sent += (size_t)sent;
    }
    return true;
}

// формирует и отправляет единый кадр протокола.
static bool send_frame(int socket_fd, msg_type_t type, uint8_t seq_id, const uint8_t *payload, uint8_t payload_length)
{
    uint8_t packet[PROTOCOL_HEADER_SIZE + PROTOCOL_MAX_PAYLOAD_SIZE];

    if (payload_length > PROTOCOL_MAX_PAYLOAD_SIZE || (payload_length > 0 && payload == NULL)) return false;
    packet[0] = (uint8_t)type;
    packet[1] = seq_id;
    packet[2] = payload_length;
    if (payload_length > 0) memcpy(packet + PROTOCOL_HEADER_SIZE, payload, payload_length);
    return send_all(socket_fd, packet, PROTOCOL_HEADER_SIZE + payload_length);
}

// отправляет данные для команд чтения.
bool protocol_send_response(int socket, uint8_t seq_id, const uint8_t *payload, uint8_t payload_length)
{
    return send_frame(socket, MSG_TYPE_DATA, seq_id, payload, payload_length);
}

// подтверждает успешное выполнение команды изменения.
bool protocol_send_ack(int socket, uint8_t seq_id)
{
    const uint8_t payload = RESULT_OK;
    return send_frame(socket, MSG_TYPE_DATA, seq_id, &payload, sizeof(payload));
}

// отправляет код ошибки команды.
// подтверждает успешное выполнение команды канала.
bool protocol_send_channel_ack(int socket, uint8_t seq_id, uint8_t channel)
{
    const uint8_t payload[] = {channel, RESULT_OK};
    return protocol_send_response(socket, seq_id, payload, sizeof(payload));
}

bool protocol_send_error(int socket, uint8_t seq_id, result_t result)
{
    const uint8_t payload = (uint8_t)result;
    return send_frame(socket, MSG_TYPE_ERROR, seq_id, &payload, sizeof(payload));
}

protocol_recv_result_t protocol_receive_frame(int socket_fd, protocol_frame_t *frame)
{
    uint8_t header[PROTOCOL_HEADER_SIZE];
    protocol_recv_result_t read_result;

    if (frame == NULL) return PROTOCOL_RECV_ERROR;
    read_result = recv_all(socket_fd, header, sizeof(header));
    if (read_result != PROTOCOL_RECV_OK) return read_result;
    frame->msg_type = header[0];
    frame->seq_id = header[1];
    frame->payload_length = header[2];
    if (frame->payload_length > PROTOCOL_MAX_PAYLOAD_SIZE) return PROTOCOL_RECV_ERROR;
    if (frame->payload_length == 0) return PROTOCOL_RECV_OK;
    return recv_all(socket_fd, frame->payload, frame->payload_length);
}

bool protocol_parse_request(const protocol_frame_t *frame, request_t *request)
{
    if (frame == NULL || request == NULL) return false;
    if (frame->msg_type != MSG_TYPE_COMMAND || frame->payload_length == 0) return false;
    request->seq_id = frame->seq_id;
    request->command_id = frame->payload[0];
    request->payload_length = frame->payload_length - 1;
    if (request->payload_length > 0) memcpy(request->payload, frame->payload + 1, request->payload_length);
    return true;
}
