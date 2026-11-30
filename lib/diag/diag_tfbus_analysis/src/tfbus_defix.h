#pragma once

// Start condition of a passive TF-Bus receiver on the DE hardware fix of an RS-485 transceiver: listening may start
// only when the product's user declared the fix (a pull-down from the DE pin to GND on the MCU side, so DE stays low
// while the pin floats from power-on until the receive-only hold, tfbus_hold.h) AND the start-up read confirmed it
// (the DE pin read LOW with the internal pull-up on, tfbus_defix_read.h).  A pull-down the MCU cannot see (fitted on
// the bus side of an isolator) reads HIGH and is not enough.  The declaration setting is optional (0.35.0): a product
// without one passes `declared` = true and decides from the read alone; the setting and the user texts belong to the
// product (docs/contract.md, TF-Bus receiver).
//
// Pure logic, tested in test/native/diag/test_tfbus_defix.  No state: any thread.

#include <cstdint>

namespace diag_tfbus_analysis
{

// Result of the start-up read of the DE pin.
enum class DeMeasure : uint8_t
{
  NotChecked = 0, // not read (no DE pin on the board, or the read failed)
  Low,            // read LOW against the internal pull-up: the pull-down is fitted
  High,           // read HIGH: no pull-down on the MCU side
};

// Why a start is refused.
enum class DeRefusal : uint8_t
{
  None = 0,    // start allowed
  NotDeclared, // the fix is not declared
  Missing,     // declared, but the read found no pull-down
  NotChecked,  // declared, but the pin could not be read
};

// Refusal for declaration `declared` and read result `m`: None only for declared and Low; an undeclared board is
// refused first (NotDeclared), whatever the read.
DeRefusal de_refusal(bool declared, DeMeasure m);

// JSON name of `m` ("not_checked", "low", "high").
const char *de_measure_name(DeMeasure m);

// JSON name of `r` ("none", "not_declared", "missing", "not_checked").
const char *de_refusal_name(DeRefusal r);

} // namespace diag_tfbus_analysis
