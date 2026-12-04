#pragma once

#include <Arduino.h>

enum class LedStatus : uint8_t {
  Booting,
  AccessPoint,
  Connecting,
  Connected,
  WifiError,
  CameraError,
  Fatal,
};

void startStatusLed();
void setStatusLed(LedStatus status);
void updateStatusLed();
const char *statusLedName(LedStatus status);
