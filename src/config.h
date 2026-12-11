#ifndef CONFIG_H
#define CONFIG_H

#include <EEPROM.h>

// Failsafe-Verhalten je Ausgang (config.failsafe_mode)
const int FAILSAFE_OFF   = 0;   // Ausgang aus (z. B. Motor)
const int FAILSAFE_HOLD  = 1;   // letzten Zustand halten (Blinken läuft weiter)
const int FAILSAFE_FIXED = 2;   // fester PWM-Wert (z. B. Warnlicht an)

// Alle Einstellungen, die im EEPROM gespeichert werden.
// Achtung: Änderungen an dieser Struktur erfordern eine neue Versionsnummer (Version in main.cpp),
// sonst werden alte EEPROM-Daten falsch gelesen. Neue Felder immer hinten anfügen und in
// loadConfig() eine Übernahme der alten Version einbauen.
struct ConfigData {
  uint16_t version;      // Firmware-Version beim Speichern; passt sie nicht, werden Werkseinstellungen geladen
  int RC_System;         // 0 = FrSky, 1 = FlySky, 2 = ELRS (SBUS), 3 = HoTT, 4 = ELRS (CRSF)
  int SBUS_Channel;      // SBUS-Kanal mit den Schaltinformationen (0..15)
  int einkanal_mode;     // 0 = Mehrkanalbetrieb, 10..13 = Einkanalbetrieb mit Adresse 0..3
  int modul_adress;      // Moduladresse für CRSF-Multiswitch (0..255)
  int Ausgang_Kanal[8];  // Schaltquelle je Ausgang: 0..15 Bit, 20..35 Kanal unten, 40..55 Kanal oben
  int pwm_wert[8];       // PWM je Ausgang: 0..255 fest, 300..315 folgt SBUS-Kanal (Wert - 300)
  int mode[8];           // Blinkzeiten je Ausgang in 50 ms: High-Byte = an, Low-Byte = aus (High-Byte 0 = Dauerlicht)
  // ab Version 81:
  int failsafe_mode[8];  // Verhalten bei Signalverlust: FAILSAFE_OFF / FAILSAFE_HOLD / FAILSAFE_FIXED
  int failsafe_wert[8];  // PWM-Wert 0..255 für FAILSAFE_FIXED
};

// Globale Konfiguration (definiert in config.cpp)
extern ConfigData config;

void loadConfig();   // Einstellungen aus dem EEPROM laden (bei falscher Version: Werkseinstellungen)
void saveConfig();   // Einstellungen ins EEPROM schreiben
void Reset_all();    // Werkseinstellungen setzen (ohne zu speichern)

#endif
