// HTTPS client of the notification channels szybkisms.pl and Pushover (docs/contract.md §31, port of the source's
// HTTPS task): its own task runs one request at a time for the notifier's owner task, which reaches it through the
// https::HttpPort of the channel hook (begin() hands a request over, take() returns its outcome once). The request
// runs here, never in the owner task or httpd: a name lookup, a TCP connect, a TLS handshake and a gateway that thinks
// for seconds would stall them. esp_http_client verifies the server certificate with the certificate bundle.
//
// Every step is bounded and fed: the name is looked up in the tcpip thread and polled every kPollMs with a feed
// (getaddrinfo() would block for the whole lwIP retry series; esp-tls then finds the name in the lwIP cache). The
// client runs non-blocking (`is_async`), so no call waits for a whole TLS record or handshake: esp_http_client_open()
// returns ESP_ERR_HTTP_EAGAIN while the TCP connect (one select of at most cfg::kNotifyHttpsStepMs) or the handshake
// is not done and is called again after the socket became readable; a write that sent nothing is tried again; a read
// that found no complete record returns -ESP_ERR_HTTP_EAGAIN. Outcomes as the Node transport: no name, no connection
// or no TLS, a connect and handshake not done within cfg::kNotifyHttpsConnectMs and any other failure before the
// reply header: NoConnection; the limit of the request passed first: Timeout; a reply: its status and at most
// https::kReplyMax + 1 body bytes, a read error after the header keeping the status with an empty body. No redirect,
// no keep-alive. The hook and the connection check live in notify_https_channel.cpp.
//
// Threads: the HTTPS task; begin() and take() from the owner task (the slot under s_lock, moves only); start_https()
// from the start task. Never logs a header, a body or a URL (tokens, the number and the user key travel in them).
// Compiled only with notify/notify_https_product.h.

#if __has_include("notify/notify_product.h") && __has_include("notify/notify_https_product.h")

// Arduino first: its IPAddress declares INADDR_NONE, which lwIP's inet.h (via esp_http_client.h) defines as a macro.
#include <Arduino.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <esp_tls_errors.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <lwip/dns.h>
#include <lwip/ip_addr.h>
#include <lwip/sockets.h>
#include <lwip/tcpip.h>

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>

#include "app/app_config.h"
#include "core/log.h"
#include "core/rtos_lock.h"
#include "core/sockets.h"
#include "core/supervisor.h"
#include "core/task_start.h"
#include "https_channels.h"
#include "https_transport.h"
#include "notify/notify_internal.h"

namespace notify
{

namespace
{

constexpr const char *kTag = "notify_https";
constexpr TickType_t kLockWait = pdMS_TO_TICKS(cfg::kNotifyLockWaitMs);
// The socket service of the HTTPS task in the product's list (one request at a time).
constexpr sockets::Service kSocketService = sockets::service_named("NotifyHttps");
static_assert(kSocketService != sockets::Service::Count, "the product's socket list needs the service NotifyHttps");
// TLS opens a TCP connection: an active TCP open must not run on a PSRAM stack (lwIP core locking, ISN hook).
static_assert(!cfg::kTaskNotifyHttps.psram_stack, "the HTTPS task needs an internal stack");
// Longest host name looked up: the gateways are api.szybkisms.pl and api.pushover.net; DNS allows 253.
constexpr std::size_t kHostMax = 253;
// The name lookup in the tcpip thread is polled this often, and a write that sent nothing is tried again after it,
// each with a feed (as the portal client's lookup).
constexpr uint32_t kPollMs = 50;
// The reply, and the socket between two open calls, are waited for in slices of 1 s with a feed between them (the
// gateway may think for seconds).
constexpr uint32_t kSliceMs = 1000;
// Idle wake of the task for its feed while no request waits; far under the watchdog.
constexpr uint32_t kIdleMs = 1000;
// The TLS computation of one non-blocking handshake step (ECDHE and the chain verification of the certificate bundle)
// on the S3 at 240 MHz: about 1 s, 2 s with margin (source estimate, not measured).
constexpr uint32_t kTlsCpuMs = 2000;
// Receive and send buffers of the client: the request line and the longest header (`Authorization: Bearer` with a
// 256-character token) fit one send buffer; above the 1 KB malloc threshold, so both come from PSRAM.
constexpr int kBufferBytes = 1536;
// Between two feeds run at most one readiness wait (a slice) and one open call (its connect select and a handshake
// step's computation); the connect limit spans several fed calls.
static_assert(kSliceMs + cfg::kNotifyHttpsStepMs + kTlsCpuMs < cfg::kWdtTimeoutMs,
              "a wait and an open call of the HTTPS task must end between two feeds");
static_assert(kIdleMs < cfg::kWdtTimeoutMs, "the HTTPS task feeds in time while idle");
static_assert(cfg::kNotifyHttpsConnectMs > cfg::kNotifyHttpsStepMs, "the connect limit spans fed open calls");

// The request slot: the owner writes `request` and `asked`, the task takes the request and writes the outcome; all
// under s_lock.
struct Slot
{
  uint32_t asked = 0; // id of the last request handed over
  uint32_t taken = 0; // id of the last request the task took
  bool busy = false;  // the task runs a request
  bool ready = false; // `outcome` belongs to `asked` and was not taken
  https::HttpRequest request;
  https::HttpOutcome outcome;
};


StaticSemaphore_t s_lock_buf;
SemaphoreHandle_t s_lock = nullptr;
Slot s_slot;                          // guarded by s_lock
TaskHandle_t s_task = nullptr;        // written once by start_https() before s_running
std::atomic<bool> s_running{ false }; // the start task writes once; the owner reads
supervisor::Task s_wdt_task{};        // written once by start_https() before the task runs
supervisor::Stage s_wdt_stage{};      // written once by start_https() before the task runs

// The name lookup in flight (the pattern of the portal client's lookup): s_host and s_gen are written by the task only
// while no start is pending (s_started == s_gen); the tcpip thread reads them in on_start() and writes s_started
// (after lwIP copied the name), s_found and s_done.
char s_host[kHostMax + 1] = {};
std::atomic<uint32_t> s_gen{ 0 };
std::atomic<uint32_t> s_started{ 0 };
std::atomic<uint32_t> s_done{ 0 };
std::atomic<bool> s_found{ false };

// Monotonic milliseconds since start.
int64_t mono_ms()
{
  return esp_timer_get_time() / 1000;
}

// Milliseconds left until `deadline`, 0 when it has passed.
uint32_t left_until(int64_t deadline)
{
  return https::left_until(deadline, mono_ms());
}

// Feeds the task's watchdog entry.
void feed()
{
  supervisor::feed(s_wdt_task);
}

// A NoConnection outcome with its reason.
https::HttpOutcome no_connection(const char *detail)
{
  https::HttpOutcome outcome;
  outcome.kind = https::HttpOutcome::Kind::NoConnection;
  outcome.detail = detail;
  return outcome;
}

// A NoConnection outcome naming the failed step, the error and the socket errno (no part of the request).
https::HttpOutcome failed_step(const char *step, esp_err_t err, int socket_errno)
{
  char detail[96];
  std::snprintf(detail, sizeof detail, "%s failed: %s (errno %d)", step, esp_err_to_name(err), socket_errno);
  return no_connection(detail);
}

// A Timeout outcome: the request ran out of time before a complete reply.
https::HttpOutcome timed_out()
{
  https::HttpOutcome outcome;
  outcome.kind = https::HttpOutcome::Kind::Timeout;
  return outcome;
}

// Records the answer of lookup `gen`; an answer of an older lookup (given up) is dropped. tcpip thread.
void finish_lookup(uint32_t gen, bool found)
{
  if (gen != s_gen.load())
  {
    return;
  }
  s_found.store(found);
  s_done.store(gen);
}

// lwIP DNS callback (tcpip thread): the answer of the lookup whose generation travels in `arg`.
void on_found(const char *, const ip_addr_t *addr, void *arg)
{
  finish_lookup(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arg)), addr != nullptr);
}

// Starts the lookup in the tcpip thread (the lwIP DNS client may only be called there): a cached name answers at once,
// an unknown one later through on_found(), anything else fails at once.
void on_start(void *arg)
{
  const uint32_t gen = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arg));
  ip_addr_t addr;
  const err_t err = dns_gethostbyname(s_host, &addr, on_found, arg);
  s_started.store(gen);
  if (err != ERR_INPROGRESS)
  {
    finish_lookup(gen, err == ERR_OK);
  }
}

// Looks `host` up into the lwIP cache, polled every kPollMs with a feed until it answers or `deadline` passes. True
// when found.
bool resolve(std::string_view host, int64_t deadline)
{
  if (host.empty() || host.size() > kHostMax || s_started.load() != s_gen.load())
  {
    return false;
  }
  std::memcpy(s_host, host.data(), host.size());
  s_host[host.size()] = '\0';
  const uint32_t gen = s_gen.load() + 1;
  s_gen.store(gen);
  if (tcpip_callback(on_start, reinterpret_cast<void *>(static_cast<uintptr_t>(gen))) != ERR_OK)
  {
    s_started.store(gen); // never started: a later lookup must not wait for it
    return false;
  }
  while (s_done.load() != gen)
  {
    if (left_until(deadline) == 0)
    {
      return false;
    }
    feed();
    vTaskDelay(pdMS_TO_TICKS(kPollMs));
  }
  return s_found.load();
}

// Gives the client the step limit or the time left, whichever is shorter, and feeds the watchdog before the next
// blocking call. False when the deadline has passed.
bool next_step(esp_http_client_handle_t client, int64_t deadline, uint32_t step_ms)
{
  const uint32_t left = left_until(deadline);
  if (left == 0)
  {
    return false;
  }
  feed();
  return esp_http_client_set_timeout_ms(client, static_cast<int>(left < step_ms ? left : step_ms)) == ESP_OK;
}

// Waits until the client's socket is readable, at most a slice or the time left to `deadline`; a short poll while it
// has no socket yet. The caller feeds after it.
void wait_readable(esp_http_client_handle_t client, int64_t deadline)
{
  const uint32_t left = left_until(deadline);
  const uint32_t wait_ms = left < kSliceMs ? left : kSliceMs;
  const int fd = esp_http_client_get_socket(client);
  if (fd < 0)
  {
    vTaskDelay(pdMS_TO_TICKS(kPollMs));
    return;
  }
  fd_set readable;
  FD_ZERO(&readable);
  FD_SET(fd, &readable);
  timeval tv = {};
  tv.tv_sec = static_cast<time_t>(wait_ms / 1000u);
  tv.tv_usec = static_cast<suseconds_t>((wait_ms % 1000u) * 1000u);
  select(fd + 1, &readable, nullptr, nullptr, &tv);
}

// Sets the headers of `request` in the order given, then `Connection: close`. ESP_OK, else the first failure
// (ESP_ERR_NO_MEM): a request without one of them (e.g. its token) must not go out.
esp_err_t set_headers(esp_http_client_handle_t client, const https::HttpRequest &request)
{
  for (const https::Header &header : request.headers)
  {
    const esp_err_t set = esp_http_client_set_header(client, header.name.c_str(), header.value.c_str());
    if (set != ESP_OK)
    {
      return set;
    }
  }
  // The reply ends at the peer close when it carries neither a length nor chunks.
  return esp_http_client_set_header(client, "Connection", "close");
}

// Creates the non-blocking client of `request` (method, certificate bundle, no redirect, no keep-alive) with the
// first step limit; the headers are set by set_headers(). nullptr without memory.
esp_http_client_handle_t make_client(const https::HttpRequest &request, int64_t deadline)
{
  const uint32_t left = left_until(deadline);
  esp_http_client_config_t config = {};
  config.url = request.url.c_str();
  config.method = request.method == https::HttpMethod::Post ? HTTP_METHOD_POST : HTTP_METHOD_GET;
  // The first open's limit is the select of the TCP connect in every later open call (esp-tls keeps it).
  config.timeout_ms = static_cast<int>(left < cfg::kNotifyHttpsStepMs ? left : cfg::kNotifyHttpsStepMs);
  config.disable_auto_redirect = true;
  config.keep_alive_enable = false;
  config.buffer_size = kBufferBytes;
  config.buffer_size_tx = kBufferBytes;
  config.addr_type = HTTP_ADDR_TYPE_INET; // the address the lookup put in the lwIP cache
  config.crt_bundle_attach = esp_crt_bundle_attach;
  config.is_async = true; // non-blocking socket: no call waits for a whole record (file header)
  return esp_http_client_init(&config);
}

// Connects (TCP and TLS) and sends the request header: esp_http_client_open() called again while it answers
// ESP_ERR_HTTP_EAGAIN, after the socket became readable, until cfg::kNotifyHttpsConnectMs from `start` (NoConnection)
// or the deadline (Timeout), whichever comes first. Nothing when connected, else the outcome.
std::optional<https::HttpOutcome> open_connection(esp_http_client_handle_t client, int length, int64_t start,
                                                  int64_t deadline)
{
  const int64_t connect_deadline = start + cfg::kNotifyHttpsConnectMs;
  const bool connect_first = connect_deadline <= deadline;
  const int64_t limit = connect_first ? connect_deadline : deadline;
  for (;;)
  {
    if (!next_step(client, limit, cfg::kNotifyHttpsStepMs))
    {
      return connect_first ? no_connection("connect timed out") : timed_out();
    }
    const esp_err_t opened = esp_http_client_open(client, length);
    if (opened == ESP_OK)
    {
      return std::nullopt;
    }
    if (opened != ESP_ERR_HTTP_EAGAIN)
    {
      const int socket_errno = esp_http_client_get_errno(client);
      if (socket_errno == ENFILE || socket_errno == EMFILE)
      {
        sockets::failed(kSocketService);
      }
      return failed_step("connect", opened, socket_errno);
    }
    wait_readable(client, limit);
  }
}

// Whether a write result means "nothing went out now, try again": 0 (the socket was not writable in time) or the TLS
// layer's want-read or want-write of a non-blocking socket.
bool write_again(int written)
{
  return https::want_again(written, ESP_TLS_ERR_SSL_WANT_READ, ESP_TLS_ERR_SSL_WANT_WRITE) !=
         https::WriteAgain::None;
}

// Connects and sends the request with its body; between every two calls a feed and the deadline. Nothing when sent,
// else the outcome.
std::optional<https::HttpOutcome> send_request(esp_http_client_handle_t client, const https::HttpRequest &request,
                                               int64_t start, int64_t deadline)
{
  const int length = static_cast<int>(request.body.size());
  if (std::optional<https::HttpOutcome> failed = open_connection(client, length, start, deadline))
  {
    return failed;
  }
  for (int sent = 0; sent < length;)
  {
    if (!next_step(client, deadline, cfg::kNotifyHttpsStepMs))
    {
      return timed_out();
    }
    const int written = esp_http_client_write(client, request.body.data() + sent, length - sent);
    if (write_again(written))
    {
      vTaskDelay(pdMS_TO_TICKS(kPollMs));
      continue;
    }
    if (written < 0)
    {
      return failed_step("send", ESP_ERR_HTTP_WRITE_DATA, esp_http_client_get_errno(client));
    }
    sent += written;
  }
  return std::nullopt;
}

// Waits for the reply header in fed slices. Nothing when it came, else the outcome.
std::optional<https::HttpOutcome> read_header(esp_http_client_handle_t client, int64_t deadline)
{
  for (;;)
  {
    if (!next_step(client, deadline, kSliceMs))
    {
      return timed_out();
    }
    const int64_t fetched = esp_http_client_fetch_headers(client);
    if (fetched == -ESP_ERR_HTTP_EAGAIN)
    {
      continue;
    }
    if (fetched < 0)
    {
      const int socket_errno = esp_http_client_get_errno(client);
      return left_until(deadline) == 0 ? timed_out() : failed_step("reply", ESP_ERR_HTTP_FETCH_HEADER, socket_errno);
    }
    return std::nullopt;
  }
}

// Reads the reply body into `body`, at most https::kReplyMax + 1 bytes, in fed slices. Nothing when it ended (or a
// read failed: the status stays with an empty body), a Timeout when the deadline passed first.
std::optional<https::HttpOutcome> read_body(esp_http_client_handle_t client, std::string &body, int64_t deadline)
{
  constexpr std::size_t kMost = https::kReplyMax + 1;
  body.reserve(kMost);
  while (body.size() < kMost)
  {
    if (!next_step(client, deadline, kSliceMs))
    {
      return timed_out();
    }
    const std::size_t had = body.size();
    body.resize(kMost);
    const int got = esp_http_client_read(client, body.data() + had, static_cast<int>(kMost - had));
    body.resize(had + (got > 0 ? static_cast<std::size_t>(got) : 0));
    if (got == -ESP_ERR_HTTP_EAGAIN)
    {
      continue;
    }
    if (got < 0)
    {
      if (left_until(deadline) == 0)
      {
        return timed_out();
      }
      body.clear();
      return std::nullopt;
    }
    if (got == 0)
    {
      return std::nullopt;
    }
  }
  return std::nullopt;
}

// One request: the lookup, the client and its headers, the request, the reply header and the body; the socket is
// counted while the client exists.
https::HttpOutcome exchange(const https::HttpRequest &request)
{
  const int64_t start = mono_ms();
  const int64_t deadline = start + request.timeout_ms;
  if (!resolve(https::host_of(request.url), deadline))
  {
    return no_connection("name lookup failed");
  }
  esp_http_client_handle_t client = make_client(request, deadline);
  if (client == nullptr)
  {
    return no_connection("no memory for the HTTPS client");
  }
  const esp_err_t headers = set_headers(client, request);
  if (headers != ESP_OK)
  {
    // Logged without the header (it may carry a token); the attempt ends as one without connection.
    LOGE(kTag, "request headers not set: %s", esp_err_to_name(headers));
    esp_http_client_cleanup(client);
    return failed_step("headers", headers, 0);
  }
  sockets::opened(kSocketService);
  std::optional<https::HttpOutcome> failed = send_request(client, request, start, deadline);
  if (!failed.has_value())
  {
    failed = read_header(client, deadline);
  }
  https::HttpOutcome outcome;
  if (!failed.has_value())
  {
    outcome.kind = https::HttpOutcome::Kind::Reply;
    outcome.reply.status = esp_http_client_get_status_code(client);
    failed = read_body(client, outcome.reply.body, deadline);
  }
  feed();
  esp_http_client_close(client);
  esp_http_client_cleanup(client);
  sockets::closed(kSocketService);
  return failed.has_value() ? std::move(*failed) : std::move(outcome);
}

// Takes the request handed over, if any, into `request`; true when one was taken (the slot is then busy).
bool take_request(https::HttpRequest &request, uint32_t &id)
{
  const rtos::MutexLock lock(s_lock, kLockWait);
  if (!lock.locked() || s_slot.taken == s_slot.asked)
  {
    return false;
  }
  request = std::move(s_slot.request);
  id = s_slot.asked;
  s_slot.taken = id;
  s_slot.busy = true;
  return true;
}

// Hands the outcome of request `id` back; waits for the lock in fed slices (its holders only move data).
void hand_back(uint32_t id, https::HttpOutcome &&outcome)
{
  for (;;)
  {
    const rtos::MutexLock lock(s_lock, kLockWait);
    if (lock.locked())
    {
      s_slot.busy = false;
      s_slot.ready = id == s_slot.asked;
      if (s_slot.ready)
      {
        s_slot.outcome = std::move(outcome);
      }
      return;
    }
    feed();
  }
}

// The task: never returns.
void task(void *)
{
  supervisor::register_task(s_wdt_task);
  supervisor::mark(s_wdt_task, s_wdt_stage);
  sockets::prepare_task();
  for (;;)
  {
    feed();
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(kIdleMs));
    https::HttpRequest request;
    uint32_t id = 0;
    if (take_request(request, id))
    {
      hand_back(id, exchange(request));
    }
  }
}

// The port the channel hook uses (https_transport.h, contract in its header).
class HttpsPort : public https::HttpPort
{
public:
  // Hands `request` to the task, dropping an outcome not taken; false when the task is not running, still runs a
  // request (one the transport gave up on) or the slot lock stayed busy.
  bool begin(const https::HttpRequest &request) override
  {
    if (!s_running.load())
    {
      return false;
    }
    {
      const rtos::MutexLock lock(s_lock, kLockWait);
      if (!lock.locked() || s_slot.busy)
      {
        return false;
      }
      s_slot.request = request;
      s_slot.asked += 1;
      s_slot.ready = false;
    }
    xTaskNotifyGive(s_task);
    return true;
  }

  // The outcome of the request begun last, once; nothing while it runs or while the lock is held (no wait).
  std::optional<https::HttpOutcome> take() override
  {
    const rtos::MutexLock lock(s_lock, 0);
    if (!lock.locked() || !s_slot.ready)
    {
      return std::nullopt;
    }
    s_slot.ready = false;
    return std::move(s_slot.outcome);
  }
};

HttpsPort s_port;

} // namespace

// See notify.h.
bool start_https(supervisor::Task task_id, supervisor::Stage stage)
{
  s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
  internal::https_init_check();
  s_wdt_task = task_id;
  s_wdt_stage = stage;
  // The client's own lines repeat per attempt and per wait slice; the outcome is logged once by the runtime.
  esp_log_level_set("HTTP_CLIENT", ESP_LOG_NONE);
  esp_log_level_set("esp-tls", ESP_LOG_NONE);
  esp_log_level_set("transport_base", ESP_LOG_NONE);
  if (!task_start::start(cfg::kTaskNotifyHttps, task, nullptr, &s_task))
  {
    LOGE(kTag, "task not started: notifications over szybkisms.pl and Pushover end without connection");
    return false;
  }
  s_running.store(true);
  return true;
}

namespace internal
{

// See notify_internal.h.
https::HttpPort &https_port()
{
  return s_port;
}

} // namespace internal

} // namespace notify

#endif
