#pragma once

// Only in builds with LINK_TEST=1. See link_test_proto.h and tools/link_test/README.md.

#include "types.h"

#define LINK_TEST_ROM  "sdmc:/3ds/open_agb_firm/link_test.gba"

void linkTestStart(void);               // After the switch to GBA mode. Uses core 1.
void linkTestUpdate(const bool wifi);   // Once per frame. Shows the state on the console.
