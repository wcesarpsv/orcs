#include "Arduino.h"
#include "LoRaWan_APP.h"
#include "HT_SSD1306Wire.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <Preferences.h>
#include <ArduinoJson.h>

// ===== CONFIGURATION =====

const char* API_URL =
  "https://orcs-reports.vercel.app/api/jackpots";

const char* AP_NAME = "Heltec-Jackpot-Setup";
const char* AP_PASSWORD = "Jackpot915";

#define FETCH_INTERVAL 120000UL
#define TX_INTERVAL 30000UL
#define RETRY_INTERVAL 15000UL
#define MAX_DATA_AGE 180000UL

// ===== LORA =====

#define RF_FREQUENCY 915000000
#define TX_OUTPUT_POWER 10
#define LORA_BANDWIDTH 0
#define LORA_SPREADING_FACTOR 7
#define LORA_CODINGRATE 1
#define LORA_PREAMBLE_LENGTH 8

static RadioEvents_t RadioEvents;

// ===== OLED =====

SSD1306Wire oled(
  0x3c, 500000,
  SDA_OLED, SCL_OLED,
  GEOMETRY_128_64, RST_OLED
);

// ===== GLOBAL VARIABLES =====

Preferences prefs;
WebServer server(80);

String wifiSSID;
String wifiPassword;
String apiStatus = "WAIT";
String txStatus = "WAIT";

long RJone = 0;
long RJtwo = 0;
long RJthree = 0;

bool apiValid = false;
bool transmitAllowed = false;
bool portalActive = false;
bool firstFetch = true;
bool sendNow = false;
volatile bool txReady = true;

unsigned long lastFetch = 0;
unsigned long lastValidFetch = 0;
unsigned long lastTX = 0;
unsigned long lastDisplay = 0;
unsigned long lastReconnect = 0;
unsigned long packetCount = 0;

char txpacket[100];

// ===== OLED DISPLAY =====

void updateDisplay() {
  oled.clear();
  oled.setFont(ArialMT_Plain_10);

  oled.drawString(0, 0, "JACKPOT TX v0.2");
  oled.drawHorizontalLine(0, 12, 128);

  if (WiFi.status() == WL_CONNECTED) {
    oled.drawString(0, 14, "WiFi: OK API: " + apiStatus);

    if (apiValid) {
      oled.drawString(0, 27,
        "RJ1:" + String(RJone) +
        " RJ2:" + String(RJtwo));

      oled.drawString(0, 39,
        "RJ3:" + String(RJthree));
    } else {
      oled.drawString(0, 27, "Waiting for data");
    }

    oled.drawString(0, 52,
      "TX:" + txStatus +
      " #" + String(packetCount));

  } else {
    oled.drawString(0, 15, "WiFi: OFFLINE");

    if (portalActive) {
      oled.drawString(0, 28, "WiFi Setup");
      oled.drawString(0, 40, "192.168.4.1");
      oled.drawString(0, 52, "AP: Heltec-Jackpot");
    } else {
      oled.drawString(0, 28, "Connecting...");
    }
  }

  oled.display();
}

// ===== WIFI PORTAL =====

void handleRoot() {
  String html = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta name="viewport"
content="width=device-width,initial-scale=1">
<title>Heltec Jackpot Setup</title>
<style>
body{background:#101820;color:white;
font-family:Arial;padding:25px}
main{max-width:400px;margin:auto}
input,button{box-sizing:border-box;
width:100%;padding:14px;margin:8px 0;
border-radius:8px;border:0}
button{background:#1683ff;color:white;
font-weight:bold}
</style>
</head>
<body>
<main>
<h2>Heltec Jackpot TX</h2>
<p>Wi-Fi Configuration</p>
<form action="/save" method="POST">
<label>Wi-Fi SSID</label>
<input name="ssid" required maxlength="32">
<label>Password</label>
<input name="password" type="password"
maxlength="64">
<button>Save and Connect</button>
</form>
<p>LoRa: 915 MHz</p>
<p>Firmware: v0.2</p>
</main>
</body>
</html>
)rawliteral";

  server.send(200, "text/html", html);
}

void handleSave() {
  String ssid = server.arg("ssid");
  String password = server.arg("password");

  if (ssid.length() == 0 || ssid.length() > 32 ||
      password.length() > 64) {
    server.send(400, "text/plain", "Invalid credentials");
    return;
  }

  prefs.putString("ssid", ssid);
  prefs.putString("password", password);

  server.send(200, "text/html",
    "<h2>Wi-Fi saved!</h2>"
    "<p>Device restarting...</p>");

  delay(1000);
  ESP.restart();
}

void startPortal() {
  if (portalActive) return;

  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(AP_NAME, AP_PASSWORD);

  server.on("/", HTTP_GET, handleRoot);
  server.on("/save", HTTP_POST, handleSave);
  server.begin();

  portalActive = true;

  Serial.println("WiFi Setup Portal");
  Serial.println("SSID: Heltec-Jackpot-Setup");
  Serial.println("IP: 192.168.4.1");

  updateDisplay();
}

void connectWiFi() {
  if (wifiSSID.isEmpty()) {
    startPortal();
    return;
  }

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);

  WiFi.begin(
    wifiSSID.c_str(),
    wifiPassword.c_str()
  );

  Serial.println("Connecting WiFi...");

  unsigned long started = millis();

  while (WiFi.status() != WL_CONNECTED &&
         millis() - started < 15000) {
    delay(250);
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("WiFi CONNECTED");
    Serial.println(WiFi.localIP());
  } else {
    startPortal();
  }

  updateDisplay();
}

// ===== VERCEL API =====

bool fetchJackpots() {
  apiValid = false;
  transmitAllowed = false;

  if (WiFi.status() != WL_CONNECTED) {
    apiStatus = "OFF";
    return false;
  }

  WiFiClientSecure client;

  // Development test only.
  // Replace with certificate validation
  // before production use.
  client.setInsecure();

  HTTPClient https;
  https.setTimeout(10000);

  apiStatus = "GET";
  updateDisplay();

  Serial.println("Fetching Vercel API...");

  if (!https.begin(client, API_URL)) {
    apiStatus = "ERR";
    return false;
  }

  int httpCode = https.GET();

  Serial.printf("HTTP: %d\n", httpCode);

  if (httpCode != HTTP_CODE_OK) {
    apiStatus = "ERR";
    https.end();
    return false;
  }

  String payload = https.getString();
  https.end();

  Serial.println("API RESPONSE:");
  Serial.println(payload);

  JsonDocument doc;

  DeserializationError error =
    deserializeJson(doc, payload);

  if (error) {
    apiStatus = "JSON";
    Serial.println("JSON parsing failed");
    return false;
  }

  String status = doc["status"] | "";

  if (status != "ok" ||
      !doc["transmit_allowed"].is<bool>()) {
    apiStatus = "ERR";
    return false;
  }

  transmitAllowed =
    doc["transmit_allowed"].as<bool>();

  if (!transmitAllowed) {
    apiStatus = "LOCK";
    txStatus = "BLOCK";
    Serial.println("Transmission blocked by API");
    return false;
  }

  JsonObject values =
    doc["values"].as<JsonObject>();

  if (values.isNull() ||
      !values["lotto_max"].is<long>() ||
      !values["gold_ball"].is<long>() ||
      !values["maxmillions"].is<long>()) {
    apiStatus = "DATA";
    return false;
  }

  long newRJone = values["lotto_max"].as<long>();
  long newRJtwo = values["gold_ball"].as<long>();
  long newRJthree = values["maxmillions"].as<long>();

  if (newRJone < 0 || newRJtwo < 0 ||
      newRJthree < 0) {
    apiStatus = "DATA";
    return false;
  }

  bool changed =
    newRJone != RJone ||
    newRJtwo != RJtwo ||
    newRJthree != RJthree;

  RJone = newRJone;
  RJtwo = newRJtwo;
  RJthree = newRJthree;

  apiValid = true;
  apiStatus = "OK";
  lastValidFetch = millis();

  if (changed || packetCount == 0) {
    sendNow = true;
  }

  Serial.printf(
    "RJone=%ld RJtwo=%ld RJthree=%ld\n",
    RJone, RJtwo, RJthree
  );

  updateDisplay();
  return true;
}

// ===== LORA CALLBACKS =====

void OnTxDone() {
  Serial.println("TX DONE");
  txStatus = "OK";
  txReady = true;
}

void OnTxTimeout() {
  Radio.Sleep();
  Serial.println("TX TIMEOUT");
  txStatus = "ERR";
  txReady = true;
}

// ===== LORA TRANSMISSION =====

void sendJackpots() {
  if (!apiValid || !transmitAllowed ||
      !txReady ||
      WiFi.status() != WL_CONNECTED ||
      millis() - lastValidFetch > MAX_DATA_AGE) {
    return;
  }

  txReady = false;
  sendNow = false;
  packetCount++;
  txStatus = "SEND";

  snprintf(
    txpacket,
    sizeof(txpacket),
    "RJone=%ld;RJtwo=%ld;RJthree=%ld;SEQ=%lu",
    RJone, RJtwo, RJthree, packetCount
  );

  Serial.println("--------------------");
  Serial.printf("Sending: %s\n", txpacket);

  Radio.Send(
    (uint8_t*)txpacket,
    strlen(txpacket)
  );

  lastTX = millis();
}

// ===== SETUP =====

void setup() {
  Serial.begin(115200);

  Mcu.begin(HELTEC_BOARD, SLOW_CLK_TPYE);

  pinMode(Vext, OUTPUT);
  digitalWrite(Vext, LOW);
  delay(150);

  oled.init();
  oled.clear();
  oled.setFont(ArialMT_Plain_10);
  oled.drawString(0, 0, "Heltec TX v0.2");
  oled.drawString(0, 20, "Initializing...");
  oled.display();

  RadioEvents.TxDone = OnTxDone;
  RadioEvents.TxTimeout = OnTxTimeout;

  Radio.Init(&RadioEvents);
  Radio.SetChannel(RF_FREQUENCY);
  Radio.SetPublicNetwork(false);

  Radio.SetTxConfig(
    MODEM_LORA,
    TX_OUTPUT_POWER,
    0,
    LORA_BANDWIDTH,
    LORA_SPREADING_FACTOR,
    LORA_CODINGRATE,
    LORA_PREAMBLE_LENGTH,
    false,
    true,
    false,
    0,
    false,
    3000
  );

  Serial.println("Heltec Jackpot TX v0.2");
  Serial.println("LoRa INIT OK - 915 MHz");

  prefs.begin("jackpot", false);

  wifiSSID = prefs.getString("ssid", "");
  wifiPassword = prefs.getString("password", "");

  connectWiFi();
}

// ===== MAIN LOOP =====

void loop() {
  Radio.IrqProcess();

  if (portalActive) {
    server.handleClient();
  }

  unsigned long now = millis();

  if (WiFi.status() == WL_CONNECTED) {

    if (portalActive) {
      server.stop();
      WiFi.softAPdisconnect(true);
      WiFi.mode(WIFI_STA);
      portalActive = false;
    }

    unsigned long interval =
      apiValid ? FETCH_INTERVAL : RETRY_INTERVAL;

    if (txReady &&
        (firstFetch || now - lastFetch >= interval)) {
      firstFetch = false;
      fetchJackpots();
      lastFetch = millis();
    }

    if (sendNow ||
        millis() - lastTX >= TX_INTERVAL) {
      sendJackpots();
    }

  } else {
    apiValid = false;
    transmitAllowed = false;
    apiStatus = "OFF";
    txStatus = "WAIT";
    firstFetch = true;

    if (!portalActive &&
        now - lastReconnect >= RETRY_INTERVAL) {
      lastReconnect = now;
      startPortal();
      if (!wifiSSID.isEmpty()) {
        WiFi.begin(wifiSSID.c_str(),
                   wifiPassword.c_str());
      }
    }
  }

  if (millis() - lastDisplay >= 1000) {
    lastDisplay = millis();
    updateDisplay();
  }

  delay(5);
}
