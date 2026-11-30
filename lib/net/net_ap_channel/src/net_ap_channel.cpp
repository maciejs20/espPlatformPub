// Channel choice of the configuration AP: score, pick and log lines (net_ap_channel.h, contract section 25).

#include "net_ap_channel.h"

#include <cstdio>
#include <initializer_list>

namespace ap_channel
{

namespace
{

// Returns the overlap factor of channels `a` and `b`: 5 - distance up to kOverlapSpan, else 0.
uint32_t overlap(uint8_t a, uint8_t b)
{
  const int d = a > b ? a - b : b - a;
  return d <= kOverlapSpan ? static_cast<uint32_t>(kOverlapSpan + 1 - d) : 0;
}

// Adds weight `w` of a signal on channel `ch` to every candidate score of `s`.
void add_channel(Survey &s, uint8_t ch, uint32_t w)
{
  for (size_t i = 0; i < kCandidateCount; ++i)
  {
    s.score[i] += w * overlap(ch, kCandidates[i]);
  }
}

// Returns the secondary channel of an HT40 record (0 when none or outside 1..kMaxChannel).
uint8_t secondary(const Seen &seen)
{
  const int ch = seen.primary + seen.second * static_cast<int>(kOverlapSpan);
  return seen.second != 0 && ch >= 1 && ch <= kMaxChannel ? static_cast<uint8_t>(ch) : 0;
}

// Returns the index of candidate `ch` in kCandidates, or kCandidateCount when it is none.
size_t index_of(uint8_t ch)
{
  for (size_t i = 0; i < kCandidateCount; ++i)
  {
    if (kCandidates[i] == ch)
    {
      return i;
    }
  }
  return kCandidateCount;
}

// Returns the length snprintf wrote into `out` of `cap` (0 on an error, cap - 1 when truncated).
size_t written(int n, size_t cap)
{
  if (n < 0 || cap == 0)
  {
    return 0;
  }
  return static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : cap - 1;
}

} // namespace

// See net_ap_channel.h: dB above -100 dBm, at least 1, at most kWeightMax.
uint32_t weight(int rssi)
{
  const int w = rssi + 100;
  if (w < 1)
  {
    return 1;
  }
  return w > static_cast<int>(kWeightMax) ? kWeightMax : static_cast<uint32_t>(w);
}

// See net_ap_channel.h: weight times overlap on every candidate, for the primary and the HT40 secondary channel.
void add(Survey &s, const Seen &seen)
{
  if (seen.primary == 0 || seen.primary > kMaxChannel)
  {
    return;
  }
  const uint32_t w = weight(seen.rssi);
  add_channel(s, seen.primary, w);
  const uint8_t sec = secondary(seen);
  if (sec != 0)
  {
    add_channel(s, sec, w);
  }
  ++s.networks;
}

// See net_ap_channel.h: lowest score; ties to previous, fallback, lower channel.
uint8_t pick(const Survey &s, uint8_t previous, uint8_t fallback)
{
  uint32_t best = s.score[0];
  for (size_t i = 1; i < kCandidateCount; ++i)
  {
    best = s.score[i] < best ? s.score[i] : best;
  }
  for (const uint8_t pref : {previous, fallback})
  {
    const size_t i = index_of(pref);
    if (i < kCandidateCount && s.score[i] == best)
    {
      return pref;
    }
  }
  size_t i = 0;
  while (s.score[i] != best)
  {
    ++i;
  }
  return kCandidates[i];
}

// See net_ap_channel.h.
const char *fail_text(Fail f)
{
  switch (f)
  {
  case Fail::RadioBusy:
    return "radio busy";
  case Fail::StartRefused:
    return "scan start refused";
  case Fail::DriverFailed:
    return "driver reported a failure";
  case Fail::Timeout:
    return "timeout";
  case Fail::Aborted:
    return "aborted";
  }
  return "unknown";
}

// See net_ap_channel.h.
size_t format_chosen(const Survey &s, uint8_t ch, char *out, size_t cap)
{
  const int n = std::snprintf(out, cap, "AP channel %u chosen (score 1:%lu 6:%lu 11:%lu, %u networks seen)",
                              static_cast<unsigned>(ch), static_cast<unsigned long>(s.score[0]),
                              static_cast<unsigned long>(s.score[1]), static_cast<unsigned long>(s.score[2]),
                              static_cast<unsigned>(s.networks));
  return written(n, cap);
}

// See net_ap_channel.h.
size_t format_failed(uint8_t ch, Fail f, char *out, size_t cap)
{
  const int n = std::snprintf(out, cap, "AP channel %u (default): scan failed: %s", static_cast<unsigned>(ch),
                              fail_text(f));
  return written(n, cap);
}

} // namespace ap_channel
