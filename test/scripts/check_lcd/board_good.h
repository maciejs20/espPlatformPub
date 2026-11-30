// Fixture of the check_targets.py LCD literal rule (Z-874 A1-12): every LCD constant read from the board spec.
#pragma once
constexpr uint32_t kLcdPclkHz = kDisplay.lcd_pclk_hz;
constexpr bool kLcdPclkActiveNeg = kDisplay.lcd_pclk_active_neg;
constexpr int kLcdHsync = board_model::pin_of(kSpec, board_model::Role::LcdHsync);
