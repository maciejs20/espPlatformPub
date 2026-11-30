// Start condition of a passive TF-Bus receiver on the DE hardware fix (see tfbus_defix.h).

#include "tfbus_defix.h"

namespace diag_tfbus_analysis
{

// Declaration first, then the read.
DeRefusal de_refusal(bool declared, DeMeasure m)
{
  if (!declared)
  {
    return DeRefusal::NotDeclared;
  }
  switch (m)
  {
  case DeMeasure::Low: return DeRefusal::None;
  case DeMeasure::High: return DeRefusal::Missing;
  case DeMeasure::NotChecked: break;
  }
  return DeRefusal::NotChecked;
}

// JSON names of the read results.
const char *de_measure_name(DeMeasure m)
{
  switch (m)
  {
  case DeMeasure::Low: return "low";
  case DeMeasure::High: return "high";
  case DeMeasure::NotChecked: break;
  }
  return "not_checked";
}

// JSON names of the refusals.
const char *de_refusal_name(DeRefusal r)
{
  switch (r)
  {
  case DeRefusal::None: return "none";
  case DeRefusal::NotDeclared: return "not_declared";
  case DeRefusal::Missing: return "missing";
  case DeRefusal::NotChecked: break;
  }
  return "not_checked";
}

} // namespace diag_tfbus_analysis
