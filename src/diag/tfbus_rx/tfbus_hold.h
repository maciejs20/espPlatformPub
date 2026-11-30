#pragma once

// Receive-only hold of an RS-485 transceiver on the TF-Bus: the DE/RE line driven low (receiver on, driver off) and
// latched by the pad hold, the TX line parked as a plain GPIO without a UART signal.  The one place for this line state
// for every product code that listens to the bus (a passive receiver, tfbus_rx.h) or holds the line before it
// transmits on its own (a product's bus module, which releases the hold itself).
//
// Header only (driver/gpio calls), so a product's code that only holds the line needs none of the receiver's
// sources.  Threads: any task, also first in setup() before the log starts: no log here, callers log the result.

#include <driver/gpio.h>
#include <esp_err.h>

#include <cstdint>

namespace diag::tfbus_rx
{

// A pin the transceiver does not have (a DE line of a transceiver with automatic direction).
inline constexpr uint8_t kNoPin = 0xFF;

// The transceiver's UART unit and lines, from the product's board spec (roles RS-485 RX, DE, TX).
struct Pins
{
  uint8_t uart = 0;   // UART unit of the transceiver
  uint8_t rx = 0;     // RO -> MCU
  uint8_t de = kNoPin; // DE/RE (driver enable, receiver enable inverted); kNoPin: automatic direction
  uint8_t tx = 0;     // MCU -> DI
};

// Holds the transceiver in receive: DE (when it exists) as an output driven low with its pad held, then TX reset to a
// plain GPIO.  ESP_OK or the first failed call.
//
// The output register of DE is set low before the pin becomes an output and the pin is never reset on the way
// (gpio_reset_pin would enable its pull-up and, with a board pull-up, raise DE for a moment).  The pad hold
// (gpio_hold_en; an RTC pad keeps its hold bit in RTC_CNTL_PAD_HOLD_REG) latches DE low: it is kept by every reset of
// the digital core only (software restart, task/interrupt watchdog, panic, USB serial/JTAG reset; ESP-IDF 5.4
// soc/esp32s3 reset_reasons.h) and cleared by power-on, the EN/RESET key and the resets of the RTC module (RTC/super
// watchdog, clock glitch; brown-out: hypothesis); the startup code releases holds only after deep sleep (cpu_start.c,
// reset reason 5).  On a call while the pad is held (a restart) the GPIO writes take effect only on a release; the pad
// stays low (Z-805).  TX is then reset to a plain GPIO, so no UART signal reaches the driver.
inline esp_err_t hold_receive(const Pins &pins)
{
  esp_err_t err = ESP_OK;
  if (pins.de != kNoPin)
  {
    const auto pin = static_cast<gpio_num_t>(pins.de);
    gpio_config_t c = {};
    c.pin_bit_mask = 1ull << pins.de;
    c.mode = GPIO_MODE_OUTPUT;
    c.pull_up_en = GPIO_PULLUP_DISABLE;
    c.pull_down_en = GPIO_PULLDOWN_DISABLE;
    c.intr_type = GPIO_INTR_DISABLE;
    err = gpio_set_level(pin, 0);
    if (err == ESP_OK)
    {
      err = gpio_config(&c);
    }
    if (err == ESP_OK)
    {
      err = gpio_set_level(pin, 0);
    }
    if (err == ESP_OK)
    {
      err = gpio_hold_en(pin);
    }
  }
  if (err == ESP_OK)
  {
    err = gpio_reset_pin(static_cast<gpio_num_t>(pins.tx));
  }
  return err;
}

} // namespace diag::tfbus_rx
