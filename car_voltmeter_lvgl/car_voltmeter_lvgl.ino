// Car voltmeter, LVGL version, for ESP32 + GC9A01A 240x240 round display.
// Reads a 0-25 V voltage sensor module (5:1 divider) on an ADC1 pin.
// Memory: LVGL renders into a 240x24 partial buffer (11.5 KB), never a
// full frame. LVGL's own object pool is 40 KB (set in libraries/lv_conf.h).

#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_GC9A01A.h>
#include <lvgl.h>

#define TFT_CS   5
#define TFT_DC   2
#define TFT_RST  4
#define SPI_HZ   20000000   // lower to 10000000 if the image looks garbled

Adafruit_GC9A01A tft(TFT_CS, TFT_DC, TFT_RST);

// ---- Layout (same as car_voltmeter) ---------------------------------------
const int W = 240, H = 240;
const int GX = 40, GW = 160, GY = 150, GH = 50;   // graph: 160 points = 60 s
const int16_t V_MIN_CV = 1100, V_MAX_CV = 1600;   // graph range in centivolts (11-16 V)
const int16_t WARN_LOW_CV = 1180, WARN_HIGH_CV = 1520;   // red outside 11.8-15.2 V (charging is ~14.8 V)
const uint32_t SAMPLE_MS = 60000UL / GW;          // 375 ms

// ---- Voltage sensor ---------------------------------------------------------
const int   SENSOR_PIN   = 34;      // ADC1 pin (32, 33, 34, 35, 36, 39). Avoid ADC2 and display pins 5, 2, 4.
const float DIVIDER      = 5.0f;    // 0-25 V module: 30k + 7.5k divider = 5:1
// Calibration: 14.6 V real read as 14.3 V when powered from the car (not the PC),
// so 14.6 / 14.3 = 1.021. To recalibrate: measure the input with a multimeter,
// read the displayed (or serial) value, and set
// CAL_FACTOR = old CAL_FACTOR * multimeter volts / displayed volts.
const float CAL_FACTOR   = 1.021f;
const int   ADC_SAMPLES  = 32;      // readings averaged per sample
const float SENSOR_MIN_V = 3.0f;    // below this the sensor is treated as missing/disconnected

// ---- Colors ---------------------------------------------------------------
#define C_DIM      lv_color_hex(0x7B7D7B)
#define C_GRID     lv_color_hex(0x202420)
#define C_GREEN    lv_color_hex(0x00FC42)
#define C_GREENDIM lv_color_hex(0x006400)
#define C_RED      lv_color_hex(0xFF1410)
#define C_REDDIM   lv_color_hex(0x500000)

// ---- LVGL display glue ----------------------------------------------------
const int BUF_LINES = 24;
// LVGL silently refuses a buffer that isn't aligned, so force the alignment
static uint16_t drawBuf[W * BUF_LINES] __attribute__((aligned(16)));   // 11.5 KB
volatile uint32_t flushCount = 0;

void flushCb(lv_display_t *disp, const lv_area_t *area, uint8_t *px) {
  flushCount++;
  uint32_t w = lv_area_get_width(area), h = lv_area_get_height(area);
  tft.startWrite();
  tft.setAddrWindow(area->x1, area->y1, w, h);
  tft.writePixels((uint16_t *)px, w * h, true, false);
  tft.endWrite();
  lv_display_flush_ready(disp);
}

uint32_t tickCb() { return millis(); }

// ---- Measurement ------------------------------------------------------------
float volts = 0;
int16_t cv = 0, cvMin = 32767, cvMax = 0;   // centivolts
bool sensorOk = false;

bool isWarn(int16_t c) { return c < WARN_LOW_CV || c > WARN_HIGH_CV; }
lv_color_t cvColor(int16_t c) { return isWarn(c) ? C_RED : C_GREEN; }

// Average many ADC readings (in millivolts, using the ESP32's factory
// calibration), then undo the sensor's voltage divider.
void measure() {
  uint32_t sum = 0;
  for (int i = 0; i < ADC_SAMPLES; i++) sum += analogReadMilliVolts(SENSOR_PIN);
  float pinVolts = (sum / (float)ADC_SAMPLES) / 1000.0f;
  volts = pinVolts * DIVIDER * CAL_FACTOR;
  // A floating or disconnected input reads ~0 V; a real battery never does
  sensorOk = volts >= SENSOR_MIN_V;
  if (!sensorOk) return;
  // Not clamped: the number must be able to show (and turn red for) any voltage.
  // Only the graph points are clamped to the graph range, in sampleTimer().
  cv = (int16_t)lroundf(volts * 100);
  if (cv < cvMin) cvMin = cv;
  if (cv > cvMax) cvMax = cv;
}

// ---- UI objects -----------------------------------------------------------
lv_obj_t *ring, *numLabel, *unitLabel, *minLabel, *maxLabel, *statusLabel, *welcomeLabel, *chart;
lv_chart_series_t *serGreen, *serRed;

// Everything except the ring and the big number fades in during the intro
lv_obj_t *fadeObjs[16];
uint8_t fadeCount = 0;
void addFade(lv_obj_t *o) {
  if (fadeCount < 16) fadeObjs[fadeCount++] = o;
  lv_obj_set_style_opa(o, LV_OPA_TRANSP, 0);
}

lv_obj_t *makeLabel(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *txt) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, color, 0);
  lv_label_set_text(l, txt);
  return l;
}

int cvToY(int16_t c) { return GY + (int32_t)(V_MAX_CV - c) * (GH - 1) / (V_MAX_CV - V_MIN_CV); }

// Dotted horizontal reference line across the graph
void makeRefLine(lv_obj_t *parent, int16_t c, lv_color_t color) {
  static lv_point_precise_t pts[4][2];
  static int n = 0;
  pts[n][0] = { 0, 0 };
  pts[n][1] = { GW - 1, 0 };
  lv_obj_t *line = lv_line_create(parent);
  lv_line_set_points(line, pts[n], 2);
  lv_obj_set_style_line_color(line, color, 0);
  lv_obj_set_style_line_width(line, 1, 0);
  lv_obj_set_style_line_dash_width(line, 1, 0);
  lv_obj_set_style_line_dash_gap(line, 3, 0);
  lv_obj_set_pos(line, GX, cvToY(c));
  addFade(line);
  n++;
}

void buildUi() {
  lv_obj_t *scr = lv_screen_active();
  lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  // Status ring around the edge (an arc, so the intro can sweep it in)
  ring = lv_arc_create(scr);
  lv_obj_set_size(ring, 240, 240);
  lv_obj_center(ring);
  lv_obj_remove_style(ring, NULL, LV_PART_KNOB);
  lv_obj_remove_flag(ring, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_opa(ring, LV_OPA_TRANSP, LV_PART_MAIN);
  lv_obj_set_style_arc_width(ring, 4, LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(ring, true, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(ring, C_GREEN, LV_PART_INDICATOR);
  lv_obj_set_style_pad_all(ring, 0, 0);
  lv_arc_set_mode(ring, LV_ARC_MODE_NORMAL);
  lv_arc_set_rotation(ring, 270);           // start at 12 o'clock
  lv_arc_set_bg_angles(ring, 0, 360);
  lv_arc_set_angles(ring, 0, 0);            // empty until the intro

  // MIN / MAX at the top
  lv_obj_t *l;
  lv_obj_t *minTitle = makeLabel(scr, &lv_font_montserrat_12, C_DIM, "MIN");
  lv_obj_align(minTitle, LV_ALIGN_TOP_MID, -48, 30);
  lv_obj_t *maxTitle = makeLabel(scr, &lv_font_montserrat_12, C_DIM, "MAX");
  lv_obj_align(maxTitle, LV_ALIGN_TOP_MID, 48, 30);
  minLabel = makeLabel(scr, &lv_font_montserrat_20, C_GREEN, "--.-");
  lv_obj_align(minLabel, LV_ALIGN_TOP_MID, -48, 45);
  maxLabel = makeLabel(scr, &lv_font_montserrat_20, C_GREEN, "--.-");
  lv_obj_align(maxLabel, LV_ALIGN_TOP_MID, 48, 45);

  // Big number with a small "V"
  numLabel = makeLabel(scr, &lv_font_montserrat_48, C_GREEN, "12.6");
  lv_obj_align(numLabel, LV_ALIGN_TOP_MID, -8, 74);
  unitLabel = makeLabel(scr, &lv_font_montserrat_20, C_GREEN, "V");
  lv_obj_align_to(unitLabel, numLabel, LV_ALIGN_OUT_RIGHT_BOTTOM, 4, -8);

  // Only used for "SENSOR ERROR"; empty during normal operation
  statusLabel = makeLabel(scr, &lv_font_montserrat_12, C_RED, "");
  lv_obj_align(statusLabel, LV_ALIGN_TOP_MID, 0, 128);

  // Welcome text, shown during the intro in the middle of the screen
  welcomeLabel = makeLabel(scr, &lv_font_montserrat_20, C_GREEN, "WELCOME");
  lv_obj_align(welcomeLabel, LV_ALIGN_CENTER, 0, 0);
  lv_obj_set_style_opa(welcomeLabel, LV_OPA_TRANSP, 0);

  // Reference lines: normal levels in grey, warning levels in dim red
  makeRefLine(scr, 1260, C_GRID);
  makeRefLine(scr, 1480, C_GRID);
  makeRefLine(scr, WARN_HIGH_CV, C_REDDIM);
  makeRefLine(scr, WARN_LOW_CV, C_REDDIM);

  // 60 s graph: one green and one red series sharing the same x positions
  chart = lv_chart_create(scr);
  lv_obj_set_size(chart, GW, GH);
  lv_obj_set_pos(chart, GX, GY);
  lv_obj_set_style_bg_opa(chart, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(chart, 0, 0);
  lv_obj_set_style_pad_all(chart, 0, 0);
  lv_obj_set_style_radius(chart, 0, 0);
  lv_obj_set_style_line_width(chart, 2, LV_PART_ITEMS);
  lv_obj_set_style_width(chart, 0, LV_PART_INDICATOR);   // no point dots
  lv_obj_set_style_height(chart, 0, LV_PART_INDICATOR);
  lv_chart_set_type(chart, LV_CHART_TYPE_LINE);
  lv_chart_set_div_line_count(chart, 0, 0);
  lv_chart_set_point_count(chart, GW);
  lv_chart_set_update_mode(chart, LV_CHART_UPDATE_MODE_SHIFT);
  lv_chart_set_axis_range(chart, LV_CHART_AXIS_PRIMARY_Y, V_MIN_CV, V_MAX_CV);
  serGreen = lv_chart_add_series(chart, C_GREEN, LV_CHART_AXIS_PRIMARY_Y);
  serRed   = lv_chart_add_series(chart, C_RED,   LV_CHART_AXIS_PRIMARY_Y);
  lv_chart_set_all_values(chart, serGreen, LV_CHART_POINT_NONE);
  lv_chart_set_all_values(chart, serRed,   LV_CHART_POINT_NONE);

  lv_obj_t *axis = lv_obj_create(scr);
  lv_obj_set_size(axis, GW, 1);
  lv_obj_set_pos(axis, GX, GY + GH);
  lv_obj_set_style_bg_color(axis, C_GRID, 0);
  lv_obj_set_style_border_width(axis, 0, 0);
  lv_obj_set_style_radius(axis, 0, 0);
  addFade(axis);
  addFade(chart);

  l = makeLabel(scr, &lv_font_montserrat_12, C_DIM, "60 s");
  lv_obj_align(l, LV_ALIGN_TOP_MID, 0, GY + GH + 4);
  addFade(l);
  addFade(minLabel); addFade(maxLabel); addFade(unitLabel);
  addFade(minTitle); addFade(maxTitle);

  // Big number starts invisible too; the intro scales it up from 0.0
  lv_obj_set_style_opa(numLabel, LV_OPA_TRANSP, 0);
}

// ---- Update every sample --------------------------------------------------
void sampleTimer(lv_timer_t *) {
  static int16_t shownCv = -1, shownMin = -1, shownMax = -1;
  static int8_t shownWarn = -1, prevWarn = -1, shownOk = -1;
  static bool blinkOn = false;
  char buf[8];

  measure();

  if (!sensorOk) {
    // No usable reading: show dashes and an error, keep the graph empty
    if (shownOk != 0) {
      lv_label_set_text(numLabel, "--.-");
      lv_obj_set_style_text_color(numLabel, C_RED, 0);
      lv_obj_set_style_text_color(unitLabel, C_RED, 0);
      lv_obj_align_to(unitLabel, numLabel, LV_ALIGN_OUT_RIGHT_BOTTOM, 4, -8);
      lv_label_set_text_static(statusLabel, "SENSOR ERROR");
      shownOk = 0; shownCv = -1; shownWarn = -1; prevWarn = -1;
    }
    blinkOn = !blinkOn;
    lv_obj_set_style_arc_color(ring, blinkOn ? C_RED : C_REDDIM, LV_PART_INDICATOR);
    lv_chart_set_next_value(chart, serGreen, LV_CHART_POINT_NONE);
    lv_chart_set_next_value(chart, serRed,   LV_CHART_POINT_NONE);
    Serial.println("SENSOR ERROR (no voltage on sensor pin)");
    return;
  }
  if (shownOk != 1) {
    lv_label_set_text_static(statusLabel, "");
    shownOk = 1;
  }

  bool warn = isWarn(cv);

  if (cv / 10 != shownCv / 10 || (int8_t)warn != shownWarn) {
    lv_snprintf(buf, sizeof(buf), "%d.%d", cv / 100, (cv % 100) / 10);
    lv_label_set_text(numLabel, buf);
    lv_obj_set_style_text_color(numLabel, cvColor(cv), 0);
    lv_obj_set_style_text_color(unitLabel, cvColor(cv), 0);
    lv_obj_align_to(unitLabel, numLabel, LV_ALIGN_OUT_RIGHT_BOTTOM, 4, -8);
    shownCv = cv;
  }
  if (cvMin / 10 != shownMin / 10) {
    lv_snprintf(buf, sizeof(buf), "%d.%d", cvMin / 100, (cvMin % 100) / 10);
    lv_label_set_text(minLabel, buf);
    lv_obj_set_style_text_color(minLabel, cvColor(cvMin), 0);
    shownMin = cvMin;
  }
  if (cvMax / 10 != shownMax / 10) {
    lv_snprintf(buf, sizeof(buf), "%d.%d", cvMax / 100, (cvMax % 100) / 10);
    lv_label_set_text(maxLabel, buf);
    lv_obj_set_style_text_color(maxLabel, cvColor(cvMax), 0);
    shownMax = cvMax;
  }

  blinkOn = !blinkOn;
  if ((int8_t)warn != shownWarn || warn)
    lv_obj_set_style_arc_color(ring, warn ? (blinkOn ? C_RED : C_REDDIM) : C_GREENDIM, LV_PART_INDICATOR);
  shownWarn = warn;

  // Graph: put the sample in the series for its colour. On a colour change,
  // also add it to the previous colour's series so the line stays joined.
  bool joinGreen = !warn || prevWarn == 0;
  bool joinRed   =  warn || prevWarn == 1;
  int16_t gcv = constrain(cv, V_MIN_CV, V_MAX_CV);   // keep the line inside the graph
  lv_chart_set_next_value(chart, serGreen, joinGreen ? gcv : LV_CHART_POINT_NONE);
  lv_chart_set_next_value(chart, serRed,   joinRed   ? gcv : LV_CHART_POINT_NONE);
  prevWarn = warn;

  Serial.printf("%.2f V  heap %u  flushes %u\n", volts, ESP.getFreeHeap(), flushCount);
}

// ---- Glitch-free display start -----------------------------------------------
// The library's begin() turns the panel on before its memory is cleared, so
// leftover random pixels flash briefly. This is the same init sequence as
// Adafruit_GC9A01A::begin(), except the panel stays off until it is black.
static const uint8_t PROGMEM initCmds[] = {
  GC9A01A_INREGEN2, 0,
  0xEB, 1, 0x14,
  GC9A01A_INREGEN1, 0,
  GC9A01A_INREGEN2, 0,
  0xEB, 1, 0x14,
  0x84, 1, 0x40,
  0x85, 1, 0xFF,
  0x86, 1, 0xFF,
  0x87, 1, 0xFF,
  0x88, 1, 0x0A,
  0x89, 1, 0x21,
  0x8A, 1, 0x00,
  0x8B, 1, 0x80,
  0x8C, 1, 0x01,
  0x8D, 1, 0x01,
  0x8E, 1, 0xFF,
  0x8F, 1, 0xFF,
  0xB6, 2, 0x00, 0x00,
  GC9A01A_MADCTL, 1, 0x48,           // MX | BGR (rotation 0)
  GC9A01A_COLMOD, 1, 0x05,
  0x90, 4, 0x08, 0x08, 0x08, 0x08,
  0xBD, 1, 0x06,
  0xBC, 1, 0x00,
  0xFF, 3, 0x60, 0x01, 0x04,
  GC9A01A1_POWER2, 1, 0x13,
  GC9A01A1_POWER3, 1, 0x13,
  GC9A01A1_POWER4, 1, 0x22,
  0xBE, 1, 0x11,
  0xE1, 2, 0x10, 0x0E,
  0xDF, 3, 0x21, 0x0c, 0x02,
  GC9A01A_GAMMA1, 6, 0x45, 0x09, 0x08, 0x08, 0x26, 0x2A,
  GC9A01A_GAMMA2, 6, 0x43, 0x70, 0x72, 0x36, 0x37, 0x6F,
  GC9A01A_GAMMA3, 6, 0x45, 0x09, 0x08, 0x08, 0x26, 0x2A,
  GC9A01A_GAMMA4, 6, 0x43, 0x70, 0x72, 0x36, 0x37, 0x6F,
  0xED, 2, 0x1B, 0x0B,
  0xAE, 1, 0x77,
  0xCD, 1, 0x63,
  GC9A01A_FRAMERATE, 1, 0x34,
  0x62, 12, 0x18, 0x0D, 0x71, 0xED, 0x70, 0x70, 0x18, 0x0F, 0x71, 0xEF, 0x70, 0x70,
  0x63, 12, 0x18, 0x11, 0x71, 0xF1, 0x70, 0x70, 0x18, 0x13, 0x71, 0xF3, 0x70, 0x70,
  0x64, 7, 0x28, 0x29, 0xF1, 0x01, 0xF1, 0x00, 0x07,
  0x66, 10, 0x3C, 0x00, 0xCD, 0x67, 0x45, 0x45, 0x10, 0x00, 0x00, 0x00,
  0x67, 10, 0x00, 0x3C, 0x00, 0x00, 0x00, 0x01, 0x54, 0x10, 0x32, 0x98,
  0x74, 7, 0x10, 0x85, 0x80, 0x00, 0x00, 0x4E, 0x00,
  0x98, 2, 0x3e, 0x07,
  GC9A01A_TEON, 0,
  GC9A01A_INVON, 0,
  GC9A01A_SLPOUT, 0x80,             // exit sleep, wait 150 ms
  0x00                              // end (no DISPON here)
};

void displayBeginDark() {
  tft.initSPI(SPI_HZ);              // also pulses the RST pin: panel is off
  const uint8_t *p = initCmds;
  uint8_t cmd;
  while ((cmd = pgm_read_byte(p++)) > 0) {
    uint8_t x = pgm_read_byte(p++), n = x & 0x7F;
    tft.sendCommand(cmd, p, n);
    p += n;
    if (x & 0x80) delay(150);
  }
  tft.setRotation(0);               // sets the 240x240 size
  tft.fillScreen(0x0000);           // clear memory while the panel is still off
  tft.sendCommand(GC9A01A_DISPON);
  delay(20);
}

// ---- Startup animation (about 3.5 s) ---------------------------------------
// 1. The ring sweeps around the screen from 12 o'clock.
// 2. "WELCOME" fades in, holds, then fades out.
// 3. Labels, min/max and the graph fade in, and the big number appears.
// 4. The ring settles to its normal dim colour and live readings begin.
void ringSweepCb(void *, int32_t v) { lv_arc_set_angles(ring, 0, v); }

void welcomeCb(void *, int32_t v) { lv_obj_set_style_opa(welcomeLabel, (lv_opa_t)v, 0); }

void fadeInCb(void *, int32_t v) {
  for (uint8_t i = 0; i < fadeCount; i++) lv_obj_set_style_opa(fadeObjs[i], (lv_opa_t)v, 0);
  lv_obj_set_style_opa(numLabel, (lv_opa_t)v, 0);
}

void ringSettleCb(void *, int32_t v) {
  lv_obj_set_style_arc_color(ring, lv_color_mix(C_GREENDIM, C_GREEN, (uint8_t)v), LV_PART_INDICATOR);
}

void startLive(lv_anim_t *) {
  lv_timer_create(sampleTimer, SAMPLE_MS, NULL);
}

void introDone(lv_anim_t *) {
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_exec_cb(&a, ringSettleCb);
  lv_anim_set_values(&a, 0, 255);
  lv_anim_set_duration(&a, 500);
  lv_anim_set_completed_cb(&a, startLive);
  lv_anim_start(&a);
}

void startIntro() {
  lv_label_set_text(numLabel, "--.-");
  lv_label_set_text(minLabel, "--.-");
  lv_label_set_text(maxLabel, "--.-");
  lv_obj_align_to(unitLabel, numLabel, LV_ALIGN_OUT_RIGHT_BOTTOM, 4, -8);

  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_exec_cb(&a, ringSweepCb);
  lv_anim_set_values(&a, 0, 360);
  lv_anim_set_duration(&a, 900);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
  lv_anim_start(&a);

  // Welcome text: fade in, hold, fade out
  lv_anim_init(&a);
  lv_anim_set_exec_cb(&a, welcomeCb);
  lv_anim_set_values(&a, 0, 255);
  lv_anim_set_delay(&a, 300);
  lv_anim_set_duration(&a, 500);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_start(&a);

  lv_anim_init(&a);
  lv_anim_set_exec_cb(&a, welcomeCb);
  lv_anim_set_values(&a, 255, 0);
  lv_anim_set_delay(&a, 1800);
  lv_anim_set_duration(&a, 500);
  lv_anim_start(&a);

  // Everything else fades in once the welcome is gone
  lv_anim_init(&a);
  lv_anim_set_exec_cb(&a, fadeInCb);
  lv_anim_set_values(&a, 0, 255);
  lv_anim_set_delay(&a, 2300);
  lv_anim_set_duration(&a, 700);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
  lv_anim_set_completed_cb(&a, introDone);
  lv_anim_start(&a);
}

void setup() {
  Serial.begin(115200);
  analogReadResolution(12);
  analogSetPinAttenuation(SENSOR_PIN, ADC_11db);   // full 0-3.3 V range at the pin
  displayBeginDark();

  lv_init();
  lv_tick_set_cb(tickCb);
  lv_display_t *disp = lv_display_create(W, H);
  lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
  lv_display_set_flush_cb(disp, flushCb);
  lv_display_set_buffers(disp, drawBuf, NULL, sizeof(drawBuf), LV_DISPLAY_RENDER_MODE_PARTIAL);

  Serial.printf("LVGL draw buffer %s\n", lv_display_get_buf_active(disp) ? "OK" : "REJECTED");

  buildUi();
  startIntro();   // live readings start when the intro finishes

  Serial.printf("Free heap: %u bytes, largest block: %u bytes\n",
                ESP.getFreeHeap(), ESP.getMaxAllocHeap());
}

void loop() {
  lv_timer_handler();
  delay(5);
}
