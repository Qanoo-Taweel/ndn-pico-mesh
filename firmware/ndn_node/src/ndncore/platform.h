// What the forwarder core needs from the outside world.
// The Pico firmware and the PC simulator each provide their own implementation.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace ndn {

class Platform {
 public:
  virtual ~Platform() {}
  virtual uint64_t nowUs() = 0;                               // monotonic microseconds
  uint32_t nowMs() { return (uint32_t)(nowUs() / 1000); }
  virtual uint32_t random32() = 0;
  virtual void sendFrame(const uint8_t* frame, size_t len) = 0;  // to the multicast group
  virtual void logLine(const char* line) = 0;                  // one CSV line, no newline
  virtual int32_t freeHeap() { return -1; }                    // -1 = not available
};

// Wrap-safe "a is at or after b" for millisecond timestamps.
inline bool timeReached(uint32_t now, uint32_t when) { return (int32_t)(now - when) >= 0; }

}  // namespace ndn
