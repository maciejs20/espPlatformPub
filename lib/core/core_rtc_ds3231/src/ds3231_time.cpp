// DS3231 time block <-> UTC epoch and the start check of Control/Status (ds3231_time.h); the BCD and civil-date
// helpers are the shared ones of core_rtc_time (rtc_time.h).

#include "ds3231_time.h"

namespace rtc_time::ds3231
{

namespace
{

constexpr int kFirstYear = 2000;

} // namespace

// See ds3231_time.h.  Every Control bit but EOSC is kept: alarms, square wave and temperature conversion stay as the
// chip has them (the panel uses none).
StatusCheck check_status(uint8_t control, uint8_t status, uint8_t hours)
{
  StatusCheck c{};
  c.control = static_cast<uint8_t>(control & ~kControlEosc);
  c.write = (control & kControlEosc) != 0;
  c.time_trusted = (status & kStatusOsf) == 0 && !c.write && (hours & kHours12h) == 0;
  return c;
}

// See ds3231_time.h.
bool decode(const uint8_t (&reg)[kRegCount], int64_t &epoch)
{
  if ((reg[2] & kHours12h) != 0 || (reg[5] & kMonthCentury) != 0)
  {
    return false;
  }
  const int day_of_week = bcd_value(reg[3], 0x07);
  if (day_of_week < 1 || day_of_week > 7 || (reg[3] & 0xF8) != 0)
  {
    return false;
  }
  const int yy = bcd_value(reg[6], 0xFF);
  const Fields f{ yy < 0 ? -1 : kFirstYear + yy, bcd_value(reg[5], 0x1F), bcd_value(reg[4], 0x3F),
                  bcd_value(reg[2], 0x3F), bcd_value(reg[1], 0x7F), bcd_value(reg[0], 0x7F), day_of_week - 1 };
  return fields_to_epoch(f, epoch);
}

// See ds3231_time.h.
void encode(int64_t epoch, uint8_t (&reg)[kRegCount])
{
  const Fields f = epoch_to_fields(epoch);
  reg[0] = bcd_byte(f.second);
  reg[1] = bcd_byte(f.minute);
  reg[2] = bcd_byte(f.hour);
  reg[3] = static_cast<uint8_t>(f.weekday + 1);
  reg[4] = bcd_byte(f.day);
  reg[5] = bcd_byte(f.month);
  reg[6] = bcd_byte(f.year - kFirstYear);
}

} // namespace rtc_time::ds3231
