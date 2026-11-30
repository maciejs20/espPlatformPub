// Log console on the native USB-Serial-JTAG port (log_usb.h): the ESP-IDF usb_serial_jtag driver with a TX ring and
// non-blocking writes, so the console never waits for a host that does not read (terminal closed, cable unplugged,
// host asleep).  Built only on a board with the usb_console feature (KC868-A2v3, operator 2026-10-27, Z-792); the
// reason the other boards keep UART0 (an open USB-Serial-JTAG terminal stalls Wi-Fi transmission) does not apply to a
// board without Wi-Fi.  Arduino HWCDC stays off (ARDUINO_USB_CDC_ON_BOOT=0) and does not install this driver.

#include "core/log_usb.h"

#include <cstdint>

#include <driver/usb_serial_jtag.h>
#include <esp_err.h>
#include <freertos/FreeRTOS.h>

#include "app/app_config.h"
#include "core/log.h"

namespace applog::usb
{

namespace
{

constexpr const char *kTag = "log";

} // namespace

// Installs the driver once; true when it is installed (also by an earlier caller).  Console task.
bool begin()
{
  if (usb_serial_jtag_is_driver_installed())
  {
    return true;
  }
  usb_serial_jtag_driver_config_t config{};
  config.tx_buffer_size = static_cast<uint32_t>(cfg::kLogUsbTxBuffer);
  config.rx_buffer_size = static_cast<uint32_t>(cfg::kLogUsbRxBuffer);
  const esp_err_t err = usb_serial_jtag_driver_install(&config);
  if (err != ESP_OK)
  {
    LOGE(kTag, "USB console driver: %s", esp_err_to_name(err));
    return false;
  }
  return true;
}

// Writes one line with timeout 0; the outcome decision is logring::console_write_outcome().  Any task.
logring::ConsoleWrite write(const char *line, size_t len)
{
  const bool connected = usb_serial_jtag_is_connected();
  size_t accepted = 0;
  if (connected && len > 0)
  {
    const int n = usb_serial_jtag_write_bytes(line, len, 0);
    accepted = n > 0 ? static_cast<size_t>(n) : 0;
  }
  return logring::console_write_outcome(connected, accepted, len);
}

// Bounded wait for the TX ring to drain; a timeout is not an error (a connected host with no open terminal never
// reads).  Any task.
void flush()
{
  if (!usb_serial_jtag_is_connected())
  {
    return;
  }
  const esp_err_t err = usb_serial_jtag_wait_tx_done(pdMS_TO_TICKS(cfg::kLogUsbFlushWaitMs));
  if (err != ESP_OK && err != ESP_ERR_TIMEOUT)
  {
    LOGW(kTag, "USB console flush: %s", esp_err_to_name(err));
  }
}

} // namespace applog::usb
