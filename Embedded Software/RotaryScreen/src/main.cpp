#include <Arduino.h>
#include <Wire.h>
#include <lvgl.h>
#include <Arduino_GFX_Library.h>
#include <Adafruit_CST8XX.h>
#include <PCF8574.h>
#include <esp_heap_caps.h>

static constexpr uint16_t SCREEN_WIDTH = 480;
static constexpr uint16_t SCREEN_HEIGHT = 480;
static constexpr int I2C_SDA_PIN = 38;
static constexpr int I2C_SCL_PIN = 39;
static constexpr int SCREEN_BACKLIGHT_PIN = 6;
static constexpr int ENCODER_A_PIN = 42;
static constexpr int ENCODER_B_PIN = 4;
static constexpr uint32_t SCREEN_TIMEOUT_MS = 5UL * 60UL * 1000UL;

PCF8574 boardPcf(0x21);
Adafruit_CST8XX boardTouch;

Arduino_DataBus *panelBus = new Arduino_SWSPI(
  GFX_NOT_DEFINED, 16, 2, 1, GFX_NOT_DEFINED);

Arduino_ESP32RGBPanel *rgbPanel = new Arduino_ESP32RGBPanel(
  40, 7, 15, 41, 46, 3, 8, 18, 17, 14, 13, 12, 11, 10, 9,
  5, 45, 48, 47, 21, 1, 10, 4, 20, 1, 10, 4, 20, 0, 12000000,
  false, 0, 0, 480 * 20);

Arduino_RGB_Display *gfx = new Arduino_RGB_Display(
  SCREEN_WIDTH, SCREEN_HEIGHT, rgbPanel, 0, true, panelBus,
  GFX_NOT_DEFINED, st7701_type5_init_operations,
  sizeof(st7701_type5_init_operations));

static lv_display_t *lvDisplay = nullptr;
static uint8_t *lvBuffer1 = nullptr;
static uint8_t *lvBuffer2 = nullptr;
static uint8_t lastEncoderState = 0;
static int8_t encoderSteps = 0;
static uint8_t brightnessPercent = 80;
static bool screenOff = false;
static uint32_t lastInteractionMillis = 0;
static uint8_t rawEncoderButtonState = HIGH;
static uint8_t stableEncoderButtonState = HIGH;
static uint32_t encoderButtonChangedAt = 0;
static lv_obj_t *moistureScreen = nullptr;
static lv_obj_t *temperatureScreen = nullptr;
static lv_obj_t *homeScreen = nullptr;
static uint8_t activeScreenIndex = 0;
static bool wasTouchDown = false;
static bool touchStartedOff = false;
static int16_t swipeStartX = 0;
static int16_t swipeLastX = 0;

static const int8_t encoderTransitions[16] = {
  0, -1, 1, 0,
  1, 0, 0, -1,
  -1, 0, 0, 1,
  0, 1, -1, 0
};

void setBrightness(int percent) {
  percent = constrain(percent, 5, 100);
  brightnessPercent = static_cast<uint8_t>(percent);
  ledcWrite(
    SCREEN_BACKLIGHT_PIN,
    (uint32_t)brightnessPercent * 255 / 100);
}

void registerInteraction() {
  lastInteractionMillis = millis();
}

void wakeScreen() {
  if (!screenOff) return;

  screenOff = false;
  ledcWrite(
    SCREEN_BACKLIGHT_PIN,
    (uint32_t)brightnessPercent * 255 / 100);
  registerInteraction();
}

void turnScreenOff() {
  if (screenOff) return;

  screenOff = true;
  ledcWrite(SCREEN_BACKLIGHT_PIN, 0);
}

void animateLeafScale(void *object, int32_t scale) {
  lv_obj_set_style_transform_scale(
    static_cast<lv_obj_t *>(object), scale, LV_PART_MAIN);
}

void animateNameScale(void *object, int32_t scale) {
  lv_obj_set_style_transform_scale(
    static_cast<lv_obj_t *>(object), scale, LV_PART_MAIN);
}

void animateOpacity(void *object, int32_t opacity) {
  lv_obj_set_style_opa(
    static_cast<lv_obj_t *>(object), opacity, LV_PART_MAIN);
}

void createScaleAnimation(
  lv_obj_t *object, int32_t startScale, int32_t endScale,
  uint32_t delay, lv_anim_exec_xcb_t execCallback) {
  lv_anim_t animation;
  lv_anim_init(&animation);
  lv_anim_set_var(&animation, object);
  lv_anim_set_values(&animation, startScale, endScale);
  lv_anim_set_duration(&animation, 480);
  lv_anim_set_delay(&animation, delay);
  lv_anim_set_exec_cb(&animation, execCallback);
  lv_anim_set_path_cb(&animation, lv_anim_path_ease_in_out);
  lv_anim_start(&animation);
}

void lvglFlush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels) {
  uint16_t *rgbPixels = (uint16_t *)pixels;
  const uint32_t pixelCount =
    (area->x2 - area->x1 + 1) * (area->y2 - area->y1 + 1);

  for (uint32_t i = 0; i < pixelCount; ++i) {
    const uint16_t color = rgbPixels[i];
    rgbPixels[i] =
      (color & 0x07E0) |
      ((color & 0x001F) << 11) |
      ((color & 0xF800) >> 11);
  }

  gfx->draw16bitRGBBitmap(
    area->x1, area->y1, rgbPixels,
    area->x2 - area->x1 + 1, area->y2 - area->y1 + 1);
  lv_display_flush_ready(display);
}

void boardPowerOn() {
  Wire.begin(I2C_SDA_PIN, I2C_SCL_PIN);

  boardPcf.pinMode(P0, OUTPUT);
  boardPcf.pinMode(P2, OUTPUT);
  boardPcf.pinMode(P3, OUTPUT);
  boardPcf.pinMode(P4, OUTPUT);
  boardPcf.pinMode(P5, INPUT_PULLUP);
  boardPcf.begin();

  boardPcf.digitalWrite(P3, HIGH);
  delay(50);
  boardPcf.digitalWrite(P4, LOW);
  delay(100);
  boardPcf.digitalWrite(P4, HIGH);
  delay(100);
  boardPcf.digitalWrite(P0, LOW);
  delay(100);
  boardPcf.digitalWrite(P0, HIGH);
  delay(100);
  boardPcf.digitalWrite(P2, HIGH);

  pinMode(SCREEN_BACKLIGHT_PIN, OUTPUT);
  ledcAttach(SCREEN_BACKLIGHT_PIN, 5000, 8);
  setBrightness(brightnessPercent);
}

void createWelcomeScreen(lv_obj_t *screen) {
  lv_obj_set_style_bg_color(screen, lv_color_hex(0x183C2B), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, LV_PART_MAIN);

  lv_obj_t *leaf = lv_obj_create(screen);
  lv_obj_remove_style_all(leaf);
  lv_obj_set_size(leaf, 170, 230);
  lv_obj_align(leaf, LV_ALIGN_CENTER, -15, -35);
  lv_obj_set_style_radius(leaf, 110, LV_PART_MAIN);
  lv_obj_set_style_bg_color(leaf, lv_color_hex(0x4F8A52), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(leaf, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_border_width(leaf, 0, LV_PART_MAIN);
  lv_obj_set_style_transform_rotation(leaf, 450, LV_PART_MAIN);
  lv_obj_set_style_transform_scale(leaf, 192, LV_PART_MAIN);
  lv_obj_set_style_opa(leaf, LV_OPA_TRANSP, LV_PART_MAIN);

  lv_obj_t *vein = lv_obj_create(screen);
  lv_obj_remove_style_all(vein);
  lv_obj_set_size(vein, 8, 170);
  lv_obj_align(vein, LV_ALIGN_CENTER, -32, -45);
  lv_obj_set_style_radius(vein, 4, LV_PART_MAIN);
  lv_obj_set_style_bg_color(vein, lv_color_hex(0xC9DFA9), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(vein, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_transform_rotation(vein, 450, LV_PART_MAIN);
  lv_obj_set_style_transform_scale(vein, 192, LV_PART_MAIN);
  lv_obj_set_style_opa(vein, LV_OPA_TRANSP, LV_PART_MAIN);

  lv_obj_t *name = lv_label_create(screen);
  lv_label_set_text(name, "Samwise");
  lv_obj_set_style_text_font(name, &lv_font_montserrat_48, LV_PART_MAIN);
  lv_obj_set_style_text_color(name, lv_color_hex(0xF1ECDC), LV_PART_MAIN);
  lv_obj_align(name, LV_ALIGN_CENTER, 0, 155);
  lv_obj_set_style_transform_scale(name, 192, LV_PART_MAIN);
  lv_obj_set_style_opa(name, LV_OPA_TRANSP, LV_PART_MAIN);

  createScaleAnimation(leaf, 192, 256, 50, animateLeafScale);
  createScaleAnimation(vein, 192, 256, 150, animateLeafScale);
  createScaleAnimation(name, 192, 256, 300, animateNameScale);

  lv_anim_t leafFade;
  lv_anim_init(&leafFade);
  lv_anim_set_var(&leafFade, leaf);
  lv_anim_set_values(&leafFade, LV_OPA_TRANSP, LV_OPA_COVER);
  lv_anim_set_duration(&leafFade, 360);
  lv_anim_set_delay(&leafFade, 50);
  lv_anim_set_exec_cb(&leafFade, animateOpacity);
  lv_anim_set_path_cb(&leafFade, lv_anim_path_ease_out);
  lv_anim_start(&leafFade);

  lv_anim_t veinFade;
  lv_anim_init(&veinFade);
  lv_anim_set_var(&veinFade, vein);
  lv_anim_set_values(&veinFade, LV_OPA_TRANSP, LV_OPA_COVER);
  lv_anim_set_duration(&veinFade, 300);
  lv_anim_set_delay(&veinFade, 150);
  lv_anim_set_exec_cb(&veinFade, animateOpacity);
  lv_anim_set_path_cb(&veinFade, lv_anim_path_ease_out);
  lv_anim_start(&veinFade);

  lv_anim_t nameFade;
  lv_anim_init(&nameFade);
  lv_anim_set_var(&nameFade, name);
  lv_anim_set_values(&nameFade, LV_OPA_TRANSP, LV_OPA_COVER);
  lv_anim_set_duration(&nameFade, 300);
  lv_anim_set_delay(&nameFade, 300);
  lv_anim_set_exec_cb(&nameFade, animateOpacity);
  lv_anim_set_path_cb(&nameFade, lv_anim_path_ease_out);
  lv_anim_start(&nameFade);
}

void createTemperatureScreen(lv_obj_t *screen) {
  lv_obj_set_style_bg_color(screen, lv_color_hex(0x183C2B), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, LV_PART_MAIN);

  lv_obj_t *title = lv_label_create(screen);
  lv_label_set_text(title, "Ambient Temperature");
  lv_obj_set_style_text_font(title, &lv_font_montserrat_32, LV_PART_MAIN);
  lv_obj_set_style_text_color(title, lv_color_hex(0xF1ECDC), LV_PART_MAIN);
  lv_obj_align(title, LV_ALIGN_CENTER, 0, -80);

  lv_obj_t *value = lv_label_create(screen);
  lv_label_set_text(value, "-- C");
  lv_obj_set_style_text_font(value, &lv_font_montserrat_48, LV_PART_MAIN);
  lv_obj_set_style_text_color(value, lv_color_hex(0xF1ECDC), LV_PART_MAIN);
  lv_obj_align(value, LV_ALIGN_CENTER, 0, 20);

  lv_obj_t *status = lv_label_create(screen);
  lv_label_set_text(status, "Waiting for sensor");
  lv_obj_set_style_text_font(status, &lv_font_montserrat_20, LV_PART_MAIN);
  lv_obj_set_style_text_color(status, lv_color_hex(0xC9DFA9), LV_PART_MAIN);
  lv_obj_align(status, LV_ALIGN_CENTER, 0, 100);
}

void createMoistureScreen(lv_obj_t *screen) {
  lv_obj_set_style_bg_color(screen, lv_color_hex(0x183C2B), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, LV_PART_MAIN);

  lv_obj_t *title = lv_label_create(screen);
  lv_label_set_text(title, "Soil Moisture");
  lv_obj_set_style_text_font(title, &lv_font_montserrat_32, LV_PART_MAIN);
  lv_obj_set_style_text_color(title, lv_color_hex(0xF1ECDC), LV_PART_MAIN);
  lv_obj_align(title, LV_ALIGN_CENTER, 0, -80);

  lv_obj_t *value = lv_label_create(screen);
  lv_label_set_text(value, "--%");
  lv_obj_set_style_text_font(value, &lv_font_montserrat_48, LV_PART_MAIN);
  lv_obj_set_style_text_color(value, lv_color_hex(0xF1ECDC), LV_PART_MAIN);
  lv_obj_align(value, LV_ALIGN_CENTER, 0, 20);

  lv_obj_t *status = lv_label_create(screen);
  lv_label_set_text(status, "Waiting for sensor");
  lv_obj_set_style_text_font(status, &lv_font_montserrat_20, LV_PART_MAIN);
  lv_obj_set_style_text_color(status, lv_color_hex(0xC9DFA9), LV_PART_MAIN);
  lv_obj_align(status, LV_ALIGN_CENTER, 0, 100);
}

void switchToScreen(uint8_t index) {
  if (index > 2 || index == activeScreenIndex) return;

  lv_obj_t *target = nullptr;
  lv_screen_load_anim_t animation = LV_SCR_LOAD_ANIM_MOVE_LEFT;
  if (index < activeScreenIndex) {
    animation = LV_SCR_LOAD_ANIM_MOVE_RIGHT;
  }

  if (index == 0) target = homeScreen;
  if (index == 1) target = moistureScreen;
  if (index == 2) target = temperatureScreen;

  activeScreenIndex = index;
  lv_screen_load_anim(
    target, animation, 220, 0, false);
}

void setup() {
  Serial.begin(115200);
  boardPowerOn();

  pinMode(ENCODER_A_PIN, INPUT);
  pinMode(ENCODER_B_PIN, INPUT);
  lastEncoderState =
    (digitalRead(ENCODER_A_PIN) << 1) |
    digitalRead(ENCODER_B_PIN);

  rawEncoderButtonState = boardPcf.digitalRead(P5, true);
  stableEncoderButtonState = rawEncoderButtonState;
  encoderButtonChangedAt = millis();
  lastInteractionMillis = millis();

  gfx->begin();
  panelBus->beginWrite();
  panelBus->writeCommand(0x36);
  panelBus->write(0x08);
  panelBus->endWrite();
  gfx->fillScreen(0x0000);

  boardTouch.begin(&Wire, 0x15);

  lv_init();
  lv_tick_set_cb(millis);

  const size_t bufferSize = sizeof(uint16_t) * SCREEN_WIDTH * 80;
  lvBuffer1 = (uint8_t *)heap_caps_malloc(bufferSize, MALLOC_CAP_SPIRAM);
  lvBuffer2 = (uint8_t *)heap_caps_malloc(bufferSize, MALLOC_CAP_SPIRAM);
  if (!lvBuffer1) lvBuffer1 = (uint8_t *)malloc(bufferSize);
  if (!lvBuffer2) lvBuffer2 = (uint8_t *)malloc(bufferSize);

  lvDisplay = lv_display_create(SCREEN_WIDTH, SCREEN_HEIGHT);
  lv_display_set_color_format(lvDisplay, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(
    lvDisplay, lvBuffer1, lvBuffer2, bufferSize,
    LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(lvDisplay, lvglFlush);

  homeScreen = lv_obj_create(NULL);
  moistureScreen = lv_obj_create(NULL);
  temperatureScreen = lv_obj_create(NULL);

  createWelcomeScreen(homeScreen);
  createMoistureScreen(moistureScreen);
  createTemperatureScreen(temperatureScreen);

  activeScreenIndex = 0;
  lv_screen_load(homeScreen);
}

void loop() {
  const uint8_t encoderState =
    (digitalRead(ENCODER_A_PIN) << 1) |
    digitalRead(ENCODER_B_PIN);

  encoderSteps += encoderTransitions[
    (lastEncoderState << 2) | encoderState];
  lastEncoderState = encoderState;

  if (encoderSteps >= 4) {
    if (screenOff) {
      wakeScreen();
    } else {
      setBrightness(brightnessPercent - 5);
      registerInteraction();
    }
    encoderSteps = 0;
  } else if (encoderSteps <= -4) {
    if (screenOff) {
      wakeScreen();
    } else {
      setBrightness(brightnessPercent + 5);
      registerInteraction();
    }
    encoderSteps = 0;
  }

  uint8_t sampledEncoderButton =
    boardPcf.digitalRead(P5, true);
  if (sampledEncoderButton != rawEncoderButtonState) {
    rawEncoderButtonState = sampledEncoderButton;
    encoderButtonChangedAt = millis();
  }
  if (rawEncoderButtonState != stableEncoderButtonState &&
      millis() - encoderButtonChangedAt >= 50) {
    stableEncoderButtonState = rawEncoderButtonState;
    if (stableEncoderButtonState == LOW) {
      registerInteraction();
      if (screenOff) {
        wakeScreen();
      }
    }
  }

  if (boardTouch.touched()) {
    CST_TS_Point point = boardTouch.getPoint(0);
    if (!wasTouchDown) {
      swipeStartX = point.x;
      swipeLastX = point.x;
      touchStartedOff = screenOff;
      wasTouchDown = true;
    } else {
      swipeLastX = point.x;
    }
    registerInteraction();
    if (screenOff) wakeScreen();
  } else if (wasTouchDown) {
    if (!touchStartedOff && !screenOff) {
      const int16_t deltaX = swipeLastX - swipeStartX;
      if (deltaX <= -80 && activeScreenIndex < 2) {
        switchToScreen(activeScreenIndex + 1);
      } else if (deltaX >= 80 && activeScreenIndex > 0) {
        switchToScreen(activeScreenIndex - 1);
      }
    }
    wasTouchDown = false;
  }

  if (!screenOff && millis() - lastInteractionMillis >= SCREEN_TIMEOUT_MS) {
    turnScreenOff();
  }

  lv_timer_handler();
  delay(1);
}