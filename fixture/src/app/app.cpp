// Start order and app loop of the fixture product: the shared code alone (docs/contract.md, "Start order").  Built to
// prove that the shared tree compiles and links without any product feature; never flashed.  loopTask.

#include <Arduino.h>
#include <esp_heap_caps.h>

#include "app/app_config.h"
#include "bsp/board.h"
#include "core/board_status.h"
#include "core/config_store.h"
#include "core/cpu_load.h"
#include "core/flash_io.h"
#include "core/fs/fs.h"
#include "core/log.h"
#include "core/mem_registry.h"
#include "core/mem_steps.h"
#include "core/product_switch/product_switch.h"
#include "core/supervisor.h"
#include "net/net.h"
#include "notify/notify.h"
#include "notify/notify_product.h"
#include "web/http_server.h"
#include "web/wifi_setup.h"

// Starts the shared modules in the order a product keeps.
void setup()
{
  supervisor::watch_early_setup();
  if constexpr (board::kFeatures.psram)
  {
    heap_caps_malloc_extmem_enable(cfg::kMallocExtmemThreshold);
  }
  mem_registry::init();
  mem_steps::init();
  applog::init();
  board_status::init();
  supervisor::early_init();
  // Before the first task with a PSRAM stack (logcon, started by start_console).
  if (flash_io::start(supervisor::Task::FlashIo, supervisor::RestartReason::FlashIo) && flash_io::kNeeded)
  {
    supervisor::expect_task(supervisor::Task::FlashIo);
  }
  applog::start_console();
  config_store::init(supervisor::settings_defaults());
  core_fs::init();
  product_switch::check();
  notify::init();
  // Only with the HTTPS channels (contract 31): fixture-s3-n16r8-nohttps has no start_https() definition.
  if constexpr (notify::kHttpsChannels)
  {
    if (notify::start_https(supervisor::Task::NotifyHttps, supervisor::Stage::NotifyHttps))
    {
      supervisor::expect_task(supervisor::Task::NotifyHttps);
    }
  }
  cpu_load::init();
  if (net::start())
  {
    supervisor::expect_task(supervisor::Task::Net);
  }
  if (supervisor::web_mode() != supervisor::WebMode::Off)
  {
    web::start();
  }
  supervisor::setup_done();
}

// One pass of the app loop.
void loop()
{
  supervisor::feed(supervisor::Task::App);
  supervisor::tick();
  web::apply_client_limit();
  web::liveness_step();
  web::wifi_setup_step();
  vTaskDelay(pdMS_TO_TICKS(100));
}
