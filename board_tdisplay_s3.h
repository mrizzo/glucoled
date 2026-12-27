// LilyGO T-Display S3 (ESP32-S3, 1.9" ST7789 170x320, 8-bit parallel bus).
// Same as TFT_eSPI's User_Setups/Setup206_LilyGo_T_Display_S3.h; force-included by build.sh.
#pragma once
#define USER_SETUP_LOADED 1
#define ST7789_DRIVER
#define INIT_SEQUENCE_3
#define CGRAM_OFFSET
#define TFT_RGB_ORDER TFT_RGB
#define TFT_INVERSION_ON
#define TFT_PARALLEL_8_BIT
#define TFT_WIDTH  170
#define TFT_HEIGHT 320
#define TFT_CS   6
#define TFT_DC   7
#define TFT_RST  5
#define TFT_WR   8
#define TFT_RD   9
#define TFT_D0  39
#define TFT_D1  40
#define TFT_D2  41
#define TFT_D3  42
#define TFT_D4  45
#define TFT_D5  46
#define TFT_D6  47
#define TFT_D7  48
#define TFT_BL  38
#define TFT_BACKLIGHT_ON HIGH
#define LOAD_GLCD
#define LOAD_FONT2
#define LOAD_FONT4
#define LOAD_FONT7
#define SMOOTH_FONT
// GPIO15 powers the screen: must be driven HIGH or the display stays dark on battery.
#define BOARD_POWER_PIN 15
// Battery (JST 1.25 connector) through a 1:2 divider to GPIO4; shown on the debug page.
#define BOARD_BATTERY_PIN 4
// Pump radio (PUMP_RF=1 builds): CC1101 module (E07-900MM10S) on free header pins.
#define PUMP_RF_SCK  12
#define PUMP_RF_MOSI 11
#define PUMP_RF_MISO 13
#define PUMP_RF_CS   10
#define PUMP_RF_GDO0 16
