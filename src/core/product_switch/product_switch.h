#pragma once

// Cross-product switch (op. 2026-11-02, docs/contract.md "Cross-product switch"): the first boot after the other
// product was installed by OTA erases that product's NVS namespaces and LittleFS paths, then stores this product's id;
// an update within one product changes nothing.  The data of the products comes from the product header
// core/product_switch_product.h; the decision from lib/core/core_product_switch.
//
// check() once in setup(), after core_fs::init() and before boot_marker::check() (NVS is initialised by the Arduino
// core before setup()).  loopTask only; no state shared with other tasks.

namespace product_switch
{

// Reads the stored product id, erases another product's data when this boot follows a switch (every erased namespace
// and path logged at error level) and writes this product's id once nothing is left to erase.  A failed step leaves
// the id unwritten, so the next boot repeats the erase.  Feeds the watchdog while removing files.  loopTask (setup).
void check();

} // namespace product_switch
