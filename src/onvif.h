#pragma once

#include <Arduino.h>

void updateOnvifDiscovery(IPAddress deviceIp);
void processOnvifDiscovery();
bool onvifDiscoveryActive();
bool handleOnvifRequest(const String &request, const String &host, uint16_t width, uint16_t height, String &response);
