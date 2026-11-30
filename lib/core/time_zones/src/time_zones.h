#pragma once

// Strefy czasowe panelu: ta sama lista co enum cechy CLU 23 TimeZone w Object Managerze
// (opis klasy clu_ZWAVE_2, D-23). Indeks jest wartością cechy i polem `time_zone` ustawień.
//
// Czysta logika (bez Arduino/ESP-IDF), test natywny test/native/test_time_zones.
// Reguły POSIX dobrane z bazy IANA – treści `timezone_lut` CLU w dumpie nie ma (hipoteza, D-23).
// Dane stałe – wolno wołać z dowolnego wątku.

#include <cstddef>
#include <cstdint>

namespace time_zones
{

constexpr std::uint32_t kCount = 28;
constexpr std::uint32_t kDefault = 0; // Europe/Warsaw

// nullptr, gdy indeks spoza tablicy.
const char *name(std::uint32_t index);
const char *rule(std::uint32_t index);

bool valid(std::int64_t index);

// Indeks strefy o dokładnie tej regule POSIX; kDefault, gdy żadna nie pasuje.
std::uint32_t from_rule(const char *posix_rule);

} // namespace time_zones
