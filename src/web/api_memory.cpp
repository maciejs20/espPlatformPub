// Memory routes of the web API (docs/api.md, page "Pamięć", operator 2026-10-13):
// GET /api/memory - internal SRAM and PSRAM heap figures with the named blocks of core/mem_registry (sorted
// by size, plus the unattributed rest), the code and constants of the image copied to PSRAM (XIP) with the pages
// saved by the assets partition (D-47), the flash: partition table, app images, LittleFS, NVS and assets use, and
// the task stacks with their memory (0.2.7), the LVGL own pool (0.2.14), the per-object state of the CLU
// script with its internal-RAM part (0.2.38), the boot memory breakdown (core/mem_steps, Z-515), at the top level
// the internal figures, thresholds and low states of /api/status "memory" (LITE stage 4c), and the largest
// internal-RAM drop of one request of every route (Z-743).  The "psram" object has the same keys on every board: 0
// figures and no blocks without PSRAM.  The reply is streamed in sections (Z-743, web/json_reply).
// GET /api/memory/heap - one page of the used internal heap blocks (address, size) from an address on (Z-742): two
// walks before and after an MQTT session list the blocks the session leaves behind.
// Read-only, no login, like GET /api/status.
// The registry rows are copied under its lock into a PSRAM work block, then sorted and printed unlocked.

#include <esp_flash.h>
#include <esp_heap_caps.h>
#include <esp_image_format.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <nvs.h>

#include <cstdio>
#include <cstring>

#include "app/app_config.h"
#include "core/fs/fs.h"
#include "core/heap_timing.h"
#include "core/log.h"
#include "core/mem_registry.h"
#include "core/mem_steps.h"
#include "core/psram.h"
#include "core/supervisor.h"
#include "core/task_start.h"
#include "heap_page.h"
#include "mem_registry_model.h"
#include "web/api_memory_figures.h"
#include "web/hooks.h"
#include "web/http_util.h"
#include "web/json_reply.h"
#include "web/memory_product.h"
#include "web/routes.h"

namespace web
{
namespace
{

constexpr const char *kTag = "api";
// App partitions whose image size is kept (the table has two OTA slots; room for a factory and a test one).
constexpr std::size_t kMaxAppImages = 4;
// Characters of a subtype written as a number (0x + 2 hex digits + NUL).
constexpr std::size_t kHexLen = 8;
// Rows of the task stack list: every task of the product's list (task_start::kKnownStacks, 20 B each on the httpd
// stack; 13 in the largest product, 2026-11-18).
constexpr std::size_t kMaxStacks = task_start::kKnownStacks;
static_assert(kMaxStacks <= 24, "the stack rows stay a small part of the httpd stack frame");

// Rows of the registry copy and the two sorted views, one PSRAM block per request.
struct Work
{
  mem_registry::Entry rows[cfg::kMemRegistryEntries];
  const mem_registry::Entry *view[cfg::kMemRegistryEntries];
  // Copy of the boot memory breakdown (core/mem_steps, Z-515).
  mem_registry::BootStep steps[mem_registry::BootSteps::kCap];
};

// Image size of one app partition, read once per run (an image only changes by an OTA update, which
// restarts the panel).  Written and read by the httpd task only.
struct AppImage
{
  std::uint32_t address;
  std::uint32_t length;
  bool valid;
};
AppImage s_images[kMaxAppImages] = {};
std::size_t s_image_count = 0;
// The NVS statistics failure was logged (once per run; the page shows the missing figures).
bool s_nvs_logged = false;

// Heap figures and the sorted rows of one memory kind as member `key` of the open object: total, free, largest free
// block, minimum free since boot, used, listed and unattributed bytes, then the blocks one element at a time.
[[gnu::noinline]] void fill_heap(JsonReply &r, const char *key, std::uint32_t caps, mem_registry::Mem mem, Work &w,
                                  std::size_t rows)
{
  r.open_object(key);
  JsonObject o = r.doc().to<JsonObject>();
  const std::size_t total = heap_caps_get_total_size(caps);
  const std::size_t free = heap_caps_get_free_size(caps);
  o["total"] = total;
  o["free"] = free;
  // Timed walk (heap_timing.h): one site for both memory kinds of this page.
  static heap_timing::Site s_site{"api_memory largest"};
  o["largest"] = heap_timing::largest_free_block(caps, s_site);
  o["min_free"] = heap_caps_get_minimum_free_size(caps);
  const std::size_t used = total > free ? total - free : 0;
  o["used"] = used;
  const std::size_t n = mem_registry::sort_view(w.rows, rows, mem, w.view, cfg::kMemRegistryEntries);
  const std::uint64_t listed = mem_registry::listed_bytes(w.view, n);
  o["listed"] = listed;
  o["unattributed"] = mem_registry::unattributed(used, listed);
  r.put();
  r.open_array("blocks");
  for (std::size_t i = 0; i < n; ++i)
  {
    const mem_registry::Entry &e = *w.view[i];
    JsonObject b = r.doc().to<JsonObject>();
    b["name"] = static_cast<const char *>(e.name);
    b["owner"] = static_cast<const char *>(e.owner);
    b["bytes"] = e.bytes;
    b["count"] = e.count;
    // Optional fields only where they mean something (smaller answer).
    if (e.item_bytes != 0)
    {
      b["item_bytes"] = e.item_bytes;
    }
    if (e.max_count != 0)
    {
      b["max_count"] = e.max_count;
    }
    if (e.limit != 0)
    {
      b["peak"] = e.peak;
      b["limit"] = e.limit;
    }
    r.put_element();
  }
  r.close();
}

// Code and constants of the image and the PSRAM pages their XIP copies take.
[[gnu::noinline]] void fill_xip(JsonObject o)
{
  const mem_registry::ImageSections s = mem_registry::image_sections();
  o["page_bytes"] = mem_registry::kXipPageBytes;
  o["text_bytes"] = s.text_end - s.text_start;
  o["rodata_bytes"] = s.rodata_end - s.rodata_start;
  o["text_in_psram"] = s.text_in_psram;
  o["rodata_in_psram"] = s.rodata_in_psram;
  const std::uint32_t text_pages = s.text_in_psram ? mem_registry::xip_pages(s.text_start, s.text_end) : 0;
  const std::uint32_t rodata_pages = s.rodata_in_psram ? mem_registry::xip_pages(s.rodata_start, s.rodata_end) : 0;
  o["text_pages"] = text_pages;
  o["rodata_pages"] = rodata_pages;
  o["bytes"] = static_cast<std::uint64_t>(text_pages + rodata_pages) * mem_registry::kXipPageBytes;
  // Data the product reads from flash outside rodata: the pages rodata would take with it, i.e. the PSRAM the move
  // saves.
  const std::uint32_t moved = memory_moved_rodata_bytes();
  const std::uint32_t saved =
      s.rodata_in_psram ? mem_registry::xip_pages_saved(s.rodata_start, s.rodata_end, moved) : 0;
  o["assets_moved_bytes"] = moved;
  o["rodata_pages_saved"] = saved;
  o["rodata_pages_before"] = rodata_pages + saved;
  o["saved_bytes"] = static_cast<std::uint64_t>(saved) * mem_registry::kXipPageBytes;
}

// Cached image of the app partition `p`: read with esp_image_get_metadata (segment headers, no hash) on the
// first request; a failure is logged once and cached as invalid.  nullptr when the cache is full.
const AppImage *app_image(const esp_partition_t *p, supervisor::WdtRequestGuard &wdt)
{
  for (std::size_t i = 0; i < s_image_count; ++i)
  {
    if (s_images[i].address == p->address)
    {
      return &s_images[i];
    }
  }
  if (s_image_count >= kMaxAppImages)
  {
    return nullptr;
  }
  wdt.feed();
  const esp_partition_pos_t pos = {p->address, p->size};
  esp_image_metadata_t meta = {};
  const esp_err_t err = esp_image_get_metadata(&pos, &meta);
  if (err != ESP_OK)
  {
    LOGI(kTag, "memory: no app image in %s (%s)", p->label, esp_err_to_name(err));
  }
  AppImage &img = s_images[s_image_count++];
  img = AppImage{p->address, err == ESP_OK ? meta.image_len : 0, err == ESP_OK};
  return &img;
}

// Type and subtype of `p` by name, the subtype as a number when it has no ESP-IDF name.
void fill_partition_kind(JsonObject o, const esp_partition_t *p)
{
  const auto type = static_cast<std::uint8_t>(p->type);
  const auto subtype = static_cast<std::uint8_t>(p->subtype);
  const char *type_name = mem_registry::partition_type_name(type);
  const char *sub_name = mem_registry::partition_subtype_name(type, subtype);
  char hex[kHexLen];
  if (type_name != nullptr)
  {
    o["type"] = type_name;
  }
  else
  {
    std::snprintf(hex, sizeof hex, "0x%02x", type);
    o["type"] = static_cast<const char *>(hex);
  }
  if (sub_name != nullptr)
  {
    o["subtype"] = sub_name;
  }
  else
  {
    std::snprintf(hex, sizeof hex, "0x%02x", subtype);
    o["subtype"] = static_cast<const char *>(hex);
  }
}

// One partition: label, kind, offset, size; an app slot with its image and the running mark, the LittleFS
// partition with its cached use and the age of that figure, the assets partition with the size of its image.
void fill_partition(JsonObject o, const esp_partition_t *p, const esp_partition_t *running,
                    supervisor::WdtRequestGuard &wdt)
{
  o["label"] = static_cast<const char *>(p->label);
  fill_partition_kind(o, p);
  o["offset"] = p->address;
  o["size"] = p->size;
  if (p->type == ESP_PARTITION_TYPE_APP)
  {
    o["running"] = running != nullptr && running->address == p->address;
    const AppImage *img = app_image(p, wdt);
    if (img != nullptr && img->valid)
    {
      o["image_bytes"] = img->length;
    }
    return;
  }
  if (memory_fill_partition(o, p->label))
  {
    return;
  }
  // The cached figure of the app loop's walk, with its age (Z-752: no file system walk in the reply).
  core_fs::Usage fs;
  if (std::strcmp(p->label, core_fs::partition_label()) == 0 && core_fs::usage(fs))
  {
    o["fs_total"] = fs.total;
    o["fs_used"] = fs.used;
    o["fs_age_s"] = fs.age_s;
  }
}

// NVS entry statistics of the default partition; a failure is logged once and leaves the object out.
void fill_nvs(JsonObject flash)
{
  nvs_stats_t st = {};
  const esp_err_t err = nvs_get_stats(nullptr, &st);
  if (err != ESP_OK)
  {
    if (!s_nvs_logged)
    {
      s_nvs_logged = true;
      LOGW(kTag, "memory: nvs_get_stats failed (%s)", esp_err_to_name(err));
    }
    return;
  }
  JsonObject o = flash["nvs"].to<JsonObject>();
  o["used_entries"] = st.used_entries;
  o["free_entries"] = st.free_entries;
  o["total_entries"] = st.total_entries;
  o["namespaces"] = st.namespace_count;
}

// "flash": chip size, every partition in table order (one element at a time), the NVS statistics, the assets
// partition.
[[gnu::noinline]] void fill_flash(JsonReply &r, supervisor::WdtRequestGuard &wdt)
{
  r.open_object("flash");
  JsonDocument &d = r.doc();
  std::uint32_t chip = 0;
  const esp_err_t err = esp_flash_get_size(nullptr, &chip);
  if (err == ESP_OK)
  {
    d["chip_bytes"] = chip;
    r.put();
  }
  const esp_partition_t *running = esp_ota_get_running_partition();
  r.open_array("partitions");
  esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr);
  while (it != nullptr)
  {
    fill_partition(d.to<JsonObject>(), esp_partition_get(it), running, wdt);
    r.put_element();
    it = esp_partition_next(it);
  }
  r.close();
  fill_nvs(d.to<JsonObject>());
  r.put();
  memory_extra_flash(r);
  r.close();
}

// "stacks": the task stacks of the firmware (0.2.7), one element each: name, configured size, memory and the least
// free stack since boot (also as stack_free, with stack_low against the board threshold; never low for a task that
// does not run, Z-766).
[[gnu::noinline]] void fill_stacks(JsonReply &r)
{
  task_start::StackInfo stacks[kMaxStacks];
  const std::size_t n = task_start::stacks(stacks, kMaxStacks);
  r.open_array("stacks");
  for (std::size_t i = 0; i < n; ++i)
  {
    JsonObject o = r.doc().to<JsonObject>();
    o["name"] = stacks[i].name;
    o["bytes"] = stacks[i].bytes;
    o["running"] = stacks[i].running;
    o["psram"] = stacks[i].in_psram;
    o["min_free"] = stacks[i].min_free;
    // Same names as the task rows of /api/status (LITE stage 4c).
    o["stack_free"] = stacks[i].min_free;
    o["stack_low"] = mem_health::task_stack_low(stacks[i].running, stacks[i].min_free, cfg::kMemThresholds);
    r.put_element();
  }
  r.close();
}

// Boot memory breakdown (Z-515): one row per start step in the order the steps ended (name, owner module, internal
// bytes taken, internal free and largest free block after it), one element each, and the rows lost to a full table
// or a lock timeout.
[[gnu::noinline]] void fill_boot_steps(JsonReply &r, Work &w)
{
  std::uint32_t dropped = 0;
  const std::size_t n = mem_steps::copy(w.steps, mem_registry::BootSteps::kCap, dropped);
  r.open_array("boot_steps");
  for (std::size_t i = 0; i < n; ++i)
  {
    JsonObject o = r.doc().to<JsonObject>();
    o["name"] = w.steps[i].name;
    o["owner"] = w.steps[i].owner;
    o["bytes"] = w.steps[i].taken;
    o["free_after"] = w.steps[i].free_after;
    o["largest_after"] = w.steps[i].largest_after;
    r.put_element();
  }
  r.close();
  r.doc()["boot_steps_dropped"] = dropped;
  r.put();
}

// "web_replies" (Z-743): every registered route that answered at least once with the largest drop of the internal
// free RAM during one of its requests since boot (method, path, bytes), in registration order.
[[gnu::noinline]] void fill_web_replies(JsonReply &r)
{
  r.open_array("web_replies");
  RoutePeak peak;
  for (std::size_t i = 0; route_peak(i, peak); ++i)
  {
    if (peak.peak == 0)
    {
      continue;
    }
    JsonObject o = r.doc().to<JsonObject>();
    o["method"] = peak.method;
    o["uri"] = peak.uri;
    o["peak"] = peak.peak;
    r.put_element();
  }
  r.close();
}

// The product's object memory figures (web/hooks.h), then the registry counters.
[[gnu::noinline]] void fill_objects_registry(JsonReply &r, const mem_registry::Counters &counters)
{
  JsonDocument &d = r.doc();
  memory_extra_objects(d);
  JsonObject reg = d["registry"].to<JsonObject>();
  reg["ready"] = counters.ready;
  reg["in_psram"] = counters.in_psram;
  reg["tracked"] = counters.tracked;
  reg["dropped"] = counters.dropped;
  reg["rows_left_out"] = counters.rows_left_out;
  reg["missed"] = counters.missed;
  r.put();
}

// GET /api/memory.  The first request reads the app image headers (a few flash reads per slot), hence the
// request watchdog guard.  Streamed in sections in the order of the reply (Z-743); every section is filled by a
// [[gnu::noinline]] function, so only one section's locals sit on the httpd stack at a time.
esp_err_t handle_memory(httpd_req_t *req)
{
  if (!allow_read(req))
  {
    return send_error(req, 401, kReadRefusedText);
  }
  supervisor::WdtRequestGuard wdt("http_memory");
  const psram::Array<Work> block = psram::make_array<Work>(1);
  if (!block)
  {
    return send_error(req, 503, "Brak pamięci na odpowiedź");
  }
  Work &work = block[0];
  mem_registry::Counters counters;
  const std::size_t rows = mem_registry::copy(work.rows, cfg::kMemRegistryEntries, counters);
  JsonReply r(req, 200);
  // The internal figures and thresholds of /api/status "memory" at the top level (LITE stage 4c).
  fill_internal_memory(r.doc().to<JsonObject>());
  r.put();
  fill_heap(r, "sram", MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, mem_registry::Mem::Sram, work, rows);
  r.close();
  fill_heap(r, "psram", psram::kHeapCaps, mem_registry::Mem::Psram, work, rows);
  fill_xip(r.doc()["xip"].to<JsonObject>());
  r.put();
  memory_extra_pool(r); // the product's memory pool section, if any (web/hooks.h)
  r.close();
  fill_flash(r, wdt);
  fill_stacks(r);
  fill_objects_registry(r, counters);
  fill_boot_steps(r, work);
  fill_web_replies(r);
  return r.finish();
}

// Walker of GET /api/memory/heap: offers every used block to the page (runs under the heap lock: no allocation, no
// log).  Always goes on.
bool add_used_block(walker_heap_into_t, walker_block_info_t block, void *user)
{
  if (block.used)
  {
    static_cast<heap_page::Page *>(user)->add(reinterpret_cast<std::uintptr_t>(block.ptr),
                                              static_cast<std::uint32_t>(block.size));
  }
  return true;
}

// GET /api/memory/heap?from=<address, decimal>: up to cfg::kHeapPageBlocks used internal blocks at or above the
// address, in address order, as [address, size] pairs; "bytes" of every used block at or above it; "next" the
// address of the next page, 0 on the last page.  The page buffer is taken before the walk (the walk holds the heap
// lock).
esp_err_t handle_heap(httpd_req_t *req)
{
  if (!allow_read(req))
  {
    return send_error(req, 401, kReadRefusedText);
  }
  const std::uint32_t from = query_u32(req, "from", 0);
  const psram::Array<heap_page::Block> buf = psram::make_array<heap_page::Block>(cfg::kHeapPageBlocks);
  if (!buf)
  {
    return send_error(req, 503, "Brak pamięci na odpowiedź");
  }
  heap_page::Page page(buf.get(), cfg::kHeapPageBlocks, from);
  static heap_timing::Site s_site{"api_memory heap"};
  heap_timing::walk(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, add_used_block, &page, s_site);
  JsonReply r(req, 200);
  r.doc()["from"] = from;
  r.put();
  r.open_array("blocks");
  for (std::size_t i = 0; i < page.count(); ++i)
  {
    JsonArray pair = r.doc().to<JsonArray>();
    pair.add(static_cast<std::uint32_t>(page.at(i).addr));
    pair.add(page.at(i).size);
    r.put_element();
  }
  r.close();
  r.doc()["bytes"] = page.bytes();
  r.doc()["next"] = static_cast<std::uint32_t>(page.next());
  r.put();
  return r.finish();
}

} // namespace

// Registers GET /api/memory and GET /api/memory/heap.
void register_memory(httpd_handle_t server)
{
  static const httpd_uri_t route = {"/api/memory", HTTP_GET, handle_memory, nullptr};
  static const httpd_uri_t heap = {"/api/memory/heap", HTTP_GET, handle_heap, nullptr};
  register_route(server, route);
  register_route(server, heap);
}

} // namespace web
