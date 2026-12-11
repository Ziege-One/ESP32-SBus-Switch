#pragma once

#include <Arduino.h>
#include <WebServer.h>

// Konfigurations-Webseite über einen eigenen WLAN-Zugangspunkt (IP 192.168.1.1).
//
// Seiten:  /          Übersicht mit Live-Anzeige der Ausgänge
//          /settings  Einstellungen
//          /debug     Live-Anzeige der Empfängerkanäle
//          /firmware  Firmware-Update (OTA)
class WebServerManager {
public:
  static void begin(const char* apSsid, const char* apPassword);  // Zugangspunkt und Webserver starten
  static void end();                                               // Webserver und WLAN beenden
  static void handleClient();                                      // im loop() aufrufen
  static void updateDebugChannels(const uint16_t* channels, bool isCrsf);  // 16 Kanalwerte für /debug

  static bool serverRunning;

private:
  static WebServer server;
  static const char index_html[];
  static const char firmware_html[];
  static const char settings_html[];
  static const char debug_html[];
};
