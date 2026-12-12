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

// =========================================================================
// 1. CẤU HÌNH MẠNG, MQTT, CLOUD (PLACEHOLDER) & CHÂN PHẦN CỨNG
// =========================================================================
// true: mô phỏng trên Wokwi (Wi-Fi "Wokwi-GUEST", độ ồn bằng biến trở)
// false: mạch ESP32 thật (dùng Wi-Fi thật bên dưới & cảm biến KY-037)
#define SIMULATE_WOKWI true

// --- Cấu hình Wi-Fi (Auto-Reconnect) ---
#define WIFI_SSID_WOKWI "Wokwi-GUEST"
#define WIFI_PASS_WOKWI ""
#define WIFI_SSID_REAL "YOUR_WIFI_SSID"     // <-- Thay tên Wi-Fi khi chạy mạch thật
#define WIFI_PASS_REAL "YOUR_WIFI_PASSWORD" // <-- Thay mật khẩu Wi-Fi khi chạy mạch thật

// --- Cấu hình EMQX Cloud (MQTT TLS Port 8883) ---
#define MQTT_BROKER_HOST "y1f77411.ala.asia-southeast1.emqxsl.com"
#define MQTT_BROKER_PORT 8883
#define MQTT_USERNAME "ESP"
#define MQTT_PASSWORD "ESP1234" // <-- Thay mật khẩu MQTT user ESP của bạn

// --- Cấu hình Firebase Realtime Database (theo 4.4 ESP32 Cloud.pdf) ---
// Chỉ điền host KHÔNG kèm "https://" và KHÔNG có dấu "/" ở cuối
// Ví dụ: "smart-study-desk-default-rtdb.firebaseio.com"
#define FIREBASE_HOST "pomodoro-609d4-default-rtdb.asia-southeast1.firebasedatabase.app" // <-- Thay Firebase Host của bạn
#define FIREBASE_AUTH "E7bfgkFSgxL9QryTKIjiBoxia1fPNtyRoOPlyFpQ"                                 // <-- Thay Database Secret Key của bạn

// --- MQTT Topics (khớp 100% với Node-RED flows.json) ---
#define TOPIC_TELEMETRY "study_desk/telemetry"
#define TOPIC_EVENT "study_desk/event"
#define TOPIC_NOTIFY "study_desk/notify"
#define TOPIC_ALARM "study_desk/alarm"
#define TOPIC_EMAIL "study_desk/email"
#define TOPIC_COMMAND "study_desk/command"

// --- Sơ đồ chân phần cứng ---
#define PIN_I2C_SDA 21
#define PIN_I2C_SCL 22
#define PIN_TRIG 5
#define PIN_ECHO 35
#define PIN_LDR 34
#define PIN_POT_DIMMER 32
#define PIN_SOUND 36    // Chân VP trên ESP32 DevKit V1
#define PIN_GAS_FIRE 39 // Chân VN trên ESP32 DevKit V1 (MQ-2 / Báo cháy)
#define PIN_DHT 23      // Cảm biến DHT22
#define PIN_LED 2
#define PIN_BUZZER 4

#define DHT_TYPE DHT22

// --- Ngưỡng cảm biến & Thời gian ---
#define DIST_PRESENT_CM 50        // < 50cm: có người ngồi tại bàn
#define LDR_DARK_THRESHOLD 2000   // > 2000: trời tối (module LDR chuẩn / Wokwi)
#define NOISE_THRESHOLD 2500      // > 2500: môi trường ồn ào
#define FIRE_ALARM_THRESHOLD 3200 // >= 3200: kích hoạt báo cháy (lọc mức cao cho MQ-2 Wokwi)
#define FIRE_CLEAR_THRESHOLD 2600 // < 2600: tắt báo cháy (hysteresis tránh nhấp nháy)
#define MAX_BREAK_MINUTES 10      // Giới hạn thời gian nghỉ tối đa (phút)

#define SENSOR_INTERVAL_MS 300  // Chu kỳ quét cảm biến
#define LEAVE_DEBOUNCE_MS 3000  // Rời bàn liên tục 3s mới tính 1 lần
#define NOISE_DEBOUNCE_MS 5000  // Ồn liên tục 5s mới tính 1 lần vi phạm
#define FIRE_DEBOUNCE_MS 1500   // Khí gas vượt ngưỡng liên tục 1.5s mới báo cháy
#define SUBVIEW_TIMEOUT_MS 4000 // Tự thoát màn hình phụ (phím C / D) sau 4s
#define WIFI_RETRY_INTERVAL_MS 10000
#define MQTT_RETRY_INTERVAL_MS 5000
#define CLOUD_LOG_INTERVAL_MS 15000 // Gửi log cảm biến lên Firebase mỗi 15 giây
#define LCD_SCROLL_INTERVAL_MS 400  // Tốc độ cuộn chữ tin nhắn dài trên LCD 16x2

enum SystemState
{
  STATE_IDLE,
  STATE_WELCOME,
  STATE_INPUT_TOTAL,
  STATE_INPUT_STUDY,
  STATE_INPUT_BREAK,
  STATE_RUNNING,
  STATE_PAUSED
};

enum SubViewMode
{
  VIEW_MAIN,
  VIEW_NOISE,
  VIEW_ENV
};

enum LampMode
{
  LAMP_AUTO,     // Tự động theo cảm biến LDR + biến trở Dimmer khi đang học
  LAMP_FORCE_ON, // Bật cưỡng bức từ Web
  LAMP_FORCE_OFF // Tắt cưỡng bức từ Web
};

struct StudySession
{
  int totalStudyMin = 0;
  int cycleStudyMin = 0;
  int cycleBreakMin = 0;

  bool isBreakPhase = false;
  unsigned long cycleElapsedSec = 0;
  unsigned long totalStudyElapsedSec = 0;

  int leaveDeskCount = 0;
  int noiseViolationCount = 0;

  void resetCounters()
  {
    isBreakPhase = false;
    cycleElapsedSec = 0;
    totalStudyElapsedSec = 0;
    leaveDeskCount = 0;
    noiseViolationCount = 0;
  }
};

// Khai báo trước hàm xử lý lệnh từ xa để MQTT callback gọi được
void handleRemoteCommand(const char *jsonPayload);

// =========================================================================
// 2. MODULE CLOUD (FIREBASE REALTIME DATABASE - THEO 4.4 ESP32 CLOUD.PDF)
// =========================================================================
namespace CloudSync
{
  bool isConfigured()
  {
    String host = FIREBASE_HOST;
    String auth = FIREBASE_AUTH;
    return host.length() > 0 &&
           host.indexOf("YOUR_FIREBASE") == -1 &&
           auth.length() > 0 &&
           auth.indexOf("YOUR_FIREBASE") == -1;
  }

  String buildUrl(const char *path)
  {
    String host = FIREBASE_HOST;
    host.trim();
    if (host.startsWith("https://"))
      host.remove(0, 8);
    else if (host.startsWith("http://"))
      host.remove(0, 7);
    while (host.endsWith("/"))
      host.remove(host.length() - 1);

    String url = "https://";
    url += host;
    url += path;
    url += ".json?auth=";
    url += FIREBASE_AUTH;
    return url;
  }

  bool sendJson(const char *method, const char *path, const String &jsonBody)
  {
    if (WiFi.status() != WL_CONNECTED)
      return false;

    if (!isConfigured())
    {
      Serial.printf("[FIREBASE_PLACEHOLDER] %s %s -> %s\n", method, path, jsonBody.c_str());
      return false;
    }

    WiFiClientSecure cloudClient;
    cloudClient.setInsecure();

    HTTPClient http;
    http.setTimeout(2500);
    String url = buildUrl(path);
    if (!http.begin(cloudClient, url))
    {
      Serial.println("[FIREBASE] Khong the khoi tao ket noi HTTPS.");
      return false;
    }

    http.addHeader("Content-Type", "application/json");
    int httpCode = (strcmp(method, "PUT") == 0) ? http.PUT(jsonBody) : http.POST(jsonBody);
    http.end();

    if (httpCode >= 200 && httpCode < 300)
    {
      Serial.printf("[FIREBASE] %s %s thanh cong (HTTP %d)\n", method, path, httpCode);
      return true;
    }
    Serial.printf("[FIREBASE] Loi %s %s (HTTP %d)\n", method, path, httpCode);
    return false;
  }

  void pushTelemetrySnapshot(const String &telemetryJson)
  {
    // Cập nhật bản ghi mới nhất + lưu log lịch sử cảm biến lên Firebase Cloud
    sendJson("PUT", "/smart_study_station/latest_telemetry", telemetryJson);
    sendJson("POST", "/smart_study_station/sensor_logs", telemetryJson);
  }

  void pushSessionComplete(const StudySession &s)
  {
    const char *rating = "Tot";
    if (s.leaveDeskCount >= 3 || s.noiseViolationCount >= 3)
      rating = "Mat tap trung";
    else if (s.leaveDeskCount >= 1 || s.noiseViolationCount >= 1)
      rating = "Kha";

    char buf[220];
    snprintf(buf, sizeof(buf),
             "{\"event\":\"session_complete\",\"study_min\":%d,\"leaves\":%d,\"noise_alerts\":%d,\"rating\":\"%s\",\"uptime_sec\":%lu}",
             s.totalStudyMin, s.leaveDeskCount, s.noiseViolationCount, rating, millis() / 1000UL);
    sendJson("POST", "/smart_study_station/study_history", String(buf));
  }
}

// =========================================================================
// 3. MODULE WI-FI AUTO-RECONNECT & MQTT TLS (EMQX CLOUD PORT 8883)
// =========================================================================
namespace WebComm
{
  WiFiClientSecure mqttSecureClient;
  PubSubClient mqttClient(mqttSecureClient);

  unsigned long lastWifiAttemptMs = 0;
  unsigned long lastMqttAttemptMs = 0;

  bool isMqttConfigured()
  {
    String pass = MQTT_PASSWORD;
    return pass.length() > 0 && pass.indexOf("YOUR_EMQX") == -1;
  }

  const char *lampModeToStr(LampMode mode)
  {
    switch (mode)
    {
    case LAMP_FORCE_ON:
      return "on";
    case LAMP_FORCE_OFF:
      return "off";
    default:
      return "auto";
    }
  }

  void mqttCallback(char *topic, byte *payload, unsigned int length)
  {
    static char msgBuf[512];
    unsigned int copyLen = (length < sizeof(msgBuf) - 1) ? length : (sizeof(msgBuf) - 1);
    memcpy(msgBuf, payload, copyLen);
    msgBuf[copyLen] = '\0';

    Serial.printf("[MQTT_RX] Topic: %s | Payload: %s\n", topic, msgBuf);
    if (strcmp(topic, TOPIC_COMMAND) == 0)
    {
      handleRemoteCommand(msgBuf);
    }
  }

  void connectWiFiInitial()
  {
    const char *ssid = SIMULATE_WOKWI ? WIFI_SSID_WOKWI : WIFI_SSID_REAL;
    const char *pass = SIMULATE_WOKWI ? WIFI_PASS_WOKWI : WIFI_PASS_REAL;

    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.persistent(false);

    if (!SIMULATE_WOKWI && String(ssid).indexOf("YOUR_WIFI") != -1)
    {
      Serial.println("[WIFI] Chua cau hinh WIFI_SSID_REAL -> chay che do offline local.");
      return;
    }

    Serial.printf("[WIFI] Dang ket noi toi %s", ssid);
    WiFi.begin(ssid, pass);

    unsigned long startMs = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - startMs < 8000)
    {
      delay(250);
      Serial.print(".");
    }
    Serial.println();

    if (WiFi.status() == WL_CONNECTED)
    {
      Serial.printf("[WIFI] Da ket noi! IP: %s\n", WiFi.localIP().toString().c_str());
    }
    else
    {
      Serial.println("[WIFI] Tam thoi chua ket noi duoc -> se tu dong thu lai ngam.");
    }
  }

  void init()
  {
    connectWiFiInitial();
    mqttSecureClient.setInsecure(); // TLS nhanh cho EMQX Cloud port 8883
    mqttClient.setServer(MQTT_BROKER_HOST, MQTT_BROKER_PORT);
    mqttClient.setBufferSize(1024);
    mqttClient.setCallback(mqttCallback);
  }

  void maintainConnection()
  {
    unsigned long now = millis();

    // 1. Tự động kết nối lại Wi-Fi (non-blocking)
    if (WiFi.status() != WL_CONNECTED)
    {
      if (now - lastWifiAttemptMs >= WIFI_RETRY_INTERVAL_MS)
      {
        lastWifiAttemptMs = now;
        const char *ssid = SIMULATE_WOKWI ? WIFI_SSID_WOKWI : WIFI_SSID_REAL;
        const char *pass = SIMULATE_WOKWI ? WIFI_PASS_WOKWI : WIFI_PASS_REAL;
        if (SIMULATE_WOKWI || String(ssid).indexOf("YOUR_WIFI") == -1)
        {
          Serial.println("[WIFI] Thu ket noi lai Wi-Fi...");
          WiFi.disconnect();
          WiFi.begin(ssid, pass);
        }
      }
      return;
    }

    // 2. Tự động kết nối lại EMQX Cloud MQTT TLS (non-blocking)
    if (!mqttClient.connected())
    {
      if (!isMqttConfigured())
      {
        if (now - lastMqttAttemptMs >= 15000)
        {
          lastMqttAttemptMs = now;
          Serial.println("[MQTT_PLACEHOLDER] Hay dien MQTT_PASSWORD o dau file main.cpp de ket noi EMQX Cloud.");
        }
        return;
      }

      if (now - lastMqttAttemptMs >= MQTT_RETRY_INTERVAL_MS)
      {
        lastMqttAttemptMs = now;
        String clientId = "SmartStudyESP32-" + String((uint32_t)ESP.getEfuseMac(), HEX);
        Serial.printf("[MQTT] Dang ket noi EMQX TLS (%s)...", clientId.c_str());
        if (mqttClient.connect(clientId.c_str(), MQTT_USERNAME, MQTT_PASSWORD))
        {
          Serial.println(" THANH CONG!");
          mqttClient.subscribe(TOPIC_COMMAND, 1);
          Serial.printf("[MQTT] Da subscribe topic dieu khien: %s\n", TOPIC_COMMAND);
        }
        else
        {
          Serial.printf(" THAT BAI (rc=%d), thu lai sau 5s.\n", mqttClient.state());
        }
      }
    }
    else
    {
      mqttClient.loop();
    }
  }

  bool publishJson(const char *topic, const char *payload)
  {
    Serial.printf("[MQTT_TX] %s -> %s\n", topic, payload);
    if (mqttClient.connected())
    {
      return mqttClient.publish(topic, payload);
    }
    return false;
  }

  String buildTelemetryJson(SystemState state, float distCm, int ldrVal, int noiseVal,
                            int gasVal, float tempC, float humPct, int lampPwm,
                            LampMode lampMode, const StudySession &s)
  {
    unsigned long targetMin = s.isBreakPhase ? s.cycleBreakMin : s.cycleStudyMin;
    char buf[340];
    snprintf(
        buf, sizeof(buf),
        "{\"state\":%d,\"is_break\":%s,\"cycle_sec\":%lu,\"target_min\":%lu,"
        "\"dist\":%.1f,\"ldr\":%d,\"noise\":%d,\"gas\":%d,\"temp\":%.1f,\"hum\":%.1f,"
        "\"lamp\":%d,\"lamp_mode\":\"%s\",\"leaves\":%d,\"noise_alerts\":%d}",
        (int)state, s.isBreakPhase ? "true" : "false", s.cycleElapsedSec, targetMin,
        distCm, ldrVal, noiseVal, gasVal, tempC, humPct,
        lampPwm, lampModeToStr(lampMode), s.leaveDeskCount, s.noiseViolationCount);
    return String(buf);
  }

  void sendTelemetry(const String &telemetryJson)
  {
    publishJson(TOPIC_TELEMETRY, telemetryJson.c_str());
  }

  void logLeaveDesk(int count)
  {
    char buf[96];
    snprintf(buf, sizeof(buf), "{\"event\":\"leave_desk\",\"count\":%d}", count);
    publishJson(TOPIC_EVENT, buf);
  }

  void logNoiseAlert(int count, int noiseVal)
  {
    char buf[120];
    snprintf(buf, sizeof(buf), "{\"event\":\"noise_alert\",\"count\":%d,\"level\":%d}", count, noiseVal);
    publishJson(TOPIC_EVENT, buf);
  }

  void sendFireAlarm(int gasVal, float tempC)
  {
    char buf[180];
    snprintf(
        buf, sizeof(buf),
        "{\"event\":\"fire_detected\",\"gas\":%d,\"temp\":%.1f,\"msg\":\"KHAN CAP! Phat hien khoi/chay tai ban hoc!\"}",
        gasVal, tempC);
    publishJson(TOPIC_ALARM, buf);
  }

  void sendPushNotification(const char *message)
  {
    char buf[220];
    snprintf(buf, sizeof(buf), "{\"notify\":\"%s\"}", message);
    publishJson(TOPIC_NOTIFY, buf);
  }

  void sendSessionSummaryEmail(const StudySession &s, bool earlyExit, int actualStudyMin)
  {
    char buf[200];
    snprintf(
        buf, sizeof(buf),
        "{\"event\":\"session_complete\",\"early_exit\":%s,\"study_min\":%d,\"leaves\":%d,\"noise_alerts\":%d}",
        earlyExit ? "true" : "false", actualStudyMin, s.leaveDeskCount, s.noiseViolationCount);
    publishJson(TOPIC_EMAIL, buf);
  }
}

// =========================================================================
// 4. MODULE PHẦN CỨNG (CẢM BIẾN, ĐÈN PWM, CÒI)
// =========================================================================
namespace Hardware
{
  DHT dht(PIN_DHT, DHT_TYPE);

  void init()
  {
    pinMode(PIN_TRIG, OUTPUT);
    pinMode(PIN_ECHO, INPUT);
    pinMode(PIN_LDR, INPUT);
    pinMode(PIN_POT_DIMMER, INPUT);
    pinMode(PIN_SOUND, INPUT);
    pinMode(PIN_GAS_FIRE, INPUT);
    pinMode(PIN_LED, OUTPUT);
    pinMode(PIN_BUZZER, OUTPUT);
    analogWrite(PIN_LED, 0);
    dht.begin();
  }

  void beep(int count, int durationMs, int pauseMs = 150)
  {
    for (int i = 0; i < count; i++)
    {
      tone(PIN_BUZZER, 2000);
      delay(durationMs);
      noTone(PIN_BUZZER);
      if (i < count - 1)
        delay(pauseMs);
    }
  }

  void setAlarmSiren(bool active)
  {
    if (active)
      tone(PIN_BUZZER, 3000);
    else
      noTone(PIN_BUZZER);
  }

  float readDistanceCm()
  {
    digitalWrite(PIN_TRIG, LOW);
    delayMicroseconds(2);
    digitalWrite(PIN_TRIG, HIGH);
    delayMicroseconds(10);
    digitalWrite(PIN_TRIG, LOW);

    long duration = pulseIn(PIN_ECHO, HIGH, 30000);
    return (duration == 0) ? 999.0f : (duration * 0.034f / 2.0f);
  }

  int readLightRaw()
  {
    return analogRead(PIN_LDR);
  }

  int readGasRaw()
  {
    // Đọc trung bình 8 mẫu để lọc nhiễu gai ADC trên GPIO 39
    long sum = 0;
    for (int i = 0; i < 8; i++)
    {
      sum += analogRead(PIN_GAS_FIRE);
    }
    return (int)(sum / 8);
  }

  bool readDHT(float &tempOut, float &humOut)
  {
    float t = dht.readTemperature();
    float h = dht.readHumidity();
    if (isnan(t) || isnan(h))
      return false;
    tempOut = t;
    humOut = h;
    return true;
  }

  int readNoiseRaw()
  {
#if SIMULATE_WOKWI
    return analogRead(PIN_SOUND);
#else
    unsigned long startMs = millis();
    int signalMax = 0, signalMin = 4095;
    while (millis() - startMs < 50)
    {
      int sample = analogRead(PIN_SOUND);
      if (sample > signalMax)
        signalMax = sample;
      if (sample < signalMin)
        signalMin = sample;
    }
    return signalMax - signalMin;
#endif
  }

  int noiseToPercent(int rawVal)
  {
    return constrain(map(rawVal, 0, 4095, 0, 100), 0, 100);
  }

  int updateSmartLamp(bool inSession, LampMode mode)
  {
    if (mode == LAMP_FORCE_OFF)
    {
      analogWrite(PIN_LED, 0);
      return 0;
    }

    if (mode == LAMP_FORCE_ON)
    {
      int pwmVal = map(analogRead(PIN_POT_DIMMER), 0, 4095, 0, 255);
      // Nếu núm vặn đang ở mức quá thấp khi bật từ xa -> bật mức sáng mặc định 200
      if (pwmVal < 25)
        pwmVal = 200;
      analogWrite(PIN_LED, pwmVal);
      return pwmVal;
    }

    // LAMP_AUTO: tự động theo phiên học & cảm biến quang trở LDR
    if (!inSession)
    {
      analogWrite(PIN_LED, 0);
      return 0;
    }
    if (readLightRaw() > LDR_DARK_THRESHOLD)
    {
      int pwmVal = map(analogRead(PIN_POT_DIMMER), 0, 4095, 0, 255);
      analogWrite(PIN_LED, pwmVal);
      return pwmVal;
    }
    analogWrite(PIN_LED, 0);
    return 0;
  }

  void turnOffLamp()
  {
    analogWrite(PIN_LED, 0);
  }
}

// =========================================================================
// 5. MODULE HIỂN THỊ LCD 16x2
// =========================================================================
namespace Display
{
  LiquidCrystal_I2C lcd(0x27, 16, 2);

  void init()
  {
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
    lcd.init();
    lcd.noBacklight();
    lcd.clear();
  }

  void wake()
  {
    lcd.backlight();
    lcd.clear();
  }

  void sleep()
  {
    lcd.clear();
    lcd.noBacklight();
  }

  void showWelcome()
  {
    lcd.backlight();
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("CHAO MUNG DA DEN");
    lcd.setCursor(0, 1);
    lcd.print("BAM # DE BAT DAU");
  }

  void showInputIntro()
  {
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("NHAP TONG T.GIAN");
    lcd.setCursor(0, 1);
    lcd.print("CHU KY HOC&NGHI ");
  }

  void showInput(const char *title, const String &value)
  {
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print(title);
    lcd.setCursor(0, 1);
    lcd.print("> ");
    lcd.print(value);
    lcd.print(" phut");
  }

  void showBreakLimitError()
  {
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("BAO LOI NHAP:   ");
    lcd.setCursor(0, 1);
    lcd.print("NGHI TOI DA 10P ");
  }

  void showRunning(SystemState state, const StudySession &s)
  {
    lcd.setCursor(0, 0);
    if (state == STATE_PAUSED)
      lcd.print("CHU KY: TAM DUNG");
    else if (s.isBreakPhase)
      lcd.print("CHU KY: NGHI    ");
    else
      lcd.print("CHU KY: DANG HOC");

    unsigned long targetMin = s.isBreakPhase ? s.cycleBreakMin : s.cycleStudyMin;
    unsigned long curMin = s.cycleElapsedSec / 60;
    unsigned long curSec = s.cycleElapsedSec % 60;

    char line2[17];
    snprintf(line2, sizeof(line2), "  %02lu:%02lu/%02lu:00   ", curMin, curSec, targetMin);
    lcd.setCursor(0, 1);
    lcd.print(line2);
  }

  void showNoiseMonitor(int rawVal, int percent, bool isNoisy)
  {
    char line1[17], line2[17];
    snprintf(line1, sizeof(line1), "DO ON:%3d%% %-5s", percent, isNoisy ? "(ON!)" : "(OK)");
    snprintf(line2, sizeof(line2), "ADC:%4d | C:TAT", rawVal);
    lcd.setCursor(0, 0);
    lcd.print(line1);
    lcd.setCursor(0, 1);
    lcd.print(line2);
  }

  void showEnvMonitor(float tempC, float humPct)
  {
    char line1[17], line2[17];
    snprintf(line1, sizeof(line1), "NHIET DO:%5.1f C", tempC);
    snprintf(line2, sizeof(line2), "DO AM:%5.1f%% |D ", humPct);
    lcd.setCursor(0, 0);
    lcd.print(line1);
    lcd.setCursor(0, 1);
    lcd.print(line2);
  }

  void showRemoteMessage(const String &line1, const String &line2)
  {
    lcd.backlight();
    char row1[17], row2[17];
    snprintf(row1, sizeof(row1), "%-16.16s", line1.c_str());
    snprintf(row2, sizeof(row2), "%-16.16s", line2.c_str());
    lcd.setCursor(0, 0);
    lcd.print(row1);
    lcd.setCursor(0, 1);
    lcd.print(row2);
  }

  void showFireAlarm(int gasVal)
  {
    lcd.backlight();
    char line2[17];
    snprintf(line2, sizeof(line2), "CHAY! GAS:%4d  ", gasVal);
    lcd.setCursor(0, 0);
    lcd.print("!!! CANH BAO !!!");
    lcd.setCursor(0, 1);
    lcd.print(line2);
  }

  void showFinished(bool earlyExit)
  {
    lcd.clear();
    if (earlyExit)
    {
      lcd.setCursor(0, 0);
      lcd.print("KET THUC SOM!   ");
      lcd.setCursor(0, 1);
      lcd.print("HEN GAP LAI BAN ");
    }
    else
    {
      lcd.setCursor(0, 0);
      lcd.print("DA HOAN TAT HOC!");
      lcd.setCursor(0, 1);
      lcd.print("CHUC MUNG BAN!  ");
    }
  }
}

// =========================================================================
// 6. KHỞI TẠO KEYPAD & BIẾN ĐIỀU PHỐI CHÍNH (SINGLE SOURCE OF TRUTH)
// =========================================================================
const byte ROWS = 4, COLS = 4;
char keys[ROWS][COLS] = {
    {'1', '2', '3', 'A'},
    {'4', '5', '6', 'B'},
    {'7', '8', '9', 'C'},
    {'*', '0', '#', 'D'}};
byte rowPins[ROWS] = {13, 18, 14, 27};
byte colPins[COLS] = {26, 25, 33, 19};
Keypad keypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);

SystemState currentState = STATE_IDLE;
SubViewMode currentSubView = VIEW_MAIN;
LampMode currentLampMode = LAMP_AUTO;
StudySession session;
String inputBuffer = "";

unsigned long lastSecondTick = 0;
unsigned long lastSensorTick = 0;
unsigned long lastCloudLogTick = 0;
unsigned long subViewStartMs = 0;

// Giá trị cảm biến hiện tại
float currentDistCm = 999.0f;
int currentLdrRaw = 0;
int currentNoiseRaw = 0;
int currentGasRaw = 0;
float currentTempC = 0.0f;
float currentHumPct = 0.0f;
int currentLampPwm = 0;

// Cờ cảnh báo cháy
bool isFireAlarm = false;
bool sirenToggle = false;
bool gasHighPending = false;
unsigned long gasHighStartMs = 0;

// Cờ theo dõi rời bàn & tiếng ồn
bool wasPresent = true, leaveCounted = false;
unsigned long absentStartMs = 0;

bool wasNoisy = false, noiseCounted = false;
unsigned long noisyStartMs = 0;

// Trạng thái tin nhắn từ xa của phụ huynh hiển thị đè trên LCD 16x2
bool isShowingLcdMessage = false;
String lcdMsgLine1 = "";
String lcdMsgLine2 = "";
String lcdMsgFullText = "";
bool lcdMsgScroll = false;
int lcdMsgScrollPos = 0;
unsigned long lcdMsgUntilMs = 0;
unsigned long lastLcdScrollMs = 0;

// =========================================================================
// 7. LOGIC NGHIỆP VỤ, ĐIỀU KHIỂN TỪ XA & XỬ LÝ PHÍM
// =========================================================================
void publishTelemetryNow()
{
  String json = WebComm::buildTelemetryJson(
      currentState, currentDistCm, currentLdrRaw, currentNoiseRaw,
      currentGasRaw, currentTempC, currentHumPct, currentLampPwm,
      currentLampMode, session);
  WebComm::sendTelemetry(json);
}

void restoreCurrentScreen()
{
  switch (currentState)
  {
  case STATE_IDLE:
    Display::sleep();
    break;
  case STATE_WELCOME:
    Display::showWelcome();
    break;
  case STATE_INPUT_TOTAL:
    Display::showInput("1.TONG TG HOC:", inputBuffer);
    break;
  case STATE_INPUT_STUDY:
    Display::showInput("2.CHU KY HOC:", inputBuffer);
    break;
  case STATE_INPUT_BREAK:
    Display::showInput("3.THOI GIAN NGHI", inputBuffer);
    break;
  case STATE_RUNNING:
  case STATE_PAUSED:
    Display::showRunning(currentState, session);
    break;
  }
}

void finishSession(bool earlyExit)
{
  isShowingLcdMessage = false;
  currentSubView = VIEW_MAIN;
  if (currentLampMode == LAMP_AUTO)
  {
    Hardware::turnOffLamp();
    currentLampPwm = 0;
  }
  Display::showFinished(earlyExit);

  if (earlyExit)
  {
    Hardware::beep(1, 400);
    int actualMin = (session.totalStudyElapsedSec > 0) ? (int)((session.totalStudyElapsedSec + 59) / 60) : 0;
    WebComm::sendSessionSummaryEmail(session, true, actualMin);
  }
  else
  {
    Hardware::beep(3, 600, 250);
    WebComm::sendSessionSummaryEmail(session, false, session.totalStudyMin);
  }

  delay(3000);
  Display::sleep();
  currentState = STATE_IDLE;
  publishTelemetryNow();
}

void startSession()
{
  isShowingLcdMessage = false;
  Hardware::beep(1, 300);
  session.resetCounters();
  wasPresent = true;
  leaveCounted = false;
  wasNoisy = false;
  noiseCounted = false;
  currentSubView = VIEW_MAIN;

  lastSecondTick = millis();
  currentState = STATE_RUNNING;
  Display::wake();
  Display::showRunning(currentState, session);
  currentLampPwm = Hardware::updateSmartLamp(true, currentLampMode);
  publishTelemetryNow();
}

void handleSetupKeys(char key)
{
  if (currentState == STATE_WELCOME)
  {
    if (key == '#')
    {
      Display::showInputIntro();
      delay(1600);
      inputBuffer = "";
      currentState = STATE_INPUT_TOTAL;
      Display::showInput("1.TONG TG HOC:", inputBuffer);
    }
    return;
  }

  if (key >= '0' && key <= '9')
  {
    int maxLen = (currentState == STATE_INPUT_BREAK) ? 2 : 3;
    if ((int)inputBuffer.length() < maxLen)
    {
      inputBuffer += key;
      const char *title = (currentState == STATE_INPUT_TOTAL) ? "1.TONG TG HOC:" : (currentState == STATE_INPUT_STUDY) ? "2.CHU KY HOC:"
                                                                                                                       : "3.THOI GIAN NGHI";
      Display::showInput(title, inputBuffer);
    }
    return;
  }

  if (key == '*')
  {
    if (inputBuffer.length() > 0)
    {
      inputBuffer.remove(inputBuffer.length() - 1);
      const char *title = (currentState == STATE_INPUT_TOTAL) ? "1.TONG TG HOC:" : (currentState == STATE_INPUT_STUDY) ? "2.CHU KY HOC:"
                                                                                                                       : "3.THOI GIAN NGHI";
      Display::showInput(title, inputBuffer);
    }
    else if (currentState == STATE_INPUT_TOTAL)
    {
      currentState = STATE_WELCOME;
      Display::showWelcome();
    }
    else if (currentState == STATE_INPUT_STUDY)
    {
      inputBuffer = String(session.totalStudyMin);
      currentState = STATE_INPUT_TOTAL;
      Display::showInput("1.TONG TG HOC:", inputBuffer);
    }
    else if (currentState == STATE_INPUT_BREAK)
    {
      inputBuffer = String(session.cycleStudyMin);
      currentState = STATE_INPUT_STUDY;
      Display::showInput("2.CHU KY HOC:", inputBuffer);
    }
    return;
  }

  if (key == '#' && inputBuffer.length() > 0)
  {
    int val = inputBuffer.toInt();
    if (val <= 0)
      return;

    if (currentState == STATE_INPUT_TOTAL)
    {
      session.totalStudyMin = val;
      inputBuffer = "";
      currentState = STATE_INPUT_STUDY;
      Display::showInput("2.CHU KY HOC:", inputBuffer);
    }
    else if (currentState == STATE_INPUT_STUDY)
    {
      session.cycleStudyMin = val;
      inputBuffer = "";
      currentState = STATE_INPUT_BREAK;
      Display::showInput("3.THOI GIAN NGHI", inputBuffer);
    }
    else if (currentState == STATE_INPUT_BREAK)
    {
      if (val > MAX_BREAK_MINUTES)
      {
        Display::showBreakLimitError();
        Hardware::beep(2, 150, 100);
        delay(2000);
        inputBuffer = "";
        Display::showInput("3.THOI GIAN NGHI", inputBuffer);
      }
      else
      {
        session.cycleBreakMin = val;
        startSession();
      }
    }
  }
}

void handleSessionKeys(char key)
{
  if (key == 'A')
  {
    currentSubView = VIEW_MAIN;
    if (currentState == STATE_RUNNING)
    {
      currentState = STATE_PAUSED;
    }
    else
    {
      lastSecondTick = millis();
      currentState = STATE_RUNNING;
    }
    Display::showRunning(currentState, session);
    publishTelemetryNow();
  }
  else if (key == 'B')
  {
    finishSession(true);
  }
  else if (key == 'C')
  {
    if (currentSubView == VIEW_NOISE)
    {
      currentSubView = VIEW_MAIN;
      Display::showRunning(currentState, session);
    }
    else
    {
      currentSubView = VIEW_NOISE;
      subViewStartMs = millis();
      currentNoiseRaw = Hardware::readNoiseRaw();
      Display::showNoiseMonitor(
          currentNoiseRaw,
          Hardware::noiseToPercent(currentNoiseRaw),
          currentNoiseRaw > NOISE_THRESHOLD);
    }
  }
  else if (key == 'D')
  {
    if (currentSubView == VIEW_ENV)
    {
      currentSubView = VIEW_MAIN;
      Display::showRunning(currentState, session);
    }
    else
    {
      currentSubView = VIEW_ENV;
      subViewStartMs = millis();
      Hardware::readDHT(currentTempC, currentHumPct);
      Display::showEnvMonitor(currentTempC, currentHumPct);
    }
  }
}

// =========================================================================
// 8. XỬ LÝ LỆNH ĐIỀU KHIỂN TỪ XA QUA MQTT (study_desk/command)
// =========================================================================
void handleRemoteCommand(const char *jsonPayload)
{
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, jsonPayload);
  if (err)
  {
    Serial.printf("[REMOTE_CMD] Loi parse JSON: %s\n", err.c_str());
    return;
  }

  const char *cmd = doc["cmd"] | "";

  // 1. Điều khiển đèn (cho phép bật/tắt/auto mọi lúc kể cả ngoài phiên học)
  if (strcmp(cmd, "set_lamp") == 0)
  {
    const char *state = doc["state"] | "auto";
    if (strcmp(state, "on") == 0)
      currentLampMode = LAMP_FORCE_ON;
    else if (strcmp(state, "off") == 0)
      currentLampMode = LAMP_FORCE_OFF;
    else
      currentLampMode = LAMP_AUTO;

    bool inSession = (currentState == STATE_RUNNING || currentState == STATE_PAUSED);
    currentLampPwm = Hardware::updateSmartLamp(inSession, currentLampMode);
    Serial.printf("[REMOTE_CMD] Den chuyen che do: %s (PWM=%d)\n", state, currentLampPwm);
    publishTelemetryNow();
    return;
  }

  // Báo cháy 24/7 có mức ưu tiên tuyệt đối -> khóa mọi lệnh phiên học & LCD
  if (isFireAlarm)
  {
    Serial.println("[REMOTE_CMD] Tu choi lenh vi dang co bao chay khan cap!");
    return;
  }

  // 2. Tạo phiên học Pomodoro từ xa
  if (strcmp(cmd, "start_session") == 0)
  {
    if (currentState == STATE_RUNNING || currentState == STATE_PAUSED)
    {
      // Chính sách an toàn: không ghi đè ngang phiên đang chạy
      Hardware::beep(2, 80, 80);
      WebComm::sendPushNotification("Dang co phien hoc chay! Hay bam Ket thuc som truoc khi tao phien moi.");
      return;
    }

    int totalMin = doc["total_min"] | 0;
    int studyMin = doc["study_min"] | 0;
    int breakMin = doc["break_min"] | 0;

    if (totalMin <= 0 || studyMin <= 0 || breakMin <= 0 || breakMin > MAX_BREAK_MINUTES)
    {
      Serial.println("[REMOTE_CMD] Thong so phien hoc khong hop le!");
      return;
    }

    inputBuffer = "";
    session.totalStudyMin = totalMin;
    session.cycleStudyMin = studyMin;
    session.cycleBreakMin = breakMin;
    Serial.printf("[REMOTE_CMD] Bat dau phien tu xa: %dp (%dp/%dp)\n", totalMin, studyMin, breakMin);
    startSession();
    return;
  }

  // 3. Tạm dừng / Tiếp tục từ xa (tương đương phím A)
  if (strcmp(cmd, "toggle_pause") == 0)
  {
    if (currentState == STATE_RUNNING || currentState == STATE_PAUSED)
    {
      handleSessionKeys('A');
    }
    return;
  }

  // 4. Kết thúc sớm từ xa (tương đương phím B)
  if (strcmp(cmd, "stop_session") == 0)
  {
    if (currentState == STATE_RUNNING || currentState == STATE_PAUSED)
    {
      finishSession(true);
    }
    return;
  }

  // 5. Phụ huynh gửi lời nhắn lên màn LCD 16x2 (hiển thị đè không làm gián đoạn đồng hồ)
  if (strcmp(cmd, "lcd_message") == 0)
  {
    lcdMsgLine1 = String(doc["line1"] | "TIN NHAN TU NHA:");
    lcdMsgLine2 = String(doc["line2"] | "");
    lcdMsgFullText = String(doc["text"] | lcdMsgLine2.c_str());
    lcdMsgScroll = doc["scroll"] | false;
    unsigned long durationSec = doc["duration_sec"] | 10;
    if (durationSec < 3)
      durationSec = 3;
    if (durationSec > 30)
      durationSec = 30;

    isShowingLcdMessage = true;
    lcdMsgScrollPos = 0;
    lcdMsgUntilMs = millis() + durationSec * 1000UL;
    lastLcdScrollMs = millis();

    Hardware::beep(2, 100, 80);
    Display::showRemoteMessage(lcdMsgLine1, lcdMsgLine2);
    Serial.printf("[REMOTE_CMD] Hien thi LCD (%lus): [%s] / [%s]\n",
                  durationSec, lcdMsgLine1.c_str(), lcdMsgLine2.c_str());
    return;
  }
}

void processSensors(unsigned long now)
{
  currentDistCm = Hardware::readDistanceCm();
  bool userPresent = (currentDistCm < DIST_PRESENT_CM);
  currentLdrRaw = Hardware::readLightRaw();
  currentNoiseRaw = Hardware::readNoiseRaw();
  currentGasRaw = Hardware::readGasRaw();

  // Đọc DHT22 định kỳ mỗi ~2.1 giây (7 * 300ms) đúng chuẩn DHT22
  static int dhtTick = 7;
  if (++dhtTick >= 7)
  {
    dhtTick = 0;
    Hardware::readDHT(currentTempC, currentHumPct);
  }

  // 1. ƯU TIÊN CAO NHẤT: Kiểm tra báo cháy 24/7 (có debounce 1.5s chống nhiễu nhảy lung tung)
  if (!isFireAlarm)
  {
    if (currentGasRaw >= FIRE_ALARM_THRESHOLD)
    {
      if (!gasHighPending)
      {
        gasHighPending = true;
        gasHighStartMs = now;
      }
      else if (now >= gasHighStartMs && (now - gasHighStartMs >= FIRE_DEBOUNCE_MS))
      {
        isFireAlarm = true;
        gasHighPending = false;
        sirenToggle = true;
        isShowingLcdMessage = false;
        Hardware::setAlarmSiren(true);
        Display::showFireAlarm(currentGasRaw);
        WebComm::sendFireAlarm(currentGasRaw, currentTempC);
        publishTelemetryNow();
      }
    }
    else
    {
      gasHighPending = false;
    }
  }
  else
  {
    if (currentGasRaw < FIRE_CLEAR_THRESHOLD)
    {
      isFireAlarm = false;
      gasHighPending = false;
      Hardware::setAlarmSiren(false);
      restoreCurrentScreen();
      publishTelemetryNow();
    }
    else
    {
      sirenToggle = !sirenToggle;
      Hardware::setAlarmSiren(sirenToggle);
      Display::showFireAlarm(currentGasRaw);
    }
  }

  bool inSession = (currentState == STATE_RUNNING || currentState == STATE_PAUSED);
  currentLampPwm = Hardware::updateSmartLamp(inSession, currentLampMode);

  // 2. Tự mở màn hình chào khi có người lại gần (nếu không báo cháy và không đang hiện tin nhắn)
  if (!isFireAlarm && currentState == STATE_IDLE && userPresent)
  {
    currentState = STATE_WELCOME;
    if (!isShowingLcdMessage)
      Display::showWelcome();
  }

  // 3. Giám sát rời bàn & tiếng ồn trong chu kỳ ĐANG HỌC
  if (currentState == STATE_RUNNING && !session.isBreakPhase)
  {
    if (!userPresent)
    {
      if (wasPresent)
      {
        wasPresent = false;
        absentStartMs = now;
      }
      else if (!leaveCounted && (now - absentStartMs >= LEAVE_DEBOUNCE_MS))
      {
        session.leaveDeskCount++;
        leaveCounted = true;
        WebComm::logLeaveDesk(session.leaveDeskCount);
      }
    }
    else
    {
      wasPresent = true;
      leaveCounted = false;
    }

    if (currentNoiseRaw > NOISE_THRESHOLD)
    {
      if (!wasNoisy)
      {
        wasNoisy = true;
        noisyStartMs = now;
      }
      else if (!noiseCounted && (now - noisyStartMs >= NOISE_DEBOUNCE_MS))
      {
        session.noiseViolationCount++;
        noiseCounted = true;
        WebComm::logNoiseAlert(session.noiseViolationCount, currentNoiseRaw);
      }
    }
    else
    {
      wasNoisy = false;
      noiseCounted = false;
    }
  }

  // 4. Cập nhật màn hình phụ (Phím C: Độ ồn | Phím D: Nhiệt độ & Độ ẩm)
  if (!isFireAlarm && !isShowingLcdMessage && currentSubView != VIEW_MAIN && inSession)
  {
    if (now >= subViewStartMs && (now - subViewStartMs >= SUBVIEW_TIMEOUT_MS))
    {
      currentSubView = VIEW_MAIN;
      Display::showRunning(currentState, session);
    }
    else if (currentSubView == VIEW_NOISE)
    {
      Display::showNoiseMonitor(
          currentNoiseRaw,
          Hardware::noiseToPercent(currentNoiseRaw),
          currentNoiseRaw > NOISE_THRESHOLD);
    }
    else if (currentSubView == VIEW_ENV)
    {
      Display::showEnvMonitor(currentTempC, currentHumPct);
    }
  }

  // 5. Gửi Telemetry qua MQTT định kỳ mỗi 3 giây (10 * 300ms)
  static int telemetryTick = 0;
  if (++telemetryTick >= 10)
  {
    telemetryTick = 0;
    String json = WebComm::buildTelemetryJson(
        currentState, currentDistCm, currentLdrRaw, currentNoiseRaw,
        currentGasRaw, currentTempC, currentHumPct, currentLampPwm,
        currentLampMode, session);
    WebComm::sendTelemetry(json);

    // 6. Đẩy dữ liệu cảm biến lên Firebase Cloud định kỳ mỗi 15 giây
    if (now >= lastCloudLogTick && (now - lastCloudLogTick >= CLOUD_LOG_INTERVAL_MS))
    {
      lastCloudLogTick = now;
      CloudSync::pushTelemetrySnapshot(json);
    }
  }
}

void processLcdMessageOverlay(unsigned long now)
{
  if (!isShowingLcdMessage || isFireAlarm)
    return;

  if (now >= lcdMsgUntilMs)
  {
    isShowingLcdMessage = false;
    restoreCurrentScreen();
    return;
  }

  // Nếu tin nhắn dài > 32 ký tự -> cuộn ngang mượt trên dòng 2
  if (lcdMsgScroll && now >= lastLcdScrollMs && (now - lastLcdScrollMs >= LCD_SCROLL_INTERVAL_MS))
  {
    lastLcdScrollMs = now;
    String padded = lcdMsgFullText + "    ";
    int len = padded.length();
    if (len > 16)
    {
      String window = "";
      for (int i = 0; i < 16; i++)
      {
        window += padded[(lcdMsgScrollPos + i) % len];
      }
      Display::showRemoteMessage(lcdMsgLine1, window);
      lcdMsgScrollPos = (lcdMsgScrollPos + 1) % len;
    }
  }
}

void processTimerTick()
{
  session.cycleElapsedSec++;

  if (!session.isBreakPhase)
  {
    session.totalStudyElapsedSec++;

    if (session.totalStudyElapsedSec >= (unsigned long)session.totalStudyMin * 60UL)
    {
      finishSession(false);
      return;
    }

    if (session.cycleElapsedSec >= (unsigned long)session.cycleStudyMin * 60UL)
    {
      session.isBreakPhase = true;
      session.cycleElapsedSec = 0;
      if (!isFireAlarm)
        Hardware::beep(1, 400);
      WebComm::sendPushNotification("Het chu ky hoc! Hay nghi ngoi thu gian.");
    }
  }
  else
  {
    if (session.cycleElapsedSec >= (unsigned long)session.cycleBreakMin * 60UL)
    {
      session.isBreakPhase = false;
      session.cycleElapsedSec = 0;
      if (!isFireAlarm)
        Hardware::beep(1, 400);
      WebComm::sendPushNotification("Het gio nghi! Quay lai ban hoc tiep nhe.");
    }
  }

  if (!isFireAlarm && !isShowingLcdMessage && currentSubView == VIEW_MAIN)
  {
    Display::showRunning(currentState, session);
  }
}

// =========================================================================
// 9. SETUP & LOOP CHÍNH
// =========================================================================
void setup()
{
  Serial.begin(115200);
  Hardware::init();
  Display::init();
  WebComm::init();
  Serial.println("=== SMART STUDY DESK MONITOR READY (WIFI + MQTT TLS + FIREBASE) ===");
}

void loop()
{
  // 0. Duy trì kết nối Wi-Fi & EMQX Cloud MQTT (non-blocking)
  WebComm::maintainConnection();

  // 1. Quét phím bấm (tạm khóa thao tác phím khi đang báo cháy khẩn cấp)
  char key = keypad.getKey();
  if (key && !isFireAlarm)
  {
    Serial.printf("[KEYPAD] Phim nhan: %c\n", key);

    // Nếu đang hiện tin nhắn từ phụ huynh -> bấm bất kỳ phím nào để tắt sớm về màn hình chính
    if (isShowingLcdMessage)
    {
      isShowingLcdMessage = false;
      restoreCurrentScreen();
      return;
    }

    if (currentState == STATE_RUNNING || currentState == STATE_PAUSED)
      handleSessionKeys(key);
    else
      handleSetupKeys(key);
    return;
  }

  // 2. Xử lý cảm biến định kỳ 300ms
  unsigned long now = millis();
  if (now >= lastSensorTick && (now - lastSensorTick >= SENSOR_INTERVAL_MS))
  {
    lastSensorTick = now;
    processSensors(now);
  }

  // 3. Xử lý hiển thị & cuộn chữ tin nhắn LCD từ phụ huynh
  now = millis();
  processLcdMessageOverlay(now);

  // 4. Đếm giờ mỗi 1000ms khi đang chạy
  now = millis();
  if (currentState == STATE_RUNNING && now >= lastSecondTick && (now - lastSecondTick >= 1000))
  {
    lastSecondTick = now;
    processTimerTick();
  }
}
