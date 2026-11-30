// Fixture of the include check self-test (scripts/build/check_targets.py include_self_test): an always-built file
// including a gated header (error), the thin header (allowed), a gated library (error, also through its .hpp
// wrapper), the library shared by "f" and "g" (error: not built while both are off) and an ungated library.
#include "gated/x.h"
#include "gated/thin.h"
#include "lib_gated.h"
#include "lib_gated.hpp"
#include "lib_any.h"
#include "free.h"
