#include "status_led.h"

#include <Adafruit_NeoPixel.h>

#include "config.h"

namespace {
Adafruit_NeoPixel rgb(1, RGB_PIN, NEO_RGB + NEO_KHZ800);

struct Pattern {
  uint8_t r;
  uint8_t g;
  uint8_t b;
  uint16_t onMs;
  uint16_t offMs;  // 0 indica color fijo.
};

// Brillo bajo para que el LED no moleste. El orden coincide con LedStatus.
constexpr Pattern PATTERNS[] = {
    {20, 20, 20, 120, 120},  // Booting: blanco parpadeo rapido.
    {0, 0, 40, 300, 1700},   // AccessPoint: azul parpadeo lento.
    {40, 25, 0, 150, 350},   // Connecting: ambar.
    {0, 40, 0, 0, 0},        // Connected: verde fijo.
    {40, 0, 40, 250, 250},   // WifiError: magenta parpadeo.
    {40, 0, 0, 250, 250},    // CameraError: rojo parpadeo.
    {40, 0, 0, 0, 0},        // Fatal: rojo fijo.
};

LedStatus current = LedStatus::Booting;
unsigned long changedAt = 0;
uint32_t lastColor = 0;
}

void startStatusLed() {
  rgb.begin();
  rgb.setPixelColor(0, 0);
  rgb.show();
}

void setStatusLed(LedStatus status) {
  if (status == current) return;
  current = status;
  changedAt = millis();
}

void updateStatusLed() {
  const Pattern &pattern = PATTERNS[static_cast<uint8_t>(current)];
  bool on = true;
  if (pattern.offMs) {
    const unsigned long cycle = pattern.onMs + pattern.offMs;
    on = (millis() - changedAt) % cycle < pattern.onMs;
  }
  const uint32_t color = on ? rgb.Color(pattern.r, pattern.g, pattern.b) : 0;
  if (color != lastColor) {
    rgb.setPixelColor(0, color);
    rgb.show();
    lastColor = color;
  }
}

const char *statusLedName(LedStatus status) {
  switch (status) {
    case LedStatus::Booting: return "booting";
    case LedStatus::AccessPoint: return "access_point";
    case LedStatus::Connecting: return "connecting";
    case LedStatus::Connected: return "connected";
    case LedStatus::WifiError: return "wifi_error";
    case LedStatus::CameraError: return "camera_error";
    case LedStatus::Fatal: return "fatal";
  }
  return "unknown";
}
