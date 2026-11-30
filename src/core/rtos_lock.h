#pragma once

// Strażnicy muteksów FreeRTOS (RAII) – jedna implementacja dla wszystkich modułów.
// Zasada projektu: muteks bierzemy wyłącznie przez te klasy (nigdy ręczne
// xSemaphoreTake/Give), a czas oczekiwania jest zawsze ograniczony tam, gdzie
// blokada mogłaby zatrzymać zadanie pilnowane przez watchdog.

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace rtos
{

// Muteks z limitem czasu – zawsze sprawdzić `locked()`.
class MutexLock
{
public:
  MutexLock(SemaphoreHandle_t m, TickType_t wait) : m_(m), ok_(m != nullptr && xSemaphoreTake(m, wait) == pdTRUE) {}
  ~MutexLock()
  {
    if (ok_)
    {
      xSemaphoreGive(m_);
    }
  }
  MutexLock(const MutexLock &) = delete;
  MutexLock &operator=(const MutexLock &) = delete;

  bool locked() const { return ok_; }

private:
  SemaphoreHandle_t m_;
  bool ok_;
};

// Muteks rekurencyjny z limitem czasu – zawsze sprawdzić `locked()`.
class RecursiveLock
{
public:
  RecursiveLock(SemaphoreHandle_t m, TickType_t wait)
      : m_(m), ok_(m != nullptr && xSemaphoreTakeRecursive(m, wait) == pdTRUE)
  {
  }
  ~RecursiveLock()
  {
    if (ok_)
    {
      xSemaphoreGiveRecursive(m_);
    }
  }
  RecursiveLock(const RecursiveLock &) = delete;
  RecursiveLock &operator=(const RecursiveLock &) = delete;

  bool locked() const { return ok_; }

private:
  SemaphoreHandle_t m_;
  bool ok_;
};

} // namespace rtos
