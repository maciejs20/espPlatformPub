// Log ring for the panel firmware: buffers log entries in PSRAM (or internal RAM as a fallback),
// drains them to the board's log console (board::kConsole) from a dedicated console task, and intercepts ESP-IDF log
// output.  The console is UART0 (CH343/CH340 bridge) on a board with the UART0 console pins, the native
// USB-Serial-JTAG port on a board with the usb_console feature (KC868-A2v3: no UART0 pins, no Wi-Fi; operator
// 2026-10-27, Z-792; core/log_usb), none otherwise.
// The console task runs on core 0 and starts the console itself, so the driver interrupt and its TX ring
// critical sections stay off core 1, where the RGB screen interrupt refills the bounce buffers (Z-200).
// Entries written before the task started wait in the ring and are sent from the first one.  A board without a
// console (board::kConsole None) builds neither the console task nor any console code (LineConsole<Console::None>);
// a UART0 board links no USB-Serial-JTAG code and the USB board no UART0 code (if constexpr in LineConsole).
// Thread safety: entry (emit) protected by s_mutex; init() and start_console() called from setup()
// before any task starts.

#include "core/log.h"

#include <Arduino.h>
#include <esp_cpu.h>
#include <esp_heap_caps.h>
#include <esp_attr.h>
#include <esp_log.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <type_traits>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/log_usb.h"
#include "core/mem_registry.h"
#include "core/psram.h"
#include "core/rtos_lock.h"
#include "core/supervisor.h"
#include "core/task_start.h"
#include "log_ring.h"
#include "log_tail.h"

namespace applog
{

namespace
{

constexpr const char *kTag = "log";
// Ring entries in internal RAM when PSRAM has no block for the ring: at most 32, and never more than the board's log
// slots.
constexpr size_t kFallbackSlotsMax = 32;
constexpr size_t kFallbackSlots = cfg::kLogSlots < kFallbackSlotsMax ? cfg::kLogSlots : kFallbackSlotsMax;
// UART0 TX ring of the driver: 1024 B since 0.2.7 (was 4096; operator decision 2026-10-14, radical SRAM
// reduction).  No line is lost by the smaller ring: the console task waits for room and sends the waiting line
// again (console_task); a line is lost for the console only when the log ring overwrites it first, and that is
// counted (uart_dropped_count()).
constexpr size_t kUartTxBuffer = 1024;
// Wait of the console task for room in the UART0 TX ring: about 100 bytes at 115200 baud.
constexpr TickType_t kUartRoomWait = pdMS_TO_TICKS(10);

constexpr char kLevelChars[] = "NEWIDV";

// ESP-IDF tags switched off at start (Z-879): esp_http_client ("HTTP_CLIENT"), the TCP transport ("transport_base")
// and esp-tls ("esp-tls") print an error line on every failed connect, so an unreachable startupPortal host repeated
// three lines at every backoff step (5, 10, 20 ... s).  The callers report these failures themselves: the portal
// logs once per episode and keeps its state in /api/status (portalState, portalHttp), the MQTT plugin maps the
// esp-mqtt error handle to its own status.  Tag names from the ESP-IDF 5.4 sources (esp_http_client.c,
// transport_ssl.c, esp_tls.c `TAG`).
constexpr const char *kSilencedIdfTags[] = {"HTTP_CLIENT", "transport_base", "esp-tls"};

// Log tail across a software restart (Z-881): a region of board::kLimits.buffers.log_tail_bytes in RTC_NOINIT memory
// (RTC slow memory: kept by a software restart, not by a power loss), written by save_tail() under s_mutex and read
// once by init() before any task starts.  A board with 0 builds no region and no tail code.
constexpr std::size_t kTailBytes = board::kLimits.buffers.log_tail_bytes;
template <std::size_t N>
struct TailRegion
{
  log_tail::Header h;
  char text[N - sizeof(log_tail::Header)];
};
struct NoTailRegion
{
};
using Region = std::conditional_t<(kTailBytes > 0), TailRegion<kTailBytes>, NoTailRegion>;
static_assert(kTailBytes == 0 || sizeof(Region) == kTailBytes, "log tail region must take exactly its board size");
RTC_NOINIT_ATTR Region s_tail;
// One tail line: level, uptime in ms and the entry text (cut to the ring's text limit).
constexpr std::size_t kTailLineCap = cfg::kLogTextMax + 16;
// What init() replayed (written once by init() before any task starts, read by any task).
PrevTail s_prev_tail;

SemaphoreHandle_t s_mutex = nullptr;
StaticSemaphore_t s_mutex_buf;
TaskHandle_t s_console_task = nullptr;
// Console started (by the console task, or by start_console() when the task could not start); written once,
// read by emit() and Out::write() from any task.
std::atomic<bool> s_console_ready{false};
logring::LogRing s_ring;
std::atomic<uint32_t> s_lost{0};
// Log lines the console never sent: the log ring overwrote them while the console was busy, or (USB console) no host
// was connected (console task and the direct fallback of emit() write, the httpd task reads; SRAM, fetch_add allowed).
std::atomic<uint32_t> s_console_dropped{0};
// ESP-IDF log lines stored as their raw format text because the logging task had too little free stack to format
// them (Z-546; any task writes, the httpd task reads; SRAM, fetch_add allowed).
std::atomic<uint32_t> s_idf_raw{0};
Level s_min_level = kInfo;

// Maps a level index to a single character tag (N/E/W/I/D/V); '?' for unknown.
char level_char(uint8_t level)
{
  return level < sizeof(kLevelChars) - 1 ? kLevelChars[level] : '?';
}

// Log console of kind `K` (board::kConsole).  A class template: its members (line buffer, mutex, driver calls) are
// instantiated only for the console of the board, and each driver call sits in an `if constexpr` branch of its kind,
// so a UART0 board links no USB-Serial-JTAG call and the USB board (KC868-A2v3, Z-792) no UART0 call; a board without
// a console builds the empty LineConsole<Console::None> (op. 2026-10-23).
template <board_model::Console K>
struct LineConsole
{
  // Wait of the console task before it sends a line again that the full TX ring did not take.
  static constexpr TickType_t kRoomWait =
      K == board_model::Console::UsbJtag ? pdMS_TO_TICKS(cfg::kLogUsbRoomWaitMs) : kUartRoomWait;

  // Guards `line` of write(): the console task and the direct fallback of emit() may both write.  Taken alone
  // (never together with s_mutex).
  static inline SemaphoreHandle_t mutex = nullptr;
  static inline StaticSemaphore_t mutex_buf;
  // One line buffer for every caller (too large for the small task stacks), used under `mutex`.
  static inline char line[32 + cfg::kLogTextMax + 2];

  // Creates the line buffer mutex.  Once, from init() before any task starts.
  static void init()
  {
    mutex = xSemaphoreCreateMutexStatic(&mutex_buf);
  }

  // Starts the console: UART0 with its TX buffer, or the USB-Serial-JTAG driver (core/log_usb); the driver interrupt
  // is allocated on the calling core.  Once.  A USB driver that fails to install leaves the console off (logged).
  static void begin()
  {
    if constexpr (K == board_model::Console::UsbJtag)
    {
      s_console_ready.store(usb::begin());
    }
    else
    {
      Serial0.setTxBufferSize(kUartTxBuffer);
      Serial0.begin(115200, SERIAL_8N1, board::kUart0Rx, board::kUart0Tx);
      s_console_ready.store(true);
    }
  }

  // Hands one formatted line to the driver without waiting: UART0 takes it only when its TX buffer has room for the
  // whole line (else Retry); the USB console decides by logring::console_write_outcome() (core/log_usb).
  static logring::ConsoleWrite send(const char *text, size_t len)
  {
    if constexpr (K == board_model::Console::UsbJtag)
    {
      return usb::write(text, len);
    }
    else
    {
      if (static_cast<size_t>(Serial0.availableForWrite()) < len)
      {
        return logring::ConsoleWrite::Retry;
      }
      Serial0.write(reinterpret_cast<const uint8_t *>(text), len);
      return logring::ConsoleWrite::Sent;
    }
  }

  // Writes one formatted log line to the console; non-blocking: returns false without writing when the TX ring has
  // no room for the line (the console task tries again), true when the line was written, dropped (USB console
  // without a connected host: counted in s_console_dropped) or the console is not started (nothing to wait for).
  // Native USB is the console only on a board without Wi-Fi (an open USB-Serial-JTAG terminal stalls Wi-Fi
  // transmission; validate() rule 28).
  static bool write(uint32_t now_ms, uint8_t level, const char *text, size_t len)
  {
    if (!s_console_ready.load())
    {
      return true;
    }
    // A busy buffer counts like a full TX ring (the console task retries, the fallback drops the line).
    rtos::MutexLock lock(mutex, pdMS_TO_TICKS(cfg::kLogLockWaitMs));
    if (!lock.locked())
    {
      return false;
    }
    const int n = snprintf(line, sizeof line, "[%6lu.%03lu] %c %.*s\r\n", static_cast<unsigned long>(now_ms / 1000),
                           static_cast<unsigned long>(now_ms % 1000), level_char(level), static_cast<int>(len), text);
    if (n <= 0)
    {
      return true;
    }
    const size_t line_len = static_cast<size_t>(n) < sizeof line ? static_cast<size_t>(n) : sizeof line - 1;
    switch (send(line, line_len))
    {
    case logring::ConsoleWrite::Retry:
      return false;
    case logring::ConsoleWrite::Dropped:
      s_console_dropped.fetch_add(1, std::memory_order_relaxed);
      return true;
    case logring::ConsoleWrite::Sent:
      break;
    }
    return true;
  }

  // Sends the TX ring before a restart: UART0 blocks until it is empty, the USB console waits at most
  // cfg::kLogUsbFlushWaitMs; nothing while the console is not started.
  static void flush()
  {
    if (!s_console_ready.load())
    {
      return;
    }
    if constexpr (K == board_model::Console::UsbJtag)
    {
      usb::flush();
    }
    else
    {
      Serial0.flush();
    }
  }
};

// The board without a console: every call does nothing (write() reports the line as done).
template <>
struct LineConsole<board_model::Console::None>
{
  // Never used (no console task).
  static constexpr TickType_t kRoomWait = 0;
  // Nothing to create.
  static void init() {}
  // Nothing to start.
  static void begin() {}
  // Nothing to write; true (no retry).
  static bool write(uint32_t, uint8_t, const char *, size_t)
  {
    return true;
  }
  // Nothing to send.
  static void flush() {}
};

// The log console of this board.
using Out = LineConsole<board::kConsole>;

// Console task (core 0): starts the console here, so its driver interrupt lands on core 0, then drains the ring buffer
// to it from the first entry (entries written before the task started wait in the ring).
void console_task(void *)
{
  supervisor::register_task(supervisor::Task::Log);
  Out::begin();
  uint32_t next = 1;
  for (;;)
  {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));
    supervisor::feed(supervisor::Task::Log);
    for (;;)
    {
      uint32_t ts = 0;
      uint32_t id = 0;
      uint8_t level = kInfo;
      char text[cfg::kLogTextMax + 1];
      size_t tlen = 0;
      bool have = false;
      {
        rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kLogLockWaitMs));
        if (!lock.locked() || !s_ring.ready())
        {
          break;
        }
        s_ring.for_each_since(
            next,
            [&](const logring::EntryView &e) {
              if (have)
              {
                return;
              }
              ts = e.timestamp_ms;
              level = e.level;
              tlen = e.length;
              if (tlen > cfg::kLogTextMax)
              {
                tlen = cfg::kLogTextMax;
              }
              std::memcpy(text, e.text, tlen);
              text[tlen] = '\0';
              id = e.id;
              have = true;
            },
            1);
      }
      if (!have)
      {
        break;
      }
      // Entries between `next` and the oldest one were overwritten in the ring before they reached the console.
      s_console_dropped.fetch_add(logring::skipped(next, id), std::memory_order_relaxed);
      next = id;
      if (!Out::write(ts, level, text, tlen))
      {
        // TX ring full: the same entry is sent again after a short wait; producers never wait for the console.
        vTaskDelay(Out::kRoomWait);
        supervisor::feed(supervisor::Task::Log);
        continue;
      }
      next = id + 1;
    }
  }
}

// Appends one log entry to the ring; notifies the console task or falls back to a direct console write when the
// task is not up yet.  Protected by s_mutex; call from any task, never from an ISR.
void emit(uint8_t level, const char *text, size_t len)
{
  const uint32_t now = millis();
  {
    rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kLogLockWaitMs));
    if (!lock.locked())
    {
      s_lost.fetch_add(1, std::memory_order_relaxed);
      return;
    }
    if (s_ring.ready())
    {
      s_ring.push(now, level, text, len);
    }
    else
    {
      s_lost.fetch_add(1, std::memory_order_relaxed);
      return;
    }
  }
  if (s_console_task != nullptr)
  {
    xTaskNotifyGive(s_console_task);
  }
  else
  {
    Out::write(now, level, text, len);
  }
}

// Converts the single-character level prefix used by ESP-IDF ("E"/"W"/"I"/"D"/"V") to the
// internal level constant.
uint8_t idf_level_from_char(char c)
{
  switch (c)
  {
  case 'E':
    return kError;
  case 'W':
    return kWarn;
  case 'I':
    return kInfo;
  case 'D':
    return kDebug;
  case 'V':
    return kVerbose;
  default:
    return kInfo;
  }
}

// Strips the colour code, the "L (12345) " prefix, the line end and the colour reset from one ESP-IDF line
// (formatted text, or the raw format text on a small stack) and emits the rest at the level of its first
// character.  `p` is only read.  Any task (IDF log hook).
void emit_idf_line(const char *p, size_t len)
{
  if (len > 0 && *p == '\033') // colour: ESC [ ... m
  {
    const char *m = static_cast<const char *>(std::memchr(p, 'm', len));
    if (m != nullptr)
    {
      len -= static_cast<size_t>(m + 1 - p);
      p = m + 1;
    }
  }
  uint8_t level = kInfo;
  if (len > 3 && p[1] == ' ' && p[2] == '(')
  {
    level = idf_level_from_char(p[0]);
    const char *close = static_cast<const char *>(std::memchr(p, ')', len));
    if (close != nullptr && static_cast<size_t>(close + 2 - p) <= len)
    {
      len -= static_cast<size_t>(close + 2 - p);
      p = close + 2;
    }
  }
  // Trailing line end and colour reset.
  while (len > 0 && (p[len - 1] == '\n' || p[len - 1] == '\r'))
  {
    --len;
  }
  if (len >= 4 && std::memcmp(p + len - 4, "\033[0m", 4) == 0)
  {
    len -= 4;
  }
  if (len > 0)
  {
    emit(level, p, len);
  }
}

// Formats one ESP-IDF line into a stack buffer and emits it.  Not inlined: its buffer and the printf chain must
// not be part of idf_vprintf()'s frame, which also runs on small stacks (Z-546).  Returns the vsnprintf result.
[[gnu::noinline]] int idf_format_and_emit(const char *fmt, va_list args)
{
  char buf[cfg::kLogTextMax + 32];
  const int n = vsnprintf(buf, sizeof(buf), fmt, args);
  if (n <= 0)
  {
    return n;
  }
  const size_t len = static_cast<size_t>(n) < sizeof(buf) ? static_cast<size_t>(n) : sizeof(buf) - 1;
  emit_idf_line(buf, len);
  return n;
}

// ESP-IDF vprintf intercept (any task, never an ISR: IDF logs from an ISR bypass this hook).  Measures the free
// stack of the calling task in O(1) (stack pointer against the stack start); with at least cfg::kIdfLogMinFreeStack
// left the line is formatted, otherwise its raw format text is stored unformatted and counted (Z-546: sys_evt and
// other small system stacks).  Returns the number of characters handled.
int idf_vprintf(const char *fmt, va_list args)
{
  const uintptr_t sp = reinterpret_cast<uintptr_t>(esp_cpu_get_sp());
  const uintptr_t start = reinterpret_cast<uintptr_t>(pxTaskGetStackStart(nullptr));
  if (logring::idf_log_can_format(sp, start, cfg::kIdfLogMinFreeStack))
  {
    return idf_format_and_emit(fmt, args);
  }
  s_idf_raw.fetch_add(1, std::memory_order_relaxed);
  const size_t len = strnlen(fmt, cfg::kLogTextMax + 32);
  emit_idf_line(fmt, len);
  return static_cast<int>(len);
}

} // namespace

namespace
{

// Replays a valid tail of the previous run (log_tail::should_replay: never after a power-on) as "previous boot:" lines
// and clears the region, so a later reset without a new tail replays nothing.  From init() after the ring is ready.
void replay_tail()
{
  if constexpr (kTailBytes > 0)
  {
    const esp_reset_reason_t why = esp_reset_reason();
    const bool power_on = why == ESP_RST_POWERON || why == ESP_RST_BROWNOUT;
    if (log_tail::should_replay(s_tail.h, s_tail.text, sizeof s_tail.text, power_on))
    {
      s_prev_tail.present = true;
      s_prev_tail.lines = s_tail.h.lines;
      s_prev_tail.reason = s_tail.h.reason;
      LOGI(kTag, "previous boot: %u lines before the restart (%s)", static_cast<unsigned>(s_tail.h.lines),
           supervisor::restart_reason_name(static_cast<supervisor::RestartReason>(s_tail.h.reason)));
      char line[kTailLineCap];
      std::size_t pos = 0;
      while (log_tail::next_line(s_tail.h, s_tail.text, sizeof s_tail.text, pos, line, sizeof line))
      {
        LOGI(kTag, "previous boot: %s", line);
      }
    }
    log_tail::clear(s_tail.h);
  }
}

} // namespace

// Initialises the log ring (the console is started by the console task), then redirects ESP-IDF logging.
// Called once from setup() before any task starts.  Does NOT use psram::allocate for the ring buffer
// because psram::allocate calls LOGW on the SRAM fallback path, and s_ring is not initialised yet at
// that point: the log call would write to an uninitialised ring, causing undefined behaviour or a silent loss.  The
// own two-step allocation below is safe because it writes to s_ring only after init().
void init()
{
  if (s_mutex != nullptr)
  {
    return;
  }
  s_mutex = xSemaphoreCreateMutexStatic(&s_mutex_buf);
  Out::init();

  size_t slots = cfg::kLogSlots;
  size_t bytes = logring::LogRing::storage_size(slots, cfg::kLogTextMax);
  // Try PSRAM first; fall back to a smaller ring in internal RAM without logging (the ring is not
  // ready yet).  A board without PSRAM takes its whole ring (the board's log slots) from internal RAM by design.
  void *mem = heap_caps_malloc(bytes, psram::kCaps);
  const bool in_psram = psram::kEnabled && mem != nullptr;
  if constexpr (psram::kEnabled)
  {
    if (mem == nullptr)
    {
      slots = kFallbackSlots;
      bytes = logring::LogRing::storage_size(slots, cfg::kLogTextMax);
      mem = heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
  }
  if (mem != nullptr)
  {
    s_ring.init(mem, bytes, slots, cfg::kLogTextMax);
    // The ring is listed on the memory page as `slots` entries (the size includes the ring header).
    mem_registry::Usage ring;
    ring.bytes = static_cast<std::uint32_t>(bytes);
    ring.count = static_cast<std::uint32_t>(slots);
    mem_registry::set("log ring", kTag, in_psram ? mem_registry::Mem::Psram : mem_registry::Mem::Sram, ring);
    // Log the ring size when the ring is where the board puts it (PSRAM, or internal RAM on a board without PSRAM);
    // the internal fallback ring of a PSRAM board is tiny and psram::allocate warnings already tell PSRAM is short.
    if (in_psram || !psram::kEnabled)
    {
      LOGI(kTag, "log ring %u slots, %u B", static_cast<unsigned>(slots), static_cast<unsigned>(bytes));
    }
  }

  replay_tail();
  esp_log_set_vprintf(idf_vprintf);
  esp_log_level_set("*", ESP_LOG_INFO);
  for (const char *tag : kSilencedIdfTags)
  {
    esp_log_level_set(tag, ESP_LOG_NONE);
  }
}

// Starts the console task that drains the ring to the board's console (none without a console).  Called once from
// setup() after init().
void start_console()
{
  // A board without a console has no console task (and no logcon stack): the web log, telnet 23 and
  // /api/logs read the ring directly (read_since()).
  if constexpr (board::kConsole != board_model::Console::None)
  {
    if (s_console_task != nullptr)
    {
      return;
    }
    const cfg::TaskSpec &spec = cfg::kTaskLog;
    // Stack in PSRAM (cfg::kTaskLog.psram_stack, 0.2.7).
    if (!task_start::start(spec, console_task, nullptr, &s_console_task))
    {
      // Without the task emit() writes to the console directly; start it here (setup, core 1) so the log still
      // reaches the console.
      s_console_task = nullptr;
      Out::begin();
    }
  }
}

// Formats and emits one log entry at `level` with the given `tag` prefix.  The public API used by
// the LOGI/LOGW/... macros from core/log.h; call from any task, never from an ISR.
void write(Level level, const char *tag, const char *fmt, ...)
{
  if (level > s_min_level)
  {
    return;
  }
  char line[cfg::kLogTextMax + 1];
  int head = snprintf(line, sizeof(line), "%s: ", tag != nullptr ? tag : "app");
  if (head < 0)
  {
    return;
  }
  size_t used = static_cast<size_t>(head) < sizeof(line) ? static_cast<size_t>(head) : sizeof(line) - 1;
  va_list args;
  va_start(args, fmt);
  int body = vsnprintf(line + used, sizeof(line) - used, fmt, args);
  va_end(args);
  if (body > 0)
  {
    used += static_cast<size_t>(body);
    if (used > sizeof(line) - 1)
    {
      used = sizeof(line) - 1; // przycięte
    }
  }
  while (used > 0 && line[used - 1] == '\n')
  {
    --used;
  }
  emit(level, line, used);
}

// Reads at most `max_entries` log entries whose id is >= `since_id` and calls `visit` for each.
// Sets `*dropped` (when non-null) to the count of entries older than the ring oldest entry.
// Returns the id to use in the next call; acquires s_mutex with a cfg::kLogLockWaitMs timeout.
uint32_t read_since(uint32_t since_id, size_t max_entries, Visitor visit, void *ctx, uint32_t *dropped)
{
  if (dropped != nullptr)
  {
    *dropped = 0;
  }
  rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kLogLockWaitMs));
  if (!lock.locked() || !s_ring.ready())
  {
    return since_id;
  }
  // identyfikator "z przyszłości" = klient pamięta poprzednie uruchomienie panelu
  if (since_id > s_ring.next_id())
  {
    since_id = 0;
  }
  const uint32_t oldest = s_ring.oldest_id();
  if (dropped != nullptr && since_id != 0 && oldest != 0 && since_id < oldest)
  {
    *dropped = oldest - since_id;
  }
  uint32_t next = 0;
  s_ring.for_each_since(
      since_id,
      [&](const logring::EntryView &e) {
        Entry out{e.id, e.timestamp_ms, e.level, e.text, e.length};
        visit(out, ctx);
        next = e.id + 1;
      },
      max_entries);
  // brak nowych wpisów: klient dostaje bieżący licznik
  return next != 0 ? next : s_ring.next_id();
}

// Returns the count of entries dropped because the mutex was unavailable or the ring was not ready.
uint32_t lost_count()
{
  return s_lost.load(std::memory_order_relaxed);
}

// Returns the count of log lines the console skipped because the ring overwrote them first (0.2.7), or because no
// USB host was connected (USB console, Z-792).  Any task.
uint32_t uart_dropped_count()
{
  return s_console_dropped.load(std::memory_order_relaxed);
}

// Returns the count of ESP-IDF log lines stored as raw format text because the logging task's stack was too small
// to format them (Z-546).  Any task.
uint32_t idf_raw_count()
{
  return s_idf_raw.load(std::memory_order_relaxed);
}

// Sends the console TX buffer before a restart or deep sleep: UART0 blocks until all bytes are sent, the USB console
// waits at most cfg::kLogUsbFlushWaitMs.  Nothing while the console is not started (no console, or before the
// console task started it).
void flush()
{
  Out::flush();
}

// Copies every ring entry, oldest first, into the tail region (log_tail::append keeps the newest that fit) and seals
// it with `reason`.  Under s_mutex with its timeout; a timed-out lock or a ring that is not ready leaves an empty,
// unsealed region (nothing is replayed).  Nothing on a board without a tail.
void save_tail(uint8_t reason)
{
  if constexpr (kTailBytes > 0)
  {
    log_tail::clear(s_tail.h);
    rtos::MutexLock lock(s_mutex, pdMS_TO_TICKS(cfg::kLogLockWaitMs));
    if (!lock.locked() || !s_ring.ready())
    {
      return;
    }
    char line[kTailLineCap];
    s_ring.for_each_since(0, [&](const logring::EntryView &e) {
      const int n = snprintf(line, sizeof line, "%c %lu %.*s", level_char(e.level),
                             static_cast<unsigned long>(e.timestamp_ms), static_cast<int>(e.length), e.text);
      if (n > 0)
      {
        const std::size_t len =
            static_cast<std::size_t>(n) < sizeof line ? static_cast<std::size_t>(n) : sizeof line - 1;
        log_tail::append(s_tail.h, s_tail.text, sizeof s_tail.text, line, len);
      }
    });
    log_tail::seal(s_tail.h, s_tail.text, sizeof s_tail.text, reason);
  }
}

// The replay of this boot.
PrevTail prev_tail()
{
  return s_prev_tail;
}

} // namespace applog
