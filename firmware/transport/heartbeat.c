#include "heartbeat.h"
#include "stimulation.h"
#include "utils.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"

typedef struct {
    uint16_t timeout_ms;
    int64_t last_seen_ms;
    bool enabled;
    portMUX_TYPE lock;
} heartbeat_state_t;

static int64_t heartbeat_now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static heartbeat_state_t s_heartbeat = {
    .timeout_ms = HEARTBEAT_DEFAULT_TIMEOUT_MS, .last_seen_ms = 0,
    .enabled = false, .lock = portMUX_INITIALIZER_UNLOCKED,
};

void heartbeat_init(void)
{
    int64_t now = heartbeat_now_ms();
    portENTER_CRITICAL(&s_heartbeat.lock);
    s_heartbeat.timeout_ms = HEARTBEAT_DEFAULT_TIMEOUT_MS;
    s_heartbeat.last_seen_ms = now;
    s_heartbeat.enabled = true;
    portEXIT_CRITICAL(&s_heartbeat.lock);
}

void heartbeat_stop(void)
{
    portENTER_CRITICAL(&s_heartbeat.lock);
    s_heartbeat.enabled = false;
    portEXIT_CRITICAL(&s_heartbeat.lock);
}

void heartbeat_feed(void)
{
    int64_t now = heartbeat_now_ms();
    portENTER_CRITICAL(&s_heartbeat.lock);
    s_heartbeat.last_seen_ms = now;
    portEXIT_CRITICAL(&s_heartbeat.lock);
}

bool heartbeat_get_command(int socket, uint8_t seq_id, const request_t *request)
{
    if (request == NULL) return false;
    if (request->payload_length != 0) return protocol_send_error(socket, seq_id, RESULT_INVALID_LENGTH);
    return protocol_send_ack(socket, seq_id);
}

bool heartbeat_set_command(int socket, uint8_t seq_id, const request_t *request)
{
    uint16_t timeout_ms;

    if (request == NULL) return false;
    if (request->payload_length != HEARTBEAT_SET_PAYLOAD_SIZE) return protocol_send_error(socket, seq_id, RESULT_INVALID_LENGTH);
    timeout_ms = read_u16(&request->payload[0]);
    if (timeout_ms < HEARTBEAT_MIN_TIMEOUT_MS) return protocol_send_error(socket, seq_id, RESULT_INVALID_PARAM);

    portENTER_CRITICAL(&s_heartbeat.lock);
    s_heartbeat.timeout_ms = timeout_ms;
    portEXIT_CRITICAL(&s_heartbeat.lock);
    return protocol_send_ack(socket, seq_id);
}

static void heartbeat_task(void *arg)
{
    bool enabled;
    int64_t last_seen_ms;
    uint16_t timeout_ms;

    (void)arg;
    esp_task_wdt_add(NULL);
    for (;;) {
        esp_task_wdt_reset();
        vTaskDelay(pdMS_TO_TICKS(HEARTBEAT_TASK_TICK_MS));

        portENTER_CRITICAL(&s_heartbeat.lock);
        enabled = s_heartbeat.enabled;
        last_seen_ms = s_heartbeat.last_seen_ms;
        timeout_ms = s_heartbeat.timeout_ms;
        portEXIT_CRITICAL(&s_heartbeat.lock);

        if (!enabled) continue;
        if (heartbeat_now_ms() - last_seen_ms > timeout_ms) {
            stimulation_stop_all();
            heartbeat_stop();
        }
    }
}

void heartbeat_start(void)
{
    xTaskCreatePinnedToCore(heartbeat_task, "heartbeat", HEARTBEAT_TASK_STACK_SIZE, NULL,
        HEARTBEAT_TASK_PRIORITY, NULL, HEARTBEAT_TASK_CORE);
}
