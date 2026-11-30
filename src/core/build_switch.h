#pragma once

// Compile-time switches a build sets in its source flags, read only through the constants below under `if constexpr`
// (never by #if in other files).  Constants only: use from any task.
//
// PLATFORM_STARTUP_PORTAL: the startupPortal self-registration (src/net/startup_portal/).  Off unless the build sets
// -DPLATFORM_STARTUP_PORTAL=1 in its source flags, e.g. from the environment of a private build
// (PLATFORMIO_BUILD_SRC_FLAGS); op. 2026-11-02: an image released to the public has it off and its code not compiled
// in.  The feature table entry "startup_portal" of scripts/build/features_base.py leaves src/net/startup_portal/ out
// of every other build, and check_targets.py rejects the flag in a tracked ini file (docs/contract.md section 21).
// The same flag marks a private build (kPrivateBuild, since 0.51.0): op. 2026-11-26, a public image offers only the
// generic notifier format; the zteBridge order format (notify_transport.h ZteFormat) is linked only into a private
// build (docs/contract.md section 31).

#ifndef PLATFORM_STARTUP_PORTAL
#define PLATFORM_STARTUP_PORTAL 0
#endif

namespace build_switch
{

// True in a private build (never released to the public): the startupPortal registration and the zteBridge
// notifier format are compiled in.
inline constexpr bool kPrivateBuild = PLATFORM_STARTUP_PORTAL != 0;
// True when the build has the startupPortal registration.
inline constexpr bool kStartupPortal = kPrivateBuild;

} // namespace build_switch
