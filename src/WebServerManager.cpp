#include "WebServerManager.h"
#include "config.h"
#include <WiFi.h>
#include <Update.h>      // Firmware-Update (OTA)
#include "esp_bt.h"      // Bluetooth abschalten
#include "esp_wifi.h"

WebServer WebServerManager::server(80);
bool WebServerManager::serverRunning = false;

// Aus main.cpp
extern char versionString[8];
extern const uint8_t OutPin[8];

namespace {

// Zuletzt empfangene Kanalwerte für die Debug-Seite
uint16_t debugChannelValues[16] = {};
bool debugCrsfMode = false;

// Prüft eine Eingabe aus dem Formular: nur Ziffern und im Bereich minimum..maximum.
// Bei Erfolg steht die Zahl in value und es wird true zurückgegeben.
bool parseSetting(const String& text, int minimum, int maximum, int& value) {
  if (text.length() == 0) {
    return false;
  }
  for (size_t i = 0; i < text.length(); ++i) {
    if (text[i] < '0' || text[i] > '9') {
      return false;
    }
  }
  long parsed = strtol(text.c_str(), nullptr, 10);
  if (parsed < minimum || parsed > maximum) {
    return false;
  }
  value = static_cast<int>(parsed);
  return true;
}

// Hängt ein int-Array als JSON-Liste an, z. B. "[1,2,3]"
void appendJsonArray(String& json, const int* values, int count) {
  json += "[";
  for (int i = 0; i < count; i++) {
    if (i > 0) json += ",";
    json += String(values[i]);
  }
  json += "]";
}

}  // namespace

// ======== HTML: Übersicht (/) =======================================
const char WebServerManager::index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="de">
<head>
<meta charset="UTF-8">
<title>ESP32‑SBus‑Switch</title>
<meta name="viewport" content="width=device-width, initial-scale=1">
<link rel="icon" href="data:,">
<style>
* { box-sizing: border-box; }
html, body { font-family: Verdana, Helvetica, sans-serif; background-color: #f4f4f9; margin: 0; padding: 0; }
body { max-width: 600px; margin: 20px auto; padding: 15px; }

.card {
  background: white;
  padding: 20px;
  border-radius: 12px;
  border: 4px solid black;
  box-shadow: 0 4px 10px rgba(0,0,0,0.1);
}

/* Navigation jetzt untereinander */
.nav {
  display: flex;
  flex-direction: column;
  gap: 12px;
  margin-bottom: 20px;
}

.nav a {
  text-align: center;
  padding: 12px;
  border: 3px solid black;
  border-radius: 8px;
  text-decoration: none;
  font-weight: bold;
  color: white;
}

/* Farben pro Button */
.nav a.btn-settings { background: #247a48; }   /* Grün */
.nav a.btn-debug    { background: #175a9c; }   /* Blau */
.nav a.btn-fw       { background: #ff3b30; }   /* Rot */
.nav a.btn-home     { background: #8e44ad; }   /* Lila */

.nav a.active {
  border-color: #000;
  box-shadow: 0 0 6px rgba(0,0,0,0.3);
}

.text1 {
  font-size: 25px;
  text-align: center;
  font-weight: bold;
  margin: 0 0 15px 0;
}

.version {
  text-align: center;
  font-size: 16px;
  margin-top: 20px;
}

.output-title {
  margin: 22px 0 12px;
  font-size: 18px;
  text-align: center;
}

.output-grid {
  display: grid;
  grid-template-columns: repeat(4, minmax(0, 1fr));
  gap: 10px;
}

.output-item {
  min-width: 0;
  padding: 12px 6px;
  border: 2px solid #b8c0c7;
  border-radius: 8px;
  text-align: center;
  background: #f3f5f6;
}

.output-lamp {
  width: 24px;
  height: 24px;
  margin: 0 auto 8px;
  border: 2px solid #5c666d;
  border-radius: 50%;
  background: #c4c9cc;
}

.output-item.active {
  border-color: #247a48;
  background: #edf7f0;
}

.output-item.active .output-lamp {
  border-color: #176638;
  background: #33b765;
  box-shadow: 0 0 10px rgba(51, 183, 101, 0.65);
}

.output-name { font-weight: bold; }
.output-meter { height: 5px; margin-top: 8px; background: #d8dddf; }
.output-meter span { display: block; height: 100%; width: 0; background: #247a48; }
#outputStatus { min-height: 1.2em; margin: 10px 0 0; text-align: center; font-size: 12px; color: #4b555b; }

@media (max-width: 420px) {
  .output-grid { grid-template-columns: repeat(2, minmax(0, 1fr)); }
}
</style>
</head>
<body>
<div class="card">

  <div class="nav">
    <a href="/settings" class="btn-settings">Einstellungen</a>
    <a href="/debug" class="btn-debug">Debug</a>
    <a href="/firmware" class="btn-fw">Firmware Update</a>
    <a href="/" class="btn-home active">Startseite</a>
  </div>

  <p class="text1">ESP32‑SBus‑Switch</p>

  <h2 class="output-title">Ausgangsstatus</h2>
  <div class="output-grid" id="outputGrid" aria-live="polite">
    <div class="output-item" data-output="0"><div class="output-lamp"></div><div class="output-name">Ausgang 1</div><div class="output-value">0 %</div><div class="output-meter"><span></span></div></div>
    <div class="output-item" data-output="1"><div class="output-lamp"></div><div class="output-name">Ausgang 2</div><div class="output-value">0 %</div><div class="output-meter"><span></span></div></div>
    <div class="output-item" data-output="2"><div class="output-lamp"></div><div class="output-name">Ausgang 3</div><div class="output-value">0 %</div><div class="output-meter"><span></span></div></div>
    <div class="output-item" data-output="3"><div class="output-lamp"></div><div class="output-name">Ausgang 4</div><div class="output-value">0 %</div><div class="output-meter"><span></span></div></div>
    <div class="output-item" data-output="4"><div class="output-lamp"></div><div class="output-name">Ausgang 5</div><div class="output-value">0 %</div><div class="output-meter"><span></span></div></div>
    <div class="output-item" data-output="5"><div class="output-lamp"></div><div class="output-name">Ausgang 6</div><div class="output-value">0 %</div><div class="output-meter"><span></span></div></div>
    <div class="output-item" data-output="6"><div class="output-lamp"></div><div class="output-name">Ausgang 7</div><div class="output-value">0 %</div><div class="output-meter"><span></span></div></div>
    <div class="output-item" data-output="7"><div class="output-lamp"></div><div class="output-name">Ausgang 8</div><div class="output-value">0 %</div><div class="output-meter"><span></span></div></div>
  </div>
  <p id="outputStatus">Ausgänge werden geladen...</p>

  <p class="version">Firmware: <span id="fwVersion">...</span></p>

</div>

<script>
fetch('/version')
  .then(r => r.text())
  .then(v => document.getElementById('fwVersion').innerText = v)
  .catch(() => document.getElementById('fwVersion').innerText = "unbekannt");

async function updateOutputs() {
  const status = document.getElementById('outputStatus');
  try {
    const response = await fetch('/api/outputs', { cache: 'no-store' });
    if (!response.ok) throw new Error('HTTP ' + response.status);
    const outputs = await response.json();
    outputs.forEach((pwm, index) => {
      const item = document.querySelector('[data-output="' + index + '"]');
      const percent = Math.round(pwm * 100 / 255);
      item.classList.toggle('active', pwm > 0);
      item.querySelector('.output-value').textContent = percent + ' %';
      item.querySelector('.output-meter span').style.width = percent + '%';
    });
    status.textContent = 'Live · Aktualisierung alle 500 ms';
  } catch (error) {
    status.textContent = 'Status momentan nicht verfügbar';
  }
}

updateOutputs();
setInterval(updateOutputs, 500);
</script>
</body>
</html>
)rawliteral";

// ======== HTML: Einstellungen (/settings) =======================================
const char WebServerManager::settings_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="de">
<head>
<meta charset="UTF-8">
<title>ESP32‑SBus‑Switch Einstellungen</title>
<meta name="viewport" content="width=device-width, initial-scale=1">
<link rel="icon" href="data:,">
<style>
* { box-sizing: border-box; }
html, body { font-family: Verdana, Helvetica, sans-serif; background-color: #f4f4f9; margin: 0; padding: 0; }
body { max-width: 600px; margin: 20px auto; padding: 15px; }

.card {
  background: white;
  padding: 20px;
  border-radius: 12px;
  border: 4px solid black;
  box-shadow: 0 4px 10px rgba(0,0,0,0.1);
}

/* Navigation untereinander */
.nav {
  display: flex;
  flex-direction: column;
  gap: 12px;
  margin-bottom: 20px;
}

.nav a {
  text-align: center;
  padding: 12px;
  border: 3px solid black;
  border-radius: 8px;
  text-decoration: none;
  font-weight: bold;
  color: white;
}

/* Farben pro Button */
.nav a.btn-home     { background: #8e44ad; }   /* Lila */
.nav a.btn-debug    { background: #175a9c; }   /* Blau */
.nav a.btn-fw       { background: #ff3b30; }   /* Rot */
.nav a.btn-settings { background: #247a48; }   /* Grün */

.nav a.active {
  border-color: #000;
  box-shadow: 0 0 6px rgba(0,0,0,0.3);
}

.text1 { font-size: 25px; text-align: center; font-weight: bold; margin: 0 0 15px 0; }
.text2 { font-size: 18px; text-align: center; font-weight: bold; margin: 10px 0; }

label { display: block; margin: 12px 0 4px; font-weight: bold; }
select, input, button {
  box-sizing: border-box;
  width: 100%;
  padding: 10px;
  margin: 4px 0;
  font-size: 16px;
}

fieldset {
  border: 2px solid black;
  border-radius: 8px;
  margin: 14px 0;
  padding: 12px;
}

.save {
  background: #247a48;
  color: white;
  border: 4px solid black;
  border-radius: 10px;
  font-weight: bold;
  padding: 14px;
  margin-top: 10px;
}

#resetButton {
  background: #ff0000;
  color: white;
  border: 4px solid black;
  border-radius: 10px;
  font-weight: bold;
  padding: 14px;
  margin-top: 10px;
  width: 100%;
}

#status {
  min-height: 1.4em;
  font-weight: bold;
  margin-top: 10px;
  text-align: center;
}
</style>
</head>
<body>
<div class="card">

  <div class="nav">
    <a href="/" class="btn-home">Startseite</a>
    <a href="/debug" class="btn-debug">Debug</a>
    <a href="/firmware" class="btn-fw">Firmware Update</a>
    <a href="/settings" class="btn-settings active">Einstellungen</a>
  </div>

  <p class="text1">ESP32‑SBus‑Switch</p>
  <p class="text2">Einstellungen</p>

  <form id="settingsForm">

    <fieldset>
      <legend>Empfänger</legend>

      <label for="rcSystem">RC‑System</label>
      <select id="rcSystem">
        <option value="0">FrSky</option>
        <option value="1">FlySky</option>
        <option value="2">ELRS / SBUS</option>
        <option value="3">HoTT</option>
        <option value="4">ELRS / CRSF</option>
      </select>

      <div id="sbusChannelSetting">
        <label for="sbusChannel">SBUS Kanal</label>
        <select id="sbusChannel"></select>
      </div>

      <div id="einkanalSetting">
        <label for="einkanalMode">Einkanal‑Mode</label>
        <select id="einkanalMode">
          <option value="0">Normal</option>
          <option value="10">SBUS WM Adr 0</option>
          <option value="11">SBUS WM Adr 1</option>
          <option value="12">SBUS WM Adr 2</option>
          <option value="13">SBUS WM Adr 3</option>
        </select>
      </div>

      <div id="moduleAddressSetting">
        <label for="moduleAddress">CRSF‑Moduladresse</label>
        <select id="moduleAddress"></select>
      </div>
    </fieldset>

    <h2 class="text2">Ausgänge</h2>
    <div id="outputs"></div>

    <button class="save" type="submit">Einstellungen speichern</button>
  </form>

  <button id="resetButton" type="button">Werkseinstellung</button>

  <p id="status" role="status"></p>

</div>

<script>
const outputContainer = document.getElementById('outputs');

// 8 Ausgänge erzeugen
for (let output = 0; output < 8; output++) {
  const fieldset = document.createElement('fieldset');
  fieldset.innerHTML = `
    <legend>Ausgang ${output + 1}</legend>

    <div>
      <label for="source${output}">Quelle Ausgang</label>
      <select id="source${output}"></select>
    </div>

    <label for="pwm${output}">PWM‑Wert: <output id="pwmValue${output}"></output></label>
    <input id="pwm${output}" type="range" min="0" max="255" step="5">

    <div>
      <label for="pwmChannel${output}">PWM‑Wert aus Kanal</label>
      <select id="pwmChannel${output}">
        <option value="-1">Fester PWM‑Wert / Regler verwenden</option>
      </select>
    </div>

    <label for="on${output}">Funktion</label>
    <select id="on${output}"></select>

    <div id="offSetting${output}">
      <label for="off${output}">Blinken: Zeit aus</label>
      <select id="off${output}"></select>
    </div>

    <label for="failsafeMode${output}">Bei Signalverlust (Failsafe)</label>
    <select id="failsafeMode${output}">
      <option value="0">Aus</option>
      <option value="1">Letzten Zustand halten</option>
      <option value="2">Fester Wert</option>
    </select>

    <div id="failsafeValueSetting${output}">
      <label for="failsafeValue${output}">Failsafe‑Wert: <output id="failsafeValueOut${output}"></output></label>
      <input id="failsafeValue${output}" type="range" min="0" max="255" step="5" value="255">
    </div>
  `;
  outputContainer.appendChild(fieldset);

  const source = document.getElementById(`source${output}`);
  for (let bit = 0; bit < 8; bit++) source.add(new Option(`Einzelkanal ${String(bit + 1).padStart(2, '0')}`, bit));
  for (let channel = 0; channel < 16; channel++) source.add(new Option(`Kanal ${channel + 1}: niedrig`, 20 + channel));
  for (let channel = 0; channel < 16; channel++) source.add(new Option(`Kanal ${channel + 1}: hoch`, 40 + channel));

  const pwmChannel = document.getElementById(`pwmChannel${output}`);
  for (let channel = 0; channel < 16; channel++) pwmChannel.add(new Option(`Kanal ${channel + 1}`, channel));

  document.getElementById(`pwm${output}`).addEventListener('input', event => {
    document.getElementById(`pwmValue${output}`).value = event.target.value;
  });

  const blinkSteps = [0, 1, 2, 5, 10, 15, 20, 40, 60, 80, 100, 120, 140, 160, 180, 200];
  blinkSteps.forEach(step => {
    const label = step === 0 ? 'Dauerlicht' : `Blinken ${Number((step * 0.05).toFixed(2))} s`;
    document.getElementById(`on${output}`).add(new Option(label + (step > 0 ? ' an' : ''), step));
    document.getElementById(`off${output}`).add(new Option(step === 0 ? 'Dauerlicht' : label + ' aus', step));
  });

  const functionSelect = document.getElementById(`on${output}`);
  const updateOffTimeVisibility = () => {
    document.getElementById(`offSetting${output}`).hidden = functionSelect.value === '0';
  };
  functionSelect.addEventListener('change', updateOffTimeVisibility);
  updateOffTimeVisibility();

  // Failsafe-Wert nur bei "Fester Wert" anzeigen
  const failsafeMode = document.getElementById(`failsafeMode${output}`);
  const failsafeValue = document.getElementById(`failsafeValue${output}`);
  const updateFailsafeVisibility = () => {
    document.getElementById(`failsafeValueSetting${output}`).hidden = failsafeMode.value !== '2';
  };
  failsafeMode.addEventListener('change', updateFailsafeVisibility);
  failsafeValue.addEventListener('input', () => {
    document.getElementById(`failsafeValueOut${output}`).value = failsafeValue.value;
  });
  updateFailsafeVisibility();
}

const moduleAddress = document.getElementById('moduleAddress');
for (let address = 0; address <= 20; address++) moduleAddress.add(new Option(String(address), address));

function updateRcFields() {
  const isCrsf = document.getElementById('rcSystem').value === '4';
  document.getElementById('sbusChannelSetting').hidden = isCrsf;
  document.getElementById('einkanalSetting').hidden = isCrsf;
  document.getElementById('moduleAddressSetting').hidden = !isCrsf;
}
document.getElementById('rcSystem').addEventListener('change', updateRcFields);

fetch('/api/settings')
  .then(r => {
    if (!r.ok) throw new Error('Einstellungen konnten nicht geladen werden');
    return r.json();
  })
  .then(settings => {
    document.getElementById('rcSystem').value = settings.rcSystem;

    const channelSelect = document.getElementById('sbusChannel');
    for (let channel = 0; channel < 16; channel++) channelSelect.add(new Option(`Kanal ${channel + 1}`, channel));
    channelSelect.value = settings.sbusChannel;

    document.getElementById('einkanalMode').value = settings.einkanalMode;
    moduleAddress.value = settings.moduleAddress;

    settings.outputs.forEach((item, output) => {
      document.getElementById(`source${output}`).value = item.source;

      if (item.pwm >= 300) {
        document.getElementById(`pwmChannel${output}`).value = item.pwm - 300;
        document.getElementById(`pwm${output}`).disabled = true;
      } else {
        document.getElementById(`pwm${output}`).value = item.pwm;
        document.getElementById(`pwmChannel${output}`).value = -1;
      }

      document.getElementById(`pwmValue${output}`).value = item.pwm >= 300 ? 'Kanal' : item.pwm;

      document.getElementById(`pwmChannel${output}`).addEventListener('change', event => {
        document.getElementById(`pwm${output}`).disabled = event.target.value !== '-1';
      });

      document.getElementById(`on${output}`).value = item.blinkOn;
      document.getElementById(`off${output}`).value = item.blinkOff;
      document.getElementById(`on${output}`).dispatchEvent(new Event('change'));

      document.getElementById(`failsafeMode${output}`).value = item.failsafeMode;
      document.getElementById(`failsafeValue${output}`).value = item.failsafeValue;
      document.getElementById(`failsafeValueOut${output}`).value = item.failsafeValue;
      document.getElementById(`failsafeMode${output}`).dispatchEvent(new Event('change'));
    });

    updateRcFields();
  })
  .catch(error => {
    document.getElementById('status').textContent = error.message;
  });

document.getElementById('settingsForm').addEventListener('submit', async event => {
  event.preventDefault();

  const values = new URLSearchParams();
  values.set('rcSystem', document.getElementById('rcSystem').value);
  values.set('sbusChannel', document.getElementById('sbusChannel').value);
  values.set('einkanalMode', document.getElementById('einkanalMode').value);
  values.set('moduleAddress', document.getElementById('moduleAddress').value);

  for (let output = 0; output < 8; output++) {
    const pwmChannel = document.getElementById(`pwmChannel${output}`).value;
    values.set(`source${output}`, document.getElementById(`source${output}`).value);
    values.set(`pwm${output}`, pwmChannel === '-1'
      ? document.getElementById(`pwm${output}`).value
      : 300 + Number(pwmChannel));
    values.set(`blinkOn${output}`, document.getElementById(`on${output}`).value);
    values.set(`blinkOff${output}`, document.getElementById(`off${output}`).value);
    values.set(`failsafeMode${output}`, document.getElementById(`failsafeMode${output}`).value);
    values.set(`failsafeValue${output}`, document.getElementById(`failsafeValue${output}`).value);
  }

  const status = document.getElementById('status');

  try {
    const response = await fetch('/api/settings', {
      method: 'POST',
      headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
      body: values
    });

    const result = await response.text();
    if (!response.ok) throw new Error(result || 'Speichern fehlgeschlagen');

    status.textContent = 'Einstellungen gespeichert. Änderungen am RC‑System benötigen einen Neustart.';
  } catch (error) {
    status.textContent = error.message;
  }
});

document.getElementById('resetButton').addEventListener('click', async () => {
  if (!confirm('Alle Einstellungen auf Werkseinstellung zurücksetzen?')) return;

  const status = document.getElementById('status');

  try {
    const response = await fetch('/api/reset', { method: 'POST' });
    if (!response.ok) throw new Error('Zurücksetzen fehlgeschlagen');

    status.textContent = 'Werkseinstellungen geladen.';
    setTimeout(() => location.reload(), 700);
  } catch (error) {
    status.textContent = error.message;
  }
});
</script>
</body>
</html>
)rawliteral";

// ======== HTML: Debug / Kanalanzeige (/debug) =======================================
const char WebServerManager::debug_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="de">
<head>
<meta charset="UTF-8">
<title>ESP32‑SBus‑Switch Debug</title>
<meta name="viewport" content="width=device-width, initial-scale=1">
<link rel="icon" href="data:,">
<style>
* { box-sizing: border-box; }
html, body { font-family: Verdana, Helvetica, sans-serif; background-color: #f4f4f9; margin: 0; padding: 0; }
body { max-width: 600px; margin: 20px auto; padding: 15px; }

.card {
  background: white;
  padding: 20px;
  border-radius: 12px;
  border: 4px solid black;
  box-shadow: 0 4px 10px rgba(0,0,0,0.1);
}

/* Navigation untereinander */
.nav {
  display: flex;
  flex-direction: column;
  gap: 12px;
  margin-bottom: 20px;
}

.nav a {
  text-align: center;
  padding: 12px;
  border: 3px solid black;
  border-radius: 8px;
  text-decoration: none;
  font-weight: bold;
  color: white;
}

/* Farben pro Button */
.nav a.btn-home     { background: #8e44ad; }   /* Lila */
.nav a.btn-settings { background: #247a48; }   /* Grün */
.nav a.btn-debug    { background: #175a9c; }   /* Blau */
.nav a.btn-fw       { background: #ff3b30; }   /* Rot */

.nav a.active {
  border-color: #000;
  box-shadow: 0 0 6px rgba(0,0,0,0.3);
}

.text1 { font-size: 25px; text-align: center; font-weight: bold; margin: 0 0 15px 0; }
.text2 { font-size: 18px; text-align: center; font-weight: bold; margin: 10px 0; }

.state {
  display: flex;
  justify-content: space-between;
  align-items: center;
  margin: 12px 0;
  font-weight: bold;
}

.table {
  display: grid;
  grid-template-columns: 70px 1fr 72px;
  align-items: center;
  gap: 8px 12px;
}

.channel { display: contents; }

.bar {
  height: 14px;
  background: #e5e5e5;
  border: 2px solid black;
  border-radius: 6px;
}

.fill {
  height: 100%;
  width: 0;
  background: #247a48;
}

.value {
  text-align: right;
  font-variant-numeric: tabular-nums;
}

#connection {
  color: #555;
  font-size: 14px;
}

#configValues {
  padding: 12px;
  overflow-x: auto;
  background: #f3f5f6;
  border: 2px solid #b8c0c7;
  border-radius: 8px;
  font-size: 12px;
}
</style>
</head>
<body>
<div class="card">

  <div class="nav">
    <a href="/" class="btn-home">Startseite</a>
    <a href="/settings" class="btn-settings">Einstellungen</a>
    <a href="/debug" class="btn-debug active">Debug</a>
    <a href="/firmware" class="btn-fw">Firmware Update</a>
  </div>

  <p class="text1">ESP32‑SBus‑Switch</p>
  <p class="text2">Live Debug</p>

  <div class="state">
    <span id="protocol">Lade...</span>
    <span id="connection">Warte auf Werte</span>
  </div>

  <div id="channels" class="table"></div>

  <p class="text2">Config</p>
  <pre id="configValues">Config wird geladen...</pre>

</div>

<script>
const channelsElement = document.getElementById('channels');

async function loadConfig() {
  const configElement = document.getElementById('configValues');
  try {
    const response = await fetch('/api/config', { cache: 'no-store' });
    if (!response.ok) throw new Error('Keine Verbindung');
    const config = await response.json();
    configElement.textContent = JSON.stringify(config, null, 2);
  } catch (error) {
    configElement.textContent = 'Config momentan nicht verfügbar';
  }
}

// 16 Kanäle erzeugen
for (let channel = 0; channel < 16; channel++) {
  channelsElement.insertAdjacentHTML('beforeend', `
    <div class="channel">
      <strong>Kanal ${String(channel + 1).padStart(2, '0')}</strong>
      <div class="bar"><div class="fill" id="bar${channel}"></div></div>
      <span class="value" id="value${channel}">0</span>
    </div>
  `);
}

async function refreshChannels() {
  try {
    const response = await fetch('/api/debug', { cache: 'no-store' });
    if (!response.ok) throw new Error('Keine Verbindung');

    const data = await response.json();

    document.getElementById('protocol').textContent =
      data.isCrsf ? 'CRSF‑Kanäle' : 'SBUS‑Kanäle';

    data.channels.forEach((value, channel) => {
      document.getElementById(`value${channel}`).textContent = value;
      document.getElementById(`bar${channel}`).style.width =
        `${Math.max(0, Math.min(100, (value / 2047) * 100))}%`;
    });

    document.getElementById('connection').textContent = 'Live';
  } catch (error) {
    document.getElementById('connection').textContent = 'Warte auf Verbindung';
  }
}

refreshChannels();
setInterval(refreshChannels, 250);
loadConfig();
</script>
</body>
</html>
)rawliteral";

// ======== HTML: Firmware-Update (/firmware) =======================================
const char WebServerManager::firmware_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta charset="UTF-8">
<title>ESP32-SBus-Switch Firmware Update</title>
<meta name="viewport" content="width=device-width, initial-scale=1">
<link rel="icon" href="data:,">
<style>
* { box-sizing: border-box; }
html, body { font-family: Verdana, Helvetica, sans-serif; background-color: #f4f4f9; margin: 0; padding: 0; }
body { max-width: 600px; margin: 20px auto; padding: 15px; }

.card {
  background: white;
  padding: 20px;
  border-radius: 12px;
  border: 4px solid black;
  box-shadow: 0 4px 10px rgba(0,0,0,0.1);
}

/* Navigation untereinander */
.nav {
  display: flex;
  flex-direction: column;
  gap: 12px;
  margin-bottom: 20px;
}

.nav a {
  text-align: center;
  padding: 12px;
  border: 3px solid black;
  border-radius: 8px;
  text-decoration: none;
  font-weight: bold;
  color: white;
}

/* Farben pro Button */
.nav a.btn-home     { background: #8e44ad; }   /* Lila */
.nav a.btn-settings { background: #247a48; }   /* Grün */
.nav a.btn-debug    { background: #175a9c; }   /* Blau */
.nav a.btn-fw       { background: #ff3b30; }   /* Rot */

.nav a.active {
  border-color: #000;
  box-shadow: 0 0 6px rgba(0,0,0,0.3);
}

.text1 { font-size: 25px; text-align: center; font-weight: bold; margin: 0 0 15px 0; }
.text2 { font-size: 20px; text-align: center; font-weight: bold; margin: 15px 0 10px 0; }
.text3 { font-size: 15px; text-align: center; font-weight: bold; margin-top: 10px; }
.text4 { font-size: 11px; text-align: center; color: #555; margin-top: 15px; }

.file-input {
  display: block;
  width: 100%;
  padding: 10px;
  margin-bottom: 10px;
  font-size: 15px;
  border: 2px dashed #888;
  border-radius: 8px;
  background-color: #fafafa;
  text-align: center;
}

.buttonA {
  outline: none;
  cursor: pointer;
  padding: 14px;
  margin: 10px 0;
  width: 100%;
  font-size: 20px;
  background-color: #ff3b30;
  color: white;
  border: 4px solid black;
  border-radius: 10px;
  font-weight: bold;
}

progress {
  width: 100%;
  height: 25px;
  margin-top: 10px;
  border: 2px solid black;
  border-radius: 8px;
  overflow: hidden;
}
</style>
</head>
<body>
<div class="card">

  <div class="nav">
    <a href="/" class="btn-home">Startseite</a>
    <a href="/settings" class="btn-settings">Einstellungen</a>
    <a href="/debug" class="btn-debug">Debug</a>
    <a href="/firmware" class="btn-fw active">Firmware Update</a>
  </div>

  <p class="text1">ESP32‑SBus‑Switch</p>
  <p class="text2">Firmware Update (.bin)</p>

  <input type="file" id="fwInput" accept=".bin" class="file-input">
  <button class="buttonA" id="fwBtn" onclick="uploadFirmware()">Firmware flashen</button>

  <progress id="fwProgress" value="0" max="100" style="display:none;"></progress>
  <p id="fwStatus" class="text3" style="display:none;"></p>

  <p class="text4">Firmware Version: <span id="fwVersion">...</span></p>
</div>

<script>
function loadVersion() {
  fetch('/version')
    .then(r => r.text())
    .then(ver => document.getElementById('fwVersion').innerText = ver)
    .catch(() => document.getElementById('fwVersion').innerText = "unbekannt");
}

function uploadFirmware() {
  let fwInput = document.getElementById('fwInput');
  if (!fwInput.files.length) {
    alert("Bitte zuerst eine .bin Firmware-Datei auswählen!");
    return;
  }

  if (!confirm("Firmware-Update wirklich starten? Der ESP32 startet danach neu.")) {
    return;
  }

  let file = fwInput.files[0];
  let formData = new FormData();
  formData.append("update", file, file.name);

  let xhr = new XMLHttpRequest();
  let progress = document.getElementById('fwProgress');
  let status = document.getElementById('fwStatus');
  let btn = document.getElementById('fwBtn');

  progress.style.display = 'block';
  status.style.display = 'block';
  progress.value = 0;
  status.style.color = '#111';
  status.innerText = "Übertragung läuft: 0%";
  btn.disabled = true;

  xhr.upload.addEventListener('progress', function(e) {
    if (e.lengthComputable) {
      let percent = Math.round((e.loaded / e.total) * 100);
      progress.value = percent;
      status.innerText = "Übertragung läuft: " + percent + "%";
    }
  });

  xhr.onload = function() {
    if (xhr.status === 200) {
      status.style.color = '#388E3C';
      status.innerText = "Update erfolgreich! ESP32 startet neu...";
      setTimeout(() => window.location.href = "/", 8000);
    } else {
      btn.disabled = false;
      status.style.color = '#d32f2f';
      status.innerText = "Fehler beim Update: " + xhr.responseText;
    }
  };

  xhr.onerror = function() {
    btn.disabled = false;
    status.style.color = '#d32f2f';
    status.innerText = "Verbindungsfehler beim Update!";
  };

  xhr.open("POST", "/update", true);
  xhr.send(formData);
}

loadVersion();
</script>
</body>
</html>
)rawliteral";

// ======== begin =======================================
// Startet den WLAN-Zugangspunkt und registriert alle Seiten und API-Aufrufe.
void WebServerManager::begin(const char* apSsid, const char* apPassword) {
  if (serverRunning) {
    return;
  }

  // -------- WLAN-Zugangspunkt --------
  esp_bt_controller_disable();   // Bluetooth wird nicht gebraucht
  WiFi.softAPdisconnect(true);
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  delay(150);
  WiFi.mode(WIFI_AP);

  esp_netif_t* netif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  if (netif) {
    esp_netif_set_hostname(netif, "esp32sbuswitch");
  }

  // feste IP 192.168.1.1, Kanal 6, sichtbare SSID, max. 4 Clients
  WiFi.softAPConfig(IPAddress(192, 168, 1, 1), IPAddress(192, 168, 1, 1), IPAddress(255, 255, 255, 0));
  WiFi.softAP(apSsid, apPassword, 6, 0, 4);
  WiFi.setSleep(false);

  // -------- HTML-Seiten --------
  server.on("/", HTTP_GET, []() {
    server.send(200, "text/html", index_html);
  });

  server.on("/settings", HTTP_GET, []() {
    server.send(200, "text/html", settings_html);
  });

  server.on("/debug", HTTP_GET, []() {
    server.send(200, "text/html", debug_html);
  });

  server.on("/firmware", HTTP_GET, []() {
    server.send(200, "text/html", firmware_html);
  });

  // -------- API: Live-Daten --------

  // Aktuelle PWM-Werte der 8 Ausgänge, z. B. [255,0,0,...]
  server.on("/api/outputs", HTTP_GET, []() {
    String json = "[";
    for (int output = 0; output < 8; output++) {
      if (output > 0) json += ",";
      json += String(ledcRead(OutPin[output]));
    }
    json += "]";
    server.send(200, "application/json", json);
  });

  // Empfangene Kanalwerte: {"isCrsf":false,"channels":[...16 Werte...]}
  server.on("/api/debug", HTTP_GET, []() {
    String json = String("{\"isCrsf\":") + (debugCrsfMode ? "true" : "false") + ",\"channels\":[";
    for (int channel = 0; channel < 16; channel++) {
      if (channel > 0) json += ",";
      json += String(debugChannelValues[channel]);
    }
    json += "]}";
    server.send(200, "application/json", json);
  });

  // -------- API: Einstellungen --------

  // Rohdaten der Konfiguration (für die Debug-Seite)
  server.on("/api/config", HTTP_GET, []() {
    String json = "{\"version\":" + String(config.version) +
                  ",\"RC_System\":" + String(config.RC_System) +
                  ",\"SBUS_Channel\":" + String(config.SBUS_Channel) +
                  ",\"einkanal_mode\":" + String(config.einkanal_mode) +
                  ",\"modul_adress\":" + String(config.modul_adress);
    json += ",\"Ausgang_Kanal\":";
    appendJsonArray(json, config.Ausgang_Kanal, 8);
    json += ",\"pwm_wert\":";
    appendJsonArray(json, config.pwm_wert, 8);
    json += ",\"mode\":";
    appendJsonArray(json, config.mode, 8);
    json += ",\"failsafe_mode\":";
    appendJsonArray(json, config.failsafe_mode, 8);
    json += ",\"failsafe_wert\":";
    appendJsonArray(json, config.failsafe_wert, 8);
    json += "}";
    server.send(200, "application/json", json);
  });

  // Einstellungen für das Formular (Blinkzeiten aufgeteilt in an/aus)
  server.on("/api/settings", HTTP_GET, []() {
    String json = "{\"rcSystem\":" + String(config.RC_System) +
                  ",\"sbusChannel\":" + String(config.SBUS_Channel) +
                  ",\"einkanalMode\":" + String(config.einkanal_mode) +
                  ",\"moduleAddress\":" + String(config.modul_adress) +
                  ",\"outputs\":[";
    for (int output = 0; output < 8; output++) {
      if (output > 0) json += ",";
      const int blinkOn  = (config.mode[output] >> 8) & 0xFF;
      const int blinkOff = config.mode[output] & 0xFF;
      json += "{\"source\":" + String(config.Ausgang_Kanal[output]) +
              ",\"pwm\":" + String(config.pwm_wert[output]) +
              ",\"blinkOn\":" + String(blinkOn) +
              ",\"blinkOff\":" + String(blinkOff) +
              ",\"failsafeMode\":" + String(config.failsafe_mode[output]) +
              ",\"failsafeValue\":" + String(config.failsafe_wert[output]) + "}";
    }
    json += "]}";
    server.send(200, "application/json", json);
  });

  // Einstellungen speichern. Alle Werte werden geprüft; ist einer ungültig,
  // wird nichts übernommen und eine Fehlermeldung zurückgegeben.
  server.on("/api/settings", HTTP_POST, []() {
    ConfigData updated = config;
    int value;

    // RC-System 0..4
    if (!server.hasArg("rcSystem") || !parseSetting(server.arg("rcSystem"), 0, 4, value)) {
      server.send(400, "text/plain", "Ungueltiges RC-System");
      return;
    }
    updated.RC_System = value;

    // Schaltkanal 0..15
    if (!server.hasArg("sbusChannel") || !parseSetting(server.arg("sbusChannel"), 0, 15, value)) {
      server.send(400, "text/plain", "Ungueltiger SBUS-Kanal");
      return;
    }
    updated.SBUS_Channel = value;

    // Betriebsart: 0 oder 10..13
    if (!server.hasArg("einkanalMode") || !parseSetting(server.arg("einkanalMode"), 0, 13, value) ||
        (value != 0 && value < 10)) {
      server.send(400, "text/plain", "Ungueltige Betriebsart");
      return;
    }
    updated.einkanal_mode = value;

    // CRSF-Moduladresse 0..255
    if (!server.hasArg("moduleAddress") || !parseSetting(server.arg("moduleAddress"), 0, 255, value)) {
      server.send(400, "text/plain", "Ungueltige Moduladresse");
      return;
    }
    updated.modul_adress = value;

    for (int output = 0; output < 8; output++) {
      const String suffix = String(output);

      // Schaltquelle: 0..15, 20..35 oder 40..55
      if (!server.hasArg("source" + suffix) || !parseSetting(server.arg("source" + suffix), 0, 55, value) ||
          (value > 15 && value < 20) || (value > 35 && value < 40)) {
        server.send(400, "text/plain", "Ungueltige Schaltquelle");
        return;
      }
      updated.Ausgang_Kanal[output] = value;

      // PWM: 0..255 oder 300..315
      if (!server.hasArg("pwm" + suffix) || !parseSetting(server.arg("pwm" + suffix), 0, 315, value) ||
          (value > 255 && value < 300)) {
        server.send(400, "text/plain", "Ungueltiger PWM-Wert");
        return;
      }
      updated.pwm_wert[output] = value;

      // Blinkzeiten an/aus: je 0..200 (× 50 ms)
      int blinkOn;
      int blinkOff;
      if (!server.hasArg("blinkOn" + suffix) || !parseSetting(server.arg("blinkOn" + suffix), 0, 200, blinkOn) ||
          !server.hasArg("blinkOff" + suffix) || !parseSetting(server.arg("blinkOff" + suffix), 0, 200, blinkOff)) {
        server.send(400, "text/plain", "Ungueltige Blinkzeit");
        return;
      }
      updated.mode[output] = (blinkOn << 8) | blinkOff;

      // Failsafe: 0 = aus, 1 = halten, 2 = fester Wert; Wert 0..255
      if (!server.hasArg("failsafeMode" + suffix) ||
          !parseSetting(server.arg("failsafeMode" + suffix), FAILSAFE_OFF, FAILSAFE_FIXED, value)) {
        server.send(400, "text/plain", "Ungueltiges Failsafe-Verhalten");
        return;
      }
      updated.failsafe_mode[output] = value;
      if (!server.hasArg("failsafeValue" + suffix) ||
          !parseSetting(server.arg("failsafeValue" + suffix), 0, 255, value)) {
        server.send(400, "text/plain", "Ungueltiger Failsafe-Wert");
        return;
      }
      updated.failsafe_wert[output] = value;
    }

    config = updated;
    saveConfig();
    server.send(200, "text/plain", "OK");
  });

  // Werkseinstellungen laden und speichern
  server.on("/api/reset", HTTP_POST, []() {
    Reset_all();
    saveConfig();
    server.send(200, "text/plain", "OK");
  });

  // -------- Firmware-Update --------

  server.on("/version", HTTP_GET, []() {
    server.send(200, "text/plain", versionString);
  });

  // Erster Handler: Antwort nach dem Upload, bei Erfolg Neustart.
  // Zweiter Handler: schreibt die hochgeladene Datei stückweise in den Flash.
  server.on("/update", HTTP_POST, []() {
    const bool hasError = Update.hasError();
    server.send(hasError ? 500 : 200, "text/plain", hasError ? "FAIL" : "OK");
    if (!hasError) {
      delay(500);
      ESP.restart();
    }
  }, []() {
    HTTPUpload& upload = server.upload();
    if (upload.status == UPLOAD_FILE_START) {
      Serial.printf("Update gestartet: %s\n", upload.filename.c_str());
      if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
        Update.printError(Serial);
      }
    } else if (upload.status == UPLOAD_FILE_WRITE) {
      if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) {
        Update.printError(Serial);
      }
    } else if (upload.status == UPLOAD_FILE_END) {
      if (Update.end(true)) {
        Serial.printf("Update erfolgreich: %u Bytes\n", upload.totalSize);
      } else {
        Update.printError(Serial);
      }
    }
  });

  server.begin();
  serverRunning = true;
}

// ======== end =======================================
void WebServerManager::end() {
  if (!serverRunning) {
    return;
  }
  server.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
  serverRunning = false;
}

// ======== handleClient =======================================
void WebServerManager::handleClient() {
  if (serverRunning) {
    server.handleClient();
  }
}

// ======== updateDebugChannels =======================================
// Übernimmt 16 Kanalwerte für die Debug-Seite.
void WebServerManager::updateDebugChannels(const uint16_t* channels, bool isCrsf) {
  if (channels == nullptr) {
    return;
  }
  for (int channel = 0; channel < 16; channel++) {
    debugChannelValues[channel] = channels[channel];
  }
  debugCrsfMode = isCrsf;
}
