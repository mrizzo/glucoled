// Pump radio (optional, build with PUMP_RF=1): a CC1101 module (e.g. EBYTE E07-900MM10S) that
// LISTENS to a Medtronic pump (x22/x23) talking to Loop/Trio through its RileyLink/OrangeLink.
// The pump's replies carry reservoir, battery, temp basal and suspend state, so Glucoled can
// show them without ever transmitting. RECEIVE ONLY: nothing in this file can make the radio
// send (no STX strobe, PATABLE never written) - so it can't disturb Trio or the pump.
//
// Radio settings follow ps2/subg_rfspy (the RileyLink firmware), recalculated for the CC1101's
// 26 MHz crystal (the RileyLink's CC1110 uses 24 MHz). 4b6b decoding and CRC-8 follow
// ecc1/gnarl (MIT, Copyright (c) 2019 Eric Cooper). Message layouts from LoopKit/MinimedKit.
//
// Settings (secrets.h for now):
//   #define SECRET_PUMP_ID       "123456"   // pump serial number (back of the pump). Never logged.
//   #define SECRET_PUMP_MODEL    722        // 5xx/7xx; x22 and older count 10 strokes/U, x23+ 40
//   #define SECRET_PUMP_FREQ_KHZ 916500     // 916500 North America, 868350 worldwide pumps
// Wiring: PUMP_RF_* pins in the board header.

#ifdef PUMP_RF

#include <SPI.h>

#ifndef SECRET_PUMP_MODEL
#define SECRET_PUMP_MODEL 722
#endif
#ifndef SECRET_PUMP_FREQ_KHZ
#define SECRET_PUMP_FREQ_KHZ 916500
#endif
#if !defined(PUMP_RF_SCK) || !defined(PUMP_RF_MOSI) || !defined(PUMP_RF_MISO) || !defined(PUMP_RF_CS) || !defined(PUMP_RF_GDO0)
#error "PUMP_RF needs PUMP_RF_SCK/MOSI/MISO/CS/GDO0 in the board header"
#endif

// ---------------- CC1101 ----------------
namespace cc {
enum : uint8_t {
  IOCFG2 = 0x00, IOCFG0 = 0x02, FIFOTHR = 0x03, SYNC1 = 0x04, SYNC0 = 0x05, PKTLEN = 0x06,
  PKTCTRL1 = 0x07, PKTCTRL0 = 0x08, ADDR = 0x09, CHANNR = 0x0A, FSCTRL1 = 0x0B, FSCTRL0 = 0x0C,
  FREQ2 = 0x0D, FREQ1 = 0x0E, FREQ0 = 0x0F, MDMCFG4 = 0x10, MDMCFG3 = 0x11, MDMCFG2 = 0x12,
  MDMCFG1 = 0x13, MDMCFG0 = 0x14, DEVIATN = 0x15, MCSM2 = 0x16, MCSM1 = 0x17, MCSM0 = 0x18,
  FOCCFG = 0x19, BSCFG = 0x1A, AGCCTRL2 = 0x1B, AGCCTRL1 = 0x1C, AGCCTRL0 = 0x1D,
  FREND1 = 0x21, FREND0 = 0x22, FSCAL3 = 0x23, FSCAL2 = 0x24, FSCAL1 = 0x25, FSCAL0 = 0x26,
  TEST2 = 0x2C, TEST1 = 0x2D, TEST0 = 0x2E,
  // strobes (no STX here on purpose)
  SRES = 0x30, SCAL = 0x33, SRX = 0x34, SIDLE = 0x36, SFRX = 0x3A,
  // status registers (read with the burst bit)
  PARTNUM = 0x30, VERSION = 0x31, RSSI = 0x34, MARCSTATE = 0x35, RXBYTES = 0x3B,
  FIFO = 0x3F,
  MARC_RX = 0x0D,
};
const uint32_t XTAL_HZ = 26000000;
}

SPIClass pumpSpi(HSPI);
const SPISettings PUMP_SPI(4000000, MSBFIRST, SPI_MODE0);

static bool ccWaitReady() {                        // MISO goes low when the chip is ready
  for (uint32_t t0 = micros(); digitalRead(PUMP_RF_MISO); )
    if (micros() - t0 > 5000) return false;
  return true;
}
static uint8_t ccXfer(uint8_t addr, uint8_t val) {
  pumpSpi.beginTransaction(PUMP_SPI);
  digitalWrite(PUMP_RF_CS, LOW);
  ccWaitReady();
  pumpSpi.transfer(addr);
  uint8_t r = pumpSpi.transfer(val);
  digitalWrite(PUMP_RF_CS, HIGH);
  pumpSpi.endTransaction();
  return r;
}
static void ccWrite(uint8_t reg, uint8_t v) { ccXfer(reg, v); }
static uint8_t ccStatus(uint8_t reg) { return ccXfer(reg | 0xC0, 0); }   // status regs need the burst bit
static uint8_t ccStrobe(uint8_t s) {
  pumpSpi.beginTransaction(PUMP_SPI);
  digitalWrite(PUMP_RF_CS, LOW);
  ccWaitReady();
  uint8_t r = pumpSpi.transfer(s);
  digitalWrite(PUMP_RF_CS, HIGH);
  pumpSpi.endTransaction();
  return r;
}
static void ccReadFifo(uint8_t* buf, int n) {
  pumpSpi.beginTransaction(PUMP_SPI);
  digitalWrite(PUMP_RF_CS, LOW);
  ccWaitReady();
  pumpSpi.transfer(cc::FIFO | 0xC0);               // burst read
  for (int i = 0; i < n; i++) buf[i] = pumpSpi.transfer(0);
  digitalWrite(PUMP_RF_CS, HIGH);
  pumpSpi.endTransaction();
}
static uint8_t ccRxBytes() {                       // errata: read until two reads agree
  uint8_t a = ccStatus(cc::RXBYTES), b;
  while ((b = ccStatus(cc::RXBYTES)) != a) a = b;
  return a;
}
static int ccRssiDbm() {
  int r = ccStatus(cc::RSSI);
  return (r >= 128 ? r - 256 : r) / 2 - 74;
}

static bool ccReset() {
  digitalWrite(PUMP_RF_CS, HIGH); delayMicroseconds(5);
  digitalWrite(PUMP_RF_CS, LOW);  delayMicroseconds(10);
  digitalWrite(PUMP_RF_CS, HIGH); delayMicroseconds(45);
  ccStrobe(cc::SRES);
  digitalWrite(PUMP_RF_CS, LOW);
  bool ok = ccWaitReady();
  digitalWrite(PUMP_RF_CS, HIGH);
  return ok;
}

// subg_rfspy's configure_radio() (CC1110 @ 24 MHz) translated for a CC1101 @ 26 MHz.
static void ccConfigure(uint32_t freqHz) {
  using namespace cc;
  ccWrite(IOCFG2, 0x2E);     // GDO2 unused (high impedance)
  ccWrite(IOCFG0, 0x06);     // GDO0: high from sync word until end of packet -> our interrupt
  ccWrite(FIFOTHR, 0x07);
  ccWrite(SYNC1, 0xFF);      // Medtronic sync word FF 00
  ccWrite(SYNC0, 0x00);
  ccWrite(PKTLEN, 0xFF);
  ccWrite(PKTCTRL1, 0x00);   // no address check, no status bytes
  ccWrite(PKTCTRL0, 0x02);   // infinite length (packets end with a 0x00 byte), no CRC, no whitening
  ccWrite(ADDR, 0x00);
  ccWrite(CHANNR, 0x00);
  ccWrite(FSCTRL1, 0x06);    // IF ~152 kHz
  ccWrite(FSCTRL0, 0x00);
  uint32_t f = (uint32_t)(((uint64_t)freqHz << 16) / XTAL_HZ);
  ccWrite(FREQ2, f >> 16); ccWrite(FREQ1, f >> 8); ccWrite(FREQ0, f);
  ccWrite(MDMCFG4, 0x99);    // RX filter ~162 kHz (150 on the RileyLink), DRATE_E 9
  ccWrite(MDMCFG3, 0x4A);    // DRATE_M 74 -> 16.37 kbps (pump: 16.384)
  ccWrite(MDMCFG2, 0x33);    // ASK/OOK, 30 of 32 sync bits must match
  ccWrite(MDMCFG1, 0x61);
  ccWrite(MDMCFG0, 0x7E);
  ccWrite(DEVIATN, 0x15);
  ccWrite(MCSM2, 0x07);
  ccWrite(MCSM1, 0x30);      // stay put after a packet; we restart RX ourselves
  ccWrite(MCSM0, 0x18);      // calibrate when going IDLE -> RX
  ccWrite(FOCCFG, 0x17);
  ccWrite(BSCFG, 0x6C);
  ccWrite(AGCCTRL2, 0x07);
  ccWrite(AGCCTRL1, 0x00);
  ccWrite(AGCCTRL0, 0x91);
  ccWrite(FREND1, 0xB6);
  ccWrite(FREND0, 0x11);
  ccWrite(FSCAL3, 0xE9); ccWrite(FSCAL2, 0x2A); ccWrite(FSCAL1, 0x00); ccWrite(FSCAL0, 0x1F);
  ccWrite(TEST2, 0x81); ccWrite(TEST1, 0x35); ccWrite(TEST0, 0x09);
}

static void ccStartRx() {
  ccStrobe(cc::SIDLE);
  ccStrobe(cc::SFRX);
  ccStrobe(cc::SRX);
}

// ---------------- Medtronic packet decoding ----------------
static const uint8_t DECODE_6B[64] = {
  0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF, 0xFF,0xFF,0xFF,0x0B,0xFF,0x0D,0x0E,0xFF,
  0xFF,0xFF,0xFF,0xFF,0xFF,0x00,0x07,0xFF, 0xFF,0x09,0x08,0xFF,0x0F,0xFF,0xFF,0xFF,
  0xFF,0xFF,0xFF,0x03,0xFF,0x05,0x06,0xFF, 0xFF,0xFF,0x0A,0xFF,0x0C,0xFF,0xFF,0xFF,
  0xFF,0x01,0x02,0xFF,0x04,0xFF,0xFF,0xFF, 0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,
};
// 3 radio bytes -> 2 data bytes; a trailing pair -> 1 byte. -1 on an invalid symbol.
static int decode4b6b(const uint8_t* src, uint8_t* dst, int len) {
  int i = 0, n = 0;
  for (; i < len - 2; i += 3, n += 2) {
    uint8_t x = src[i], y = src[i + 1], z = src[i + 2];
    uint8_t a = DECODE_6B[x >> 2], b = DECODE_6B[((x & 3) << 4) | (y >> 4)];
    uint8_t c = DECODE_6B[((y & 0x0F) << 2) | (z >> 6)], d = DECODE_6B[z & 0x3F];
    if (a == 0xFF || b == 0xFF || c == 0xFF || d == 0xFF) return -1;
    dst[n] = (a << 4) | b; dst[n + 1] = (c << 4) | d;
  }
  if (i == len - 2) {
    uint8_t x = src[i], y = src[i + 1];
    uint8_t a = DECODE_6B[x >> 2], b = DECODE_6B[((x & 3) << 4) | (y >> 4)];
    if (a == 0xFF || b == 0xFF) return -1;
    dst[n++] = (a << 4) | b;
  } else if (i == len - 1) return -1;
  return n;
}
static uint8_t crc8(const uint8_t* p, int n) {      // polynomial 0x9B, as the pump uses
  uint8_t c = 0;
  while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = (c & 0x80) ? (c << 1) ^ 0x9B : c << 1; }
  return c;
}

// ---------------- receive task -> queue -> loop() ----------------
static QueueHandle_t rfQueue;
static TaskHandle_t  rfTask;
static volatile uint32_t rfRawCount = 0, rfOverflows = 0;

static void IRAM_ATTR rfSyncIsr() {
  BaseType_t woke = pdFALSE;
  if (rfTask) vTaskNotifyGiveFromISR(rfTask, &woke);
  if (woke) portYIELD_FROM_ISR();
}

static void rfTaskFn(void*) {
  static uint8_t raw[160], dec[110];
  ccStartRx();
  for (;;) {
    if (!ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5000))) {
      if (ccStatus(cc::MARCSTATE) != cc::MARC_RX) ccStartRx();   // e.g. after an RX overflow
      continue;
    }
    RfPacket p = {};
    p.at = millis();
    p.rssi = ccRssiDbm();
    int n = 0; uint32_t lastByte = millis(); bool end = false;
    while (!end && n < (int)sizeof raw) {
      uint8_t avail = ccRxBytes();
      if (avail & 0x80) { rfOverflows++; break; }
      avail &= 0x7F;
      if (avail <= 1) {                            // errata: leave the last byte while receiving
        if (millis() - lastByte > 30) break;
        vTaskDelay(1);
        continue;
      }
      uint8_t chunk[64];
      int k = min<int>(avail - 1, (int)sizeof raw - n);
      ccReadFifo(chunk, k);
      lastByte = millis();
      for (int i = 0; i < k; i++) {
        if (chunk[i] == 0x00) { end = true; break; }   // packets end with a zero byte
        raw[n++] = chunk[i];
      }
    }
    ccStartRx();                                   // back to listening straight away
    if (n > 0 && (raw[n - 1] == 0x80 || raw[n - 1] == 0xC0)) n--;   // end-of-packet glitch
    if (n < 4) continue;
    rfRawCount++;
    int m = decode4b6b(raw, dec, n);
    if (m < 0) m = decode4b6b(raw, dec, n - 1);    // one stray trailing byte
    if (m < 2) { p.len = 0; p.ok = false; xQueueSend(rfQueue, &p, 0); continue; }
    p.ok = crc8(dec, m - 1) == dec[m - 1];
    p.len = min<int>(m, (int)sizeof p.d);
    memcpy(p.d, dec, p.len);
    xQueueSend(rfQueue, &p, 0);
  }
}

// ---------------- pump state (owned by loop()) ----------------
struct PumpState {
  bool radioOk = false;
  uint8_t id[3] = {0, 0, 0}; bool haveId = false;
  uint32_t heardAt = 0, resAt = 0, batAt = 0, tbAt = 0, statusAt = 0;
  float reservoir = -1, volts = -1, tbRate = -1;
  bool batLow = false, suspended = false, bolusing = false, tbPercent = false;
  int tbMin = 0, rssi = 0;
  uint32_t mine = 0, others = 0, bad = 0;           // packets: for our pump, other devices, CRC/encoding errors
} pump;
bool pumpDirty = false;
uint32_t pumpLastBadLog = 0;

static int hexNib(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

void pumpRfBegin() {
#ifdef SECRET_PUMP_ID
  const char* s = SECRET_PUMP_ID;
  if (strlen(s) == 6) {
    pump.haveId = true;
    for (int i = 0; i < 3; i++) {
      int h = hexNib(s[2 * i]), l = hexNib(s[2 * i + 1]);
      if (h < 0 || l < 0) { pump.haveId = false; break; }
      pump.id[i] = (h << 4) | l;
    }
  }
#endif
  pinMode(PUMP_RF_CS, OUTPUT);
  digitalWrite(PUMP_RF_CS, HIGH);
  pinMode(PUMP_RF_GDO0, INPUT);
  pumpSpi.begin(PUMP_RF_SCK, PUMP_RF_MISO, PUMP_RF_MOSI, -1);
  if (!ccReset()) { logf("pump rf: no CC1101 answering (check wiring)"); return; }
  uint8_t part = ccStatus(cc::PARTNUM), ver = ccStatus(cc::VERSION);
  if (ver == 0x00 || ver == 0xFF) { logf("pump rf: no CC1101 (version %02X) - check wiring", ver); return; }
  ccConfigure((uint32_t)SECRET_PUMP_FREQ_KHZ * 1000);
  pump.radioOk = true;
  logf("pump rf: CC1101 part %02X version %02X, listening on %.3f MHz, model %d, pump id %s",
       part, ver, SECRET_PUMP_FREQ_KHZ / 1000.0, SECRET_PUMP_MODEL, pump.haveId ? "set" : "NOT SET");
  rfQueue = xQueueCreate(16, sizeof(RfPacket));
  xTaskCreatePinnedToCore(rfTaskFn, "pumprf", 4096, nullptr, 5, &rfTask, 1);
  attachInterrupt(digitalPinToInterrupt(PUMP_RF_GDO0), rfSyncIsr, RISING);
}

static uint16_t be16(const uint8_t* p) { return (p[0] << 8) | p[1]; }

static const char* msgName(uint8_t t) {
  switch (t) {
    case 0x06: return "ack";            case 0x15: return "error";
    case 0x5d: return "wakeup";         case 0x70: return "time";
    case 0x72: return "battery";        case 0x73: return "reservoir";
    case 0x80: return "history";        case 0x8d: return "model";
    case 0x98: return "temp basal";     case 0x9d: return "page number";
    case 0xc0: return "settings";       case 0xce: return "status";
    case 0x4c: return "set temp basal"; case 0x42: return "bolus";
    case 0x4d: return "suspend/resume"; case 0x40: return "set time";
    default:   return "?";
  }
}

static void pumpHandle(const RfPacket& p) {
  if (!p.ok) {
    pump.bad++;
    if (millis() - pumpLastBadLog > 60000) { pumpLastBadLog = millis(); logf("pump rf: %lu bad packets so far", pump.bad); }
    return;
  }
  // [0xA7][pump id x3][message type][body...][crc]
  if (p.len < 7 || p.d[0] != 0xA7) { pump.others++; return; }
  if (!pump.haveId || memcmp(p.d + 1, pump.id, 3) != 0) { pump.others++; return; }
  pump.mine++;
  pump.heardAt = p.at; pump.rssi = p.rssi;
  uint8_t type = p.d[4];
  const uint8_t* b = p.d + 5;                      // body
  int blen = p.len - 6;
  if (blen < 65) {                                 // a short command (from the RileyLink/OL) or an ack
    logf("pump rf: %s (%02X) short, %d dBm", msgName(type), type, p.rssi);
    return;
  }
  // 65-byte bodies of these read commands only come back from the pump
  int scale = (SECRET_PUMP_MODEL % 100 >= 23) ? 40 : 10;
  switch (type) {
    case 0x73:
      pump.reservoir = (scale == 40 ? be16(b + 3) : be16(b + 1)) / (float)scale;
      pump.resAt = p.at;
      logf("pump rf: reservoir %.1f U, %d dBm", pump.reservoir, p.rssi);
      break;
    case 0x72:
      pump.batLow = b[1] == 1;
      pump.volts = be16(b + 2) / 100.0f;
      pump.batAt = p.at;
      logf("pump rf: battery %.2f V%s, %d dBm", pump.volts, pump.batLow ? " LOW" : "", p.rssi);
      break;
    case 0x98:
      pump.tbPercent = b[1] == 1;
      pump.tbRate = pump.tbPercent ? b[2] : be16(b + 3) / 40.0f;
      pump.tbMin = be16(b + 5);
      pump.tbAt = p.at;
      logf("pump rf: temp basal %.2f%s, %d min left", pump.tbRate, pump.tbPercent ? "%" : " U/h", pump.tbMin);
      break;
    case 0xce:
      pump.bolusing = b[2] > 0;
      pump.suspended = b[3] > 0;
      pump.statusAt = p.at;
      logf("pump rf: status%s%s", pump.suspended ? " SUSPENDED" : " running", pump.bolusing ? ", bolusing" : "");
      break;
    default:
      logf("pump rf: %s (%02X) %d-byte reply, %d dBm", msgName(type), type, blen, p.rssi);
      return;
  }
  pumpDirty = true;
}

void pumpRfLoop() {
  if (!pump.radioOk) return;
  RfPacket p;
  while (xQueueReceive(rfQueue, &p, 0)) pumpHandle(p);
}

// One line under the number: "Pump 112.4U  1.38V  3m". Grey once it's 15 min old.
void drawPumpLine() {
  if (!pump.radioOk) return;
  int y = tft.height() - 18;
  tft.fillRect(0, y, tft.width(), 18, TFT_BLACK);
  tft.setTextFont(2); tft.setTextSize(1); tft.setTextDatum(BC_DATUM);
  String s; uint16_t col = TFT_LIGHTGREY;
  if (!pump.haveId)            { s = "Pump: set SECRET_PUMP_ID"; col = TFT_YELLOW; }
  else if (pump.resAt == 0 && pump.batAt == 0) { s = pump.mine ? "Pump: heard, waiting for status" : "Pump: listening"; col = TFT_DARKGREY; }
  else {
    uint32_t last = max(pump.resAt, pump.batAt);
    uint32_t mins = (millis() - last) / 60000;
    if (pump.suspended && pump.statusAt) s = "SUSPENDED  ";
    if (pump.reservoir >= 0) s += String(pump.reservoir, 1) + "U  ";
    if (pump.volts >= 0) s += String(pump.volts, 2) + "V" + (pump.batLow ? " LOW" : "") + "  ";
    s += String(mins) + "m";
    if (mins >= 15) col = TFT_DARKGREY;
    else if (pump.suspended || pump.batLow) col = TFT_RED;
    else if (pump.reservoir >= 0 && pump.reservoir < 20) col = TFT_YELLOW;
  }
  tft.setTextColor(col, TFT_BLACK);
  tft.drawString(s, tft.width() / 2, tft.height() - 2);
}

bool pumpLineDue() {                               // redraw on new data, and once a minute for the age
  static uint32_t lastDraw = 0;
  if (!pump.radioOk) return false;
  if (pumpDirty || millis() - lastDraw >= 60000) { pumpDirty = false; lastDraw = millis(); return true; }
  return false;
}

#else   // built without PUMP_RF: nothing happens
void pumpRfBegin() {}
void pumpRfLoop() {}
void drawPumpLine() {}
bool pumpLineDue() { return false; }
#endif
