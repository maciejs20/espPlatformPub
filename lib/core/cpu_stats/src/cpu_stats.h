#pragma once

// Obciążenie procesora z liczników czasu zadań FreeRTOS (run-time stats).
//
// Licznik każdego zadania rośnie o czas, przez który zadanie działało (µs,
// 32 bity – przepełnienie co ok. 71 min). Obciążenie w oknie = przyrost
// licznika / długość okna; 1000 promili = cały jeden rdzeń. Przyrosty liczone
// modulo 2^32, więc przepełnienie między próbkami nie przeszkadza, o ile okno
// jest krótsze niż ok. 71 min.
//
// Czas przerwań FreeRTOS dolicza zadaniu, które przerwały – obciążenie zadania
// zawiera więc przerwania, które trafiły w jego czas (np. przerwanie ekranu
// RGB doliczane jest najczęściej zadaniu bezczynności rdzenia).
//
// Czysta logika – testowana na PC (test/native/core/test_cpu_stats).

#include <cstddef>
#include <cstdint>

namespace cpustats
{

constexpr uint16_t kFullCore = 1000; // promile jednego rdzenia

struct Sample
{
  uint32_t id = 0;         // unikalny numer zadania (FreeRTOS xTaskNumber)
  uint32_t runtime_us = 0; // licznik czasu działania zadania
};

struct Load
{
  uint32_t id = 0;
  uint16_t permille = 0;
};

// Promile `busy_us` w oknie `elapsed_us`, ograniczone do kFullCore; okno 0 -> 0.
uint16_t permille(uint32_t busy_us, uint32_t elapsed_us);

// Obciążenie zadań obecnych w obu próbkach (dopasowanie po `id`). Zadania bez
// poprzedniej próbki (nowe) są pomijane – nie ma dla nich punktu odniesienia.
// Wynik w `out` (najwyżej `capacity` pozycji, kolejność jak w `now`); zwraca liczbę pozycji.
size_t compute(const Sample *prev, size_t prev_count, const Sample *now, size_t now_count, uint32_t elapsed_us,
               Load *out, size_t capacity);

// Malejąco po obciążeniu, przy równym – rosnąco po `id` (stała kolejność).
void sort_desc(Load *items, size_t count);

// Whether the periodic sample should run (Z-200): only while someone looks at the load.  `viewed` = the load was
// requested at least once, `last_view_ms` = time of the last request, `now_ms` = now (wrapping millisecond
// clock).  True when the last request is at most `window_ms` old.
bool sampling_wanted(bool viewed, uint32_t last_view_ms, uint32_t now_ms, uint32_t window_ms);

// Keeps the longest duration seen (Z-200 measurements): stores `value` in `max` and returns true when it is
// longer than the stored maximum (the caller logs only then); false and `max` unchanged otherwise.
bool note_max(uint32_t &max, uint32_t value);

// Whether the task list of the last full walk (`cached` tasks) may be read task by task instead of a new full walk
// (Z-771: the full walk measures the free stack of every task inside the kernel lock, about 5 ms): true when it holds
// tasks and the kernel still counts the same number of tasks (`live`).
bool cache_usable(size_t cached, size_t live);

// Whether one task of the cached list is still the same task: the handle found by its name is the cached handle
// (`same_handle`) and the task number read through it (`read_id`) is the cached one (`cached_id`; a new task of that
// name in the memory of a deleted one has a new number).  false means a full walk.
bool entry_current(bool same_handle, uint32_t cached_id, uint32_t read_id);

// Load of one core in per mille: kFullCore minus the load of its idle task, the task numbered `idle_id` among the
// `count` loads of the window.  `idle_known` false (the idle task was not in the sample) or an idle task without a
// load counts as idle 0, so the core shows full load.
uint16_t core_permille(const Load *loads, size_t count, bool idle_known, uint32_t idle_id);

// Core a task is pinned to for the JSON: `core` as reported by the kernel, -1 when it equals `no_affinity` (the
// kernel's "any core" value).
int8_t pinned_core(int32_t core, int32_t no_affinity);

} // namespace cpustats
