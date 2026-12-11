#include "config.h"

ConfigData config;

extern uint16_t Version;   // Firmware-Version aus main.cpp

// Failsafe-Werkseinstellung: alle Ausgänge aus
static void resetFailsafe() {
  for (int i = 0; i < 8; i++) {
    config.failsafe_mode[i] = FAILSAFE_OFF;
    config.failsafe_wert[i] = 255;
  }
}

// ======== Werkseinstellungen =======================================
// Setzt alle Werte auf Standard. Gespeichert wird erst mit saveConfig().
void Reset_all() {
  resetFailsafe();

  config.RC_System     = 0;   // FrSky
  config.SBUS_Channel  = 4;   // Kanal 5
  config.einkanal_mode = 0;   // Mehrkanalbetrieb
  config.modul_adress  = 0;

  for (int i = 0; i < 8; i++) {
    config.Ausgang_Kanal[i] = i;     // Ausgang n schaltet mit Bit n
    config.pwm_wert[i]      = 255;   // volle Helligkeit
    config.mode[i]          = 0;     // Dauerlicht
  }
}

// ======== Laden =======================================
void loadConfig() {
  EEPROM.begin(sizeof(ConfigData));
  EEPROM.get(0, config);

  if (config.version == 80) {
    // Version 80 kannte noch keine Failsafe-Einstellungen: alte Werte behalten,
    // neue Felder mit Werkseinstellung füllen
    Serial.println("Einstellungen von Version 0.80 übernommen, Failsafe auf Werkseinstellung.");
    resetFailsafe();
    config.version = Version;
  } else if (config.version != Version) {
    // Unbekannte Version im EEPROM (oder leeres EEPROM) → Werkseinstellungen
    Serial.println("EEPROM-Version passt nicht – Werkseinstellungen werden geladen.");
    Reset_all();
  }

  EEPROM.end();
}

// ======== Speichern =======================================
void saveConfig() {
  config.version = Version;
  EEPROM.begin(sizeof(ConfigData));
  EEPROM.put(0, config);
  EEPROM.commit();
  EEPROM.end();
}
