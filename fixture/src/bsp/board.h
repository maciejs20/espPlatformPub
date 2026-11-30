#pragma once

// The board constants the shared code reads (docs/contract.md, "Board spec"), from the only board of the fixture.  A
// product selects its spec here by build flags.  Only constants: include from any task.

#include "bsp/boards/fixture_s3/board_spec.h"

namespace board
{

inline constexpr const board_model::BoardSpec &kSpec = board_spec::fixture_s3::kBoard;
inline constexpr const board_model::Variant &kVariant = board_spec::fixture_s3::kVariant_n16r8;
inline constexpr const board_model::Features &kFeatures = kSpec.features;
inline constexpr const board_model::Limits &kLimits = board_spec::fixture_s3::kLimits_full;
inline constexpr board_model::Placement kPlacement{kFeatures.psram, !kFeatures.psram};
inline constexpr board_model::NetOffer kNetOffer = board_model::net_offer(kSpec);
constexpr int kUart0Tx = board_model::pin_of(kSpec, board_model::Role::Uart0Tx);
constexpr int kUart0Rx = board_model::pin_of(kSpec, board_model::Role::Uart0Rx);
constexpr board_model::Console kConsole = board_model::console_of(kSpec);

} // namespace board
