// ================== EDIT THIS FILE FOR EACH BOARD ==================
#pragma once

// Your 2.4 GHz Wi-Fi (router or phone hotspot; client isolation must be OFF).
#define WIFI_SSID "your-wifi-name"
#define WIFI_PASS "your-wifi-password"

// Which node this board is: 'A', 'B', 'C', 'D' or 'E'. Change before flashing each board.
#define NODE_ID 'A'

// Links of the mesh (the neighbor filter). Same string on every board.
// 5 boards: "A-B,A-C,B-D,C-D,D-E"      4 boards: "A-B,A-C,B-D,C-D" and CONSUMER_IDS "D"
#define TOPOLOGY "A-B,A-C,B-D,C-D,D-E"

// The producer publishes /mesh/<PRODUCER_ID>/temp/<seq> from the RP2350 temperature sensor.
#define PRODUCER_ID 'A'
// Nodes that run the periodic consumer (any of them; e.g. "E" or "BDE" for the RTT tests).
#define CONSUMER_IDS "E"
#define CONSUMER_PERIOD_MS 1000
#define INTEREST_LIFETIME_MS 2000

// 1 = self-learning (default), 0 = flooding. Can be changed at run time with 'f'/'l'.
#define START_WITH_LEARNING 1
// 1 = Content Store on. Toggle at run time with 'c'.
#define START_WITH_CS 1

// Set to 1 if your access point does not forward multicast: UDP broadcast is used instead.
#define USE_BROADCAST 0

// 1 = also log frames thrown away by the neighbor filter (very noisy).
#define VERBOSE_FILTER_LOG 0
