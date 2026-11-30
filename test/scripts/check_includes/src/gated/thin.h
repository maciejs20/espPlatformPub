#pragma once

// Fixture of the include check self-test: the thin header of feature "f"; it is checked as an always-built file, so
// its include of the gated library is an error.
#include "lib_gated.h"
