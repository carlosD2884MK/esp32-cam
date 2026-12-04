#include "rtsp_server.h"

#include <WiFi.h>
#include <esp_camera.h>
#include <esp_system.h>
#include <strings.h>

namespace {
constexpr uint16_t RTSP_PORT = 554;
constexpr uint32_t SESSION_IDLE_MS = 60000;
constexpr uint32_t MESSAGE_TIMEOUT_MS = 3000;
constexpr size_t MAX_PACKET = 1400;
constexpr size_t MAX_MESSAGE = 1024;
constexpr size_t QUANT_HEADER_SIZE = 4 + 64 + 64;
constexpr uint8_t JPEG_PAYLOAD_TYPE = 26;
constexpr uint32_t RTP_SSRC = 0x4D4B4341;  // "MKCA"
constexpr char ALLOWED_METHODS[] = "OPTIONS, DESCRIBE, SETUP, PLAY, PAUSE, TEARDOWN, GET_PARAMETER";

RtspConfig config = {};
WiFiServer rtspServer(RTSP_PORT);

struct JpegInfo {
  const uint8_t *scan;
  size_t scanLength;
  uint8_t type;
  uint16_t width;
  uint16_t height;
  uint8_t lumaQ[64];
  uint8_t chromaQ[64];
};

struct RtspState {
  char id[12];
  bool setup;
  bool playing;
};

enum class ReadResult { Message, Interleaved, Closed };

uint16_t readBe16(const uint8_t *p) {
  return static_cast<uint16_t>((p[0] << 8) | p[1]);
}

// Extrae tamano, muestreo, tablas de cuantizacion y datos comprimidos de un JPEG baseline.
bool parseJpeg(const uint8_t *data, size_t length, JpegInfo &info) {
  if (length < 4 || data[0] != 0xFF || data[1] != 0xD8) return false;
  bool haveSof = false;
  bool haveLuma = false;
  bool haveChroma = false;
  size_t pos = 2;
  while (pos + 4 <= length) {
    if (data[pos] != 0xFF) return false;
    const uint8_t marker = data[pos + 1];
    if (marker == 0xFF) {
      pos++;
      continue;
    }
    if (marker == 0xD9) break;
    const size_t segmentLength = readBe16(data + pos + 2);
    if (segmentLength < 2 || pos + 2 + segmentLength > length) return false;
    const uint8_t *body = data + pos + 4;
    const size_t bodyLength = segmentLength - 2;
    if (marker == 0xC0) {
      if (bodyLength < 15 || body[0] != 8 || body[5] != 3) return false;
      info.height = readBe16(body + 1);
      info.width = readBe16(body + 3);
      if (body[7] == 0x21) {
        info.type = 0;  // 4:2:2
      } else if (body[7] == 0x22) {
        info.type = 1;  // 4:2:0
      } else {
        return false;
      }
      if (body[10] != 0x11 || body[13] != 0x11) return false;
      haveSof = true;
    } else if (marker == 0xDB) {
      size_t p = 0;
      while (p < bodyLength) {
        if ((body[p] >> 4) != 0 || p + 65 > bodyLength) return false;
        const uint8_t table = body[p] & 0x0F;
        if (table == 0) {
          memcpy(info.lumaQ, body + p + 1, 64);
          haveLuma = true;
        } else if (table == 1) {
          memcpy(info.chromaQ, body + p + 1, 64);
          haveChroma = true;
        }
        p += 65;
      }
    } else if (marker == 0xDD) {
      if (bodyLength < 2 || readBe16(body) != 0) return false;  // intervalos de reinicio no soportados
    } else if (marker >= 0xC1 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
      return false;  // no baseline
    } else if (marker == 0xDA) {
      if (!haveSof || !haveLuma || !haveChroma) return false;
      size_t end = length;
      if (data[length - 2] == 0xFF && data[length - 1] == 0xD9) end = length - 2;
      const size_t scanStart = pos + 2 + segmentLength;
      if (scanStart >= end) return false;
      info.scan = data + scanStart;
      info.scanLength = end - scanStart;
      return true;
    }
    pos += 2 + segmentLength;
  }
  return false;
}

// Envia un frame como paquetes RTP (RFC 2435) dentro de la conexion RTSP.
bool sendJpegFrame(WiFiClient &client, const JpegInfo &info, uint32_t timestamp, uint16_t &sequence,
                   uint8_t *packet) {
  size_t offset = 0;
  while (true) {
    const size_t headerSize = 12 + 8 + (offset == 0 ? QUANT_HEADER_SIZE : 0);
    const size_t chunk = min(MAX_PACKET - 4 - headerSize, info.scanLength - offset);
    const bool last = offset + chunk >= info.scanLength;
    size_t p = 0;
    packet[p++] = '$';
    packet[p++] = 0;  // canal RTP
    packet[p++] = 0;  // longitud, se llena abajo
    packet[p++] = 0;
    packet[p++] = 0x80;
    packet[p++] = (last ? 0x80 : 0x00) | JPEG_PAYLOAD_TYPE;
    packet[p++] = sequence >> 8;
    packet[p++] = sequence & 0xFF;
    sequence++;
    packet[p++] = timestamp >> 24;
    packet[p++] = (timestamp >> 16) & 0xFF;
    packet[p++] = (timestamp >> 8) & 0xFF;
    packet[p++] = timestamp & 0xFF;
    packet[p++] = RTP_SSRC >> 24;
    packet[p++] = (RTP_SSRC >> 16) & 0xFF;
    packet[p++] = (RTP_SSRC >> 8) & 0xFF;
    packet[p++] = RTP_SSRC & 0xFF;
    packet[p++] = 0;  // type-specific
    packet[p++] = (offset >> 16) & 0xFF;
    packet[p++] = (offset >> 8) & 0xFF;
    packet[p++] = offset & 0xFF;
    packet[p++] = info.type;
    packet[p++] = 255;  // tablas de cuantizacion dentro del stream
    packet[p++] = info.width / 8;
    packet[p++] = info.height / 8;
    if (offset == 0) {
      packet[p++] = 0;
      packet[p++] = 0;
      packet[p++] = 0;
      packet[p++] = 128;
      memcpy(packet + p, info.lumaQ, 64);
      p += 64;
      memcpy(packet + p, info.chromaQ, 64);
      p += 64;
    }
    memcpy(packet + p, info.scan + offset, chunk);
    p += chunk;
    const size_t rtpLength = p - 4;
    packet[2] = rtpLength >> 8;
    packet[3] = rtpLength & 0xFF;
    offset += chunk;
    if (client.write(packet, p) != p) return false;
    if (last) return true;
  }
}

// Captura un frame, libera la camara y luego lo envia, para no bloquear el portal durante la red.
// Devuelve false solo si la conexion con el cliente se pierde.
bool streamOneFrame(WiFiClient &client, uint16_t &sequence, uint8_t *packet) {
  static bool warnedFormat = false;
  if (xSemaphoreTake(config.cameraMutex, pdMS_TO_TICKS(3000)) != pdTRUE) return true;
  camera_fb_t *frame = esp_camera_fb_get();
  if (!frame) {
    xSemaphoreGive(config.cameraMutex);
    delay(20);
    return true;
  }
  uint8_t *copy = psramFound() ? static_cast<uint8_t *>(ps_malloc(frame->len)) : nullptr;
  if (!copy) copy = static_cast<uint8_t *>(malloc(frame->len));
  if (copy) memcpy(copy, frame->buf, frame->len);
  const size_t length = frame->len;
  esp_camera_fb_return(frame);
  xSemaphoreGive(config.cameraMutex);
  if (!copy) return true;

  JpegInfo info = {};
  bool sent = true;
  if (parseJpeg(copy, length, info)) {
    sent = sendJpegFrame(client, info, static_cast<uint32_t>(millis()) * 90, sequence, packet);
  } else if (!warnedFormat) {
    Serial.println("El frame de la camara no es compatible con RTSP (se requiere JPEG baseline 4:2:0 o 4:2:2)");
    warnedFormat = true;
  }
  free(copy);
  return sent;
}

bool readByte(WiFiClient &client, uint8_t &value) {
  const uint32_t start = millis();
  while (!client.available()) {
    if (!client.connected() || millis() - start > MESSAGE_TIMEOUT_MS) return false;
    delay(1);
  }
  return client.read(&value, 1) == 1;
}

// Lee un mensaje RTSP completo o descarta un paquete entrelazado (RTCP) del cliente.
ReadResult readMessage(WiFiClient &client, char *buffer, size_t capacity) {
  uint8_t first = 0;
  if (!readByte(client, first)) return ReadResult::Closed;
  if (first == '$') {
    uint8_t header[3];
    for (uint8_t &b : header) {
      if (!readByte(client, b)) return ReadResult::Closed;
    }
    const size_t skip = (static_cast<size_t>(header[1]) << 8) | header[2];
    for (size_t i = 0; i < skip; i++) {
      uint8_t ignored = 0;
      if (!readByte(client, ignored)) return ReadResult::Closed;
    }
    return ReadResult::Interleaved;
  }
  size_t length = 0;
  buffer[length++] = static_cast<char>(first);
  while (length < 4 || memcmp(buffer + length - 4, "\r\n\r\n", 4) != 0) {
    if (length + 1 >= capacity) return ReadResult::Closed;
    uint8_t c = 0;
    if (!readByte(client, c)) return ReadResult::Closed;
    buffer[length++] = static_cast<char>(c);
  }
  buffer[length] = '\0';
  return ReadResult::Message;
}

// Devuelve el valor de un encabezado RTSP, sin distinguir mayusculas.
bool findHeader(const char *message, const char *name, char *value, size_t capacity) {
  const size_t nameLength = strlen(name);
  const char *line = strstr(message, "\r\n");
  while (line) {
    line += 2;
    if (strncasecmp(line, name, nameLength) == 0 && line[nameLength] == ':') {
      const char *start = line + nameLength + 1;
      while (*start == ' ') start++;
      const char *end = strstr(start, "\r\n");
      size_t valueLength = end ? static_cast<size_t>(end - start) : strlen(start);
      if (valueLength >= capacity) valueLength = capacity - 1;
      memcpy(value, start, valueLength);
      value[valueLength] = '\0';
      return true;
    }
    line = strstr(line, "\r\n");
  }
  return false;
}

void sendResponse(WiFiClient &client, int code, const char *reason, int cseq, const String &headers = "",
                  const String &body = "") {
  String response = "RTSP/1.0 " + String(code) + " " + reason + "\r\nCSeq: " + String(cseq) + "\r\n" + headers;
  if (body.length()) response += "Content-Length: " + String(body.length()) + "\r\n";
  response += "\r\n" + body;
  client.print(response);
}

String buildSdp() {
  return "v=0\r\n"
         "o=- 0 0 IN IP4 0.0.0.0\r\n"
         "s=MKJ CAM\r\n"
         "c=IN IP4 0.0.0.0\r\n"
         "t=0 0\r\n"
         "a=control:*\r\n"
         "m=video 0 RTP/AVP 26\r\n"
         "a=control:trackID=0\r\n"
         "a=rtpmap:26 JPEG/90000\r\n";
}

// Atiende una solicitud RTSP. Devuelve false si la sesion debe cerrarse.
bool handleRequest(WiFiClient &client, const char *message, RtspState &state) {
  char method[16] = {};
  char url[160] = {};
  if (sscanf(message, "%15s %159s", method, url) != 2) {
    sendResponse(client, 400, "Bad Request", 0);
    return false;
  }
  char cseqText[16] = {};
  findHeader(message, "CSeq", cseqText, sizeof(cseqText));
  const int cseq = atoi(cseqText);
  const String sessionHeader = String("Session: ") + state.id + ";timeout=60\r\n";
  const bool allowed = *config.streamAllowed;

  if (strcmp(method, "OPTIONS") == 0) {
    sendResponse(client, 200, "OK", cseq, String("Public: ") + ALLOWED_METHODS + "\r\n");
  } else if (strcmp(method, "GET_PARAMETER") == 0) {
    sendResponse(client, 200, "OK", cseq, sessionHeader);
  } else if (strcmp(method, "DESCRIBE") == 0) {
    if (!allowed) {
      sendResponse(client, 503, "Service Unavailable", cseq);
      return true;
    }
    const String sdp = buildSdp();
    sendResponse(client, 200, "OK", cseq,
                 String("Content-Base: ") + url + "/\r\nContent-Type: application/sdp\r\n", sdp);
  } else if (strcmp(method, "SETUP") == 0) {
    if (!allowed) {
      sendResponse(client, 503, "Service Unavailable", cseq);
      return true;
    }
    char transport[128] = {};
    findHeader(message, "Transport", transport, sizeof(transport));
    if (!strstr(transport, "RTP/AVP/TCP")) {
      sendResponse(client, 461, "Unsupported Transport", cseq);
      return true;
    }
    if (!state.id[0]) snprintf(state.id, sizeof(state.id), "%08lX", static_cast<unsigned long>(esp_random()));
    state.setup = true;
    sendResponse(client, 200, "OK", cseq,
                 String("Transport: RTP/AVP/TCP;unicast;interleaved=0-1\r\n") + "Session: " + state.id +
                     ";timeout=60\r\n");
  } else if (strcmp(method, "PLAY") == 0) {
    if (!state.setup) {
      sendResponse(client, 455, "Method Not Valid in This State", cseq);
      return true;
    }
    if (!allowed) {
      sendResponse(client, 503, "Service Unavailable", cseq);
      return true;
    }
    state.playing = true;
    sendResponse(client, 200, "OK", cseq, sessionHeader + "Range: npt=0.000-\r\n");
  } else if (strcmp(method, "PAUSE") == 0) {
    state.playing = false;
    sendResponse(client, 200, "OK", cseq, sessionHeader);
  } else if (strcmp(method, "TEARDOWN") == 0) {
    sendResponse(client, 200, "OK", cseq, sessionHeader);
    return false;
  } else {
    sendResponse(client, 405, "Method Not Allowed", cseq, String("Allow: ") + ALLOWED_METHODS + "\r\n");
  }
  return true;
}

void serveClient(WiFiClient &client) {
  client.setTimeout(3);
  uint8_t *packet = psramFound() ? static_cast<uint8_t *>(ps_malloc(MAX_PACKET)) : nullptr;
  if (!packet) packet = static_cast<uint8_t *>(malloc(MAX_PACKET));
  if (!packet) return;
  static char message[MAX_MESSAGE];
  RtspState state = {};
  uint16_t sequence = static_cast<uint16_t>(esp_random());
  const uint32_t generation = *config.streamGeneration;
  uint32_t lastActivity = millis();

  while (client.connected() || client.available()) {
    // Detener o Reproducir desde el portal cierra la sesion activa.
    if (*config.streamGeneration != generation) break;
    if (millis() - lastActivity > SESSION_IDLE_MS) break;
    if (client.available()) {
      const ReadResult result = readMessage(client, message, sizeof(message));
      if (result == ReadResult::Closed) break;
      if (result == ReadResult::Message) {
        lastActivity = millis();
        if (!handleRequest(client, message, state)) break;
      }
      continue;
    }
    if (state.playing) {
      if (!streamOneFrame(client, sequence, packet)) break;
    } else {
      delay(5);
    }
  }
  free(packet);
}

void rtspTask(void *) {
  while (true) {
    WiFiClient client = rtspServer.available();
    if (client) {
      serveClient(client);
      client.stop();
    } else {
      delay(20);
    }
  }
}
}  // namespace

bool startRtspServer(const RtspConfig &settings) {
  config = settings;
  rtspServer.begin();
  return xTaskCreate(rtspTask, "rtsp", 10240, nullptr, 3, nullptr) == pdPASS;
}
