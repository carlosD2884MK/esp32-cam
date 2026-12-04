#pragma once

// Red abierta para pruebas locales. Cualquier persona cercana puede acceder.
constexpr char AP_SSID[] = "MKJ-CAM";

// Mapa habitual de GOOUUU ESP32-S3-CAM; verificar en la revision V1.5.
constexpr int CAM_PWDN = -1;
constexpr int CAM_RESET = -1;
constexpr int CAM_XCLK = 15;
constexpr int CAM_SIOD = 4;
constexpr int CAM_SIOC = 5;
constexpr int CAM_D0 = 11;
constexpr int CAM_D1 = 9;
constexpr int CAM_D2 = 8;
constexpr int CAM_D3 = 10;
constexpr int CAM_D4 = 12;
constexpr int CAM_D5 = 18;
constexpr int CAM_D6 = 17;
constexpr int CAM_D7 = 16;
constexpr int CAM_VSYNC = 6;
constexpr int CAM_HREF = 7;
constexpr int CAM_PCLK = 13;
constexpr int RGB_PIN = 48;
constexpr int WIFI_RESET_PIN = 20;
