// Fixture of the include check self-test: a file of the gated directory may include its own gate's library and headers
// and a library its gate shares (libs_any).
#include "lib_gated.h"
#include "gated/x.h"
#include "lib_any.h"
