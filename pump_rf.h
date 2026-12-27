// Types for pump_rf.ino. In a header so Arduino's auto-generated prototypes can see them.
#pragma once
#include <stdint.h>
struct RfPacket { uint32_t at; int8_t rssi; uint8_t len; bool ok; uint8_t d[80]; };
