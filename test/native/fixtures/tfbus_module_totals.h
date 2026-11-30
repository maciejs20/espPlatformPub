#pragma once

// Per-address totals of a 27.8 h passive capture of a 24-module TF-Bus (2026-11-01/02; the whole-run module table a
// passive receiver wrote at the end of its last capture file): requests addressed to the module, valid first replies,
// MissingReply errors, the controller's retries and the other errors with its request as context.  A window without a
// valid reply is polls - replies (a missed reply or a damaged part instead).  No serials (the capture started without
// a controller start).  Data for the native tests of diag_tfbus_monitor: the two dimmers at 12 and 14 miss about
// 0.33 % and 0.29 % of their windows, which is normal (no warning below 1 %).

#include <cstdint>

namespace capture
{

// Totals of one address.
struct ModuleTotals
{
  uint8_t addr;
  uint32_t polls;
  uint32_t replies;
  uint32_t missed;
  uint32_t retries;
  uint32_t other;
};

// Length of the run in seconds (first to last transaction).
inline constexpr uint32_t kTotalsRunS = 100142;

// The 24 addresses of the run.
inline constexpr ModuleTotals kModuleTotals[24] = {
    {1, 762333, 762333, 0, 0, 0},       {2, 762376, 762376, 0, 0, 0},       {3, 762390, 762389, 1, 1, 0},
    {4, 762409, 762409, 0, 0, 6},       {5, 762802, 762780, 0, 22, 22},     {6, 762241, 762237, 0, 4, 4},
    {7, 762226, 762203, 0, 23, 26},     {8, 762213, 762213, 0, 0, 0},       {9, 774877, 774876, 0, 0, 1},
    {10, 762344, 762344, 0, 0, 0},      {11, 762432, 762432, 0, 0, 0},      {12, 764758, 762230, 2528, 2528, 3},
    {13, 766300, 766300, 0, 0, 0},      {14, 764566, 762322, 2244, 2244, 0}, {15, 762485, 762465, 1, 20, 19},
    {16, 762666, 762650, 0, 16, 16},    {17, 764446, 764446, 0, 0, 0},      {18, 762268, 762268, 0, 0, 0},
    {19, 764226, 764226, 0, 0, 0},      {20, 762342, 762342, 0, 0, 0},      {21, 762400, 762400, 0, 0, 0},
    {22, 762454, 762453, 1, 1, 0},      {23, 762189, 762173, 0, 16, 16},    {24, 763175, 763162, 0, 13, 14},
};

} // namespace capture
