#include "heartbeat.h"

#include "stimulation.h"

#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"


typedef struct {
    int64_t last_seen_ms;
    uint16_t timeout_ms;
    bool enabled;
    portMUX_TYPE lock;
} heartbeat_state_t;

static heartbeat_state_t s_heartbeat = {
    .last_seen_ms = 0,
    .timeout_ms = HEARTBEAT_DEFAULT_TIMEOUT_MS,
    .enabled = false,
    .lock = portMUX_INITIALIZER_UNLOCKED,
};

static TaskHandle_t s_heartbeat_task;

static int64_t heartbeat_now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static bool heartbeat_expire(void) {
    const int64_t now_ms = heartbeat_now_ms();
    bool expired = false;

    taskENTER_CRITICAL(&s_heartbeat.lock);

    if (s_heartbeat.enabled && now_ms - s_heartbeat.last_seen_ms >= s_heartbeat.timeout_ms) {
        s_heartbeat.enabled = false;
        expired = true;
    }

    taskEXIT_CRITICAL(&s_heartbeat.lock);

    return expired;
}

void heartbeat_init(void) {
    const int64_t now_ms = heartbeat_now_ms();

    taskENTER_CRITICAL(&s_heartbeat.lock);

    s_heartbeat.timeout_ms = HEARTBEAT_DEFAULT_TIMEOUT_MS;
    s_heartbeat.last_seen_ms = now_ms;
    s_heartbeat.enabled = true;

    taskEXIT_CRITICAL(&s_heartbeat.lock);
}

void heartbeat_stop(void) {
    taskENTER_CRITICAL(&s_heartbeat.lock);

    s_heartbeat.enabled = false;

    taskEXIT_CRITICAL(&s_heartbeat.lock);
}

bool heartbeat_is_active(void)
{
    bool active;

    taskENTER_CRITICAL(&s_heartbeat.lock);
    active = s_heartbeat.enabled;
    taskEXIT_CRITICAL(&s_heartbeat.lock);

    return active;
}

bool heartbeat_feed(void) {
    const int64_t now_ms = heartbeat_now_ms();
    bool accepted;

    taskENTER_CRITICAL(&s_heartbeat.lock);

    accepted = s_heartbeat.enabled;
    if (accepted) {
        s_heartbeat.last_seen_ms = now_ms;
    }

    taskEXIT_CRITICAL(&s_heartbeat.lock);

    return accepted;
}

void heartbeat_set_timeout(uint16_t timeout_ms) {
    taskENTER_CRITICAL(&s_heartbeat.lock);
    s_heartbeat.timeout_ms = timeout_ms;
    taskEXIT_CRITICAL(&s_heartbeat.lock);
}

static void heartbeat_task(void *arg)
{
    (void)arg;
    (void)esp_task_wdt_add(NULL);

    for (;;) {
        (void)esp_task_wdt_reset();
        vTaskDelay(pdMS_TO_TICKS(HEARTBEAT_TASK_TICK_MS));

        if (heartbeat_expire()) {
            stimulation_stop_all();
        }
    }
}

bool heartbeat_start(void)
{
    if (s_heartbeat_task != NULL) {
        return true;
    }

    const BaseType_t result = xTaskCreatePinnedToCore(heartbeat_task, "heartbeat",
            HEARTBEAT_TASK_STACK_SIZE, NULL, 
            HEARTBEAT_TASK_PRIORITY, &s_heartbeat_task, HEARTBEAT_TASK_CORE);

    if (result != pdPASS) {
        s_heartbeat_task = NULL;
        return false;
    }

    return true;
}
