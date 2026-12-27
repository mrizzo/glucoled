# Pump radio (experimental, branch dev-pump-rf)

A CC1101 radio module (EBYTE E07-900MM10S, 868/915 MHz) lets Glucoled **listen** to a
Medtronic x22/x23 pump while Loop/Trio talks to it through a RileyLink/OrangeLink. Every
loop, Trio asks the pump for its reservoir, battery, temp basal and status; the pump's
replies are decoded and shown under the number:

    112.4U  1.38V  3m          (yellow under 20 U, red if suspended or battery low,
                                grey once 15 min old)

**Receive only.** The code has no transmit path (no STX strobe, PA table never set), so it
cannot disturb Trio or the pump, and it does not transmit on 916.5 MHz (not an unlicensed
band in Japan).

## Build

    PUMP_RF=1 BOARD=tdisplays3 ./build.sh upload

Separate build folder (`build/<board>-pumprf`); normal and public builds are unchanged.

## Settings (secrets.h for now)

    #define SECRET_PUMP_ID       "123456"   // serial number on the back of the pump; never logged
    #define SECRET_PUMP_MODEL    722        // x22 and older: 10 strokes/U; x23+: 40
    #define SECRET_PUMP_FREQ_KHZ 916500     // 916500 North America, 868350 worldwide

## Wiring (3.3 V only)

| CC1101 | T-Display S3 | ideaspark (untested pins) |
|---|---|---|
| VCC | 3V3 | 3V3 |
| GND | GND | GND |
| SCK | 12 | 14 |
| MOSI (SI) | 11 | 13 |
| MISO (SO) | 13 | 27 |
| CSN | 10 | 26 |
| GDO0 | 16 | 25 |

Pins are in `board_*.h` (`PUMP_RF_*`). GDO2 is not used.

## Log (USB serial / Bluetooth log)

    pump rf: CC1101 part 00 version 14, listening on 916.500 MHz, model 722, pump id set
    pump rf: reservoir (73) short, -58 dBm        <- Trio's request via the OrangeLink
    pump rf: reservoir 112.4 U, -61 dBm           <- the pump's reply

No `CC1101` line or `version 00/FF` means a wiring problem. Only `bad packets` means the
radio hears something but can't decode it (frequency or data rate).

## How it works

- Radio settings: ps2/subg_rfspy `configure_radio()` (CC1110, 24 MHz crystal) recalculated for
  the CC1101's 26 MHz crystal: OOK, 16.37 kbps, sync word FF00, ~162 kHz filter.
- Packets: 4b6b-encoded, end with a 0x00 byte; `[A7][pump id x3][type][body][crc8 poly 0x9B]`.
  4b6b and CRC follow ecc1/gnarl (MIT, (c) 2019 Eric Cooper); tested against LoopKit/MinimedKit
  test vectors. Reply layouts from MinimedKit (ReadRemainingInsulin, GetBattery, ReadTempBasal,
  ReadPumpStatus).
- A FreeRTOS task reads the radio; loop() decodes and logs, so slow WiFi fetches can't drop bytes.

## Later (not built)

- Pump ID / model on the setup page instead of secrets.h.
- Acting as a RileyLink for Trio (GNARL's BLE protocol on top of this radio). That transmits
  and carries insulin commands: open-loop testing first, then closed loop.
