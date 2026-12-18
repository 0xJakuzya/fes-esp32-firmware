#include "stimulation.h"
#include "core.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <atomic>

extern "C" {
#include "init.h"
}

namespace {
using namespace fes;
static_assert(N == FES_CHANNEL_COUNT);

constexpr uint32_t PREP_LEAD_US = 20;
constexpr uint32_t HOUSEKEEP_SLACK_US = 150;
constexpr uint32_t DAC_TIMEOUT_US = 100000;

enum class Operation { Set, Start, Stop, Get, Busy, Limits, Abort };
struct Request {
    Operation op;
    uint8_t channel = 0;
    channel_state_t state{};
    const uint16_t *limits = nullptr;
    bool result = false;
};

Core core;
uint16_t limits[N];
bool limits_set;
uint8_t configured;
bool running;
uint64_t base_us;
TaskHandle_t executor;
TaskHandle_t worker;
SemaphoreHandle_t control;
SemaphoreHandle_t completed;
std::atomic<Request *> pending;
std::atomic<unsigned> aborts;

enum class JobState { Idle, Queued, Done, Failed };
std::atomic<JobState> job_state;
DacJob job;
hardware_error_t job_error;
uint64_t queued_us;

uint64_t now() { return static_cast<uint64_t>(esp_timer_get_time()); }

uint8_t mask_of(uint8_t channel) {
    if (channel == FES_ALL_CHANNELS) {
        return UINT8_MAX;
    }
    return channel < N ? (1u << channel) : 0;
}

bool submit(Request &request) {
    if (!executor) {
        return false;
    }
    xSemaphoreTake(control, portMAX_DELAY);
    pending.store(&request);
    xTaskNotifyGive(executor);
    xSemaphoreTake(completed, portMAX_DELAY);
    xSemaphoreGive(control);
    return request.result;
}

void reply(Request &request, bool result) {
    request.result = result;
    pending.store(nullptr);
    xSemaphoreGive(completed);
}

void dac_worker(void *) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (job_state.load() != JobState::Queued) {
            continue;
        }
        job_error = hardware_set_dac_code(job.ch, dacCode(job.cma));
        job_state.store(job_error == HARDWARE_ERROR_NONE ? JobState::Done : JobState::Failed);
        xTaskNotifyGive(executor);
    }
}

hardware_error_t service_dac(uint64_t time) {
    switch (job_state.load()) {
    case JobState::Failed:
        return job_error;
    case JobState::Queued:
        if (time - queued_us > DAC_TIMEOUT_US) {
            return job.ch < 4 ? HARDWARE_ERROR_DAC_1 : HARDWARE_ERROR_DAC_2;
        }
        return HARDWARE_ERROR_NONE;
    case JobState::Done:
        if (!core.dacDone(job)) {
            return HARDWARE_ERROR_MCP;
        }
        job_state.store(JobState::Idle);
        break;
    case JobState::Idle:
        break;
    }
    if (core.takeDac(job)) {
        queued_us = time;
        job_state.store(JobState::Queued);
        xTaskNotifyGive(worker);
    }
    return HARDWARE_ERROR_NONE;
}

void finish(hardware_error_t error) {
    hardware_hold_outputs();
    // RESET уже активен. Дожидаемся последней записи перед обнулением обоих ЦАП.
    while (job_state.load() == JobState::Queued) {
        ulTaskNotifyTake(pdTRUE, 1);
    }
    if (job_state.load() == JobState::Failed && error == HARDWARE_ERROR_NONE) {
        error = job_error;
    }
    job_state.store(JobState::Idle);
    hardware_block_outputs(error);
    core.clearWanted();
    core.resetRuntime();
    running = false;
}

bool begin() {
    core.resetRuntime();
    if (!hardware_prepare_outputs()) {
        core.clearWanted();
        return false;
    }
    for (unsigned i = 0; i < N; ++i) {
        auto &channel = core.c[i];
        if (!channel.want || !channel.req.cma) {
            continue;
        }
        if (aborts.load()) {
            finish(HARDWARE_ERROR_NONE);
            return false;
        }
        auto error = hardware_set_dac_code(i, dacCode(channel.req.cma));
        if (error != HARDWARE_ERROR_NONE) {
            finish(error);
            return false;
        }
        channel.verified = channel.req.cma;
    }
    if (aborts.load() || !hardware_enable_outputs()) {
        finish(HARDWARE_ERROR_NONE);
        return false;
    }
    base_us = now() + 2000;
    running = true;
    return true;
}

bool handle(Request &request) {
    const uint8_t mask = mask_of(request.channel);
    switch (request.op) {
    case Operation::Abort:
        if (running) {
            finish(HARDWARE_ERROR_NONE);
        }
        return true;
    case Operation::Busy:
        return running;
    case Operation::Get: {
        if (request.channel >= N) {
            return false;
        }
        const auto &channel = core.c[request.channel];
        request.state.params = {channel.req.cma, uint8_t(channel.req.hz), channel.req.width};
        request.state.status = channel.want || channel.phase ? CH_RUNNING
                               : (configured & mask)         ? CH_READY
                                                             : CH_DISABLED;
        return true;
    }
    case Operation::Limits:
        if (limits_set || running || !request.limits) {
            return false;
        }
        for (unsigned i = 0; i < N; ++i) {
            if (core.c[i].req.cma || request.limits[i] > FES_SPEC_MAX_CURRENT_CENTI_MA) {
                return false;
            }
        }
        for (unsigned i = 0; i < N; ++i) {
            limits[i] = request.limits[i];
        }
        limits_set = true;
        return true;
    case Operation::Set: {
        const auto &p = request.state.params;
        for (unsigned i = 0; i < N; ++i) {
            if ((mask & (1u << i)) && p.current_centi_ma > limits[i]) {
                return false;
            }
        }
        if (!core.set(mask, {p.current_centi_ma, p.frequency_hz, p.phase_width_us})) {
            return false;
        }
        configured |= mask;
        return true;
    }
    case Operation::Start:
        if (aborts.load() || !core.enable(mask, true)) {
            return false;
        }
        configured |= mask;
        return running || begin();
    case Operation::Stop:
        return core.enable(mask, false);
    }
    return false;
}

bool dispatch(Tick tick, uint64_t due) {
    Batch batch;
    if (!core.collect(tick, batch)) {
        return false;
    }
    uint8_t changed = 0;
    uint16_t width[N] = {};
    for (unsigned i = 0; i < batch.n; ++i) {
        const auto &edge = batch.e[i];
        const uint8_t bit = 1u << edge.ch;
        changed |= bit;
        width[edge.ch] = widthTicks(core.c[edge.ch].applied) * SLOT_US;
    }
    while (now() < due) {
        if (aborts.load() || job_state.load() == JobState::Failed) {
            return false;
        }
    }
    if (aborts.load() || job_state.load() == JobState::Failed) {
        return false;
    }
    uint64_t written;
    if (!hardware_set_outputs(changed, batch.a, batch.b, width, &written)) {
        return false;
    }

    const Tick nearest = (written - base_us + SLOT_US / 2) / SLOT_US;
    const Tick ceil_tick = (written - base_us + SLOT_US - 1) / SLOT_US;
    for (unsigned i = 0; i < batch.n; ++i) {
        const auto &edge = batch.e[i];
        auto &channel = core.c[edge.ch];
        if (edge.phase == 3) {
            continue;
        }
        const Tick target = edge.phase == 1 ? ceil_tick + GAP_TICKS : nearest + widthTicks(channel.applied);
        if (target > channel.due) {
            channel.due = target;
        }
    }
    return true;
}

bool drained() {
    if (core.pending || !core.allOff() || !core.drained()) {
        return false;
    }
    for (const auto &channel : core.c) {
        if (channel.want || channel.verified) {
            return false;
        }
    }
    return true;
}

void phase_task(void *) {
    uint64_t next_house = 0;
    for (;;) {
        if (!running) {
            Request *request = pending.load();
            if (!request) {
                ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
                continue;
            }
            reply(*request, handle(*request));
            next_house = 0;
            continue;
        }
        if (aborts.load() || job_state.load() == JobState::Failed || !hardware_is_ready()) {
            finish(HARDWARE_ERROR_NONE);
            continue;
        }
        const uint64_t time = now();
        if (time < base_us) {
            continue;
        }
        const Tick next = core.earliest();
        const uint64_t due = next == NEVER ? NEVER : base_us + next * SLOT_US;
        if (due <= time + PREP_LEAD_US) {
            if (!dispatch(next, due)) {
                finish(aborts.load() || job_state.load() == JobState::Failed ? HARDWARE_ERROR_NONE
                                                                             : HARDWARE_ERROR_MCP);
            }
            next_house = 0;
            continue;
        }
        if (due > time + HOUSEKEEP_SLACK_US && time >= next_house) {
            next_house = time + SLOT_US;
            auto error = service_dac(time);
            if (error != HARDWARE_ERROR_NONE) {
                finish(error);
                continue;
            }
            if (auto *request = pending.load()) {
                reply(*request, handle(*request));
            }
            if (!running) {
                continue;
            }
            core.service((now() - base_us) / SLOT_US);
            if (drained()) {
                finish(HARDWARE_ERROR_NONE);
                continue;
            }
            if (!hardware_refresh_guard()) {
                finish(HARDWARE_ERROR_MCP);
                continue;
            }
        }
        const Tick upcoming = core.earliest();
        if (upcoming == NEVER || base_us + upcoming * SLOT_US > now() + 4000) {
            ulTaskNotifyTake(pdTRUE, 1);
        }
    }
}
} // namespace

void stimulation_init(void) {
    if (executor) {
        return;
    }
    for (auto &limit : limits) {
        limit = FES_SPEC_MAX_CURRENT_CENTI_MA;
    }
    control = xSemaphoreCreateMutex();
    completed = xSemaphoreCreateBinary();
    if (!control || !completed) {
        return;
    }
    if (xTaskCreatePinnedToCore(dac_worker, "stim_dac", 4096, nullptr, 2, &worker, 0) != pdPASS) {
        return;
    }
    if (xTaskCreatePinnedToCore(phase_task, "stim_phases", 6144, nullptr, 10, &executor, 1) != pdPASS) {
        vTaskDelete(worker);
        worker = nullptr;
    }
}

bool stimulation_set_channel_params(uint8_t channel, const channel_params_t *params) {
    if (!params) {
        return false;
    }
    Request request{Operation::Set, channel};
    request.state.params = *params;
    return submit(request);
}

bool stimulation_set_current_limits(const uint16_t *values) {
    Request request{Operation::Limits};
    request.limits = values;
    return submit(request);
}

bool stimulation_get_channel(uint8_t channel, channel_state_t *out) {
    Request request{Operation::Get, channel};
    if (!out || !submit(request)) {
        return false;
    }
    *out = request.state;
    return true;
}

bool stimulation_is_busy(void) {
    Request request{Operation::Busy};
    return submit(request);
}

bool stimulation_start_channel(uint8_t channel) {
    Request request{Operation::Start, channel};
    return submit(request);
}

bool stimulation_stop_channel(uint8_t channel) {
    Request request{Operation::Stop, channel};
    return submit(request);
}

void stimulation_stop_all(void) {
    aborts.fetch_add(1);
    Request request{Operation::Abort};
    submit(request);
    aborts.fetch_sub(1);
}
