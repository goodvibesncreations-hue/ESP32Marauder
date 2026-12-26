// WatchDisplay -- see WatchDisplay.h.
#if defined(MARAUDER_WATCH206)
#include "WatchDisplay.h"
#include "configs.h"          // MARAUDER_VERSION for the diag overlay
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_attr.h>       // RTC_NOINIT_ATTR for the crash-surviving breadcrumb
#include <string.h>
#include <Preferences.h>    // shared "nwdiag" NVS crumb for NinjaWatch Diagnostics

// --- watch diagnostics overlay (long-press BOOT to toggle) ------------------
// External linkage so WatchSwitch (toggle), getTouch (live coords) and
// MenuFunctions (last tapped row) can all feed it.
bool     g_watchDiag = false;
char     g_watchReset[16] = "?";       // why the watch last rebooted
uint16_t g_watchTX = 0, g_watchTY = 0; // last touch, in canvas coords
int16_t  g_watchHit = -2;              // last menu tap: row index; -1 miss; -2 none
// Set by a deliberate BOOT double-click (see WatchSwitch::tick). The main loop
// consumes it to stop whatever scan is running and return to the Marauder menu.
// The watch has no other reliable way out of a scan: touch is only sampled when
// MenuFunctions::main happens to run during the scan, but BOOT is polled every
// loop iteration -- the same path the triple-click program-switch already uses.
volatile bool g_watchStopScan = false;

// Crash-surviving breadcrumb. RTC_NOINIT RAM keeps its value across a panic
// reboot (it is cleared only by a full power-off), so the tag Marauder last
// wrote before it died is still here on the next boot. init() reads it and,
// when the reset was a crash, publishes it to NinjaWatch's Diagnostics as the
// exact screen/menu that crashed -- the same idea as NinjaWatch's own BlackBox.
RTC_NOINIT_ATTR static uint32_t s_whereMagic;
RTC_NOINIT_ATTR static char     s_whereTag[24];
void watchWhere(const char* tag) {
  s_whereMagic = 0x7A7C0DE5;
  if (!tag) tag = "?";
  strncpy(s_whereTag, tag, sizeof(s_whereTag) - 1);
  s_whereTag[sizeof(s_whereTag) - 1] = 0;
}

// Note what Marauder is doing into the shared "nwdiag" NVS (current scan mode
// and free heap), so if it hangs there NinjaWatch's Diagnostics shows the last
// thing it was on. Called only when the scan mode changes, so NVS writes stay
// infrequent.
void watchDiagNote(uint8_t scanMode) {
  Preferences d;
  if (d.begin("nwdiag", false)) {
    d.putUChar("mmode", scanMode);
    d.putUInt("mheap", ESP.getFreeHeap());
    d.end();
  }
}

namespace {
constexpr int FACE_W = 410, FACE_H = 502;
constexpr int CANVAS_W = 240, CANVAS_H = 320;   // Marauder's portrait screen
// Safe rectangle inside the rounded corners (same as NinjaWatch learned).
// Match NinjaWatch's proven mapping on this exact CO5300 + FT3168: the app is
// inset left/right (OUT_W wide, centered) but spans the FULL panel height. Any
// vertical safe-margin here made touch land in the wrong spot, because the
// FT3168's Y is only well-behaved when mapped across the whole face height.
constexpr int OUT_W = 376, OUT_X = (FACE_W - OUT_W) / 2;   // 17
constexpr int ROWS = 16;
constexpr int I2C_PORT = 0;
constexpr uint32_t I2C_HZ = 400000;

// CO5300 init list with the delays the chip needs (from the NinjaWatch watch
// build; undoing 0xC4 too early left the panel white).
class Amoled : public lgfx::Panel_CO5300 {
  const uint8_t* getInitCommands(uint8_t listno) const override {
    static constexpr uint8_t list[] = {
        0xFE, 0x81, 0x00, 120, 0x11, 0x80, 130,
        0xFE, 1, 0x00, 0xC4, 1, 0x80, 0x3A, 1, 0x55, 0x35, 1, 0x00, 0x53, 1, 0x20, 0x63, 1, 0xFF,
        0x2A, 4, 0x00, 0x16, 0x01, 0xAF, 0x2B, 4, 0x00, 0x00, 0x01, 0xF5,
        0x51, 1, 0x00, 0x29, 0x80, 20, 0xFF, 0xFF};
    return listno ? nullptr : list;
  }
};

class Face : public lgfx::LGFX_Device {
  lgfx::Bus_SPI bus;
  Amoled panel;
  lgfx::Touch_FT5x06 touch;   // the FT3168 answers the FT5x06 register map
 public:
  Face() {
    auto b = bus.config();
    b.spi_host = SPI2_HOST; b.spi_mode = 0;
    b.freq_write = 75000000; b.freq_read = 20000000;
    b.pin_sclk = 11; b.pin_io0 = 4; b.pin_io1 = 5; b.pin_io2 = 6; b.pin_io3 = 7;
    b.dma_channel = SPI_DMA_CH_AUTO;
    bus.config(b);
    panel.setBus(&bus);
    auto p = panel.config();
    p.pin_cs = 12; p.pin_rst = 8;
    p.memory_width = p.panel_width = FACE_W;
    p.memory_height = p.panel_height = FACE_H;
    p.offset_x = 22; p.offset_y = 0; p.readable = false;
    panel.config(p);
    auto t = touch.config();
    t.i2c_port = I2C_PORT; t.i2c_addr = 0x38;
    t.pin_sda = 15; t.pin_scl = 14; t.pin_int = 38; t.pin_rst = 9;
    t.freq = I2C_HZ; t.x_min = 0; t.x_max = FACE_W - 1; t.y_min = 0; t.y_max = FACE_H - 1;
    t.bus_shared = true;
    touch.config(t);
    panel.setTouch(&touch);
    setPanel(&panel);
  }
};

Face           s_face;
lgfx::LGFX_Sprite s_canvas(&s_face);    // 240x320, Marauder draws here
uint16_t*      s_row = nullptr;         // ROWS face rows, wire order
int16_t        s_srcX[FACE_W];
bool           s_up = false;

inline uint16_t wireOf(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }
}  // namespace

WatchDisplay::WatchDisplay() {}

namespace WatchBoot {
void mark(uint16_t color) {
  s_face.fillScreen(color);
  delay(600);
}
}  // namespace WatchBoot

void WatchDisplay::init() {
  if (s_up) return;
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  strcpy(g_watchReset, "power");   break;
    case ESP_RST_SW:       strcpy(g_watchReset, "sw");      break;  // normal restart / OTA
    case ESP_RST_PANIC:    strcpy(g_watchReset, "PANIC");   break;  // a crash
    case ESP_RST_INT_WDT:  strcpy(g_watchReset, "INT_WDT"); break;
    case ESP_RST_TASK_WDT: strcpy(g_watchReset, "TASK_WDT");break;  // a hang
    case ESP_RST_WDT:      strcpy(g_watchReset, "WDT");     break;
    case ESP_RST_BROWNOUT: strcpy(g_watchReset, "BROWN");   break;  // power sag
    case ESP_RST_DEEPSLEEP:strcpy(g_watchReset, "sleep");   break;
    default:               strcpy(g_watchReset, "other");   break;
  }
  Serial.printf("[watch] reset reason: %s\n", g_watchReset);
  // Crash crumb into the shared "nwdiag" NVS, so NinjaWatch's Diagnostics
  // screen can show how Marauder last died even after it reboots into itself.
  // reason here is how the PREVIOUS Marauder boot ended (PANIC/WDT = a crash).
  {
    Preferences d;
    if (d.begin("nwdiag", false)) {
      uint32_t bn = d.getUInt("mboot", 0) + 1;
      d.putUInt("mboot", bn);
      d.putString("mrst", g_watchReset);
      d.putString("mver", MARAUDER_VERSION);
      // If this boot followed a crash, publish the breadcrumb the dying session
      // left in RTC RAM -- the exact screen/menu it was on. Cleared otherwise so
      // a stale location never shows next to a clean boot.
      const bool crashed = !strcmp(g_watchReset, "PANIC") ||
                           strstr(g_watchReset, "WDT") ||
                           !strcmp(g_watchReset, "BROWN");
      const char* where = (crashed && s_whereMagic == 0x7A7C0DE5 && s_whereTag[0])
                          ? s_whereTag : "";
      d.putString("mwhere", where);
      d.end();
    }
  }
  Serial.println("[watch] WatchDisplay::init start");
  for (int x = 0; x < FACE_W; x++)
    s_srcX[x] = (x < OUT_X || x >= OUT_X + OUT_W) ? -1 : (int16_t)((x - OUT_X) * CANVAS_W / OUT_W);
  s_row = (uint16_t*)heap_caps_malloc((size_t)FACE_W * ROWS * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  Serial.printf("[watch] row buffer %s\n", s_row ? "ok" : "FAILED");
  if (!s_face.init()) { Serial.println("[watch] CO5300 init FAILED"); return; }
  Serial.println("[watch] CO5300 init ok");
  s_face.setRotation(0);
  s_face.fillScreen(0);
  s_face.setBrightness(180);
  s_canvas.setColorDepth(16);
  s_canvas.setPsram(true);
  const bool made = s_canvas.createSprite(CANVAS_W, CANVAS_H);
  Serial.printf("[watch] canvas %s (buffer %p)\n", made ? "ok" : "FAILED", s_canvas.getBuffer());
  if (!made || !s_canvas.getBuffer()) {
    // No drawing surface: keep the marker up rather than crash in present().
    Serial.println("[watch] no canvas -- Marauder cannot draw on this watch");
    return;
  }
  s_canvas.setFont(&fonts::Font0);     // 6x8, matches Marauder's text metrics
  s_canvas.setTextWrap(false);
  s_canvas.fillScreen(0);
  s_up = s_row != nullptr;
  Serial.printf("[watch] Marauder display ready: 240x320 canvas, %dx%d (full-height, NinjaWatch mapping)\n", OUT_W, FACE_H);
  display(true);
}

void WatchDisplay::display(bool force) {
  if (!s_up) return;
  const uint32_t now = millis();
  if (!force) {
    if (!dirty_ && !g_watchDiag) return;   // keep the diag overlay live
    if (now - last_flush_ms_ < 33) return;
  }
  const uint16_t* buf = (const uint16_t*)s_canvas.getBuffer();   // 240x320 swap565
  s_face.startWrite();
  for (int y = 0; y < FACE_H; y += ROWS) {
    const int n = (FACE_H - y) < ROWS ? (FACE_H - y) : ROWS;
    for (int r = 0; r < n; r++) {
      const int cy = (y + r) * CANVAS_H / FACE_H;   // full-face Y, like NinjaWatch
      const uint16_t* line = buf + (size_t)cy * CANVAS_W;
      uint16_t* o = s_row + r * FACE_W;
      for (int x = 0; x < FACE_W; x++) o[x] = s_srcX[x] < 0 ? 0 : line[s_srcX[x]];
    }
    s_face.pushImage(0, y, FACE_W, n, reinterpret_cast<const lgfx::swap565_t*>(s_row));
  }
  s_face.endWrite();
  if (g_watchDiag) {
    // A small overlay straight on the panel (survives one frame, redrawn each
    // flush). rst: why we last rebooted (PANIC/WDT = a crash/hang). heap/ps:
    // free memory. tap/hit: the last touch's canvas coords and which menu row
    // it landed on (-1 = hit no row), so a dead button shows up at a glance.
    s_face.setFont(&fonts::Font0);
    s_face.setTextDatum(lgfx::top_left);
    s_face.fillRect(OUT_X, 34, OUT_W, 40, 0x0000);
    s_face.setTextColor(0x07E0, 0x0000);
    char ln[40];
    snprintf(ln, sizeof ln, "%s rst:%s", MARAUDER_VERSION, g_watchReset);
    s_face.drawString(ln, OUT_X + 4, 35);
    snprintf(ln, sizeof ln, "heap%uk ps%uk",
             (unsigned)(ESP.getFreeHeap() / 1024), (unsigned)(ESP.getFreePsram() / 1024));
    s_face.drawString(ln, OUT_X + 4, 47);
    snprintf(ln, sizeof ln, "tap %u,%u hit%d", g_watchTX, g_watchTY, g_watchHit);
    s_face.drawString(ln, OUT_X + 4, 59);
  }
  dirty_ = false;
  last_flush_ms_ = now;
}

// ---- drawing: forward to the canvas ----------------------------------------
void WatchDisplay::fillScreen(uint16_t c) { s_canvas.fillScreen(c); markDirty(); }
void WatchDisplay::drawPixel(int32_t x, int32_t y, uint16_t c) { s_canvas.drawPixel(x, y, c); markDirty(); }
void WatchDisplay::drawFastHLine(int32_t x, int32_t y, int32_t w, uint16_t c) { s_canvas.drawFastHLine(x, y, w, c); markDirty(); }
void WatchDisplay::drawFastVLine(int32_t x, int32_t y, int32_t h, uint16_t c) { s_canvas.drawFastVLine(x, y, h, c); markDirty(); }
void WatchDisplay::drawLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t c) { s_canvas.drawLine(x0, y0, x1, y1, c); markDirty(); }
void WatchDisplay::drawRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c) { s_canvas.drawRect(x, y, w, h, c); markDirty(); }
void WatchDisplay::fillRect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c) { s_canvas.fillRect(x, y, w, h, c); markDirty(); }
void WatchDisplay::drawRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint16_t c) { s_canvas.drawRoundRect(x, y, w, h, r, c); markDirty(); }
void WatchDisplay::fillRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint16_t c) { s_canvas.fillRoundRect(x, y, w, h, r, c); markDirty(); }
void WatchDisplay::drawCircle(int32_t x, int32_t y, int32_t r, uint16_t c) { s_canvas.drawCircle(x, y, r, c); markDirty(); }
void WatchDisplay::fillCircle(int32_t x, int32_t y, int32_t r, uint16_t c) { s_canvas.fillCircle(x, y, r, c); markDirty(); }
void WatchDisplay::drawTriangle(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint16_t c) { s_canvas.drawTriangle(x0, y0, x1, y1, x2, y2, c); markDirty(); }
void WatchDisplay::fillTriangle(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint16_t c) { s_canvas.fillTriangle(x0, y0, x1, y1, x2, y2, c); markDirty(); }
void WatchDisplay::drawXBitmap(int32_t x, int32_t y, const uint8_t *bm, int32_t w, int32_t h, uint16_t c) { s_canvas.drawXBitmap(x, y, bm, w, h, c); markDirty(); }
void WatchDisplay::drawXBitmap(int32_t x, int32_t y, const uint8_t *bm, int32_t w, int32_t h, uint16_t fg, uint16_t bg) { s_canvas.drawXBitmap(x, y, bm, w, h, fg, bg); markDirty(); }
void WatchDisplay::drawBitmap(int32_t x, int32_t y, const uint16_t *d, int32_t w, int32_t h) { s_canvas.pushImage(x, y, w, h, d); markDirty(); }
void WatchDisplay::pushImage(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *d) { s_canvas.pushImage(x, y, w, h, d); markDirty(); }

// ---- text ------------------------------------------------------------------
void WatchDisplay::setCursor(int32_t x, int32_t y) { cursor_x_ = x; cursor_y_ = y; }
void WatchDisplay::setTextColor(uint16_t fg) { text_fg_ = fg; text_bg_ = fg; }
void WatchDisplay::setTextColor(uint16_t fg, uint16_t bg) { text_fg_ = fg; text_bg_ = bg; }
void WatchDisplay::setTextSize(uint8_t s) { text_size_ = s ? s : 1; }
void WatchDisplay::setTextWrap(bool wx, bool wy) { wrap_x_ = wx; wrap_y_ = wy; }

int16_t WatchDisplay::textWidth(const String &t, uint8_t size) const { return (int16_t)(t.length() * 6 * (size ? size : text_size_)); }
int16_t WatchDisplay::textWidth(const char *t, uint8_t size) const { return (int16_t)(strlen(t) * 6 * (size ? size : text_size_)); }

int16_t WatchDisplay::drawString(const char *t, int32_t x, int32_t y, uint8_t size) {
  s_canvas.setTextSize(size ? size : text_size_);
  s_canvas.setTextColor(text_fg_, text_bg_);
  s_canvas.setTextDatum(text_datum_);
  s_canvas.drawString(t, x, y);
  s_canvas.setTextDatum(TL_DATUM);
  markDirty();
  return textWidth(t, size);
}
int16_t WatchDisplay::drawString(const String &t, int32_t x, int32_t y, uint8_t size) { return drawString(t.c_str(), x, y, size); }
int16_t WatchDisplay::drawCentreString(const char *t, int32_t x, int32_t y, uint8_t size) {
  const uint8_t d = text_datum_; text_datum_ = TC_DATUM; const int16_t w = drawString(t, x, y, size); text_datum_ = d; return w;
}
int16_t WatchDisplay::drawCentreString(const String &t, int32_t x, int32_t y, uint8_t size) { return drawCentreString(t.c_str(), x, y, size); }
int16_t WatchDisplay::drawRightString(const char *t, int32_t x, int32_t y, uint8_t size) {
  const uint8_t d = text_datum_; text_datum_ = TR_DATUM; const int16_t w = drawString(t, x, y, size); text_datum_ = d; return w;
}
int16_t WatchDisplay::drawRightString(const String &t, int32_t x, int32_t y, uint8_t size) { return drawRightString(t.c_str(), x, y, size); }

size_t WatchDisplay::write(uint8_t value) {
  if (value == '\r') return 1;
  if (value == '\n') { cursor_x_ = 0; cursor_y_ += 8 * text_size_; markDirty(); return 1; }
  s_canvas.setTextSize(text_size_);
  s_canvas.setTextColor(text_fg_, text_bg_);
  s_canvas.setTextDatum(TL_DATUM);
  s_canvas.drawChar(cursor_x_, cursor_y_, (char)value, text_fg_, text_bg_, text_size_);
  cursor_x_ += 6 * text_size_;
  if (wrap_x_ && cursor_x_ > CANVAS_W - 6 * text_size_) { cursor_x_ = 0; cursor_y_ += 8 * text_size_; }
  markDirty();
  return 1;
}

// ---- touch -----------------------------------------------------------------
bool WatchDisplay::getTouch(uint16_t *x, uint16_t *y, uint16_t) {
  if (!s_up) return false;
  lgfx::touch_point_t tp;
  if (!s_face.getTouch(&tp, 1)) return false;
  if (tp.x < OUT_X || tp.x >= OUT_X + OUT_W) return false;   // reject the side margins only
  int cx = (tp.x - OUT_X) * CANVAS_W / OUT_W;
  int cy = tp.y * CANVAS_H / FACE_H;                         // full-face Y, like NinjaWatch
  if (cx < 0) cx = 0; if (cx > CANVAS_W - 1) cx = CANVAS_W - 1;
  if (cy < 0) cy = 0; if (cy > CANVAS_H - 1) cy = CANVAS_H - 1;
  g_watchTX = (uint16_t)cx; g_watchTY = (uint16_t)cy;   // for the diag overlay
  if (x) *x = (uint16_t)cx;
  if (y) *y = (uint16_t)cy;
  return true;
}

// ---- buttons ---------------------------------------------------------------
void WatchButton::initButton(WatchDisplay *gfx, int16_t x, int16_t y, uint16_t w, uint16_t h,
                             uint16_t outline, uint16_t fill, uint16_t textcolor, char *label, uint8_t textsize) {
  gfx_ = gfx; x_ = x; y_ = y; w_ = w; h_ = h;
  outline_ = outline; fill_ = fill; text_ = textcolor; text_size_ = textsize ? textsize : 1;
  label_ = label ? String(label) : String();
}
void WatchButton::initButtonUL(WatchDisplay *gfx, int16_t x, int16_t y, uint16_t w, uint16_t h,
                               uint16_t outline, uint16_t fill, uint16_t textcolor, char *label, uint8_t textsize) {
  // Upper-left origin: store the centre like initButton does.
  initButton(gfx, x + w / 2, y + h / 2, w, h, outline, fill, textcolor, label, textsize);
}
void WatchButton::setLabelDatum(int16_t dx, int16_t dy, uint8_t datum) { label_dx_ = dx; label_dy_ = dy; label_datum_ = datum; }
void WatchButton::drawButton(bool inverted, String long_name) {
  if (!gfx_) return;
  const uint16_t fill = inverted ? text_ : fill_;
  const uint16_t txt  = inverted ? fill_ : text_;
  const int16_t x = x_ - w_ / 2, y = y_ - h_ / 2;
  gfx_->fillRoundRect(x, y, w_, h_, 4, fill);
  gfx_->drawRoundRect(x, y, w_, h_, 4, outline_);
  const String &s = long_name.length() ? long_name : label_;
  gfx_->setTextColor(txt, fill);
#if defined(MARAUDER_WATCH206)
  // Left-align the label just right of the icon strip. Centering it (the old
  // behaviour) placed the middle of the word over the button centre, so with a
  // left label offset the first letters slid under the icon drawn at x=0 --
  // "Bluetooth" showed as "ooth". 28px clears the 24px icon.
  gfx_->setTextDatum(ML_DATUM);
  gfx_->drawString(s, x + 28, y_, text_size_);
#else
  gfx_->setTextDatum(MC_DATUM);
  gfx_->drawString(s, x_ + label_dx_, y_ + label_dy_, text_size_);
#endif
  gfx_->setTextDatum(TL_DATUM);
}
bool WatchButton::contains(int16_t x, int16_t y) const {
  return x >= x_ - w_ / 2 && x < x_ + w_ / 2 && y >= y_ - h_ / 2 && y < y_ + h_ / 2;
}

// ---- leaving Marauder: three quick clicks of BOOT -------------------------
#include <Preferences.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>

namespace WatchSwitch {
namespace {
// The same program table and order NinjaWatch and Critterlink use. From
// Marauder (mar0), the next installed program is Critterlink, else NinjaWatch.
struct Prog { const char* key; const char* slots[2]; };
const Prog PROGS[] = {
  { "cl", { "app0", "app1" } },   // Critterlink
  { "nw", { "nw0",  "nw1"  } },   // NinjaWatch
  { nullptr, { "mar0", nullptr } }, // Marauder (us)
};
const int PROG_N = 3;

bool holds(const esp_partition_t* p) {
  esp_app_desc_t d;
  return p && esp_ota_get_partition_description(p, &d) == ESP_OK;
}
const esp_partition_t* slotOf(const Prog& pg) {
  char noted[17] = "";
  if (pg.key) { Preferences n; if (n.begin("nwswitch", true)) { n.getString(pg.key, noted, sizeof noted); n.end(); } }
  const esp_partition_t* found = nullptr;
  for (const char* l : pg.slots) {
    if (!l) continue;
    const esp_partition_t* q = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, l);
    if (!holds(q)) continue;
    if (noted[0] && strcmp(noted, l) == 0) return q;
    if (!found) found = q;
  }
  return found;
}
int runningProg() {
  const esp_partition_t* run = esp_ota_get_running_partition();
  if (run) for (int i = 0; i < PROG_N; i++)
    for (const char* l : PROGS[i].slots)
      if (l && strcmp(l, run->label) == 0) return i;
  return 2;  // assume Marauder
}
void leave() {
  const int me = runningProg();
  for (int step = 1; step < PROG_N; step++) {
    const esp_partition_t* q = slotOf(PROGS[(me + step) % PROG_N]);
    if (q && esp_ota_set_boot_partition(q) == ESP_OK) { delay(120); ESP.restart(); }
  }
}
}  // namespace

void tick() {
  static bool ready = false, was = false;
  static uint32_t downAt = 0, lastAt = 0;
  static uint8_t clicks = 0;
  static bool longFired = false;
  if (!ready) { pinMode(0, INPUT_PULLUP); ready = true; }
  const uint32_t now = millis();
  const bool down = digitalRead(0) == LOW;
  if (down && !was) { downAt = now; longFired = false; }
  if (down && was && !longFired && (now - downAt) > 1200) {
    // A long hold (not a click) toggles the diagnostics overlay. g_watchDiag is
    // the file-scope global defined at the top of this file, not a member of
    // this namespace -- qualify it so the linker finds the right symbol.
    ::g_watchDiag = !::g_watchDiag;
    longFired = true;
    clicks = 0;
  }
  if (!down && was) {
    const uint32_t held = now - downAt;
    if (longFired) {
      // the long-press already acted; the release is not a click
    } else if (held > 30 && held < 600) {
      clicks = (now - lastAt < 600) ? clicks + 1 : 1;
      lastAt = now;
      if (clicks >= 3) { clicks = 0; leave(); }
    } else {
      clicks = 0;
    }
  }
  // A deliberate double-click -- two clicks with no third within the window --
  // asks the main loop to stop the running scan and return to the menu. Deferred
  // until the 600ms window closes so a triple-click (program switch) passes
  // cleanly through 2 on its way to 3 without ever tripping this.
  if (clicks == 2 && !down && (now - lastAt) >= 600) {
    clicks = 0;
    ::g_watchStopScan = true;
  }
  was = down;
}
}  // namespace WatchSwitch
#endif  // MARAUDER_WATCH206
