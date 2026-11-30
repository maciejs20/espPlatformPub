#pragma once

// Pierścieniowy bufor wpisów dziennika o stałych slotach.
//
// Czysta logika (bez Arduino/FreeRTOS) – testowana na PC (test/native_log_ring).
// Klasa NIE jest bezpieczna wątkowo: synchronizację zapewnia warstwa wyżej
// (src/core/log.cpp, muteks).
//
// Każdy wpis zajmuje jeden slot: nagłówek + tekst o stałej pojemności.
// Dłuższy tekst jest przycinany. Gdy bufor jest pełny, nowy wpis zastępuje
// najstarszy. Identyfikatory rosną monotonicznie od 1 – klient (np. strona WWW)
// pobiera przyrostowo wpisy od `next_id()` zapamiętanego przy poprzednim odczycie.

#include <cstddef>
#include <cstdint>

namespace logring
{

// Entries a reader that expected entry `expected` missed when the oldest entry it got is `got` (the ring
// overwrote them meanwhile); 0 when nothing was skipped (0.2.7, UART console count).
inline uint32_t skipped(uint32_t expected, uint32_t got)
{
  return got > expected ? got - expected : 0;
}

// True when a log line may be formatted on the calling task's stack: the free stack between the stack pointer `sp`
// and the lowest stack address `stack_start` (the stack grows down) is at least `min_free` bytes.  False when `sp` is
// at or below `stack_start` (overflowed) or the start is unknown (0).  Z-546, ESP-IDF log hook.
inline bool idf_log_can_format(uintptr_t sp, uintptr_t stack_start, uint32_t min_free)
{
  return stack_start != 0 && sp > stack_start && sp - stack_start >= min_free;
}

// Outcome of one console line on a port whose host may stop reading (the USB-Serial-JTAG console, operator
// 2026-10-27, Z-792).
enum class ConsoleWrite : uint8_t
{
  Sent,    // the driver took the line (also a part of it: sending it again would repeat the part already taken)
  Retry,   // the driver had no room: the console task sends the same line again after a wait
  Dropped, // no host connected: the line is skipped and counted, so the console never waits for an absent reader
};

// Outcome of a console line of `len` bytes of which the non-blocking driver write took `accepted` bytes; with
// `host_connected` false the line is not written at all (Dropped, `accepted` ignored).
inline ConsoleWrite console_write_outcome(bool host_connected, size_t accepted, size_t len)
{
  if (!host_connected)
  {
    return ConsoleWrite::Dropped;
  }
  return accepted == 0 && len > 0 ? ConsoleWrite::Retry : ConsoleWrite::Sent;
}

struct EntryView
{
  uint32_t id;
  uint32_t timestamp_ms;
  uint8_t level;
  const char *text; // zakończony zerem
  uint16_t length;  // bez zera kończącego
};

class LogRing
{
public:
  // Rozmiar pamięci potrzebny dla `slots` slotów po `text_capacity` znaków
  // (bez zera kończącego, które jest doliczane).
  static size_t storage_size(size_t slots, size_t text_capacity);

  LogRing() = default;
  LogRing(const LogRing &) = delete;
  LogRing &operator=(const LogRing &) = delete;

  // `storage` musi mieć co najmniej storage_size(slots, text_capacity) bajtów,
  // wyrównanie do 4 bajtów i żyć dłużej niż obiekt. Zwraca false przy błędnych
  // parametrach (bufor pozostaje wtedy nieużywalny – push() nic nie robi).
  bool init(void *storage, size_t storage_bytes, size_t slots, size_t text_capacity);

  bool ready() const { return storage_ != nullptr; }

  // Dodaje wpis; zwraca nadany identyfikator (0 = bufor niezainicjowany).
  uint32_t push(uint32_t timestamp_ms, uint8_t level, const char *text, size_t length);

  // Wywołuje `visit(const EntryView&)` dla wpisów o id >= since_id, od najstarszego.
  // Zwraca liczbę odwiedzonych wpisów. `max_entries` = 0 oznacza brak limitu.
  template <typename Visitor>
  size_t for_each_since(uint32_t since_id, Visitor &&visit, size_t max_entries = 0) const
  {
    size_t visited = 0;
    for (size_t i = 0; i < count_; ++i)
    {
      const size_t slot = (oldest_ + i) % slots_;
      EntryView view = view_of(slot);
      if (view.id < since_id)
      {
        continue;
      }
      visit(view);
      ++visited;
      if (max_entries != 0 && visited >= max_entries)
      {
        break;
      }
    }
    return visited;
  }

  // Identyfikator, który dostanie następny wpis.
  uint32_t next_id() const { return next_id_; }
  // Identyfikator najstarszego przechowywanego wpisu (0 = pusty bufor).
  uint32_t oldest_id() const;
  size_t size() const { return count_; }
  size_t capacity() const { return slots_; }
  size_t text_capacity() const { return text_capacity_; }

  // Usuwa wpisy; numeracja trwa dalej (klienci nie dostaną starych id ponownie).
  void clear();

private:
  struct SlotHeader
  {
    uint32_t id;
    uint32_t timestamp_ms;
    uint16_t length;
    uint8_t level;
    uint8_t reserved;
  };

  uint8_t *slot_ptr(size_t slot) const { return storage_ + slot * slot_bytes_; }
  EntryView view_of(size_t slot) const;

  uint8_t *storage_ = nullptr;
  size_t slots_ = 0;
  size_t text_capacity_ = 0;
  size_t slot_bytes_ = 0;
  size_t oldest_ = 0; // indeks slotu z najstarszym wpisem
  size_t count_ = 0;
  uint32_t next_id_ = 1;
};

} // namespace logring
