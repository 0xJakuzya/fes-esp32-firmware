#include "mcp23s17.h"
#include <stddef.h>
#include "driver/gptimer.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"

#define MCP23S17_OPCODE_WRITE  0x40
#define MCP23S17_OPCODE_READ   0x41

#define MCP23S17_IODIRA        0x00
#define MCP23S17_IODIRB        0x01
#define MCP23S17_DEFVALA       0x06
#define MCP23S17_IOCON         0x0A
#define MCP23S17_OLATA         0x14
#define MCP23S17_OLATB         0x15

static spi_device_handle_t s_spi;
static gptimer_handle_t s_guard_timer;
static gpio_num_t s_reset_gpio = GPIO_NUM_NC;
static uint32_t s_spi_timeout_us;
static uint64_t s_alarm_count;
static bool s_reset_released;
static bool s_guard_armed;
static bool s_fault;
static portMUX_TYPE s_guard_lock = portMUX_INITIALIZER_UNLOCKED;

static void mcp23s17_fault(void) {
    portENTER_CRITICAL(&s_guard_lock);
    s_fault = true;
    s_reset_released = false;
    s_guard_armed = false;
    if (s_reset_gpio != GPIO_NUM_NC) {
        gpio_set_level(s_reset_gpio, 0);
    }
    portEXIT_CRITICAL(&s_guard_lock);
}

static bool IRAM_ATTR mcp23s17_guard_alarm(gptimer_handle_t timer, const gptimer_alarm_event_data_t *event, void *context) {
    (void)timer;
    (void)context;

    portENTER_CRITICAL_ISR(&s_guard_lock);
    if (s_guard_armed && event->alarm_value == s_alarm_count) {
        s_fault = true;
        s_reset_released = false;
        s_guard_armed = false;
        gpio_set_level(s_reset_gpio, 0);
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
        .mode = GPIO_MODE_OUTPUT,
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

    if (gptimer_start(timer) != ESP_OK) {
        gptimer_disable(timer);
        gptimer_del_timer(timer);
        return false;
    }

    s_spi_timeout_us = timeout_us;
    s_guard_timer = timer;
    return true;
}

bool mcp23s17_reset_release(void) {
    portENTER_CRITICAL(&s_guard_lock);
    bool allowed = s_guard_timer != NULL && s_spi != NULL && !s_fault && !s_guard_armed;

    if (allowed) {
        allowed = gpio_set_level(s_reset_gpio, 1) == ESP_OK;
        s_reset_released = allowed;
    }

    portEXIT_CRITICAL(&s_guard_lock);

    if (!allowed) {
        mcp23s17_fault();
    }

    return allowed;
}

void mcp23s17_reset_hold(mcp23s17_t *chip)
{
    portENTER_CRITICAL(&s_guard_lock);
    s_reset_released = false;
    s_guard_armed = false;

    if (s_reset_gpio != GPIO_NUM_NC) {
        gpio_set_level(s_reset_gpio, 0);
    }

    portEXIT_CRITICAL(&s_guard_lock);

    if (s_guard_timer != NULL &&
        gptimer_set_alarm_action(s_guard_timer, NULL) != ESP_OK) {
        mcp23s17_fault();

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
    bool operational = s_reset_released && !s_fault;
    portEXIT_CRITICAL(&s_guard_lock);
    return operational;
}

static bool mcp23s17_fail(mcp23s17_t *chip)
{
    if (mcp23s17_operational()) {
        mcp23s17_fault();
    }
    mcp23s17_invalidate(chip);
    return false;
}

static bool mcp23s17_guard_begin(void)
{
    portENTER_CRITICAL(&s_guard_lock);
    bool allowed = s_guard_timer != NULL && s_reset_released &&
        !s_fault && !s_guard_armed;
    portEXIT_CRITICAL(&s_guard_lock);

    if (!allowed) {
        return false;
    }

    uint64_t now;

    if (gptimer_get_raw_count(s_guard_timer, &now) != ESP_OK) {
        mcp23s17_fault();
        return false;
    }

    const uint64_t deadline = now + s_spi_timeout_us;
    portENTER_CRITICAL(&s_guard_lock);
    allowed = s_reset_released && !s_fault && !s_guard_armed;

    if (allowed) {
        s_guard_armed = true;
        s_alarm_count = deadline;
    }

    portEXIT_CRITICAL(&s_guard_lock);

    if (!allowed) {
        return false;
    }

    gptimer_alarm_config_t alarm = {
        .alarm_count = deadline,
    };

    if (gptimer_set_alarm_action(s_guard_timer, &alarm) != ESP_OK) {
        mcp23s17_fault();
        return false;
    }

    return !mcp23s17_faulted();
}

static bool mcp23s17_guard_end(bool transmitted)
{
    uint64_t now = 0;
    bool counted = gptimer_get_raw_count(s_guard_timer, &now) == ESP_OK;
    bool disabled = gptimer_set_alarm_action(s_guard_timer, NULL) == ESP_OK;

    portENTER_CRITICAL(&s_guard_lock);
    bool ok = transmitted && counted && disabled && s_guard_armed &&
        s_reset_released && !s_fault && now < s_alarm_count;
    bool cancelled = !s_reset_released && !s_fault;
    s_guard_armed = false;
    if (!ok && !cancelled) {
        s_fault = true;
        s_reset_released = false;
        gpio_set_level(s_reset_gpio, 0);
    }
    portEXIT_CRITICAL(&s_guard_lock);
    return ok;
}

static bool mcp23s17_transmit(spi_device_handle_t spi, spi_transaction_t *transaction)
{
    if (!mcp23s17_guard_begin()) {
        return false;
    }

    bool transmitted = spi_device_polling_transmit(spi, transaction) == ESP_OK;
    return mcp23s17_guard_end(transmitted);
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

bool mcp23s17_check_reset_state(spi_device_handle_t spi) {
    uint8_t iocon;
    uint8_t dir_a;
    uint8_t dir_b;
    return mcp23s17_read_reg(spi, MCP23S17_IOCON, &iocon) && iocon == 0 &&
        mcp23s17_read_reg(spi, MCP23S17_IODIRA, &dir_a) && dir_a == 0xFF &&
        mcp23s17_read_reg(spi, MCP23S17_IODIRB, &dir_b) && dir_b == 0xFF;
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

    if (!mcp23s17_write_reg(spi, MCP23S17_OLATA, 0) ||
        !mcp23s17_write_reg(spi, MCP23S17_OLATB, 0) ||
        !mcp23s17_read_reg(spi, MCP23S17_OLATA, &latch_a) ||
        !mcp23s17_read_reg(spi, MCP23S17_OLATB, &latch_b) ||
        latch_a != 0 || latch_b != 0) {
        return mcp23s17_fail(NULL);
    }

    if (!mcp23s17_write_reg(spi, MCP23S17_IODIRA, 0) ||
        !mcp23s17_write_reg(spi, MCP23S17_IODIRB, 0) ||
        !mcp23s17_read_reg(spi, MCP23S17_IODIRA, &dir_a) ||
        !mcp23s17_read_reg(spi, MCP23S17_IODIRB, &dir_b) ||
        dir_a != 0 || dir_b != 0) {
        return mcp23s17_fail(NULL);
    }

    chip->ready = true;
    return true;
}

bool mcp23s17_set_outputs(mcp23s17_t *chip, uint8_t changed, uint8_t push, uint8_t pull) {
    if (chip == NULL || !chip->ready || !mcp23s17_operational() ||
        (push & pull) != 0 || ((push | pull) & ~changed) != 0) {
        return false;
    }

    uint8_t next_a = chip->port_a;
    uint8_t next_b = chip->port_b;
    for (uint8_t channel = 0; channel < MCP23S17_CHANNEL_COUNT; ++channel) {
        unsigned bit = 1u << channel;
        if ((changed & bit) == 0) {
            continue;
        }
        uint8_t *port = channel < 4 ? &next_b : &next_a;
        unsigned shift = (channel % 4) * 2;
        unsigned pair = ((push & bit) != 0 ? 1u : 0u) | ((pull & bit) != 0 ? 2u : 0u);
        *port = (uint8_t)((*port & ~(3u << shift)) | (pair << shift));
    }
    if (next_a == chip->port_a && next_b == chip->port_b) {
        return true;
    }

    // IOCON=0, после OLATA автоинкремент выбирает OLATB.
    spi_transaction_t transaction = {
        .flags = SPI_TRANS_USE_TXDATA,
        .length = 32,
        .tx_data = {MCP23S17_OPCODE_WRITE, MCP23S17_OLATA, next_a, next_b},
    };
    if (!mcp23s17_transmit(chip->spi, &transaction)) {
        return mcp23s17_fail(chip);
    }
    chip->port_a = next_a;
    chip->port_b = next_b;
    return true;
}

bool mcp23s17_zero_ports(mcp23s17_t *chip)
{
    if (chip == NULL || !chip->ready || !mcp23s17_operational()) {
        return false;
    }

    if (!mcp23s17_write_reg(chip->spi, MCP23S17_OLATA, 0) ||
        !mcp23s17_write_reg(chip->spi, MCP23S17_OLATB, 0)) {
        return mcp23s17_fail(chip);
    }

    chip->port_a = 0;
    chip->port_b = 0;
    return true;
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

    if (!mcp23s17_read_reg(chip->spi, MCP23S17_OLATA, &a) ||
        !mcp23s17_read_reg(chip->spi, MCP23S17_OLATB, &b)) {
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
        mcp23s17_read_reg(chip->spi, MCP23S17_IODIRA, &dir_a) &&
        mcp23s17_read_reg(chip->spi, MCP23S17_IODIRB, &dir_b) &&
        mcp23s17_read_reg(chip->spi, MCP23S17_OLATA, &latch_a) &&
        mcp23s17_read_reg(chip->spi, MCP23S17_OLATB, &latch_b) &&
        iocon == 0 && dir_a == 0 && dir_b == 0 &&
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
