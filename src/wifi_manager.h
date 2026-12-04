#pragma once

#include <Arduino.h>

enum class WifiLinkState : uint8_t { AccessPoint, Connecting, Connected, Error };

bool startWifiManager();
void processWifiManager();
bool requestWifiScan();
bool requestWifiConnection(const char *ssid, const char *password);
WifiLinkState wifiLinkState();
String wifiStatusJson();
String wifiScanJson();
