// JSON object of the CPU load result (see cpu_load_json.h): the field order and types are the status reply format
// products already serve, so a change here changes every product's reply.

#include "cpu_load_json.h"

namespace cpuload
{

// See cpu_load_json.h.
void fill_json(JsonObject o, const Snapshot &s, CoreLabel label)
{
  if (!s.read_ok)
  {
    o["busy"] = true;
    return;
  }
  if (!s.valid)
  {
    return;
  }
  o["window_ms"] = s.window_ms;
  JsonArray cores = o["cores_permille"].to<JsonArray>();
  JsonArray labelled = o["cores"].to<JsonArray>();
  uint8_t core = 0;
  for (uint16_t p : s.core_permille)
  {
    cores.add(p);
    JsonObject row = labelled.add<JsonObject>();
    row["core"] = core;
    if (label != nullptr)
    {
      row["label"] = label(core);
    }
    row["permille"] = p;
    if (s.avg_valid)
    {
      JsonObject avg = row["avg_permille"].to<JsonObject>();
      for (size_t w = 0; w < cpustats::kAvgWindows; ++w)
      {
        avg[kAvgKeys[w]] = s.avg_permille[core][w];
      }
      row["avg_covered_s"] = s.avg_covered_s;
    }
    ++core;
  }
  JsonArray tasks = o["tasks"].to<JsonArray>();
  for (size_t i = 0; i < s.task_count && i < kTopTasks; ++i)
  {
    JsonObject t = tasks.add<JsonObject>();
    t["name"] = static_cast<const char *>(s.tasks[i].name);
    t["core"] = s.tasks[i].core;
    t["prio"] = s.tasks[i].prio;
    t["permille"] = s.tasks[i].permille;
  }
}

} // namespace cpuload
