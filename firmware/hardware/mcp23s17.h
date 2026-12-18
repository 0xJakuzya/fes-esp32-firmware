#ifndef MCP23S17_H
#define MCP23S17_H

#include <stdbool.h>
#include <stdint.h>
#include "driver/gpio.h"
#include "driver/spi_master.h"

#define MCP23S17_CHANNEL_COUNT 8
#define MCP23S17_SPI_HZ 10000000

typedef struct {
    spi_device_handle_t spi;
    uint8_t port_a;
    uint8_t port_b;
    bool ready;
} mcp23s17_t;

/**
 * Настраивает STIM_EN_MCU как выход с уровнем 0 и создаёт независимый
 * таймер контроля SPI. Вызывать до создания SPI-шины; GPIO и срок должны
 * быть подтверждены для конкретной сборки платы.
 *
 * @param reset_gpio GPIO линии STIM_EN_MCU.
 * @param timeout_us Максимальная длительность одной SPI-транзакции.
 * @return true, если сброс удерживается и таймер готов; иначе false.
 */
bool mcp23s17_guard_init(gpio_num_t reset_gpio, uint32_t timeout_us);

/**
 * Отпускает RESET# после обнуления ЦАП и подготовки SPI. После аппаратной
 * ошибки повторное освобождение запрещено до перезагрузки.
 */
bool mcp23s17_reset_release(void);

/**
 * Удерживает RESET# в нуле и сбрасывает программное состояние MCP.
 * Вызывается из задачи; после него нужен новый release и init.
 */
void mcp23s17_reset_hold(mcp23s17_t *chip);

/** Возвращает true после ошибки SPI, таймаута или неверного чтения регистров. */
bool mcp23s17_faulted(void);
bool mcp23s17_refresh_guard(void);

/**
 * Создаёт SPI2-шину и устройство MCP23S17, не меняя состояние RESET#.
 * Сначала требуется mcp23s17_guard_init(). После обнуления ЦАП и создания
 * SPI вызывают mcp23s17_reset_release(), затем mcp23s17_init().
 * Номера GPIO передаются после проверки разводки ESP32 ETH-01.
 *
 * @param sck GPIO SPI_SCK.
 * @param mosi GPIO SPI_MOSI.
 * @param miso GPIO SPI_MISO.
 * @param cs GPIO SPI_CS.
 * @param out_spi Дескриптор созданного устройства.
 * @return true, если шина и устройство созданы; иначе false.
 */
bool mcp23s17_spi_open(
    gpio_num_t sck, gpio_num_t mosi, gpio_num_t miso, gpio_num_t cs,
    spi_device_handle_t *out_spi
);

/**
 * Проверяет и настраивает MCP после освобождения RESET#.
 * Структура chip должна быть предварительно обнулена; SPI принадлежит одной
 * задаче-исполнителю. При ошибке RESET# вновь удерживается в нуле.
 */
bool mcp23s17_init(mcp23s17_t *chip, spi_device_handle_t spi);

/** После освобождения RESET# проверяет исходное состояние портов чтением. */
bool mcp23s17_check_reset_state(spi_device_handle_t spi);

/**
 * Обновляет PUSH/PULL каналов в changed под контролем таймера SPI.
 * Читает GPIO после записи и контролирует срок подтверждения OFF.
 */
bool mcp23s17_set_outputs(mcp23s17_t *chip, uint8_t changed, uint8_t next_a, uint8_t next_b,
                          const uint16_t *width_us, uint64_t *written_us);
bool mcp23s17_zero_ports(mcp23s17_t *chip);

/**
 * Читает OLATA/OLATB и сверяет с копией в памяти. Ошибка чтения либо
 * несовпадение удерживает RESET# в нуле и фиксирует аппаратную ошибку.
 */
bool mcp23s17_read_latches(mcp23s17_t *chip, uint8_t *port_a, uint8_t *port_b);

/**
 * Сверяет настройку и защёлки портов, затем проверяет ответ MCP записью
 * и чтением служебного регистра, не меняя выходов. Вызывать только из
 * владельца SPI в безопасный момент между импульсами или перед START.
 * При несовпадении удерживает RESET# в нуле до перезагрузки.
 *
 * @param chip Инициализированный MCP23S17.
 * @return true, если MCP отвечает и его состояние совпадает с ожидаемым.
 */
bool mcp23s17_check(mcp23s17_t *chip);

void mcp23s17_invalidate(mcp23s17_t *chip);

#endif
