#pragma once

// Application log: a ring in PSRAM (web view /api/logs, telnet 23) drained to the board's log console
// (board::kConsole): UART0 (CH343/CH340 bridge) on a board with the UART0 console pins; the native USB-Serial-JTAG
// port only on a board with the usb_console feature (KC868-A2v3: no UART0 pins, no Wi-Fi; operator 2026-10-27,
// Z-792), because an open USB-Serial-JTAG terminal stalls Wi-Fi transmission on a Wi-Fi board.
//
// Use only the LOGE/LOGW/LOGI/LOGD macros (never the Arduino serial print, C stdio or Arduino log macros):
//  - format jest sprawdzany przez kompilator (printf),
//  - wpis trafia do bufora i na konsolę z jednolitym nagłówkiem,
//  - logi komponentów ESP-IDF (Wi-Fi, HTTP, OTA) są przechwytywane do tego
//    samego bufora (esp_log_set_vprintf).
// Nie wolno logować z przerwań (ISR) ani z sekcji krytycznych.

#include <cstddef>
#include <cstdint>

namespace applog
{

// Zgodne z esp_log_level_t, żeby logi IDF i aplikacji miały wspólną skalę.
enum Level : uint8_t
{
  kError = 1,
  kWarn = 2,
  kInfo = 3,
  kDebug = 4,
  kVerbose = 5,
};

// Pierwsze wywołanie w setup(): bufor w PSRAM, przechwycenie logów IDF.
// Zadanie konsoli startuje później, po supervisor::early_init().
void init();
// Starts the console task that drains the ring to the board's console (none without a console).  Once from setup()
// after init().
void start_console();

void write(Level level, const char *tag, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

struct Entry
{
  uint32_t id;
  uint32_t timestamp_ms;
  uint8_t level;
  const char *text;
  uint16_t length;
};

using Visitor = void (*)(const Entry &entry, void *ctx);

// Wpisy o id >= since_id (najwyżej max_entries). Visitor działa pod blokadą
// bufora – ma tylko kopiować dane (np. do JSON), bez logowania i bez czekania.
// Zwraca id następnego wpisu (do kolejnego zapytania) i liczbę wpisów
// pominiętych, bo wypadły z bufora (`dropped`).
uint32_t read_since(uint32_t since_id, size_t max_entries, Visitor visit, void *ctx, uint32_t *dropped);

// Statystyka: wpisy niezapisane w buforze (blokada zajęta / brak PSRAM).
uint32_t lost_count();
// Log lines the console skipped because the ring overwrote them before the console had room (0.2.7), or because no
// USB host was connected (USB console, Z-792).  Any task.
uint32_t uart_dropped_count();
// ESP-IDF log lines stored as raw format text (not formatted) because the logging task had less than
// cfg::kIdfLogMinFreeStack bytes of stack left (Z-546).  Any task.
uint32_t idf_raw_count();

// Shortly before a restart or deep sleep: the console sends the rest of its TX buffer (bounded on the USB console).
void flush();

// Log tail across a software restart (Z-881, lib/core/core_log_tail): save_tail() copies the last ring lines that
// fit board::kLimits.buffers.log_tail_bytes into RTC_NOINIT memory, sealed with `reason` (the RestartReason code);
// called by the supervisor's restart path before esp_restart().  Not written by a panic, watchdog or power loss.
// Any task; takes the ring lock with its timeout (nothing written when it times out).
void save_tail(uint8_t reason);
// What init() replayed at this boot as "previous boot:" lines (/api/status device.prev_log_lines and
// prev_log_reason): `lines` 0 and `present` false when there was no valid tail.  Any task (written once by init()).
struct PrevTail
{
  bool present = false;
  uint16_t lines = 0;
  uint8_t reason = 0;
};
PrevTail prev_tail();

} // namespace applog

#define LOGE(tag, fmt, ...) ::applog::write(::applog::kError, tag, fmt, ##__VA_ARGS__)
#define LOGW(tag, fmt, ...) ::applog::write(::applog::kWarn, tag, fmt, ##__VA_ARGS__)
#define LOGI(tag, fmt, ...) ::applog::write(::applog::kInfo, tag, fmt, ##__VA_ARGS__)
#define LOGD(tag, fmt, ...) ::applog::write(::applog::kDebug, tag, fmt, ##__VA_ARGS__)

// Flow trace (protocol, TFTP).  Off by default since 0.5.43 (audit A3-07, Z-874: an OM upload gave thousands of INFO
// lines, one per datagram); for debugging build with -DCFG_TRACE=1 (e.g. build_flags of a local env in
// platformio_local.ini).
// The format is checked also when it is off.  Never put passwords or keys here.
#ifndef CFG_TRACE
#define CFG_TRACE 0
#endif
#if CFG_TRACE
#define LOGT(tag, fmt, ...) LOGI(tag, fmt, ##__VA_ARGS__)
#else
#define LOGT(tag, fmt, ...) \
  do                       \
  {                        \
    if (0)                 \
    {                      \
      LOGI(tag, fmt, ##__VA_ARGS__); \
    }                      \
  } while (0)
#endif
