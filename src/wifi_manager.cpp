#include "wifi_manager.h"

#include <DNSServer.h>
#include <Preferences.h>
#include <WiFi.h>

#include "config.h"

namespace {
constexpr unsigned long CONNECT_TIMEOUT_MS = 25000;
constexpr unsigned long EMPTY_AP_TIMEOUT_MS = 30000;
constexpr unsigned long RESET_HOLD_MS = 10000;
const IPAddress AP_IP(192, 168, 1, 1);
const IPAddress AP_MASK(255, 255, 255, 0);

struct Credentials {
  char ssid[33];
  char password[65];
};

enum class CommandType : uint8_t { Scan, Connect };
struct Command {
  CommandType type;
  Credentials credentials;
};

DNSServer dns;
Preferences preferences;
QueueHandle_t commands;
SemaphoreHandle_t stateMutex;
Credentials pending = {};
String state = "ap";
String message = "Punto de acceso listo.";
String stationIp;
String stationSsid;
String scanState = "idle";
String scanResults = "[]";
String scanMessage;
bool apActive = false;
bool connecting = false;
bool waitingDisconnect = false;
bool connectionQueued = false;
bool connected = false;
bool scanning = false;
bool buttonPressed = false;
unsigned long connectStarted = 0;
unsigned long queuedSince = 0;
unsigned long scanStarted = 0;
unsigned long emptySince = 0;
unsigned long buttonSince = 0;
unsigned long lastStatusUpdate = 0;
uint8_t apClients = 0;

String jsonString(const String &value) {
  String result = "\"";
  for (size_t i = 0; i < value.length(); ++i) {
    const unsigned char c = value[i];
    if (c == '"' || c == '\\') {
      result += '\\';
      result += static_cast<char>(c);
    } else if (c < 0x20) {
      char escape[7];
      snprintf(escape, sizeof(escape), "\\u%04x", c);
      result += escape;
    } else {
      result += static_cast<char>(c);
    }
  }
  result += '"';
  return result;
}

void setStatus(const char *newState, const char *newMessage) {
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  state = newState;
  message = newMessage;
  xSemaphoreGive(stateMutex);
}

bool startAccessPoint() {
  if (!WiFi.softAPConfig(AP_IP, AP_IP, AP_MASK) || !WiFi.softAP(AP_SSID)) {
    Serial.println("Error al iniciar el punto de acceso Wi-Fi");
    return false;
  }
  if (!dns.start(53, "*", AP_IP)) {
    Serial.println("Error al iniciar DNS del portal cautivo");
    WiFi.enableAP(false);
    return false;
  }
  apActive = true;
  emptySince = 0;
  Serial.printf("Red abierta: %s; portal: http://%s/\n", AP_SSID, AP_IP.toString().c_str());
  return true;
}

void startConnection(const Credentials &credentials) {
  if (!apActive && !startAccessPoint()) {
    setStatus("error", "No se pudo iniciar el punto de acceso.");
    return;
  }
  if (scanning) {
    setStatus("error", "Espera a que termine el escaneo.");
    return;
  }
  pending = credentials;
  waitingDisconnect = WiFi.status() == WL_CONNECTED;
  if (waitingDisconnect && !WiFi.disconnect(false, false)) {
    setStatus("error", "No se pudo desconectar de la red anterior.");
    Serial.println("Error al desconectar la red anterior");
    return;
  }
  connecting = true;
  connected = false;
  connectStarted = millis();
  emptySince = 0;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  stationIp = "";
  stationSsid = credentials.ssid;
  state = "connecting";
  message = "Conectando; el cambio de canal puede interrumpir el portal brevemente.";
  xSemaphoreGive(stateMutex);
  if (!waitingDisconnect) WiFi.begin(credentials.ssid, credentials.password);
}

bool overlapsAccessPoint() {
  const uint32_t commonMask = static_cast<uint32_t>(WiFi.subnetMask()) & static_cast<uint32_t>(AP_MASK);
  return (static_cast<uint32_t>(WiFi.localIP()) & commonMask) ==
         (static_cast<uint32_t>(AP_IP) & commonMask);
}

void finishScan(int count, const char *failureMessage = nullptr) {
  String results = "[";
  if (count >= 0) {
    const int limit = min(count, 40);
    for (int i = 0; i < limit; ++i) {
      const String ssid = WiFi.SSID(i);
      if (ssid.isEmpty()) continue;
      if (results.length() > 1) results += ',';
      results += "{\"ssid\":";
      results += jsonString(ssid);
      results += ",\"rssi\":";
      results += String(WiFi.RSSI(i));
      results += ",\"secure\":";
      results += WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "false}" : "true}";
    }
  }
  results += ']';
  WiFi.scanDelete();
  scanning = false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  scanResults = results;
  scanState = count >= 0 ? "done" : "error";
  scanMessage = count >= 0 ? "" : failureMessage;
  xSemaphoreGive(stateMutex);
  if (count < 0) {
    Serial.printf("Error al escanear redes Wi-Fi: %s (resultado=%d, tiempo=%lu ms, modo=%d, estado=%d)\n",
                  failureMessage, count, millis() - scanStarted, WiFi.getMode(), WiFi.status());
  }
}

void processCommands() {
  Command command;
  while (xQueueReceive(commands, &command, 0) == pdTRUE) {
    if (command.type == CommandType::Connect) {
      pending = command.credentials;
      connectionQueued = true;
      queuedSince = millis();
      setStatus("connecting", "Preparando la conexion Wi-Fi.");
    } else if (connecting || scanning || connectionQueued) {
      xSemaphoreTake(stateMutex, portMAX_DELAY);
      scanState = "error";
      scanMessage = "El Wi-Fi esta ocupado conectando o escaneando.";
      xSemaphoreGive(stateMutex);
    } else {
      WiFi.scanDelete();
      xSemaphoreTake(stateMutex, portMAX_DELAY);
      scanState = "scanning";
      scanResults = "[]";
      scanMessage = "";
      xSemaphoreGive(stateMutex);
      scanStarted = millis();
      // Arduino ESP32 calcula el tiempo limite como 20 veces el tiempo por canal.
      const int result = WiFi.scanNetworks(true, false, false, 750);
      if (result == WIFI_SCAN_RUNNING) scanning = true;
      else finishScan(result, "No se pudo iniciar el escaneo.");
    }
  }
}

void processConnection() {
  const bool hasIp = WiFi.status() == WL_CONNECTED;
  if (connecting && waitingDisconnect && !hasIp) {
    waitingDisconnect = false;
    WiFi.begin(pending.ssid, pending.password);
  } else if (connecting && !waitingDisconnect && hasIp) {
    connecting = false;
    if (overlapsAccessPoint()) {
      WiFi.disconnect(false, false);
      setStatus("error", "Red rechazada: su subred se superpone con 192.168.1.0/24.");
      Serial.println("Red rechazada por conflicto con la subred del AP");
      return;
    }
    connected = true;
    const bool saved = preferences.putBytes("network", &pending, sizeof(pending)) == sizeof(pending);
    xSemaphoreTake(stateMutex, portMAX_DELAY);
    stationIp = WiFi.localIP().toString();
    stationSsid = pending.ssid;
    state = "connected";
    message = saved ? "Conectado."
                    : "Conectado, pero no se pudo guardar la red para el reinicio.";
    xSemaphoreGive(stateMutex);
    Serial.printf("Wi-Fi conectado; IP: %s\n", WiFi.localIP().toString().c_str());
    if (!saved) Serial.println("Error al guardar la configuracion Wi-Fi");
  } else if (connecting && millis() - connectStarted >= CONNECT_TIMEOUT_MS) {
    WiFi.disconnect(false, false);
    connecting = false;
    setStatus("error", "No se pudo conectar. Comprueba la red y la contrasena.");
    Serial.println("Tiempo de conexion Wi-Fi agotado");
  } else if (connected && !hasIp) {
    connected = false;
    if (!apActive && !startAccessPoint()) {
      setStatus("error", "Se perdio la red y no se pudo iniciar el AP.");
      return;
    }
    xSemaphoreTake(stateMutex, portMAX_DELAY);
    stationIp = "";
    state = "error";
    message = "Se perdio la conexion Wi-Fi. El punto de acceso esta activo.";
    xSemaphoreGive(stateMutex);
    Serial.println("Se perdio la conexion Wi-Fi");
  }
}

void processButton() {
  if (digitalRead(WIFI_RESET_PIN) == LOW) {
    if (!buttonPressed) {
      buttonPressed = true;
      buttonSince = millis();
    } else if (millis() - buttonSince >= RESET_HOLD_MS) {
      buttonPressed = false;
      if (!preferences.clear()) {
        setStatus("error", "No se pudo borrar la configuracion Wi-Fi.");
        Serial.println("Error al borrar la configuracion Wi-Fi");
        return;
      }
      Serial.println("Configuracion Wi-Fi borrada; reiniciando");
      delay(100);
      ESP.restart();
    }
  } else {
    buttonPressed = false;
  }
}
}

bool startWifiManager() {
  pinMode(WIFI_RESET_PIN, INPUT_PULLUP);
  commands = xQueueCreate(4, sizeof(Command));
  stateMutex = xSemaphoreCreateMutex();
  if (!commands || !stateMutex || !preferences.begin("wifi", false)) {
    Serial.println("Error al iniciar el gestor de Wi-Fi");
    return false;
  }
  WiFi.persistent(false);
  if (!WiFi.mode(WIFI_AP_STA) || !WiFi.setAutoReconnect(false) || !startAccessPoint()) return false;
  Credentials saved = {};
  if (preferences.getBytesLength("network") == sizeof(saved) &&
      preferences.getBytes("network", &saved, sizeof(saved)) == sizeof(saved) &&
      saved.ssid[0] && memchr(saved.ssid, '\0', sizeof(saved.ssid)) &&
      memchr(saved.password, '\0', sizeof(saved.password))) {
    startConnection(saved);
  }
  return true;
}

void processWifiManager() {
  if (apActive) dns.processNextRequest();
  processButton();
  processCommands();
  if (connectionQueued && millis() - queuedSince >= 500) {
    connectionQueued = false;
    startConnection(pending);
  }
  if (scanning) {
    const int result = WiFi.scanComplete();
    if (result != WIFI_SCAN_RUNNING) finishScan(result, "El escaneo fallo o agoto el tiempo de espera.");
  }
  processConnection();
  if (millis() - lastStatusUpdate >= 1000) {
    lastStatusUpdate = millis();
    const uint8_t clients = apActive ? WiFi.softAPgetStationNum() : 0;
    xSemaphoreTake(stateMutex, portMAX_DELAY);
    apClients = clients;
    xSemaphoreGive(stateMutex);
    if (connected && apActive && !scanning && !connectionQueued) {
      if (clients) emptySince = 0;
      else if (!emptySince) emptySince = millis();
      else if (millis() - emptySince >= EMPTY_AP_TIMEOUT_MS) {
        if (WiFi.enableAP(false)) {
          dns.stop();
          apActive = false;
          Serial.println("AP apagado tras 30 segundos sin clientes");
        } else {
          Serial.println("Error al apagar el AP");
          emptySince = millis();
        }
      }
    } else {
      emptySince = 0;
    }
  }
}

bool requestWifiScan() {
  Command command = {};
  command.type = CommandType::Scan;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  scanState = "scanning";
  scanResults = "[]";
  scanMessage = "";
  const bool queued = xQueueSend(commands, &command, 0) == pdTRUE;
  if (!queued) scanState = "error";
  xSemaphoreGive(stateMutex);
  return queued;
}

bool requestWifiConnection(const char *ssid, const char *password) {
  Command command = {};
  command.type = CommandType::Connect;
  strlcpy(command.credentials.ssid, ssid, sizeof(command.credentials.ssid));
  strlcpy(command.credentials.password, password, sizeof(command.credentials.password));
  return xQueueSend(commands, &command, 0) == pdTRUE;
}

WifiLinkState wifiLinkState() {
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  WifiLinkState result = WifiLinkState::Error;
  if (state == "ap") result = WifiLinkState::AccessPoint;
  else if (state == "connecting") result = WifiLinkState::Connecting;
  else if (state == "connected") result = WifiLinkState::Connected;
  xSemaphoreGive(stateMutex);
  return result;
}

String wifiStatusJson() {
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  String json = "{\"state\":" + jsonString(state) + ",\"message\":" + jsonString(message) +
                ",\"ssid\":" + jsonString(stationSsid) + ",\"ip\":" + jsonString(stationIp) +
                ",\"clients\":" + String(apClients) + "}";
  xSemaphoreGive(stateMutex);
  return json;
}

String wifiScanJson() {
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  String json = "{\"state\":" + jsonString(scanState) + ",\"message\":" + jsonString(scanMessage) +
                ",\"networks\":" + scanResults + "}";
  xSemaphoreGive(stateMutex);
  return json;
}
