#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

struct RtspConfig {
  SemaphoreHandle_t cameraMutex;
  volatile bool *streamAllowed;
  volatile uint32_t *streamGeneration;
};

// Servidor RTSP en el puerto 554 con TCP entrelazado y JPEG (RFC 2435).
// Atiende un cliente a la vez y respeta Detener/Reproducir del portal.
bool startRtspServer(const RtspConfig &config);
