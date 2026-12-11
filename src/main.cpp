/*
   ESP32-SBus-Switch
   Ziege-One (Der RC-Modelbauer)

   8-fach Schaltmodul für RC-Modelle auf Basis eines ESP32.
   Eingang: SBUS (FrSky, FlySky, ELRS, HoTT) oder CRSF (ELRS mit Multiswitch-Befehlen).
   Ausgänge: 8 PWM-Ausgänge mit Dauerlicht oder Blinkfunktion.
   Konfiguration über eine Webseite (WLAN-Zugangspunkt, Start per Taster).

   ///// Pinbelegung /////
   GPIO  2: Onboard-LED (leuchtet, solange der WLAN-Zugangspunkt läuft)
   GPIO 13: Taster zum Starten des WLAN-Zugangspunkts (gegen GND)
   GPIO 16: SBUS/CRSF Eingang (RX)
   GPIO 17: CRSF Ausgang (TX)
   GPIO 18: Ausgang 1
   GPIO 19: Ausgang 2
   GPIO 21: Ausgang 3
   GPIO 22: Ausgang 4
   GPIO 23: Ausgang 5
   GPIO 25: Ausgang 6
   GPIO 26: Ausgang 7
   GPIO 27: Ausgang 8
*/

#include "sbus.h"              // SBUS-Bibliothek (Bolder Flight Systems)
#include "crsf_esp32.h"        // CRSF-Protokoll (ELRS / Crossfire)

#include "config.h"            // Einstellungen im EEPROM
#include "WebServerManager.h"  // Konfigurations-Webseite

// ======== Version =======================================
uint16_t Version = 81;        // Versionsnummer (z. B. 101 = Version 1.01)
char versionString[8];         // Version als Text für die Webseite, z. B. "0.80"

// ======== Hardware =======================================
const uint8_t WIFI_PIN = 13;   // Taster für den WLAN-Zugangspunkt
const uint8_t LED_PIN  = 2;    // Onboard-LED

// GPIO-Pins der 8 Ausgänge (wird auch von WebServerManager.cpp gelesen)
extern const uint8_t OutPin[8];
const uint8_t OutPin[8] = {18, 19, 21, 22, 23, 25, 26, 27};

const uint32_t PWM_FREQ       = 5000;  // PWM-Frequenz in Hz
const uint8_t  PWM_RESOLUTION = 8;     // PWM-Auflösung in Bit (Werte 0–255)

// ======== WLAN-Zugangspunkt =======================================
const char* ssid     = "ESP32-SBUS-Switch";
const char* password = "123456789";

// ======== RC-Empfang =======================================
// RC-System-Kennungen (config.RC_System)
const int RC_FRSKY  = 0;
const int RC_FLYSKY = 1;
const int RC_ELRS   = 2;   // ELRS mit SBUS-Ausgang
const int RC_HOTT   = 3;
const int RC_CRSF   = 4;   // ELRS mit CRSF-Ausgang

bfs::SbusRx sbus_rx(&Serial2, 16, 17, true);  // SBUS auf Serial2, RX=16, TX=17, invertiert
CRSF crsf;                                    // CRSF-Empfänger auf Serial1

// Zuletzt gültige Kanalwerte (SBUS oder CRSF, beide 172..1811, Mitte 992).
// Bei Signalverlust bleiben hier die letzten guten Werte stehen.
uint16_t rcChannels[16] = {992, 992, 992, 992, 992, 992, 992, 992,
                           992, 992, 992, 992, 992, 992, 992, 992};

// CRSF-Multiswitch: Kennung (Realm) und Befehle
const uint8_t MULTISWITCH = 0xA1;   // Realm für Multiswitch-Befehle
const uint8_t MW_SET      = 0x01;   // einzelnen Schalter setzen (nicht ausgewertet)
const uint8_t MW_PROP     = 0x02;   // Proportionalwert (nicht ausgewertet)
const uint8_t MW_SET4     = 0x07;   // 8 Schalter mit je 4 Zuständen setzen
const uint8_t MW_SET4M    = 0x09;   // wie MW_SET4, für mehrere Adressen in einem Paket

// ======== Failsafe =======================================
// Kommt so lange kein gültiges Signal, wird für jeden Ausgang das eingestellte
// Failsafe-Verhalten (config.failsafe_mode) ausgeführt.
const unsigned long SIGNAL_TIMEOUT_MS = 500;
unsigned long lastSbusFrameTime = 0;    // Zeitpunkt des letzten gültigen SBUS-Frames (0 = noch keiner)
unsigned long lastCrsfPacketTime = 0;   // Zeitpunkt des letzten gültigen CRSF-Pakets (0 = noch keins)
bool sbusFailsafeFlag = false;          // Empfänger meldet im SBUS-Flag-Byte Failsafe
bool hadSignal = false;                 // seit dem Start schon einmal ein gültiges Signal?
bool failsafeActive = false;            // aktueller Zustand (für Meldung im seriellen Monitor)

int RC_System_boot;   // RC-System beim Start; ein Wechsel wirkt erst nach Neustart

// ======== Schaltzustände =======================================
uint16_t Data = 0;          // Schaltbits: Bit n = 1 → Schaltquelle n ist aktiv
uint16_t einkanalBits = 0;  // im Einkanalbetrieb gesammelte Schaltbits
bool Ausgang[8];            // aktueller Zustand der 8 Ausgänge (an/aus)
unsigned long previousTimeLED[8] = {0};  // letzter Umschaltzeitpunkt im Blinkmodus

bool wifiButtonPreviousState = HIGH;    // für Flankenerkennung am WLAN-Taster


// ======== compressSwitches =======================================
// Multiswitch liefert 8 Schalter mit je 2 Bit (4 Zustände) in 16 Bit.
// Für die Ausgänge zählt nur das untere Bit jedes Schalters (an/aus).
// Ergebnis: Bit n = Schalter n+1.
uint8_t compressSwitches(uint16_t state) {
  uint8_t result = 0;
  for (uint8_t sw = 0; sw < 8; sw++) {
    result |= ((state >> (2 * sw)) & 0x1) << sw;
  }
  return result;
}

// ======== encodeFunctionCRSF =======================================
// Wertet einen empfangenen CRSF-Command-Frame aus (Multiswitch) und setzt Data.
// Aufbau im Empfangspuffer:
//   [1] = Länge, [5] = Realm (0xA1 = Multiswitch), [6] = Befehl, ab [7] = Nutzdaten
void encodeFunctionCRSF() {
  const uint8_t realm   = crsf.get_crfs_buffer(5);
  const uint8_t command = crsf.get_crfs_buffer(6);

  if (realm != MULTISWITCH) {
    return;
  }

  switch (command) {
    // Nutzdaten: <Adresse> <Zustand High> <Zustand Low>
    case MW_SET4: {
      const uint8_t address = crsf.get_crfs_buffer(7);
      if (address == config.modul_adress) {
        const uint16_t state = (crsf.get_crfs_buffer(8) << 8) | crsf.get_crfs_buffer(9);
        Data = compressSwitches(state);
      }
      break;
    }

    // Nutzdaten: <Anzahl> dann je Gruppe <Adresse> <Zustand High> <Zustand Low>
    case MW_SET4M: {
      const uint8_t count  = crsf.get_crfs_buffer(7);
      const uint8_t length = crsf.get_crfs_buffer(1);  // letztes Nutzdatenbyte liegt bei Index <length>
      for (uint8_t i = 0; i < count; i++) {
        const int pos = 8 + 3 * i;
        if (pos + 2 > length) {
          break;  // Gruppe würde über das Paketende hinausgehen
        }
        if (crsf.get_crfs_buffer(pos) == config.modul_adress) {
          const uint16_t state = (crsf.get_crfs_buffer(pos + 1) << 8) | crsf.get_crfs_buffer(pos + 2);
          Data = compressSwitches(state);
        }
      }
      break;
    }
  }
}

// ======== encodeFunction =======================================
// Rechnet den SBUS-Wert des Schaltkanals (config.SBUS_Channel) in Schaltbits (Data) um.
//
// Mehrkanalbetrieb (einkanal_mode = 0):
//   Der Kanalwert selbst ist ein Bitmuster, das ein passender Multiswitch-Sender
//   erzeugt. Je RC-System wird der Wertebereich anders zurückgerechnet.
//
// Einkanalbetrieb (einkanal_mode = 10..13):
//   Der Sender schickt nacheinander einzelne Schaltbefehle über einen Kanal.
//   Jeder Befehl enthält 2 Bit Adresse, 3 Bit Schalternummer und 1 Bit Zustand.
//   Befehle für die eigene Adresse (einkanal_mode - 10) werden in einkanalBits gesammelt.
void encodeFunction(uint16_t channel) {
  Data = channel;

  if (config.einkanal_mode == 0) {
    switch (config.RC_System) {
      case RC_FRSKY:
        Data = channel / 8;
        break;

      case RC_FLYSKY:
        Data = constrain(channel, 206, 1837);
        Data = ((Data - 206) * 10 + 20) / 64;
        break;

      case RC_ELRS: {
        // lineare Umrechnung 172..1811 → 0..255
        const float scaled = (channel - 172 + 1.5f) * 0.155677655677655f;
        Data = (long)scaled;
        break;
      }
    }
  }

  if (config.einkanal_mode >= 10) {
    uint16_t n  = 0;   // Kanalwert ohne Offset
    uint8_t  v  = 0;   // 6-Bit-Befehl: AA SSS Z

    switch (config.RC_System) {
      case RC_FRSKY:
        n = (channel >= 172) ? (channel - 172 + 1) : 0;
        v = n >> 4;
        break;

      case RC_FLYSKY:
        n = (channel >= 220) ? (channel - 220) : 0;
        v = (n + (n >> 6)) >> 4;   // kleine Korrektur des Wertebereichs
        break;

      case RC_ELRS:
        n = (channel >= 172) ? (channel - 172) : 0;
        v = n >> 4;
        break;

      case RC_HOTT:
        n = (channel >= 205) ? (channel - 205) : 0;
        v = n >> 4;
        break;
    }

    const uint8_t address = (v >> 4) & 0b11;   // Moduladresse (2 Bit)
    const uint8_t sw      = (v >> 1) & 0b111;  // Schalternummer (3 Bit)
    const uint8_t state   = v & 0b1;           // Schaltzustand (1 Bit)

    if (address == (config.einkanal_mode - 10)) {
      bitWrite(einkanalBits, sw, state);
    }

    Data = einkanalBits;
  }
}

// ======== pwmValue =======================================
// Helligkeit/PWM-Wert für einen eingeschalteten Ausgang:
//   0..255   = fester Wert
//   300..315 = Wert folgt Kanal (pwm_wert - 300)
uint32_t pwmValue(int output) {
  const int setting = config.pwm_wert[output];
  if (setting >= 300) {
    return constrain(map(rcChannels[setting - 300], 200, 1850, 0, 255), 0, 255);
  }
  return setting;
}

// ======== updateOutput =======================================
// Setzt einen Ausgang anhand der Schaltbits, der Kanalwerte und der Konfiguration.
//
// Schaltquelle je Ausgang (config.Ausgang_Kanal):
//    0..15 = Bit aus den Schaltbits
//   20..35 = Kanal (Wert - 20) unten (< 800)
//   40..55 = Kanal (Wert - 40) oben  (> 1200)
//
// Betriebsart je Ausgang (config.mode), Zeiten in 50-ms-Schritten:
//   High-Byte = Einschaltdauer, Low-Byte = Ausschaltdauer
//   High-Byte = 0 → Dauerlicht
void updateOutput(int x, uint16_t switchBits) {
  // -------- Schaltquelle auswerten --------
  const int source = config.Ausgang_Kanal[x];
  if (source < 20) {
    Ausgang[x] = bitRead(switchBits, source);
  } else if (source < 40) {
    Ausgang[x] = rcChannels[source - 20] < 800;
  } else if (source < 60) {
    Ausgang[x] = rcChannels[source - 40] > 1200;
  }

  // -------- Ausgang aus --------
  if (!Ausgang[x]) {
    ledcWrite(OutPin[x], 0);
    return;
  }

  // -------- Dauerlicht --------
  const uint16_t onTime  = (config.mode[x] >> 8) & 0xFF;
  const uint16_t offTime = config.mode[x] & 0xFF;
  if (onTime == 0) {
    ledcWrite(OutPin[x], pwmValue(x));
    return;
  }

  // -------- Blinken --------
  const unsigned long now = millis();
  if (ledcRead(OutPin[x]) == 0) {
    // gerade aus → nach Ausschaltdauer einschalten
    if (now - previousTimeLED[x] >= 50UL * offTime) {
      previousTimeLED[x] = now;
      ledcWrite(OutPin[x], pwmValue(x));
    }
  } else {
    // gerade an → nach Einschaltdauer ausschalten
    if (now - previousTimeLED[x] >= 50UL * onTime) {
      previousTimeLED[x] = now;
      ledcWrite(OutPin[x], 0);
    }
  }
}

// ======== Output =======================================
// Normalbetrieb: alle 8 Ausgänge nach Schaltbits und Kanalwerten setzen.
void Output(uint16_t switchBits) {
  for (int x = 0; x < 8; x++) {
    updateOutput(x, switchBits);
  }
}

// ======== applyFailsafe =======================================
// Signalverlust: jeder Ausgang verhält sich wie in config.failsafe_mode eingestellt.
//   FAILSAFE_OFF   → aus
//   FAILSAFE_HOLD  → mit den letzten gültigen Werten weiterlaufen (inkl. Blinken);
//                    gab es seit dem Start noch kein Signal, bleibt der Ausgang aus
//   FAILSAFE_FIXED → fester PWM-Wert (config.failsafe_wert)
void applyFailsafe() {
  for (int x = 0; x < 8; x++) {
    switch (config.failsafe_mode[x]) {
      case FAILSAFE_HOLD:
        if (hadSignal) {
          updateOutput(x, Data);
        } else {
          Ausgang[x] = false;
          ledcWrite(OutPin[x], 0);
        }
        break;

      case FAILSAFE_FIXED:
        Ausgang[x] = config.failsafe_wert[x] > 0;
        ledcWrite(OutPin[x], constrain(config.failsafe_wert[x], 0, 255));
        break;

      default:   // FAILSAFE_OFF
        Ausgang[x] = false;
        ledcWrite(OutPin[x], 0);
        break;
    }
  }
}

// ======== handleWifiButton =======================================
// Startet den WLAN-Zugangspunkt mit Webseite, wenn der Taster gedrückt wird.
void handleWifiButton() {
  const bool current = digitalRead(WIFI_PIN);
  if (wifiButtonPreviousState == HIGH && current == LOW && !WebServerManager::serverRunning) {
    digitalWrite(LED_PIN, HIGH);
    Serial.println("AP (Zugangspunkt) wird gestartet");
    WebServerManager::begin(ssid, password);
  }
  wifiButtonPreviousState = current;
}

// ======== handleCrsf =======================================
// CRSF-Betrieb: Pakete lesen, Kanäle übernehmen, Multiswitch-Befehle auswerten.
// Rückgabe: true = Verbindung in Ordnung, false = Failsafe.
bool handleCrsf() {
  crsf.read_packets(0);   // 0 = keine Debug-Ausgabe

  // Verbindung gilt als OK, solange gültige CRSF-Pakete ankommen
  if (crsf.consumePacketReceived()) {
    lastCrsfPacketTime = millis();
  }
  const bool linkOk = lastCrsfPacketTime != 0 &&
                      millis() - lastCrsfPacketTime < SIGNAL_TIMEOUT_MS;

  // Kanalwerte für die Debug-Seite
  uint16_t channels[16];
  for (int ch = 0; ch < 16; ch++) {
    channels[ch] = crsf.get_crfs_channels(ch);
  }
  WebServerManager::updateDebugChannels(channels, true);

  // Nur bei bestehender Verbindung übernehmen, sonst bleiben die letzten guten Werte stehen
  if (linkOk) {
    memcpy(rcChannels, channels, sizeof(rcChannels));
  }

  // Multiswitch-Befehl empfangen?
  if (crsf.getDeviceCommandReplyPending()) {
    crsf.setDeviceCommandReplyPending(false);   // nur einmal verarbeiten
    encodeFunctionCRSF();
  }

  return linkOk;
}

// ======== handleSbus =======================================
// SBUS-Betrieb: Frame lesen, Flag-Byte auswerten, Schaltkanal auswerten.
// Rückgabe: true = Signal in Ordnung, false = Failsafe.
//
// Flag-Byte:
//   Failsafe-Bit   → Empfänger hat keine Verbindung → sofort Failsafe
//   Frame-lost-Bit → einzelnes Funkpaket verloren; Frame wird nicht übernommen.
//                    Einzelne verlorene Frames sind normal, erst wenn
//                    SIGNAL_TIMEOUT_MS lang kein gutes Frame kommt → Failsafe
// Kommt gar kein Frame mehr (z. B. Kabel ab), greift ebenfalls der Timeout.
bool handleSbus() {
  if (sbus_rx.Read()) {
    const bfs::SbusData frame = sbus_rx.data();

    // Kanalwerte für die Debug-Seite (auch im Failsafe, zur Fehlersuche)
    uint16_t channels[16];
    for (int ch = 0; ch < 16; ch++) {
      channels[ch] = frame.ch[ch];
    }
    WebServerManager::updateDebugChannels(channels, false);

    sbusFailsafeFlag = frame.failsafe;

    if (!frame.failsafe && !frame.lost_frame) {
      lastSbusFrameTime = millis();
      memcpy(rcChannels, channels, sizeof(rcChannels));
      encodeFunction(rcChannels[config.SBUS_Channel]);
    }
  }

  return !sbusFailsafeFlag &&
         lastSbusFrameTime != 0 &&
         millis() - lastSbusFrameTime < SIGNAL_TIMEOUT_MS;
}

// ======== setup =======================================
void setup() {
  Serial.begin(115200);

  Serial.println("Einstellung laden");
  loadConfig();
  RC_System_boot = config.RC_System;

  // Empfänger-Schnittstelle je nach RC-System starten
  if (RC_System_boot == RC_CRSF) {
    crsf.init_crsf(&Serial1, 16, 17);
  } else {
    sbus_rx.Begin();
  }

  pinMode(WIFI_PIN, INPUT_PULLUP);
  pinMode(LED_PIN, OUTPUT);

  // PWM für die Ausgänge (ESP32 Arduino Core 3.x):
  // Pin i bekommt fest LEDC-Kanal i; ledcWrite/ledcRead arbeiten danach mit dem Pin.
  for (uint8_t i = 0; i < 8; i++) {
    ledcAttachChannel(OutPin[i], PWM_FREQ, PWM_RESOLUTION, i);
  }

  Serial.println("Kein AP-Normalmodus");

  // Versionsnummer als Text, z. B. 80 → "0.80"
  snprintf(versionString, sizeof(versionString), "%d.%02d", Version / 100, Version % 100);
}

// ======== loop =======================================
void loop() {
  handleWifiButton();
  WebServerManager::handleClient();   // tut nichts, solange der Server nicht läuft

  // Empfang auswerten (SBUS und CRSF liefern dasselbe: Signal OK ja/nein)
  const bool signalOk = (RC_System_boot == RC_CRSF) ? handleCrsf() : handleSbus();

  // Zustandswechsel im seriellen Monitor melden
  if (signalOk == failsafeActive) {
    failsafeActive = !signalOk;
    Serial.println(failsafeActive ? "Failsafe aktiv" : "Signal OK");
  }

  if (signalOk) {
    hadSignal = true;
    Output(Data);
  } else {
    applyFailsafe();
  }
}
