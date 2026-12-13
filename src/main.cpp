#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <LiquidCrystal_I2C.h>
#include <Keypad.h>
#include <DHT.h>

#define WIFI_SSID "Wokwi-GUEST"
#define WIFI_PASS ""

#define MQTT_HOST "y1f77411.ala.asia-southeast1.emqxsl.com"
#define MQTT_PORT 8883
#define MQTT_USER "ESP"
#define MQTT_PASS "ESP1234"

#define FIREBASE_HOST "pomodoro-609d4-default-rtdb.asia-southeast1.firebasedatabase.app"
#define FIREBASE_AUTH "E7bfgkFSgxL9QryTKIjiBoxia1fPNtyRoOPlyFpQ"

#define TOPIC_TELEMETRY "pomodoro/telemetry"
#define TOPIC_EVENT "pomodoro/event"
#define TOPIC_NOTIFY "pomodoro/notify"
#define TOPIC_ALARM "pomodoro/alarm"
#define TOPIC_EMAIL "pomodoro/email"
#define TOPIC_COMMAND "pomodoro/command"

#define PIN_SDA 21
#define PIN_SCL 22
#define PIN_TRIG 5
#define PIN_ECHO 35
#define PIN_LDR 34
#define PIN_DIMMER 32
#define PIN_SOUND 36
#define PIN_GAS 39
#define PIN_DHT 23
#define PIN_LED 2
#define PIN_BUZZER 4

#define DIST_PRESENT_CM 50
#define LDR_DARK_RAW 2000
#define NOISE_RAW_LIMIT 2500
#define FIRE_ON_RAW 3200
#define FIRE_OFF_RAW 2600
#define MAX_BREAK_MIN 10

#define SENSOR_MS 300
#define LEAVE_MS 3000
#define NOISE_MS 5000
#define FIRE_MS 1500
#define SUBVIEW_TIMEOUT_MS 4000
#define WIFI_RETRY_MS 10000
#define MQTT_RETRY_MS 5000
#define CLOUD_LOG_MS 15000
#define LCD_SCROLL_MS 400

// Enum order (0..6) must match Node-RED telemetry parser
enum SystemState {
  STATE_IDLE,
  STATE_WELCOME,
  STATE_INPUT_TOTAL,
  STATE_INPUT_STUDY,
  STATE_INPUT_BREAK,
  STATE_RUNNING,
  STATE_PAUSED
};

enum SubView { VIEW_MAIN, VIEW_NOISE, VIEW_ENV };
enum LampMode { LAMP_AUTO, LAMP_FORCE_ON, LAMP_FORCE_OFF };

struct StudySession {
  int totalMin;
  int studyMin;
  int breakMin;
  bool isBreak;
  unsigned long cycleSec;
  unsigned long totalSec;
  int leaves;
  int noiseAlerts;
};

const byte ROWS = 4, COLS = 4;
char keys[ROWS][COLS] = {
  {'1', '2', '3', 'A'},
  {'4', '5', '6', 'B'},
  {'7', '8', '9', 'C'},
  {'*', '0', '#', 'D'}
};
// Avoid boot strapping pins 12 and 15
byte rowPins[ROWS] = {13, 18, 14, 27};
byte colPins[COLS] = {26, 25, 33, 19};

Keypad keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);
LiquidCrystal_I2C lcd(0x27, 16, 2);
DHT dht(PIN_DHT, DHT22);
WiFiClientSecure mqttNet;
PubSubClient mqtt(mqttNet);

SystemState sysState = STATE_IDLE;
SubView subView = VIEW_MAIN;
LampMode lampMode = LAMP_AUTO;
StudySession session = {};
String inputBuf = "";

unsigned long lastSecondTick = 0;
unsigned long lastSensorTick = 0;
unsigned long lastCloudTick = 0;
unsigned long subViewStartMs = 0;
unsigned long lastWifiRetry = 0;
unsigned long lastMqttRetry = 0;

float distCm = 999.0f;
int ldrRaw = 0;
int noiseRaw = 0;
int gasRaw = 0;
float tempC = 0.0f;
float humPct = 0.0f;
int lampPwm = 0;

bool isFireAlarm = false;
bool sirenOn = false;
bool gasHighPending = false;
unsigned long gasHighStartMs = 0;

bool wasPresent = true;
bool leaveCounted = false;
unsigned long absentStartMs = 0;

bool wasNoisy = false;
bool noiseCounted = false;
unsigned long noisyStartMs = 0;

bool msgActive = false;
bool msgScroll = false;
int msgScrollPos = 0;
unsigned long msgStartMs = 0;
unsigned long msgDurationMs = 10000;
unsigned long lastScrollMs = 0;
String msgLine1 = "";
String msgText = "";

// Pad to 16 chars instead of lcd.clear() on live screens to prevent flicker
void lcdShow(const char *l1, const char *l2, bool clearFirst = false) {
  if (clearFirst) lcd.clear();
  char r1[17], r2[17];
  snprintf(r1, sizeof(r1), "%-16.16s", l1);
  snprintf(r2, sizeof(r2), "%-16.16s", l2);
  lcd.setCursor(0, 0);
  lcd.print(r1);
  lcd.setCursor(0, 1);
  lcd.print(r2);
}

void lcdSleep() {
  lcd.clear();
  lcd.noBacklight();
}

void showWelcome() {
  lcd.backlight();
  lcdShow("CHAO MUNG DA DEN", "BAM # DE BAT DAU", true);
}

const char *inputTitle(SystemState s) {
  if (s == STATE_INPUT_TOTAL) return "1.TONG TG HOC:";
  if (s == STATE_INPUT_STUDY) return "2.CHU KY HOC:";
  return "3.THOI GIAN NGHI";
}

void showInput() {
  char line2[17];
  snprintf(line2, sizeof(line2), "> %s phut", inputBuf.c_str());
  lcdShow(inputTitle(sysState), line2);
}

void showRunning() {
  const char *title = "CHU KY: DANG HOC";
  if (sysState == STATE_PAUSED) title = "CHU KY: TAM DUNG";
  else if (session.isBreak) title = "CHU KY: NGHI";

  unsigned long target = session.isBreak ? session.breakMin : session.studyMin;
  char line2[17];
  snprintf(line2, sizeof(line2), "  %02lu:%02lu/%02lu:00",
           session.cycleSec / 60, session.cycleSec % 60, target);
  lcdShow(title, line2);
}

void showNoise(int raw) {
  int pct = constrain(map(raw, 0, 4095, 0, 100), 0, 100);
  char l1[17], l2[17];
  snprintf(l1, sizeof(l1), "DO ON:%3d%% %s", pct, (raw > NOISE_RAW_LIMIT) ? "(ON!)" : "(OK)");
  snprintf(l2, sizeof(l2), "ADC:%4d | C:TAT", raw);
  lcdShow(l1, l2);
}

void showEnv() {
  char l1[17], l2[17];
  snprintf(l1, sizeof(l1), "NHIET DO:%5.1f C", tempC);
  snprintf(l2, sizeof(l2), "DO AM:%5.1f%% |D", humPct);
  lcdShow(l1, l2);
}

void showGasAlert(int gas) {
  lcd.backlight();
  char l2[17];
  snprintf(l2, sizeof(l2), "GAS CAO:%4d ADC", gas);
  lcdShow("CANH BAO KHOI!", l2);
}

void restoreScreen() {
  switch (sysState) {
    case STATE_IDLE:
      lcdSleep();
      break;
    case STATE_WELCOME:
      showWelcome();
      break;
    case STATE_INPUT_TOTAL:
    case STATE_INPUT_STUDY:
    case STATE_INPUT_BREAK:
      showInput();
      break;
    case STATE_RUNNING:
    case STATE_PAUSED:
      showRunning();
      break;
  }
}

void beep(int count, int durationMs, int pauseMs = 150) {
  for (int i = 0; i < count; i++) {
    tone(PIN_BUZZER, 2000);
    delay(durationMs);
    noTone(PIN_BUZZER);
    if (i < count - 1) delay(pauseMs);
  }
}

float readDistanceCm() {
  digitalWrite(PIN_TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(PIN_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);

  long duration = pulseIn(PIN_ECHO, HIGH, 30000);
  return (duration == 0) ? 999.0f : (duration * 0.034f / 2.0f);
}

int readGasRaw() {
  // Average 8 reads to smooth ADC spikes on GPIO 39
  long sum = 0;
  for (int i = 0; i < 8; i++) sum += analogRead(PIN_GAS);
  return (int)(sum / 8);
}

void updateDht() {
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  if (!isnan(t) && !isnan(h)) {
    tempC = t;
    humPct = h;
  }
}

int updateLamp(bool inSession) {
  int pwm = 0;
  if (lampMode == LAMP_FORCE_ON ||
      (lampMode == LAMP_AUTO && inSession && analogRead(PIN_LDR) > LDR_DARK_RAW)) {
    pwm = map(analogRead(PIN_DIMMER), 0, 4095, 0, 255);
    if (lampMode == LAMP_FORCE_ON && pwm < 25) pwm = 200;
  }
  analogWrite(PIN_LED, pwm);
  return pwm;
}

void formatTelemetry(char *buf, size_t len) {
  unsigned long targetMin = session.isBreak ? session.breakMin : session.studyMin;
  const char *modeStr = "auto";
  if (lampMode == LAMP_FORCE_ON) modeStr = "on";
  else if (lampMode == LAMP_FORCE_OFF) modeStr = "off";

  snprintf(
      buf, len,
      "{\"state\":%d,\"is_break\":%s,\"cycle_sec\":%lu,\"target_min\":%lu,"
      "\"dist\":%.1f,\"ldr\":%d,\"noise\":%d,\"gas\":%d,\"temp\":%.1f,\"hum\":%.1f,"
      "\"lamp\":%d,\"lamp_mode\":\"%s\",\"leaves\":%d,\"noise_alerts\":%d}",
      (int)sysState, session.isBreak ? "true" : "false", session.cycleSec, targetMin,
      distCm, ldrRaw, noiseRaw, gasRaw, tempC, humPct,
      lampPwm, modeStr, session.leaves, session.noiseAlerts);
}

void publishTelemetry() {
  if (!mqtt.connected()) return;
  char buf[340];
  formatTelemetry(buf, sizeof(buf));
  mqtt.publish(TOPIC_TELEMETRY, buf);
}

void publishNotify(const char *text) {
  if (!mqtt.connected()) return;
  char buf[220];
  snprintf(buf, sizeof(buf), "{\"notify\":\"%s\"}", text);
  mqtt.publish(TOPIC_NOTIFY, buf);
}

void sendFirebase(const char *method, const char *path, const String &body) {
  if (WiFi.status() != WL_CONNECTED) return;

  WiFiClientSecure client;
  client.setInsecure();

  HTTPClient http;
  http.setTimeout(2500);
  String url = String("https://") + FIREBASE_HOST + path + ".json?auth=" + FIREBASE_AUTH;
  if (!http.begin(client, url)) {
    Serial.println("Firebase begin err");
    return;
  }

  http.addHeader("Content-Type", "application/json");
  int code = (strcmp(method, "PUT") == 0) ? http.PUT(body) : http.POST(body);
  http.end();

  if (code < 200 || code >= 300) {
    Serial.printf("Firebase %s err: %d\n", method, code);
  }
}

void startSession() {
  msgActive = false;
  beep(1, 300);

  session.isBreak = false;
  session.cycleSec = 0;
  session.totalSec = 0;
  session.leaves = 0;
  session.noiseAlerts = 0;

  wasPresent = true;
  leaveCounted = false;
  wasNoisy = false;
  noiseCounted = false;
  subView = VIEW_MAIN;

  lastSecondTick = millis();
  sysState = STATE_RUNNING;
  lcd.backlight();
  lcd.clear();
  showRunning();
  lampPwm = updateLamp(true);
  publishTelemetry();
}

void finishSession(bool earlyExit) {
  msgActive = false;
  subView = VIEW_MAIN;
  if (lampMode == LAMP_AUTO) {
    analogWrite(PIN_LED, 0);
    lampPwm = 0;
  }

  if (earlyExit) lcdShow("KET THUC SOM!", "HEN GAP LAI BAN", true);
  else lcdShow("DA HOAN TAT HOC!", "CHUC MUNG BAN!", true);

  int actualMin = earlyExit
      ? ((session.totalSec > 0) ? (int)((session.totalSec + 59) / 60) : 0)
      : session.totalMin;

  beep(earlyExit ? 1 : 3, earlyExit ? 400 : 600, 250);

  if (mqtt.connected()) {
    char buf[200];
    snprintf(buf, sizeof(buf),
             "{\"event\":\"session_complete\",\"early_exit\":%s,\"study_min\":%d,\"leaves\":%d,\"noise_alerts\":%d}",
             earlyExit ? "true" : "false", actualMin, session.leaves, session.noiseAlerts);
    mqtt.publish(TOPIC_EMAIL, buf);
  }

  delay(3000);
  lcdSleep();
  sysState = STATE_IDLE;
  publishTelemetry();
}

void handleSetupKey(char key) {
  if (sysState == STATE_WELCOME) {
    if (key == '#') {
      lcdShow("NHAP TONG T.GIAN", "CHU KY HOC&NGHI", true);
      delay(1600);
      inputBuf = "";
      sysState = STATE_INPUT_TOTAL;
      showInput();
    }
    return;
  }

  if (key >= '0' && key <= '9') {
    int maxLen = (sysState == STATE_INPUT_BREAK) ? 2 : 3;
    if ((int)inputBuf.length() < maxLen) {
      inputBuf += key;
      showInput();
    }
    return;
  }

  if (key == '*') {
    if (inputBuf.length() > 0) {
      inputBuf.remove(inputBuf.length() - 1);
      showInput();
    } else if (sysState == STATE_INPUT_TOTAL) {
      sysState = STATE_WELCOME;
      showWelcome();
    } else if (sysState == STATE_INPUT_STUDY) {
      inputBuf = String(session.totalMin);
      sysState = STATE_INPUT_TOTAL;
      showInput();
    } else if (sysState == STATE_INPUT_BREAK) {
      inputBuf = String(session.studyMin);
      sysState = STATE_INPUT_STUDY;
      showInput();
    }
    return;
  }

  if (key == '#' && inputBuf.length() > 0) {
    int val = inputBuf.toInt();
    if (val <= 0) return;

    if (sysState == STATE_INPUT_TOTAL) {
      session.totalMin = val;
      inputBuf = "";
      sysState = STATE_INPUT_STUDY;
      showInput();
    } else if (sysState == STATE_INPUT_STUDY) {
      session.studyMin = val;
      inputBuf = "";
      sysState = STATE_INPUT_BREAK;
      showInput();
    } else if (sysState == STATE_INPUT_BREAK) {
      if (val > MAX_BREAK_MIN) {
        lcdShow("BAO LOI NHAP:", "NGHI TOI DA 10P", true);
        beep(2, 150, 100);
        delay(2000);
        inputBuf = "";
        showInput();
      } else {
        session.breakMin = val;
        startSession();
      }
    }
  }
}

void handleSessionKey(char key) {
  if (key == 'A') {
    subView = VIEW_MAIN;
    if (sysState == STATE_RUNNING) {
      sysState = STATE_PAUSED;
    } else {
      lastSecondTick = millis();
      sysState = STATE_RUNNING;
    }
    showRunning();
    publishTelemetry();
  } else if (key == 'B') {
    finishSession(true);
  } else if (key == 'C') {
    if (subView == VIEW_NOISE) {
      subView = VIEW_MAIN;
      showRunning();
    } else {
      subView = VIEW_NOISE;
      subViewStartMs = millis();
      noiseRaw = analogRead(PIN_SOUND);
      showNoise(noiseRaw);
    }
  } else if (key == 'D') {
    if (subView == VIEW_ENV) {
      subView = VIEW_MAIN;
      showRunning();
    } else {
      subView = VIEW_ENV;
      subViewStartMs = millis();
      updateDht();
      showEnv();
    }
  }
}

void handleCommand(const char *json) {
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, json);
  if (err) {
    Serial.printf("JSON err: %s\n", err.c_str());
    return;
  }

  const char *cmd = doc["cmd"] | "";

  if (strcmp(cmd, "set_lamp") == 0) {
    const char *state = doc["state"] | "auto";
    if (strcmp(state, "on") == 0) lampMode = LAMP_FORCE_ON;
    else if (strcmp(state, "off") == 0) lampMode = LAMP_FORCE_OFF;
    else lampMode = LAMP_AUTO;

    bool inSession = (sysState == STATE_RUNNING || sysState == STATE_PAUSED);
    lampPwm = updateLamp(inSession);
    publishTelemetry();
    return;
  }

  if (strcmp(cmd, "start_session") == 0) {
    if (sysState == STATE_RUNNING || sysState == STATE_PAUSED) {
      beep(2, 80, 80);
      publishNotify("Dang co phien hoc chay! Hay bam Ket thuc som truoc khi tao phien moi.");
      return;
    }

    int totalMin = doc["total_min"] | 0;
    int studyMin = doc["study_min"] | 0;
    int breakMin = doc["break_min"] | 0;
    if (totalMin <= 0 || studyMin <= 0 || breakMin <= 0 || breakMin > MAX_BREAK_MIN) {
      Serial.println("Invalid session");
      return;
    }

    inputBuf = "";
    session.totalMin = totalMin;
    session.studyMin = studyMin;
    session.breakMin = breakMin;
    startSession();
    return;
  }

  if (strcmp(cmd, "toggle_pause") == 0) {
    if (sysState == STATE_RUNNING || sysState == STATE_PAUSED) handleSessionKey('A');
    return;
  }

  if (strcmp(cmd, "stop_session") == 0) {
    if (sysState == STATE_RUNNING || sysState == STATE_PAUSED) finishSession(true);
    return;
  }

  if (strcmp(cmd, "lcd_message") == 0) {
    const char *l1 = doc["line1"] | "TIN NHAN TU NHA:";
    const char *l2 = doc["line2"] | "";
    const char *txt = doc["text"] | l2;
    int sec = doc["duration_sec"] | 10;
    if (sec < 3) sec = 3;
    if (sec > 30) sec = 30;

    msgLine1 = l1;
    msgText = txt;
    msgScroll = doc["scroll"] | false;
    msgScrollPos = 0;
    msgStartMs = millis();
    msgDurationMs = (unsigned long)sec * 1000UL;
    lastScrollMs = msgStartMs;
    msgActive = true;

    beep(2, 100, 80);
    lcd.backlight();
    lcdShow(l1, l2);
  }
}

void mqttCallback(char *topic, byte *payload, unsigned int len) {
  static char buf[512];
  unsigned int n = (len < sizeof(buf) - 1) ? len : (sizeof(buf) - 1);
  memcpy(buf, payload, n);
  buf[n] = '\0';

  if (strcmp(topic, TOPIC_COMMAND) == 0) handleCommand(buf);
}

void initNet() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.persistent(false);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 8000) delay(250);
  Serial.println(WiFi.status() == WL_CONNECTED ? "WiFi connected" : "WiFi timeout");

  mqttNet.setInsecure();
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setBufferSize(1024);
  mqtt.setCallback(mqttCallback);
}

void syncNet() {
  unsigned long now = millis();
  if (WiFi.status() != WL_CONNECTED) {
    if (now - lastWifiRetry >= WIFI_RETRY_MS) {
      lastWifiRetry = now;
      WiFi.disconnect();
      WiFi.begin(WIFI_SSID, WIFI_PASS);
    }
    return;
  }

  if (!mqtt.connected()) {
    if (now - lastMqttRetry >= MQTT_RETRY_MS) {
      lastMqttRetry = now;
      String cid = "SmartStudy-" + String((uint32_t)ESP.getEfuseMac(), HEX);
      if (mqtt.connect(cid.c_str(), MQTT_USER, MQTT_PASS)) {
        Serial.println("MQTT connected");
        mqtt.subscribe(TOPIC_COMMAND, 1);
      } else {
        Serial.printf("MQTT err=%d\n", mqtt.state());
      }
    }
  } else {
    mqtt.loop();
  }
}

// 24/7 gas/smoke warning with hysteresis (3200 trigger / 2600 clear) - non-blocking
void checkFireAlarm(unsigned long now) {
  if (!isFireAlarm) {
    if (gasRaw < FIRE_ON_RAW) {
      gasHighPending = false;
      return;
    }
    if (!gasHighPending) {
      gasHighPending = true;
      gasHighStartMs = now;
      return;
    }
    if (now - gasHighStartMs < FIRE_MS) return;

    isFireAlarm = true;
    gasHighPending = false;
    sirenOn = true;
    tone(PIN_BUZZER, 3000);
    if (!msgActive && (sysState == STATE_IDLE || sysState == STATE_WELCOME)) {
      showGasAlert(gasRaw);
    }
    if (mqtt.connected()) {
      char buf[190];
      snprintf(buf, sizeof(buf),
               "{\"event\":\"gas_high\",\"gas\":%d,\"temp\":%.1f,\"msg\":\"CANH BAO! Nong do khoi/khi gas dang tang cao tai ban hoc!\"}",
               gasRaw, tempC);
      mqtt.publish(TOPIC_ALARM, buf);
    }
    publishTelemetry();
    return;
  }

  if (gasRaw < FIRE_OFF_RAW) {
    isFireAlarm = false;
    gasHighPending = false;
    noTone(PIN_BUZZER);
    restoreScreen();
    publishTelemetry();
  } else {
    sirenOn = !sirenOn;
    if (sirenOn) tone(PIN_BUZZER, 3000);
    else noTone(PIN_BUZZER);
    if (!msgActive && (sysState == STATE_IDLE || sysState == STATE_WELCOME)) {
      showGasAlert(gasRaw);
    }
  }
}

void checkFocus(bool present, unsigned long now) {
  if (!present) {
    if (wasPresent) {
      wasPresent = false;
      absentStartMs = now;
    } else if (!leaveCounted && (now - absentStartMs >= LEAVE_MS)) {
      session.leaves++;
      leaveCounted = true;
      if (mqtt.connected()) {
        char buf[96];
        snprintf(buf, sizeof(buf), "{\"event\":\"leave_desk\",\"count\":%d}", session.leaves);
        mqtt.publish(TOPIC_EVENT, buf);
      }
    }
  } else {
    wasPresent = true;
    leaveCounted = false;
  }

  if (noiseRaw > NOISE_RAW_LIMIT) {
    if (!wasNoisy) {
      wasNoisy = true;
      noisyStartMs = now;
    } else if (!noiseCounted && (now - noisyStartMs >= NOISE_MS)) {
      session.noiseAlerts++;
      noiseCounted = true;
      if (mqtt.connected()) {
        char buf[120];
        snprintf(buf, sizeof(buf),
                 "{\"event\":\"noise_alert\",\"count\":%d,\"level\":%d}",
                 session.noiseAlerts, noiseRaw);
        mqtt.publish(TOPIC_EVENT, buf);
      }
    }
  } else {
    wasNoisy = false;
    noiseCounted = false;
  }
}

void pollSensors(unsigned long now) {
  distCm = readDistanceCm();
  bool present = (distCm < DIST_PRESENT_CM);
  ldrRaw = analogRead(PIN_LDR);
  noiseRaw = analogRead(PIN_SOUND);
  gasRaw = readGasRaw();

  // DHT22 requires >= 2s between reads (7 * 300ms = 2.1s)
  static int dhtTick = 7;
  if (++dhtTick >= 7) {
    dhtTick = 0;
    updateDht();
  }

  checkFireAlarm(now);

  bool inSession = (sysState == STATE_RUNNING || sysState == STATE_PAUSED);
  lampPwm = updateLamp(inSession);

  if (sysState == STATE_IDLE && present) {
    sysState = STATE_WELCOME;
    if (!msgActive) showWelcome();
  }

  if (sysState == STATE_RUNNING && !session.isBreak) {
    checkFocus(present, now);
  }

  if (!msgActive && subView != VIEW_MAIN && inSession) {
    if (now - subViewStartMs >= SUBVIEW_TIMEOUT_MS) {
      subView = VIEW_MAIN;
      showRunning();
    } else if (subView == VIEW_NOISE) {
      showNoise(noiseRaw);
    } else {
      showEnv();
    }
  }

  // Publish telemetry every 3s (10 * 300ms) and push Firebase snapshot every 15s
  static int telemetryTick = 0;
  if (++telemetryTick >= 10) {
    telemetryTick = 0;
    char buf[340];
    formatTelemetry(buf, sizeof(buf));
    if (mqtt.connected()) mqtt.publish(TOPIC_TELEMETRY, buf);

    if (now - lastCloudTick >= CLOUD_LOG_MS) {
      lastCloudTick = now;
      String body(buf);
      sendFirebase("PUT", "/smart_study_station/latest_telemetry", body);
      sendFirebase("POST", "/smart_study_station/sensor_logs", body);
    }
  }
}

void updateOverlay() {
  if (!msgActive) return;

  unsigned long now = millis();
  if (now - msgStartMs >= msgDurationMs) {
    msgActive = false;
    restoreScreen();
    return;
  }

  if (msgScroll && (now - lastScrollMs >= LCD_SCROLL_MS)) {
    lastScrollMs = now;
    String padded = msgText + "    ";
    int len = padded.length();
    if (len > 16) {
      String win = (padded + padded).substring(msgScrollPos, msgScrollPos + 16);
      lcdShow(msgLine1.c_str(), win.c_str());
      msgScrollPos = (msgScrollPos + 1) % len;
    }
  }
}

void tickTimer() {
  session.cycleSec++;

  if (!session.isBreak) {
    session.totalSec++;
    if (session.totalSec >= (unsigned long)session.totalMin * 60UL) {
      finishSession(false);
      return;
    }
  }

  unsigned long phaseSec = (unsigned long)(session.isBreak ? session.breakMin : session.studyMin) * 60UL;
  if (session.cycleSec >= phaseSec) {
    session.isBreak = !session.isBreak;
    session.cycleSec = 0;
    if (!isFireAlarm) beep(1, 400);
    publishNotify(session.isBreak
        ? "Het chu ky hoc! Hay nghi ngoi thu gian."
        : "Het gio nghi! Quay lai ban hoc tiep nhe.");
  }

  if (!msgActive && subView == VIEW_MAIN) showRunning();
}

void setup() {
  Serial.begin(115200);

  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  pinMode(PIN_LDR, INPUT);
  pinMode(PIN_DIMMER, INPUT);
  pinMode(PIN_SOUND, INPUT);
  pinMode(PIN_GAS, INPUT);
  pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  analogWrite(PIN_LED, 0);

  dht.begin();
  Wire.begin(PIN_SDA, PIN_SCL);
  lcd.init();
  lcdSleep();

  initNet();
  Serial.println("Ready");
}

void loop() {
  syncNet();

  char key = keypad.getKey();
  if (key) {
    if (msgActive) {
      msgActive = false;
      restoreScreen();
    } else if (sysState == STATE_RUNNING || sysState == STATE_PAUSED) {
      handleSessionKey(key);
    } else {
      handleSetupKey(key);
    }
    return;
  }

  unsigned long now = millis();
  if (now - lastSensorTick >= SENSOR_MS) {
    lastSensorTick = now;
    pollSensors(now);
  }

  updateOverlay();

  now = millis();
  if (sysState == STATE_RUNNING && now - lastSecondTick >= 1000) {
    lastSecondTick = now;
    tickTimer();
  }
}
