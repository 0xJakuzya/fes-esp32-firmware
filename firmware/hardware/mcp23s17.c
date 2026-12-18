#include "mcp23s17.h"
#include <stddef.h>
#include "driver/gptimer.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

#define MCP23S17_OPCODE_WRITE  0x40
#define MCP23S17_OPCODE_READ   0x41

#define MCP23S17_IODIRA        0x00
#define MCP23S17_DEFVALA       0x06
#define MCP23S17_IOCON         0x0A
#define MCP23S17_GPIOA         0x12
#define MCP23S17_OLATA         0x14

enum { MCP_RESET_DELAY_US = 30, MCP_GUARD_TICK_US = 50, MCP_OFF_CONFIRM_MARGIN_US = 150 };

static spi_device_handle_t s_spi;
static gptimer_handle_t s_guard_timer;
static gpio_num_t s_reset_gpio = GPIO_NUM_NC;
static uint32_t s_progress_timeout_us;
static uint64_t s_progress_deadline_us;
static uint64_t s_off_deadlines_us[MCP23S17_CHANNEL_COUNT];
static uint64_t s_next_off_deadline_us;
static bool s_reset_released;
static bool s_fault;
static bool s_testing;
static bool s_timer_started;
static portMUX_TYPE s_guard_lock = portMUX_INITIALIZER_UNLOCKED;

static void IRAM_ATTR mcp23s17_fault_locked(void) {
    s_fault = true;
    s_reset_released = false;
    s_progress_deadline_us = 0;
    s_next_off_deadline_us = 0;
    if (s_reset_gpio != GPIO_NUM_NC) {
        gpio_set_level(s_reset_gpio, 0);
    }
}

static void mcp23s17_fault(void) {
    portENTER_CRITICAL(&s_guard_lock);
    mcp23s17_fault_locked();
    portEXIT_CRITICAL(&s_guard_lock);
}

static bool IRAM_ATTR mcp23s17_guard_expired_locked(uint64_t now) {
    return (s_progress_deadline_us != 0 && now >= s_progress_deadline_us) ||
        (s_next_off_deadline_us != 0 && now >= s_next_off_deadline_us);
}

static void mcp23s17_update_off_deadline_locked(void) {
    s_next_off_deadline_us = 0;
    for (uint8_t channel = 0; channel < MCP23S17_CHANNEL_COUNT; ++channel) {
        const uint64_t deadline = s_off_deadlines_us[channel];
        if (deadline != 0 && (s_next_off_deadline_us == 0 || deadline < s_next_off_deadline_us)) {
            s_next_off_deadline_us = deadline;
        }
    }
}

static bool IRAM_ATTR mcp23s17_guard_alarm(gptimer_handle_t timer, const gptimer_alarm_event_data_t *event, void *context) {
    (void)timer;
    (void)event;
    (void)context;

    portENTER_CRITICAL_ISR(&s_guard_lock);
    if ((s_reset_released || s_testing) && (s_progress_deadline_us != 0 || s_next_off_deadline_us != 0) &&
        mcp23s17_guard_expired_locked((uint64_t)esp_timer_get_time())) {
        mcp23s17_fault_locked();
    }
    portEXIT_CRITICAL_ISR(&s_guard_lock);
    return false;
}

bool mcp23s17_guard_init(gpio_num_t reset_gpio, uint32_t timeout_us) {
    if (s_guard_timer != NULL || !GPIO_IS_VALID_OUTPUT_GPIO(reset_gpio) || timeout_us < 10 || timeout_us > 1000000) {
        return false;
    }

    if (gpio_set_level(reset_gpio, 0) != ESP_OK) {
        return false;
    }

    gpio_config_t gpio_config_value = {
        .pin_bit_mask = 1ULL << reset_gpio,
        .mode = GPIO_MODE_INPUT_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };

    if (gpio_config(&gpio_config_value) != ESP_OK) {
        return false;
    }

    s_reset_gpio = reset_gpio;
    gptimer_config_t timer_config = {
        .clk_src = GPTIMER_CLK_SRC_DEFAULT,
        .direction = GPTIMER_COUNT_UP,
        .resolution_hz = 1000000,
    };
    gptimer_handle_t timer = NULL;

    if (gptimer_new_timer(&timer_config, &timer) != ESP_OK) {
        return false;
    }

    gptimer_event_callbacks_t callbacks = {
        .on_alarm = mcp23s17_guard_alarm,
    };

    if (gptimer_register_event_callbacks(timer, &callbacks, NULL) != ESP_OK ||
        gptimer_enable(timer) != ESP_OK) {
        gptimer_del_timer(timer);
        return false;
    }

    const gptimer_alarm_config_t alarm = {
        .alarm_count = MCP_GUARD_TICK_US,
        .flags.auto_reload_on_alarm = true,
    };
    if (gptimer_set_alarm_action(timer, &alarm) != ESP_OK || gptimer_start(timer) != ESP_OK) {
        gptimer_disable(timer);
        gptimer_del_timer(timer);
        return false;
    }

    portENTER_CRITICAL(&s_guard_lock);
    s_testing = true;
    s_progress_deadline_us = (uint64_t)esp_timer_get_time() + 100;
    portEXIT_CRITICAL(&s_guard_lock);
    esp_rom_delay_us(500);
    portENTER_CRITICAL(&s_guard_lock);
    bool passed = s_fault && gpio_get_level(reset_gpio) == 0;
    s_testing = false;
    s_fault = !passed;
    s_progress_deadline_us = 0;
    portEXIT_CRITICAL(&s_guard_lock);
    if (gptimer_stop(timer) != ESP_OK || !passed) {
        gptimer_disable(timer);
        gptimer_del_timer(timer);
        return false;
    }
    s_progress_timeout_us = timeout_us;
    s_guard_timer = timer;
    return true;
}

bool mcp23s17_reset_release(void) {
    esp_rom_delay_us(MCP_RESET_DELAY_US);
    if (!s_guard_timer || s_timer_started ||
        gptimer_set_raw_count(s_guard_timer, 0) != ESP_OK ||
        gptimer_start(s_guard_timer) != ESP_OK) {
        mcp23s17_fault();
        return false;
    }
    s_timer_started = true;
    portENTER_CRITICAL(&s_guard_lock);
    bool allowed = s_guard_timer != NULL && s_spi != NULL && !s_fault && !s_reset_released;

    if (allowed) {
        allowed = gpio_set_level(s_reset_gpio, 1) == ESP_OK;
        s_reset_released = allowed;
        s_progress_deadline_us = (uint64_t)esp_timer_get_time() + s_progress_timeout_us;
    }

    portEXIT_CRITICAL(&s_guard_lock);

    if (!allowed) {
        mcp23s17_fault();
        return false;
    }

    esp_rom_delay_us(MCP_RESET_DELAY_US);
    return mcp23s17_refresh_guard();
}

void mcp23s17_reset_hold(mcp23s17_t *chip)
{
    portENTER_CRITICAL(&s_guard_lock);
    s_reset_released = false;
    s_progress_deadline_us = 0;
    s_next_off_deadline_us = 0;
    for (uint8_t channel = 0; channel < MCP23S17_CHANNEL_COUNT; ++channel) {
        s_off_deadlines_us[channel] = 0;
    }

    if (s_reset_gpio != GPIO_NUM_NC) {
        gpio_set_level(s_reset_gpio, 0);
    }

    portEXIT_CRITICAL(&s_guard_lock);

    if (s_timer_started) {
        if (gptimer_stop(s_guard_timer) != ESP_OK) {
            mcp23s17_fault();
        } else {
            s_timer_started = false;
        }
    }
    mcp23s17_invalidate(chip);
}

bool mcp23s17_faulted(void)
{
    portENTER_CRITICAL(&s_guard_lock);
    bool faulted = s_fault;
    portEXIT_CRITICAL(&s_guard_lock);
    return faulted;
}

static bool mcp23s17_operational(void)
{
    portENTER_CRITICAL(&s_guard_lock);
    bool operational = s_reset_released && !s_fault && gpio_get_level(s_reset_gpio);
    portEXIT_CRITICAL(&s_guard_lock);
    return operational;
}

static bool mcp23s17_fail(mcp23s17_t *chip)
{
    mcp23s17_fault();
    mcp23s17_invalidate(chip);
    return false;
}

bool mcp23s17_refresh_guard(void)
{
    portENTER_CRITICAL(&s_guard_lock);
    const uint64_t now = (uint64_t)esp_timer_get_time();
    bool ok = s_reset_released && !s_fault && gpio_get_level(s_reset_gpio) &&
        !mcp23s17_guard_expired_locked(now);
    if (ok) {
        s_progress_deadline_us = now + s_progress_timeout_us;
    } else {
        mcp23s17_fault_locked();
    }
    portEXIT_CRITICAL(&s_guard_lock);
    return ok;
}

static bool mcp23s17_transmit(spi_device_handle_t spi, spi_transaction_t *transaction)
{
    return mcp23s17_operational() &&
        spi_device_polling_transmit(spi, transaction) == ESP_OK &&
        mcp23s17_operational();
}

bool mcp23s17_spi_open(
    gpio_num_t sck, gpio_num_t mosi, gpio_num_t miso, gpio_num_t cs,
    spi_device_handle_t *out_spi
)
{
    if (out_spi == NULL) {
        return false;
    }

    *out_spi = NULL;

    if (s_guard_timer == NULL || s_spi != NULL || mcp23s17_faulted() ||
        !GPIO_IS_VALID_OUTPUT_GPIO(sck) ||
        !GPIO_IS_VALID_OUTPUT_GPIO(mosi) ||
        !GPIO_IS_VALID_GPIO(miso) ||
        !GPIO_IS_VALID_OUTPUT_GPIO(cs) ||
        sck == mosi || sck == miso || sck == cs ||
        mosi == miso || mosi == cs || miso == cs ||
        sck == s_reset_gpio || mosi == s_reset_gpio ||
        miso == s_reset_gpio || cs == s_reset_gpio) {
        return false;
    }

    spi_bus_config_t bus_config = {
        .sclk_io_num = sck,
        .mosi_io_num = mosi,
        .miso_io_num = miso,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 4,
    };

    if (spi_bus_initialize(SPI2_HOST, &bus_config, SPI_DMA_DISABLED) != ESP_OK) {
        return false;
    }

    spi_device_interface_config_t device_config = {
        .clock_speed_hz = MCP23S17_SPI_HZ,
        .mode = 0,
        .spics_io_num = cs,
        .queue_size = 1,
    };

    spi_device_handle_t spi = NULL;
    if (spi_bus_add_device(SPI2_HOST, &device_config, &spi) != ESP_OK) {
        spi_bus_free(SPI2_HOST);
        return false;
    }

    int frequency_khz;
    if (spi_device_get_actual_freq(spi, &frequency_khz) != ESP_OK ||
        frequency_khz != MCP23S17_SPI_HZ / 1000) {
        spi_bus_remove_device(spi);
        spi_bus_free(SPI2_HOST);
        return false;
    }
    s_spi = spi;
    *out_spi = spi;
    return true;
}

static bool mcp23s17_write_reg(spi_device_handle_t spi, uint8_t reg, uint8_t value) {
    spi_transaction_t transaction = {
        .flags = SPI_TRANS_USE_TXDATA,
        .length = 24,
        .tx_data = {MCP23S17_OPCODE_WRITE, reg, value},
    };

    return mcp23s17_transmit(spi, &transaction);
}

static bool mcp23s17_read_reg(spi_device_handle_t spi, uint8_t reg, uint8_t *value) {
    if (value == NULL) {
        return false;
    }

    spi_transaction_t transaction = {
        .flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA,
        .length = 24,
        .tx_data = {MCP23S17_OPCODE_READ, reg, 0},
    };

    if (!mcp23s17_transmit(spi, &transaction)) {
        return false;
    }

    *value = transaction.rx_data[2];
    return true;
}

static bool mcp23s17_write_pair(spi_device_handle_t spi, uint8_t reg, uint8_t a, uint8_t b) {
    spi_transaction_t transaction = {
        .flags = SPI_TRANS_USE_TXDATA,
        .length = 32,
        .tx_data = {MCP23S17_OPCODE_WRITE, reg, a, b},
    };
    return mcp23s17_transmit(spi, &transaction);
}

static bool mcp23s17_read_pair(spi_device_handle_t spi, uint8_t reg, uint8_t *a, uint8_t *b) {
    spi_transaction_t transaction = {
        .flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA,
        .length = 32,
        .tx_data = {MCP23S17_OPCODE_READ, reg, 0, 0},
    };
    if (!mcp23s17_transmit(spi, &transaction)) {
        return false;
    }
    *a = transaction.rx_data[2];
    *b = transaction.rx_data[3];
    return true;
}

bool mcp23s17_check_reset_state(spi_device_handle_t spi) {
    uint8_t iocon;
    uint8_t dir_a;
    uint8_t dir_b;
    return mcp23s17_read_reg(spi, MCP23S17_IOCON, &iocon) && iocon == 0 &&
        mcp23s17_read_pair(spi, MCP23S17_IODIRA, &dir_a, &dir_b) &&
        dir_a == 0xFF && dir_b == 0xFF;
}

bool mcp23s17_init(mcp23s17_t *chip, spi_device_handle_t spi)
{
    if (chip == NULL || spi == NULL || chip->ready ||
        spi != s_spi || mcp23s17_faulted()) {
        return false;
    }

    *chip = (mcp23s17_t) {
        .spi = spi,
    };

    uint8_t dir_a;
    uint8_t dir_b;
    uint8_t latch_a;
    uint8_t latch_b;

    if (!mcp23s17_check_reset_state(spi)) {
        return mcp23s17_fail(NULL);
    }

    if (!mcp23s17_write_pair(spi, MCP23S17_OLATA, 0, 0) ||
        !mcp23s17_read_pair(spi, MCP23S17_OLATA, &latch_a, &latch_b) ||
        latch_a != 0 || latch_b != 0) {
        return mcp23s17_fail(NULL);
    }

    if (!mcp23s17_write_pair(spi, MCP23S17_IODIRA, 0, 0) ||
        !mcp23s17_read_pair(spi, MCP23S17_IODIRA, &dir_a, &dir_b) ||
        dir_a != 0 || dir_b != 0 ||
        !mcp23s17_read_pair(spi, MCP23S17_GPIOA, &latch_a, &latch_b) ||
        latch_a != 0 || latch_b != 0) {
        return mcp23s17_fail(NULL);
    }

    chip->ready = mcp23s17_refresh_guard();
    return chip->ready;
}

bool mcp23s17_set_outputs(mcp23s17_t *chip, uint8_t changed, uint8_t next_a, uint8_t next_b,
                          const uint16_t *width_us, uint64_t *written_us) {
    if (chip == NULL || !chip->ready || !mcp23s17_operational() ||
        (next_a & (next_a >> 1) & 0x55) || (next_b & (next_b >> 1) & 0x55)) {
        return false;
    }
    uint8_t on = 0;
    for (uint8_t channel = 0; channel < MCP23S17_CHANNEL_COUNT; ++channel) {
        const uint8_t bit = 1u << channel;
        const uint8_t port = channel < 4 ? next_b : next_a;
        const uint8_t previous = channel < 4 ? chip->port_b : chip->port_a;
        const uint8_t mask = 3u << ((channel % 4) * 2);
        if (!(changed & bit)) {
            if ((port ^ previous) & mask) return false;
        } else if (port & mask) {
            if (!width_us) return false;
            on |= bit;
        }
    }
    portENTER_CRITICAL(&s_guard_lock);
    const uint64_t dispatch_us = (uint64_t)esp_timer_get_time();
    bool armed = s_reset_released && !mcp23s17_guard_expired_locked(dispatch_us);
    for (uint8_t channel = 0; armed && channel < MCP23S17_CHANNEL_COUNT; ++channel) {
        if ((on & (1u << channel)) != 0) {
            armed = s_off_deadlines_us[channel] == 0 && width_us[channel] != 0;
            if (armed) {
                s_off_deadlines_us[channel] = dispatch_us + width_us[channel] + MCP_OFF_CONFIRM_MARGIN_US;
            }
        }
    }
    if (armed) {
        s_progress_deadline_us = dispatch_us + s_progress_timeout_us;
        mcp23s17_update_off_deadline_locked();
    } else {
        mcp23s17_fault_locked();
    }
    portEXIT_CRITICAL(&s_guard_lock);

    // IOCON=0, после OLATA автоинкремент выбирает OLATB.
    if (!armed || ((next_a != chip->port_a || next_b != chip->port_b) &&
        !mcp23s17_write_pair(chip->spi, MCP23S17_OLATA, next_a, next_b))) {
        return mcp23s17_fail(chip);
    }

    const uint64_t write_time = (uint64_t)esp_timer_get_time();
    uint8_t actual_a;
    uint8_t actual_b;
    if (!mcp23s17_read_pair(chip->spi, MCP23S17_GPIOA, &actual_a, &actual_b) ||
        actual_a != next_a || actual_b != next_b) {
        return mcp23s17_fail(chip);
    }

    portENTER_CRITICAL(&s_guard_lock);
    const bool confirmed = s_reset_released &&
        !mcp23s17_guard_expired_locked((uint64_t)esp_timer_get_time());
    if (confirmed) {
        s_progress_deadline_us = (uint64_t)esp_timer_get_time() + s_progress_timeout_us;
        const uint8_t off = changed & (uint8_t)~on;
        for (uint8_t channel = 0; channel < MCP23S17_CHANNEL_COUNT; ++channel) {
            if ((off & (1u << channel)) != 0) {
                s_off_deadlines_us[channel] = 0;
            }
        }
        mcp23s17_update_off_deadline_locked();
    } else {
        mcp23s17_fault_locked();
    }
    portEXIT_CRITICAL(&s_guard_lock);
    if (!confirmed) {
        return mcp23s17_fail(chip);
    }

    if (written_us != NULL) {
        *written_us = write_time;
    }
    chip->port_a = next_a;
    chip->port_b = next_b;
    return true;
}

bool mcp23s17_zero_ports(mcp23s17_t *chip)
{
    return mcp23s17_set_outputs(chip, UINT8_MAX, 0, 0, NULL, NULL);
}

bool mcp23s17_read_latches(
    mcp23s17_t *chip, uint8_t *port_a, uint8_t *port_b
)
{
    if (chip == NULL || !chip->ready || !mcp23s17_operational() ||
        port_a == NULL || port_b == NULL) {
        return false;
    }

    uint8_t a;
    uint8_t b;

    if (!mcp23s17_read_pair(chip->spi, MCP23S17_OLATA, &a, &b)) {
        return mcp23s17_fail(chip);
    }

    *port_a = a;
    *port_b = b;

    if (a != chip->port_a || b != chip->port_b) {
        return mcp23s17_fail(chip);
    }

    return true;
}

bool mcp23s17_check(mcp23s17_t *chip)
{
    if (chip == NULL || !chip->ready || !mcp23s17_operational()) {
        return false;
    }

    uint8_t iocon;
    uint8_t dir_a;
    uint8_t dir_b;
    uint8_t latch_a;
    uint8_t latch_b;
    uint8_t probe;

    bool ok = mcp23s17_read_reg(chip->spi, MCP23S17_IOCON, &iocon) &&
        iocon == 0 &&
        mcp23s17_read_pair(chip->spi, MCP23S17_IODIRA, &dir_a, &dir_b) &&
        mcp23s17_read_pair(chip->spi, MCP23S17_OLATA, &latch_a, &latch_b) &&
        dir_a == 0 && dir_b == 0 &&
        latch_a == chip->port_a && latch_b == chip->port_b;

    if (ok) {
        ok = mcp23s17_write_reg(chip->spi, MCP23S17_DEFVALA, 0xA5) &&
            mcp23s17_read_reg(chip->spi, MCP23S17_DEFVALA, &probe) &&
            probe == 0xA5 &&
            mcp23s17_write_reg(chip->spi, MCP23S17_DEFVALA, 0) &&
            mcp23s17_read_reg(chip->spi, MCP23S17_DEFVALA, &probe) &&
            probe == 0;
    }

    if (!ok) {
        return mcp23s17_fail(chip);
    }
    return true;
}

void mcp23s17_invalidate(mcp23s17_t *chip)
{
    if (chip != NULL) {
        chip->ready = false;
        chip->port_a = 0;
        chip->port_b = 0;
    }
}
