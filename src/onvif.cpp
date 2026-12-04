#include "onvif.h"

#include <WiFiUdp.h>
#include <esp_random.h>

namespace {
const IPAddress DISCOVERY_GROUP(239, 255, 255, 250);
constexpr uint16_t DISCOVERY_PORT = 3702;
constexpr uint32_t RETRY_MS = 5000;
constexpr size_t MAX_PROBE_BYTES = 2048;

WiFiUDP discoveryUdp;
IPAddress deviceIp;
bool discoveryRunning = false;
uint32_t nextStartMs = 0;
String endpointId;

String newUuid() {
  const uint32_t a = esp_random();
  const uint32_t b = esp_random();
  const uint32_t c = esp_random();
  const uint32_t d = esp_random();
  char buffer[48];
  snprintf(buffer, sizeof(buffer), "urn:uuid:%08lx-%04lx-%04lx-%04lx-%04lx%08lx",
           static_cast<unsigned long>(a),
           static_cast<unsigned long>(b >> 16),
           static_cast<unsigned long>((b & 0x0fff) | 0x4000),
           static_cast<unsigned long>(((c >> 16) & 0x3fff) | 0x8000),
           static_cast<unsigned long>(c & 0xffff),
           static_cast<unsigned long>(d));
  return buffer;
}

String elementText(const String &xml, const char *name) {
  const String open = String(name) + ">";
  int start = xml.indexOf(open);
  if (start < 0) return "";
  start += open.length();
  const int end = xml.indexOf('<', start);
  if (end < 0) return "";
  return xml.substring(start, end);
}

bool isProbe(const String &message) {
  return message.indexOf("Probe") >= 0 && message.indexOf("ProbeMatch") < 0;
}

String probeMatchXml(const String &relatesTo) {
  String xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<s:Envelope xmlns:s="http://www.w3.org/2003/05/soap-envelope" xmlns:wsa="http://schemas.xmlsoap.org/ws/2004/08/addressing" xmlns:wsd="http://schemas.xmlsoap.org/ws/2005/04/discovery" xmlns:dn="http://www.onvif.org/ver10/network/wsdl">
<s:Header>)";
  xml += "<wsa:MessageID>" + newUuid() + "</wsa:MessageID>";
  xml += "<wsa:RelatesTo>" + relatesTo + "</wsa:RelatesTo>";
  xml += "<wsa:To>http://schemas.xmlsoap.org/ws/2004/08/addressing/role/anonymous</wsa:To>";
  xml += "<wsa:Action>http://schemas.xmlsoap.org/ws/2005/04/discovery/ProbeMatches</wsa:Action>";
  xml += "</s:Header><s:Body><wsd:ProbeMatches><wsd:ProbeMatch>";
  xml += "<wsa:EndpointReference><wsa:Address>" + endpointId + "</wsa:Address></wsa:EndpointReference>";
  xml += "<wsd:Types>dn:NetworkVideoTransmitter</wsd:Types>";
  xml += "<wsd:Scopes>onvif://www.onvif.org/type/video_encoder onvif://www.onvif.org/name/ESP32-CAM</wsd:Scopes>";
  xml += "<wsd:XAddrs>http://" + deviceIp.toString() + "/onvif/device_service</wsd:XAddrs>";
  xml += "<wsd:MetadataVersion>1</wsd:MetadataVersion>";
  xml += "</wsd:ProbeMatch></wsd:ProbeMatches></s:Body></s:Envelope>";
  return xml;
}

String soapEnvelope(const String &body) {
  return String(R"(<?xml version="1.0" encoding="UTF-8"?>
<s:Envelope xmlns:s="http://www.w3.org/2003/05/soap-envelope" xmlns:tds="http://www.onvif.org/ver10/device/wsdl" xmlns:trt="http://www.onvif.org/ver10/media/wsdl" xmlns:tt="http://www.onvif.org/ver10/schema">
<s:Body>)") + body + "</s:Body></s:Envelope>";
}

String soapFault(const char *reason) {
  return soapEnvelope(String("<s:Fault><s:Code><s:Value>s:Sender</s:Value></s:Code><s:Reason><s:Text xml:lang=\"en\">") +
                      reason + "</s:Text></s:Reason></s:Fault>");
}

String mediaUri(const String &uri) {
  return "<trt:MediaUri><tt:Uri>" + uri +
         "</tt:Uri><tt:InvalidAfterConnect>false</tt:InvalidAfterConnect>"
         "<tt:InvalidAfterReboot>false</tt:InvalidAfterReboot><tt:Timeout>PT0S</tt:Timeout></trt:MediaUri>";
}
}  // namespace

void updateOnvifDiscovery(IPAddress ip) {
  if (ip == deviceIp) return;
  if (discoveryRunning) {
    discoveryUdp.stop();
    discoveryRunning = false;
  }
  deviceIp = ip;
  nextStartMs = 0;
}

bool onvifDiscoveryActive() {
  return discoveryRunning;
}

void processOnvifDiscovery() {
  if (!discoveryRunning) {
    if (deviceIp == IPAddress() || millis() < nextStartMs) return;
    nextStartMs = millis() + RETRY_MS;
    discoveryRunning = discoveryUdp.beginMulticast(DISCOVERY_GROUP, DISCOVERY_PORT);
    if (!discoveryRunning) {
      Serial.println("No se pudo unir al grupo de descubrimiento ONVIF");
      return;
    }
    if (endpointId.isEmpty()) endpointId = newUuid();
    Serial.println("Descubrimiento ONVIF activo");
  }

  const int size = discoveryUdp.parsePacket();
  if (size <= 0) return;
  char buffer[MAX_PROBE_BYTES + 1];
  const int length = discoveryUdp.read(buffer, min(static_cast<size_t>(size), MAX_PROBE_BYTES));
  if (length <= 0) return;
  buffer[length] = '\0';
  const String message(buffer);
  if (!isProbe(message)) return;

  const IPAddress remote = discoveryUdp.remoteIP();
  const uint16_t remotePort = discoveryUdp.remotePort();
  const String reply = probeMatchXml(elementText(message, "MessageID"));
  discoveryUdp.beginPacket(remote, remotePort);
  discoveryUdp.write(reinterpret_cast<const uint8_t *>(reply.c_str()), reply.length());
  discoveryUdp.endPacket();
}

bool handleOnvifRequest(const String &request, const String &host, uint16_t width, uint16_t height, String &response) {
  const String deviceService = "http://" + host + "/onvif/device_service";
  const String mediaService = "http://" + host + "/onvif/media_service";
  const String streamUri = "rtsp://" + host + ":554/stream";
  const String snapshotUri = "http://" + host + "/snapshot.jpg";

  if (request.indexOf("GetCapabilities") >= 0) {
    response = soapEnvelope(
        "<tds:GetCapabilitiesResponse><tds:Capabilities>"
        "<tt:Device><tt:XAddr>" + deviceService + "</tt:XAddr></tt:Device>"
        "<tt:Media><tt:XAddr>" + mediaService + "</tt:XAddr>"
        "<tt:StreamingCapabilities><tt:RTPMulticast>false</tt:RTPMulticast>"
        "<tt:RTP_TCP>false</tt:RTP_TCP><tt:RTP_RTSP_TCP>false</tt:RTP_RTSP_TCP>"
        "</tt:StreamingCapabilities></tt:Media>"
        "</tds:Capabilities></tds:GetCapabilitiesResponse>");
    return true;
  }
  if (request.indexOf("GetServices") >= 0) {
    response = soapEnvelope(
        "<tds:GetServicesResponse>"
        "<tds:Service><tds:Namespace>http://www.onvif.org/ver10/device/wsdl</tds:Namespace>"
        "<tds:XAddr>" + deviceService + "</tds:XAddr>"
        "<tds:Version><tt:Major>2</tt:Major><tt:Minor>0</tt:Minor></tds:Version></tds:Service>"
        "<tds:Service><tds:Namespace>http://www.onvif.org/ver10/media/wsdl</tds:Namespace>"
        "<tds:XAddr>" + mediaService + "</tds:XAddr>"
        "<tds:Version><tt:Major>2</tt:Major><tt:Minor>0</tt:Minor></tds:Version></tds:Service>"
        "</tds:GetServicesResponse>");
    return true;
  }
  if (request.indexOf("GetDeviceInformation") >= 0) {
    char serial[16];
    snprintf(serial, sizeof(serial), "%012llX", static_cast<unsigned long long>(ESP.getEfuseMac()));
    response = soapEnvelope(
        "<tds:GetDeviceInformationResponse>"
        "<tds:Manufacturer>GOOUUU</tds:Manufacturer>"
        "<tds:Model>ESP32-S3-CAM</tds:Model>"
        "<tds:FirmwareVersion>1.0</tds:FirmwareVersion>"
        "<tds:SerialNumber>" + String(serial) + "</tds:SerialNumber>"
        "<tds:HardwareId>ESP32-S3</tds:HardwareId>"
        "</tds:GetDeviceInformationResponse>");
    return true;
  }
  if (request.indexOf("GetVideoSources") >= 0) {
    response = soapEnvelope(
        "<trt:GetVideoSourcesResponse><trt:VideoSources token=\"VS_1\">"
        "<tt:Framerate>10</tt:Framerate>"
        "<tt:Resolution><tt:Width>" + String(width) + "</tt:Width><tt:Height>" + String(height) + "</tt:Height></tt:Resolution>"
        "</trt:VideoSources></trt:GetVideoSourcesResponse>");
    return true;
  }
  if (request.indexOf("GetProfiles") >= 0) {
    response = soapEnvelope(
        "<trt:GetProfilesResponse><trt:Profiles token=\"Profile_1\" fixed=\"true\">"
        "<tt:Name>MainStream</tt:Name>"
        "<tt:VideoSourceConfiguration token=\"VSC_1\"><tt:Name>VideoSourceConfig</tt:Name>"
        "<tt:UseCount>1</tt:UseCount><tt:SourceToken>VS_1</tt:SourceToken>"
        "<tt:Bounds x=\"0\" y=\"0\" width=\"" + String(width) + "\" height=\"" + String(height) + "\"/>"
        "</tt:VideoSourceConfiguration>"
        "<tt:VideoEncoderConfiguration token=\"VEC_1\"><tt:Name>JPEG</tt:Name>"
        "<tt:UseCount>1</tt:UseCount><tt:Encoding>JPEG</tt:Encoding>"
        "<tt:Resolution><tt:Width>" + String(width) + "</tt:Width><tt:Height>" + String(height) + "</tt:Height></tt:Resolution>"
        "<tt:Quality>5</tt:Quality>"
        "<tt:RateControl><tt:FrameRateLimit>10</tt:FrameRateLimit><tt:EncodingInterval>1</tt:EncodingInterval>"
        "<tt:BitrateLimit>1024</tt:BitrateLimit></tt:RateControl>"
        "</tt:VideoEncoderConfiguration>"
        "</trt:Profiles></trt:GetProfilesResponse>");
    return true;
  }
  if (request.indexOf("GetStreamUri") >= 0) {
    response = soapEnvelope("<trt:GetStreamUriResponse>" + mediaUri(streamUri) + "</trt:GetStreamUriResponse>");
    return true;
  }
  if (request.indexOf("GetSnapshotUri") >= 0) {
    response = soapEnvelope("<trt:GetSnapshotUriResponse>" + mediaUri(snapshotUri) + "</trt:GetSnapshotUriResponse>");
    return true;
  }

  response = soapFault("Operation not supported");
  return false;
}
