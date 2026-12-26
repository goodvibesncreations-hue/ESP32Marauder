// WatchDisplay -- Marauder's screen on the Waveshare ESP32-S3-Touch-AMOLED-
// 2.06 watch (NinjaWatch family). Built: 2026-12-24.
//
// Marauder draws a 320 x 240 screen through a small set of TFT_eSPI calls and
// flushes with tft.display(). On the CYD that TFT_eSPI talks straight to an
// ILI9341. The watch has a 410 x 502 CO5300 AMOLED on a QSPI bus instead,
// which TFT_eSPI does not speak. So, exactly as Marauder's POOM build swaps
// TFT_eSPI for its own PoomDisplay (a 128 x 64 OLED), this swaps it for a
// class backed by a LovyanGFX 240 x 320 (portrait) canvas. Every draw call lands on
// canvas; display() scales the canvas 1.45x into a 348 x 462 safe rectangle
// centred on the AMOLED, clear of the rounded corners (the same safe area
// NinjaWatch learned it needs), and pushes it in whole 410-pixel rows.
//
// It transmits nothing of its own: it is a display and touch driver.
#pragma once
#if defined(MARAUDER_WATCH206)
#include <Arduino.h>
#include <Print.h>

// Matches the TFT_eSPI text-datum constants Marauder passes.
#define TL_DATUM 0
#define TC_DATUM 1
#define TR_DATUM 2
#define ML_DATUM 3
#define MC_DATUM 4
#define MR_DATUM 5
#define BL_DATUM 6
#define BC_DATUM 7
#define BR_DATUM 8

// TFT_eSPI colour names Marauder uses throughout (this build has no TFT_eSPI).
#define TFT_BLACK       0x0000
#define TFT_NAVY        0x000F
#define TFT_DARKGREEN   0x03E0
#define TFT_DARKCYAN    0x03EF
#define TFT_MAROON      0x7800
#define TFT_PURPLE      0x780F
#define TFT_OLIVE       0x7BE0
#define TFT_LIGHTGREY   0xD69A
#define TFT_DARKGREY    0x7BEF
#define TFT_BLUE        0x001F
#define TFT_GREEN       0x07E0
#define TFT_CYAN        0x07FF
#define TFT_RED         0xF800
#define TFT_MAGENTA     0xF81F
#define TFT_YELLOW      0xFFE0
#define TFT_WHITE       0xFFFF
#define TFT_ORANGE      0xFDA0
#define TFT_GREENYELLOW 0xB7E0
#define TFT_PINK        0xFE19
#define TFT_BROWN       0x9A60
#define TFT_GOLD        0xFEA0
#define TFT_SILVER      0xC618
#define TFT_SKYBLUE     0x867D
#define TFT_VIOLET      0x915C
#define TFT_TRANSPARENT 0x0120

class WatchDisplay : public Print {
 public:
  WatchDisplay();
  void init();
  void display(bool force = false);   // scale the canvas onto the AMOLED

  // --- the drawing surface (all forward to the 320x240 canvas) ---
  void fillScreen(uint16_t color);
  void drawPixel(int32_t x, int32_t y, uint16_t color);
  void drawFastHLine(int32_t x, int32_t y, int32_t w, uint16_t color);
  void drawFastVLine(int32_t x, int32_t y, int32_t h, uint16_t color);
  void drawLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t color);
  void drawRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t color);
  void fillRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t color);
  void drawRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint16_t color);
  void fillRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint16_t color);
  void drawCircle(int32_t x, int32_t y, int32_t r, uint16_t color);
  void fillCircle(int32_t x, int32_t y, int32_t r, uint16_t color);
  void drawTriangle(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint16_t color);
  void fillTriangle(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint16_t color);
  void drawXBitmap(int32_t x, int32_t y, const uint8_t *bitmap, int32_t w, int32_t h, uint16_t color);
  void drawXBitmap(int32_t x, int32_t y, const uint8_t *bitmap, int32_t w, int32_t h, uint16_t fg, uint16_t bg);
  void drawBitmap(int32_t x, int32_t y, const uint16_t *data, int32_t w, int32_t h);
  void pushImage(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *data);

  // --- text ---
  void setCursor(int32_t x, int32_t y);
  int32_t getCursorX() const { return cursor_x_; }
  int32_t getCursorY() const { return cursor_y_; }
  void setTextColor(uint16_t fg);
  void setTextColor(uint16_t fg, uint16_t bg);
  void setTextColor(uint16_t fg, uint16_t bg, bool) { setTextColor(fg, bg); }
  void setTextSize(uint8_t size);
  void setTextDatum(uint8_t datum) { text_datum_ = datum; }
  void setTextWrap(bool wrap_x, bool wrap_y = false);
  void setTextFont(uint8_t) {}
  void setFreeFont(const void *) {}
  static uint16_t color565(uint8_t r, uint8_t g, uint8_t b) {
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
  }
  int16_t textWidth(const String &text, uint8_t size = 1) const;
  int16_t textWidth(const char *text, uint8_t size = 1) const;
  int16_t fontHeight(uint8_t size = 1) const { return 8 * size; }
  int16_t drawString(const String &text, int32_t x, int32_t y, uint8_t size = 1);
  int16_t drawString(const char *text, int32_t x, int32_t y, uint8_t size = 1);
  int16_t drawCentreString(const String &text, int32_t x, int32_t y, uint8_t size = 1);
  int16_t drawCentreString(const char *text, int32_t x, int32_t y, uint8_t size = 1);
  int16_t drawRightString(const String &text, int32_t x, int32_t y, uint8_t size = 1);
  int16_t drawRightString(const char *text, int32_t x, int32_t y, uint8_t size = 1);
  size_t write(uint8_t value) override;

  // --- geometry / rotation ---
  void setRotation(uint8_t rotation) { rotation_ = rotation & 3; }
  uint8_t getRotation() const { return rotation_; }
  int16_t width() const { return 240; }
  int16_t height() const { return 320; }

  // --- touch (FT3168), handed back in the canvas's own 320x240 pixels ---
  bool getTouch(uint16_t *x, uint16_t *y, uint16_t threshold = 600);
  void setTouch(uint16_t *) {}

 private:
  int16_t cursor_x_ = 0, cursor_y_ = 0;
  uint16_t text_fg_ = 0xFFFF, text_bg_ = 0x0000;
  uint8_t text_size_ = 1, text_datum_ = TL_DATUM, rotation_ = 0;
  bool wrap_x_ = true, wrap_y_ = false;
  bool dirty_ = false;
  uint32_t last_flush_ms_ = 0;
  void markDirty() { dirty_ = true; }
};

class WatchButton {
 public:
  void initButton(WatchDisplay *gfx, int16_t x, int16_t y, uint16_t w, uint16_t h,
                  uint16_t outline, uint16_t fill, uint16_t textcolor,
                  char *label, uint8_t textsize);
  void initButtonUL(WatchDisplay *gfx, int16_t x, int16_t y, uint16_t w, uint16_t h,
                    uint16_t outline, uint16_t fill, uint16_t textcolor,
                    char *label, uint8_t textsize);
  void setLabelDatum(int16_t x_delta, int16_t y_delta, uint8_t datum = MC_DATUM);
  void drawButton(bool inverted = false, String long_name = "");
  bool contains(int16_t x, int16_t y) const;
  void press(bool pressed) { laststate_ = currstate_; currstate_ = pressed; }
  bool isPressed() const { return currstate_; }
  bool justPressed() const { return currstate_ && !laststate_; }
  bool justReleased() const { return !currstate_ && laststate_; }

 private:
  WatchDisplay *gfx_ = nullptr;
  int16_t x_ = 0, y_ = 0, w_ = 0, h_ = 0;     // x_,y_ are the centre
  int16_t label_dx_ = 0, label_dy_ = 0;
  uint16_t outline_ = 0xFFFF, fill_ = 0x0000, text_ = 0xFFFF;
  uint8_t text_size_ = 1, label_datum_ = MC_DATUM;
  String label_;
  bool currstate_ = false, laststate_ = false;
};

using TFT_eSPI = WatchDisplay;
using TFT_eSPI_Button = WatchButton;

// The watch can hold NinjaWatch and Critterlink alongside Marauder, each in
// its own flash slots. Three quick clicks of the BOOT side button (GPIO0)
// leave Marauder for the next installed program. Call watchSwitchTick() from
// loop(); it does nothing unless BOOT is triple-clicked.
// Record the current scan mode + heap into shared "nwdiag" NVS for NinjaWatch's
// Diagnostics screen. Call when the scan mode changes.
void watchDiagNote(uint8_t scanMode);

// Set true by a BOOT double-click (WatchSwitch::tick); the main loop consumes it
// to stop a running scan and return to the menu. Reliable exit from scan views,
// which otherwise trap the user because touch is sampled too rarely mid-scan.
extern volatile bool g_watchStopScan;

// Record a crash-surviving breadcrumb (the current screen/menu). Kept in RTC
// RAM across a panic reboot; surfaced by init() on the next boot when the reset
// was a crash, so NinjaWatch Diagnostics can show exactly where Marauder died.
void watchWhere(const char* tag);

namespace WatchSwitch {
  void tick();
}

// Boot diagnostic: fill the whole physical panel with a solid colour (fills
// work even when fonts don't). The last colour seen is the stage that crashed.
namespace WatchBoot {
  void mark(uint16_t color);
}
#endif  // MARAUDER_WATCH206
