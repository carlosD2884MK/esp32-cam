#include <Arduino.h>
#include <WiFi.h>
#include <esp_camera.h>
#include <esp_http_server.h>
#include <driver/gpio.h>

#include "config.h"
#include "onvif.h"
#include "portal_page.h"
#include "rtsp_server.h"
#include "status_led.h"
#include "wifi_manager.h"

namespace {
struct Resolution {
  framesize_t size;
  uint16_t width;
  uint16_t height;
};

const Resolution RESOLUTIONS[] = {
    {FRAMESIZE_QVGA, 320, 240},
    {FRAMESIZE_VGA, 640, 480},
    {FRAMESIZE_SVGA, 800, 600},
    {FRAMESIZE_XGA, 1024, 768},
    {FRAMESIZE_HD, 1280, 720},
    {FRAMESIZE_SXGA, 1280, 1024},
    {FRAMESIZE_UXGA, 1600, 1200},
};
constexpr int RESOLUTION_COUNT = sizeof(RESOLUTIONS) / sizeof(RESOLUTIONS[0]);
constexpr int DEFAULT_RESOLUTION = 1;
constexpr int MIN_QUALITY = 10;
constexpr int MAX_QUALITY = 50;
constexpr int DEFAULT_QUALITY = 12;
constexpr size_t MAX_ONVIF_BODY = 4096;

SemaphoreHandle_t cameraMutex;
bool cameraReady = false;
bool wifiManagerReady = false;
bool fatalError = false;
int resolutionIndex = DEFAULT_RESOLUTION;
int jpegQuality = DEFAULT_QUALITY;
httpd_handle_t webServer = nullptr;
httpd_handle_t streamServer = nullptr;
// El video solo sirve a un cliente a la vez: cada Reproducir/Detener cambia la generacion
// y cierra el stream activo, asi el siguiente cliente puede conectarse.
volatile bool streamAllowed = true;
volatile uint32_t streamGeneration = 0;
uint8_t *savedPhoto = nullptr;
size_t savedPhotoSize = 0;

esp_err_t pageHandler(httpd_req_t *req) {
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, PORTAL_PAGE, HTTPD_RESP_USE_STRLEN);
}

esp_err_t redirectHandler(httpd_req_t *req) {
  httpd_resp_set_status(req, "302 Found");
  httpd_resp_set_hdr(req, "Location", "http://192.168.1.1/");
  return httpd_resp_send(req, nullptr, 0);
}

// Captura un JPEG. Con keepPhoto se guarda una copia para /photo y /download.
esp_err_t sendFrame(httpd_req_t *req, bool keepPhoto) {
  if (!cameraReady) {
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Camara no disponible");
  }
  if (xSemaphoreTake(cameraMutex, pdMS_TO_TICKS(3000)) != pdTRUE) {
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Camara ocupada");
  }
  camera_fb_t *frame = esp_camera_fb_get();
  if (!frame) {
    xSemaphoreGive(cameraMutex);
    Serial.println("Error al capturar foto");
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Error de captura");
  }
  if (keepPhoto) {
    uint8_t *photo = psramFound() ? static_cast<uint8_t *>(ps_malloc(frame->len)) : nullptr;
    if (!photo) photo = static_cast<uint8_t *>(malloc(frame->len));
    if (!photo) {
      esp_camera_fb_return(frame);
      xSemaphoreGive(cameraMutex);
      Serial.println("Sin memoria para guardar la foto");
      return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Sin memoria para guardar la foto");
    }
    memcpy(photo, frame->buf, frame->len);
    free(savedPhoto);
    savedPhoto = photo;
    savedPhotoSize = frame->len;
  }
  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  esp_err_t result = httpd_resp_send(req, reinterpret_cast<const char *>(frame->buf), frame->len);
  esp_camera_fb_return(frame);
  xSemaphoreGive(cameraMutex);
  return result;
}

esp_err_t captureHandler(httpd_req_t *req) {
  return sendFrame(req, true);
}

esp_err_t snapshotHandler(httpd_req_t *req) {
  return sendFrame(req, false);
}

esp_err_t photoHandler(httpd_req_t *req) {
  if (!savedPhoto) {
    return httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Primero toma una foto");
  }
  httpd_resp_set_type(req, "image/jpeg");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  if (strcmp(req->uri, "/download") == 0) {
    httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"foto.jpg\"");
  }
  return httpd_resp_send(req, reinterpret_cast<const char *>(savedPhoto), savedPhotoSize);
}

esp_err_t sendJson(httpd_req_t *req, const String &json) {
  httpd_resp_set_type(req, "application/json; charset=utf-8");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  return httpd_resp_send(req, json.c_str(), json.length());
}

// Usa la IP con la que el navegador llego al equipo, para que las URL sean accesibles desde esa red.
String requestHost(httpd_req_t *req) {
  char host[64] = {};
  if (httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) == ESP_OK) {
    String value(host);
    const int colon = value.indexOf(':');
    if (colon >= 0) value = value.substring(0, colon);
    IPAddress address;
    if (address.fromString(value)) return value;
  }
  if (WiFi.status() == WL_CONNECTED) return WiFi.localIP().toString();
  return "192.168.1.1";
}

esp_err_t cameraInfoHandler(httpd_req_t *req) {
  const String host = requestHost(req);
  const String json = "{\"stream\":\"http://" + host + ":81/stream\"," +
                      "\"rtsp\":\"rtsp://" + host + ":554/stream\"," +
                      "\"snapshot\":\"http://" + host + "/snapshot.jpg\"," +
                      "\"onvifDevice\":\"http://" + host + "/onvif/device_service\"," +
                      "\"resolution\":" + String(resolutionIndex) + "," +
                      "\"quality\":" + String(jpegQuality) + "," +
                      "\"camera\":" + (cameraReady ? "true" : "false") + "," +
                      "\"onvif\":" + (onvifDiscoveryActive() ? "true" : "false") + "}";
  return sendJson(req, json);
}

bool parseIntValue(const char *text, int &value) {
  char *end = nullptr;
  const long parsed = strtol(text, &end, 10);
  if (end == text || *end != '\0') return false;
  value = static_cast<int>(parsed);
  return true;
}

esp_err_t cameraSettingsHandler(httpd_req_t *req) {
  char query[32] = {};
  char value[8] = {};
  if (httpd_req_get_url_query_str(req, query, sizeof(query)) != ESP_OK) {
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Falta el ajuste");
  }
  if (!cameraReady) {
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Camara no disponible");
  }

  if (httpd_query_key_value(query, "res", value, sizeof(value)) == ESP_OK) {
    int index = 0;
    if (!parseIntValue(value, index) || index < 0 || index >= RESOLUTION_COUNT) {
      return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Resolucion no valida");
    }
    if (xSemaphoreTake(cameraMutex, pdMS_TO_TICKS(3000)) != pdTRUE) {
      return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Camara ocupada");
    }
    sensor_t *sensor = esp_camera_sensor_get();
    const bool ok = sensor && sensor->set_framesize(sensor, RESOLUTIONS[index].size) == 0;
    if (ok) resolutionIndex = index;
    xSemaphoreGive(cameraMutex);
    if (!ok) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "No se pudo cambiar la resolucion");
    return httpd_resp_sendstr(req, "OK");
  }

  if (httpd_query_key_value(query, "quality", value, sizeof(value)) == ESP_OK) {
    int quality = 0;
    if (!parseIntValue(value, quality) || quality < MIN_QUALITY || quality > MAX_QUALITY) {
      return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Calidad no valida");
    }
    if (xSemaphoreTake(cameraMutex, pdMS_TO_TICKS(3000)) != pdTRUE) {
      return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Camara ocupada");
    }
    sensor_t *sensor = esp_camera_sensor_get();
    const bool ok = sensor && sensor->set_quality(sensor, quality) == 0;
    if (ok) jpegQuality = quality;
    xSemaphoreGive(cameraMutex);
    if (!ok) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "No se pudo cambiar la calidad");
    return httpd_resp_sendstr(req, "OK");
  }

  return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Ajuste no valido");
}

esp_err_t wifiStatusHandler(httpd_req_t *req) {
  return sendJson(req, wifiStatusJson());
}

esp_err_t wifiScanHandler(httpd_req_t *req) {
  if (req->method == HTTP_GET) return sendJson(req, wifiScanJson());
  if (!requestWifiScan()) {
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Gestor Wi-Fi ocupado");
  }
  return httpd_resp_sendstr(req, "OK");
}

int hexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool decodeFormValue(const char *input, char *output, size_t capacity) {
  size_t length = 0;
  while (*input) {
    char c = *input++;
    if (c == '+') c = ' ';
    else if (c == '%') {
      if (!input[0] || !input[1]) return false;
      const int high = hexDigit(input[0]);
      const int low = hexDigit(input[1]);
      if (high < 0 || low < 0) return false;
      c = static_cast<char>((high << 4) | low);
      input += 2;
      if (!c) return false;
    }
    if (length + 1 >= capacity) return false;
    output[length++] = c;
  }
  output[length] = '\0';
  return true;
}

esp_err_t wifiConnectHandler(httpd_req_t *req) {
  char body[384];
  if (req->content_len <= 0 || req->content_len >= sizeof(body)) {
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Datos Wi-Fi invalidos");
  }
  size_t received = 0;
  while (received < req->content_len) {
    const int count = httpd_req_recv(req, body + received, req->content_len - received);
    if (count <= 0) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "No se recibieron los datos Wi-Fi");
    received += count;
  }
  body[received] = '\0';
  char ssid[33] = {};
  char password[65] = {};
  bool hasSsid = false;
  bool hasPassword = false;
  char *save = nullptr;
  for (char *part = strtok_r(body, "&", &save); part; part = strtok_r(nullptr, "&", &save)) {
    if (strncmp(part, "ssid=", 5) == 0 && !hasSsid) {
      hasSsid = decodeFormValue(part + 5, ssid, sizeof(ssid));
      if (!hasSsid) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Nombre de red invalido");
    } else if (strncmp(part, "password=", 9) == 0 && !hasPassword) {
      hasPassword = decodeFormValue(part + 9, password, sizeof(password));
      if (!hasPassword) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Contrasena invalida");
    } else {
      return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Datos Wi-Fi invalidos");
    }
  }
  const size_t passwordLength = strlen(password);
  if (!hasSsid || !ssid[0] || !hasPassword ||
      (passwordLength > 0 && passwordLength < 8) ||
      (passwordLength == 64 && strspn(password, "0123456789abcdefABCDEF") != 64)) {
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Red o contrasena invalidas");
  }
  if (!requestWifiConnection(ssid, password)) {
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Gestor Wi-Fi ocupado");
  }
  return httpd_resp_sendstr(req, "OK");
}

esp_err_t onvifHandler(httpd_req_t *req) {
  if (req->content_len == 0 || req->content_len > MAX_ONVIF_BODY) {
    return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Solicitud ONVIF invalida");
  }
  char *body = static_cast<char *>(malloc(req->content_len + 1));
  if (!body) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Sin memoria");
  size_t received = 0;
  while (received < req->content_len) {
    const int count = httpd_req_recv(req, body + received, req->content_len - received);
    if (count <= 0) {
      free(body);
      return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "No se recibio la solicitud ONVIF");
    }
    received += count;
  }
  body[received] = '\0';
  String response;
  const Resolution &resolution = RESOLUTIONS[resolutionIndex];
  const bool ok = handleOnvifRequest(String(body), requestHost(req), resolution.width, resolution.height, response);
  free(body);
  httpd_resp_set_type(req, "application/soap+xml; charset=utf-8");
  httpd_resp_set_status(req, ok ? "200 OK" : "400 Bad Request");
  return httpd_resp_send(req, response.c_str(), response.length());
}

esp_err_t streamControlHandler(httpd_req_t *req) {
  streamAllowed = strcmp(req->uri, "/stream/play") == 0;
  streamGeneration = streamGeneration + 1;
  return httpd_resp_sendstr(req, "OK");
}

esp_err_t streamHandler(httpd_req_t *req) {
  if (!cameraReady) {
    return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Camara no disponible");
  }
  if (!streamAllowed) {
    httpd_resp_set_status(req, "503 Service Unavailable");
    return httpd_resp_sendstr(req, "Video detenido desde el portal");
  }
  httpd_resp_set_type(req, "multipart/x-mixed-replace; boundary=frame");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  const uint32_t generation = streamGeneration;
  while (generation == streamGeneration) {
    if (xSemaphoreTake(cameraMutex, pdMS_TO_TICKS(3000)) != pdTRUE) {
      Serial.println("Camara ocupada durante video");
      break;
    }
    camera_fb_t *frame = esp_camera_fb_get();
    if (!frame) {
      xSemaphoreGive(cameraMutex);
      Serial.println("Error al capturar video");
      break;
    }
    char header[100];
    int length = snprintf(header, sizeof(header),
                          "--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
                          static_cast<unsigned>(frame->len));
    esp_err_t result = httpd_resp_send_chunk(req, header, length);
    if (result == ESP_OK) {
      result = httpd_resp_send_chunk(req, reinterpret_cast<const char *>(frame->buf), frame->len);
    }
    if (result == ESP_OK) result = httpd_resp_send_chunk(req, "\r\n", 2);
    esp_camera_fb_return(frame);
    xSemaphoreGive(cameraMutex);
    if (result != ESP_OK) break;
    vTaskDelay(pdMS_TO_TICKS(30));
  }
  return ESP_FAIL;
}

bool startCamera() {
  camera_config_t config = {};
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = CAM_D0;
  config.pin_d1 = CAM_D1;
  config.pin_d2 = CAM_D2;
  config.pin_d3 = CAM_D3;
  config.pin_d4 = CAM_D4;
  config.pin_d5 = CAM_D5;
  config.pin_d6 = CAM_D6;
  config.pin_d7 = CAM_D7;
  config.pin_xclk = CAM_XCLK;
  config.pin_pclk = CAM_PCLK;
  config.pin_vsync = CAM_VSYNC;
  config.pin_href = CAM_HREF;
  config.pin_sccb_sda = CAM_SIOD;
  config.pin_sccb_scl = CAM_SIOC;
  config.pin_pwdn = CAM_PWDN;
  config.pin_reset = CAM_RESET;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;
  config.frame_size = RESOLUTIONS[resolutionIndex].size;
  config.jpeg_quality = jpegQuality;
  config.fb_count = psramFound() ? 2 : 1;
  config.fb_location = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;
  config.grab_mode = CAMERA_GRAB_LATEST;
  esp_err_t result = esp_camera_init(&config);
  if (result != ESP_OK) {
    Serial.printf("Error al iniciar camara: 0x%x\n", result);
    return false;
  }
  sensor_t *sensor = esp_camera_sensor_get();
  if (!sensor || sensor->set_vflip(sensor, 1) != 0 || sensor->set_hmirror(sensor, 1) != 0) {
    Serial.println("No se pudo ajustar la orientacion de la camara");
    esp_camera_deinit();
    return false;
  }
  if (gpio_set_drive_capability(static_cast<gpio_num_t>(CAM_XCLK), GPIO_DRIVE_CAP_0) != ESP_OK) {
    Serial.println("No se pudo ajustar la intensidad de XCLK");
  }
  Serial.printf("Camara iniciada. PSRAM: %s\n", psramFound() ? "si" : "no");
  return true;
}

bool startServers() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.uri_match_fn = httpd_uri_match_wildcard;
  config.send_wait_timeout = 3;
  config.max_uri_handlers = 18;
  if (httpd_start(&webServer, &config) != ESP_OK) return false;
  const httpd_uri_t page = {"/", HTTP_GET, pageHandler, nullptr};
  const httpd_uri_t capture = {"/capture", HTTP_GET, captureHandler, nullptr};
  const httpd_uri_t snapshot = {"/snapshot.jpg", HTTP_GET, snapshotHandler, nullptr};
  const httpd_uri_t photo = {"/photo", HTTP_GET, photoHandler, nullptr};
  const httpd_uri_t download = {"/download", HTTP_GET, photoHandler, nullptr};
  const httpd_uri_t cameraInfo = {"/camera/info", HTTP_GET, cameraInfoHandler, nullptr};
  const httpd_uri_t cameraSettings = {"/camera/settings", HTTP_POST, cameraSettingsHandler, nullptr};
  const httpd_uri_t streamPlay = {"/stream/play", HTTP_POST, streamControlHandler, nullptr};
  const httpd_uri_t streamStop = {"/stream/stop", HTTP_POST, streamControlHandler, nullptr};
  const httpd_uri_t wifiStatus = {"/wifi/status", HTTP_GET, wifiStatusHandler, nullptr};
  const httpd_uri_t wifiScanGet = {"/wifi/scan", HTTP_GET, wifiScanHandler, nullptr};
  const httpd_uri_t wifiScanPost = {"/wifi/scan", HTTP_POST, wifiScanHandler, nullptr};
  const httpd_uri_t wifiConnect = {"/wifi/connect", HTTP_POST, wifiConnectHandler, nullptr};
  const httpd_uri_t onvifDevice = {"/onvif/device_service", HTTP_POST, onvifHandler, nullptr};
  const httpd_uri_t onvifMedia = {"/onvif/media_service", HTTP_POST, onvifHandler, nullptr};
  const httpd_uri_t redirect = {"/*", HTTP_GET, redirectHandler, nullptr};
  if (httpd_register_uri_handler(webServer, &page) != ESP_OK ||
      httpd_register_uri_handler(webServer, &capture) != ESP_OK ||
      httpd_register_uri_handler(webServer, &snapshot) != ESP_OK ||
      httpd_register_uri_handler(webServer, &photo) != ESP_OK ||
      httpd_register_uri_handler(webServer, &download) != ESP_OK ||
      httpd_register_uri_handler(webServer, &cameraInfo) != ESP_OK ||
      httpd_register_uri_handler(webServer, &cameraSettings) != ESP_OK ||
      httpd_register_uri_handler(webServer, &streamPlay) != ESP_OK ||
      httpd_register_uri_handler(webServer, &streamStop) != ESP_OK ||
      httpd_register_uri_handler(webServer, &wifiStatus) != ESP_OK ||
      httpd_register_uri_handler(webServer, &wifiScanGet) != ESP_OK ||
      httpd_register_uri_handler(webServer, &wifiScanPost) != ESP_OK ||
      httpd_register_uri_handler(webServer, &wifiConnect) != ESP_OK ||
      httpd_register_uri_handler(webServer, &onvifDevice) != ESP_OK ||
      httpd_register_uri_handler(webServer, &onvifMedia) != ESP_OK ||
      httpd_register_uri_handler(webServer, &redirect) != ESP_OK) return false;

  config.server_port = 81;
  config.ctrl_port++;
  if (httpd_start(&streamServer, &config) != ESP_OK) return false;
  const httpd_uri_t stream = {"/stream", HTTP_GET, streamHandler, nullptr};
  return httpd_register_uri_handler(streamServer, &stream) == ESP_OK;
}

LedStatus desiredLedStatus() {
  if (fatalError) return LedStatus::Fatal;
  if (!wifiManagerReady) return LedStatus::Booting;
  if (!cameraReady) return LedStatus::CameraError;
  switch (wifiLinkState()) {
    case WifiLinkState::AccessPoint:
      return LedStatus::AccessPoint;
    case WifiLinkState::Connecting:
      return LedStatus::Connecting;
    case WifiLinkState::Connected:
      return LedStatus::Connected;
    case WifiLinkState::Error:
      break;
  }
  return LedStatus::WifiError;
}
}  // namespace

void setup() {
  Serial.begin(115200);
  delay(500);
  startStatusLed();
  setStatusLed(LedStatus::Booting);
  cameraMutex = xSemaphoreCreateMutex();
  if (!cameraMutex) {
    Serial.println("Error al crear el bloqueo de la camara");
    fatalError = true;
    return;
  }
  cameraReady = startCamera();
  wifiManagerReady = startWifiManager();
  if (!wifiManagerReady) {
    Serial.println("Error al iniciar Wi-Fi");
    fatalError = true;
    return;
  }
  if (!startServers()) {
    Serial.println("Error al iniciar los servidores HTTP");
    fatalError = true;
    return;
  }
  const RtspConfig rtspConfig = {cameraMutex, &streamAllowed, &streamGeneration};
  if (!cameraReady || !startRtspServer(rtspConfig)) {
    Serial.println("RTSP no disponible en el puerto 554");
  }
}

void loop() {
  if (wifiManagerReady) processWifiManager();
  const bool connected = wifiManagerReady && wifiLinkState() == WifiLinkState::Connected;
  updateOnvifDiscovery(connected ? WiFi.localIP() : IPAddress());
  processOnvifDiscovery();
  setStatusLed(desiredLedStatus());
  updateStatusLed();
  delay(2);
}
