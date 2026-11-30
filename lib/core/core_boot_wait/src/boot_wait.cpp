// Serial wait decision at start (boot_wait.h).

#include "boot_wait.h"

namespace boot_wait
{

// Only power-on and a USB reset wait; a stored project of the CLU emulation skips that wait.
Decision decide(Reset reset, bool clu, bool project_stored)
{
  if (reset == Reset::Other)
  {
    return Decision::NoWait;
  }
  return clu && project_stored ? Decision::SkipProject : Decision::Wait;
}

} // namespace boot_wait
