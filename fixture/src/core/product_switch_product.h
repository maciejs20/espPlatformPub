#pragma once

// Product data of the cross-product switch (docs/contract.md, "Cross-product switch"): the fixture's own id and one
// made-up other product, so the shared code compiles and its compile-time check runs.  Constants only, any task.

#include "product_switch_decide.h"

namespace product_switch
{

// Id of this product, stored in NVS after a start that left nothing of another product.
inline constexpr const char *kOwnId = "fixture";

// NVS namespaces and LittleFS paths of the made-up other product.
inline constexpr const char *kPeerNamespaces[] = {"peer_cfg", "peer_keys"};
inline constexpr const char *kPeerPaths[] = {"/peer"};

// Every other product whose data a switch from it erases.
inline constexpr Product kOthers[] = {{"peer", kPeerNamespaces, kPeerPaths}};

} // namespace product_switch
