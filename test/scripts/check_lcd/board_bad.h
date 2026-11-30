// Fixture of the check_targets.py LCD literal rule (Z-874 A1-12): two numeric LCD constants, one from the spec.
#pragma once
constexpr uint32_t kLcdPclkHz = 16000000;
constexpr bool kLcdPclkActiveNeg = true;
constexpr uint32_t kLcdHsyncPulse = kDisplay.hsync_pulse;
// constexpr uint32_t kLcdVsyncBack = 8;  (a comment is not code)
