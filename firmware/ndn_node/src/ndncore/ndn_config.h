// Compile-time sizes and defaults for the NDN forwarder core.
// All tables are fixed-size arrays: memory never grows at run time (requirement G3).
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace ndn {

// ---- Table sizes (change here, recompile) ----
constexpr size_t PIT_SIZE        = 32;   // pending Interests
constexpr size_t PIT_MAX_IN      = 4;    // downstream records per PIT entry
constexpr size_t FIB_SIZE        = 16;   // learned / static prefixes
constexpr size_t CS_SIZE         = 16;   // cached Data packets
constexpr size_t DNL_SIZE        = 64;   // dead-nonce list (recently seen name+nonce)
constexpr size_t TXQ_SIZE        = 24;   // delayed transmissions waiting in queue
constexpr size_t MAX_NAME_LEN    = 96;   // bytes of encoded Name value
constexpr size_t MAX_PACKET      = 320;  // bytes of one NDN packet (Interest/Data)
constexpr size_t MAX_FRAME       = MAX_PACKET + 16;  // + link (LpPacket) header
constexpr size_t MAX_NEIGHBORS   = 8;

// ---- Protocol defaults ----
constexpr uint16_t UDP_PORT              = 56363;
constexpr uint8_t  MCAST_ADDR[4]         = {224, 0, 23, 170};
constexpr uint8_t  DEFAULT_HOP_LIMIT     = 8;
constexpr uint32_t DEFAULT_LIFETIME_MS   = 2000;
constexpr uint32_t DEFAULT_FRESHNESS_MS  = 5000;
constexpr uint32_t TX_DELAY_MIN_MS       = 5;    // random rebroadcast delay (G6)
constexpr uint32_t TX_DELAY_MAX_MS       = 50;
constexpr uint32_t DNL_LIFETIME_MS       = 6000;
constexpr uint32_t FIB_LIFETIME_MS       = 30000; // learned route expires if not refreshed
constexpr uint32_t UNICAST_RETRY_MIN_MS  = 250;   // learning: if unicast gets no Data, flood again
constexpr uint32_t STAT_PERIOD_MS        = 10000;

constexpr uint8_t  FACE_APP       = 0xFF;  // local application face
constexpr uint8_t  FACE_BROADCAST = 0x00;  // "all neighbors"

}  // namespace ndn
