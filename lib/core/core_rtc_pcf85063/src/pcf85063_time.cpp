// PCF85063 time block <-> UTC epoch and the start check of Control_1 (pcf85063_time.h); the BCD and civil-date
// helpers are the shared ones of core_rtc_time (rtc_time.h).

#include "pcf85063_time.h"

namespace rtc_time
{

namespace
{

constexpr int kFirstYear = 2000;
// Seconds register bit 7: OS, the oscillator stopped.
constexpr uint8_t kOsBit = 0x80;

} // namespace

// See pcf85063_time.h.
bool decode(const uint8_t (&reg)[kRegCount], int64_t &epoch)
{
  if ((reg[0] & kOsBit) != 0)
  {
    return false;
  }
  const int yy = bcd_value(reg[6], 0xFF);
  const Fields f{ yy < 0 ? -1 : kFirstYear + yy, bcd_value(reg[5], 0x1F), bcd_value(reg[3], 0x3F),
                  bcd_value(reg[2], 0x3F), bcd_value(reg[1], 0x7F), bcd_value(reg[0], 0x7F), 0 };
  return fields_to_epoch(f, epoch);
}

// See pcf85063_time.h.
void encode(int64_t epoch, uint8_t (&reg)[kRegCount])
{
  const Fields f = epoch_to_fields(epoch);
  reg[0] = bcd_byte(f.second);
  reg[1] = bcd_byte(f.minute);
  reg[2] = bcd_byte(f.hour);
  reg[3] = bcd_byte(f.day);
  reg[4] = static_cast<uint8_t>(f.weekday);
  reg[5] = bcd_byte(f.month);
  reg[6] = bcd_byte(f.year - kFirstYear);
}

// See pcf85063_time.h.  SR always reads 0 and CIE is not used by the panel, so only the four checked bits decide a
// write.
// Retry of the RUN write while attempts remain and the last one failed.
bool run_write_retry(uint8_t attempts_done, bool last_ok)
{
  return !last_ok && attempts_done < kRunWriteAttempts;
}

// See pcf85063_time.h.
Control1Check check_control1(uint8_t ctrl1, bool cap_12p5pf)
{
  Control1Check c{};
  c.value = cap_12p5pf ? kCtrl1CapSel : uint8_t{ 0 };
  const uint8_t checked = kCtrl1ExtTest | kCtrl1Stop | kCtrl1Mode12h | kCtrl1CapSel;
  c.write = (ctrl1 & checked) != c.value;
  c.time_trusted = (ctrl1 & (kCtrl1ExtTest | kCtrl1Stop | kCtrl1Mode12h)) == 0;
  return c;
}

} // namespace rtc_time
