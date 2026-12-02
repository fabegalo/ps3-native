#pragma once
#include <cstdint>

// A measured USB route: six hub-port bytes followed by the original padding.
// 1: unique route, 0: no matching USB device, -1: unavailable or ambiguous.
int ps3_native_pad_usb_route(uint16_t vendor, uint16_t product, uint8_t path[8]);
