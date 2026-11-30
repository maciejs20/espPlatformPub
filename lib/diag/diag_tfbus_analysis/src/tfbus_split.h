#pragma once

// Frame splitter of the TF-Bus analysis: cuts the received byte stream into TF-Bus
// frames by their length and XOR (tfbus_proto.h scan_frame), never at a pause, because real frames pause inside
// (24-module bus capture of 2026-10-23, Z-808): dimmer replies 0.65–2.2 ms between two bytes, a master
// STATUS 9 and 4 ms.  A frame start is kept until kPartialTimeoutUs passed without a byte on a quiet line; only then
// is it a Truncated part.  A pause (a UART chunk that followed an idle line) is used only as a resync point when the
// bytes held do not form a valid frame: a frame of known length whose XOR fails, or a frame start that timed out, is
// cut at the first byte 0xAA that followed a pause, and the bytes before it become a Truncated part.
//
// Times: the receive task gives each UART chunk the estimated end of its last byte (tfbus_line.h chunk_end_us); the
// bytes before it lie one character time apart.  A part carries the estimated start of its first byte, the end of its
// last byte and the longest pause seen between two of its bytes.
//
// Value class, no heap (≈ 0.4 KB), owned by the receive task.  Pure logic, tested in
// test/native/diag/test_tfbus_analysis.

#include <cstddef>
#include <cstdint>

#include "tfbus_events.h"
#include "tfbus_line.h"
#include "tfbus_proto.h"

namespace diag_tfbus_analysis
{

// A frame start is kept this long after its last byte before it becomes a Truncated part: the longest pause seen
// inside one frame was 12.3 ms (a master STATUS cut by 9 and 4 ms pauses), so no frame part is dropped before ≈ 13 ms
// (Z-808); the next request follows 3–7 ms after a reply, so a 15 ms wait still ends before the CLU's 20 ms reply
// time-out of the next request.
constexpr uint32_t kPartialTimeoutUs = 15000;
// One character in whole microseconds (rounded), the step between the bytes of one chunk.
constexpr uint32_t kCharUs = (kCharNs + 500u) / 1000u;

// Receiver of the parts the splitter cuts.
class PartSink
{
public:
  // Part `p`; its bytes are valid only during the call.
  virtual void part(const Part &p) = 0;

protected:
  ~PartSink() = default;
};

// Byte stream to parts (see the file comment).
class Splitter
{
public:
  // Drops every held byte and flag.
  void reset();

  // Appends the `n` bytes of one UART chunk whose last byte ended at capture time `t_last_us`; `idle_after` = the
  // chunk ended with the receive time-out (the line went idle), so the next chunk starts after a pause.  Complete
  // parts go to `sink`.
  void add(const uint8_t *d, std::size_t n, uint64_t t_last_us, bool idle_after, PartSink &sink);

  // Marks the part being collected with line error `flags` (flag::kLineMask); they go with the next part emitted.
  void mark(uint8_t flags) { flags_ = static_cast<uint8_t>(flags_ | (flags & flag::kLineMask)); }

  // Time check on a quiet line (`line_quiet`: no byte in the UART FIFO or the driver ring, so nothing is on its way):
  // a frame start whose last byte is kPartialTimeoutUs old at `now_us` becomes a Truncated part (cut at a resync
  // point when one exists), and held garbage is emitted once no frame start is held.
  void poll(uint64_t now_us, bool line_quiet, PartSink &sink);

  // End of the capture or of the input (overflow): held garbage and the held frame start (Truncated) go to `sink`.
  void flush(PartSink &sink);

  // Capture time at which the held frame start times out; 0 when none is held.
  uint64_t deadline_us() const;

  // Capture time of the oldest byte held (garbage or frame start); UINT64_MAX when none.  Events after it may still
  // be in the splitter, so the tracker's deadlines are checked only up to it.
  uint64_t oldest_us() const;

  // End of the last byte added (0 before the first since reset()): the analysis' horizon while the UART still holds
  // unread input.
  uint64_t last_us() const { return last_us_; }

  // Bytes of the frame start held now and their number (context of a line error).
  const uint8_t *held() const { return buf_; }
  uint8_t held_len() const { return len_; }

private:
  // Appends byte `b` that ended at `t_us`; `gap` = it followed a pause.
  void push(uint8_t b, uint64_t t_us, bool gap, PartSink &sink);
  // Emits every complete part at the start of the buffer.
  void extract(PartSink &sink);
  // Moves the first `n` held bytes to the garbage run.
  void to_junk(std::size_t n, PartSink &sink);
  // Emits the garbage run as a Garbage part (nothing when empty).
  void emit_junk(PartSink &sink);
  // Emits the first `n` held bytes as a part of kind `kind` and drops them.
  void emit(PartKind kind, std::size_t n, PartSink &sink);
  // Drops the first `n` held bytes.
  void drop(std::size_t n);
  // First index in 1..limit-1 of a 0xAA byte that followed a pause; 0 when none.
  std::size_t resync_point(std::size_t limit) const;

  uint8_t buf_[kMaxFrame] = {};
  uint64_t t_[kMaxFrame] = {};   // end of each held byte
  bool gap_[kMaxFrame] = {};     // the byte followed a pause
  uint8_t len_ = 0;
  uint8_t junk_[kMaxFrame] = {};
  uint8_t junk_len_ = 0;
  uint64_t junk_first_us_ = 0;   // end of the first garbage byte
  uint64_t junk_last_us_ = 0;    // end of the last garbage byte
  uint32_t junk_pause_us_ = 0;
  uint8_t flags_ = 0;            // line errors for the next part
  uint64_t last_us_ = 0;         // end of the last byte added
  bool idle_ = true;             // the line was idle before the next chunk
};

} // namespace diag_tfbus_analysis
