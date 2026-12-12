# ESP32 Smart Study Station C++ Cleanup Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Rewrite `src/main.cpp` into straightforward, human-idiomatic Arduino/ESP32 code for Wokwi simulation while preserving 100% of existing hardware behavior, MQTT topics/payloads, and Firebase RTDB sync.

**Architecture:** Remove the four single-file namespaces (`CloudSync`, `WebComm`, `Hardware`, `Display`), dead code, dual-mode hardware branches, decorative banners, bracketed `[TAG]` logs, and textbook C++ abstractions. Organize `src/main.cpp` top-down as plain `#define` config, POD structs/globals, small direct helpers, command/input handlers, sensor/timer loops, and `setup()`/`loop()` without forward declarations.

**Tech Stack:** C++ (Arduino framework on ESP32 Arduino Core 3.x / `espressif32`), PlatformIO (`esp32doit-devkit-v1`), Wokwi Simulator, `PubSubClient`, `ArduinoJson` v7, `LiquidCrystal_I2C`, `Keypad`, `DHT`.

**Spec:** Agreed design from `/writing-plans` + `/grilling` Rounds 1 & 2, plus hardware/protocol contracts in `diagram.json`, `platformio.ini`, `wokwi.toml`, and `nodered/flows.json`.

## Global Constraints

- Touch only `src/main.cpp` for firmware changes; keep `diagram.json`, `platformio.ini`, `wokwi.toml`, `nodered/`, and `.vscode/` untouched.
- Target Wokwi directly: remove `SIMULATE_WOKWI`, `WIFI_SSID_REAL`, `WIFI_PASS_REAL`, and the `#else` 50ms KY-037 sampler; connect directly to `Wokwi-GUEST` and read `analogRead(PIN_SOUND)`.
- Preserve all GPIO pin mappings, I2C address (`0x27`, 16x2), `DHT22`, `analogWrite()`, state numbers (`0..6`), timing thresholds, MQTT topics/JSON fields, Firebase RTDB endpoints, and accentless Vietnamese strings on LCD/MQTT.
- Use practical Arduino style: plain POD structs (no member methods), simple `if/else` instead of lookup arrays or single-use wrappers, `snprintf` + stack `char[]` only for fixed JSON payloads and 16-char LCD rows, and Arduino `String` for dynamic text (`inputBuf`, Firebase URL, LCD scroll `substring()`).
- Use standard `millis() - lastTick >= INTERVAL` checks (read `millis()` fresh after keypad/MQTT callbacks so `now` never precedes `lastTick`) without `now >= tick &&` or `(long)` casts.
- Strip decorative `===` separators, emojis, `[MODULE]` log prefixes, and noisy periodic TX/HTTP/keypad logs; keep only casual minimal English Serial prints and sparse plain-ASCII English comments for non-obvious hardware behavior.

## Review Focus

- **Unsigned `millis()` underflow after keypad/command updates:** Re-read `millis()` after `keypad.getKey()` / `pollSensors()` and store `msgStartMs` + `msgDurationMs` for overlay expiry (`millis() - msgStartMs >= msgDurationMs`) so no underflow occurs without `(long)` casts.
- **24/7 Fire alarm hysteresis and command lockout:** `isFireAlarm` activates at `gas >= 3200` sustained for `1500ms`, clears only when `gas < 2600`, locks keypad input and session/LCD remote commands, while still permitting `set_lamp` (`on`/`off`/`auto`).
- **Fixed `char` buffer bounds & LCD scroll edge cases:** Keep `snprintf` buffer sizes bounded for telemetry (`340` bytes), MQTT RX (`512` bytes), and 16-column LCD rows; handle empty `overlayText` safely when `scroll == true`.
- **Node-RED JSON & state compatibility:** Keep `SystemState` enum order (`0..6`), all 14 `study_desk/telemetry` keys, `study_desk/event`, `study_desk/notify`, `study_desk/alarm`, `study_desk/email`, and `study_desk/command` handling identical to `nodered/flows.json`.
- **Verification honesty without repo clutter:** Do not add mock headers or test harnesses into the repo; verify syntax/types cleanly and verify full ESP32 compilation + behavior via `pio run` and Wokwi Simulator.

---

### Task 1: Audit Contracts and Simplify Config, Globals, and Network/Firebase Helpers

**Files:**
- Modify: `src/main.cpp:1-442`

- [ ] **Step 1: Simplify config defines, structs, and globals**

Keep the 10 used `#include` headers. Replace decorative banners and dual-mode Wi-Fi/placeholder macros with direct Wokwi constants (`WIFI_SSID "Wokwi-GUEST"`, `WIFI_PASS ""`), EMQX/Firebase constants, topic defines, GPIO pin defines matching `diagram.json`, and sensor/timing constants. Keep `SystemState` (`0..6`), `SubView`, `LampMode`, a plain POD `StudySession` struct (no `.reset()` method), and flat globals including simple `String` overlay state (`msgActive`, `msgScroll`, `msgScrollPos`, `msgStartMs`, `msgDurationMs`, `lastScrollMs`, `msgLine1`, `msgText`).

- [ ] **Step 2: Replace `CloudSync` namespace with direct `sendFirebase()`**

Delete `CloudSync` namespace, `isConfigured()`, `buildUrl()`, `pushSessionComplete()`, and `[FIREBASE_PLACEHOLDER]`. Add `void sendFirebase(const char *method, const char *path, const String &body)` using `WiFiClientSecure` (`setInsecure()`), `HTTPClient` (`setTimeout(2500)`), and simple `String url = String("https://") + FIREBASE_HOST + path + ".json?auth=" + FIREBASE_AUTH;`. Log only on `http.begin()` failure or non-2xx status (`Serial.printf("Firebase %s err: %d\n", method, code)`).

- [ ] **Step 3: Replace `WebComm` namespace with direct Wi-Fi & MQTT helpers**

Remove `WebComm` namespace, `isMqttConfigured()`, `lampModeToStr()`, `publishJson()`, `sendTelemetry()`, `publishTelemetryNow()`, and single-use `snprintf` wrappers (`logLeaveDesk`, `logNoiseAlert`, `sendFireAlarm`, `sendSessionSummaryEmail`). Implement:
- `void formatTelemetry(char *buf, size_t len)` using simple `if/else` for `lamp_mode` (`"on"`, `"off"`, `"auto"`) and exact 14-field JSON.
- `void publishTelemetry()` formatting into `char buf[340]` and calling `mqtt.publish(TOPIC_TELEMETRY, buf)`.
- `void publishNotify(const char *text)` formatting `{"notify":"%s"}` into `char buf[220]` and calling `mqtt.publish(TOPIC_NOTIFY, buf)`.
- `void initNet()` connecting to `WIFI_SSID`/`WIFI_PASS` cleanly (no dot-printing loop, simple `"WiFi connected"` / `"WiFi timeout"`) and configuring `mqtt` (`1024`-byte buffer, `setInsecure()`).
- `void syncNet()` handling non-blocking Wi-Fi reconnect (`10000ms`), MQTT TLS reconnect (`5000ms`, subscribing `TOPIC_COMMAND` QoS `1`, printing `"MQTT connected"` / `"MQTT err=..."`), and `mqtt.loop()`.

---

### Task 2: Simplify Hardware I/O, LCD Display, and Overlay Scrolling

**Files:**
- Modify: `src/main.cpp:443-736, 784-793, 1305-1334`

- [ ] **Step 1: Flatten `Hardware` helpers for Wokwi**

Remove `Hardware` namespace, `turnOffLamp()`, and the `#else` KY-037 sampler. Implement `initHardware()`, `beep()`, `setSiren()`, `readDistanceCm()`, `readGasRaw()` (8-sample average with short comment why), `readDht()`, and `updateLamp(bool inSession)` directly using `analogRead(PIN_SOUND)` for noise and unified `LAMP_FORCE_ON` / `LAMP_AUTO` PWM logic (`analogWrite(PIN_LED, pwm)`).

- [ ] **Step 2: Flatten `Display` helpers around `lcdShow()`**

Remove `Display` namespace and merge `Wire.begin()` + `lcd.init()` into `initHardware()`. Implement `lcdWake()`, `lcdSleep()`, and `lcdShow(const char *l1, const char *l2, bool clearFirst = false)` formatting `%-16.16s` lines (avoiding `lcd.clear()` on live-updating screens to prevent flicker). Keep concise screen helpers (`showWelcome`, `showRunning`, `showNoise`, `showEnv`, `showFireAlarm`) and inline 1-line `lcdShow(...)` messages for intro/error/finish screens.

- [ ] **Step 3: Simplify LCD message overlay with `String` `substring()`**

Implement `updateOverlay()` using `millis()`:
- Return if `!msgActive || isFireAlarm`.
- If `millis() - msgStartMs >= msgDurationMs`, clear `msgActive = false`, call `restoreScreen()`, return.
- If `msgScroll && millis() - lastScrollMs >= LCD_SCROLL_MS`, build `String padded = msgText + "    ";` (if `padded.length() > 16`), slice 16-char window with `substring()` wrapping modulo `len`, call `lcdShow(msgLine1.c_str(), win.c_str())`, and advance `msgScrollPos`.

---

### Task 3: Simplify State Machine, Handlers, Loop, and Verify

**Files:**
- Modify: `src/main.cpp:738-1434`

- [ ] **Step 1: Place helpers top-down cleanly and simplify `restoreScreen()`, `startSession()`, `finishSession()`**

Organize `src/main.cpp` top-down so `handleCommand()` precedes `mqttCallback()` (eliminating forward declarations). Add `const char *inputTitle(SystemState s)` and `showInput()` to deduplicate the 3 setup prompts. Unify `finishSession(bool earlyExit)` into a single `actualMin` calculation, `beep(...)`, and `snprintf` publish to `TOPIC_EMAIL`.

- [ ] **Step 2: Simplify `handleCommand()`, `handleSetupKey()`, `handleSessionKey()`, `pollSensors()`, `tickTimer()`, `setup()`, `loop()`**

- Drop `[KEYPAD]` keypress log and verbose remote-command logs; keep minimal error prints (`JSON err`, `Invalid session`).
- In `pollSensors()`: read ultrasonic/LDR/noise/gas every `300ms` and DHT22 every 7 ticks (`~2.1s`); handle 24/7 fire alarm (`>= 3200` for `1500ms`, clear `< 2600`), lamp update, `IDLE -> WELCOME` wake, `leave_desk` (`>= 3000ms`), `noise_alert` (`> 2500` for `>= 5000ms`), 4s subview timeout, 3s MQTT telemetry, and 15s Firebase `PUT` + `POST`.
- In `loop()`: call `syncNet()`, handle keypad (`return;` early on key), then refresh `now = millis()` before `pollSensors()`, `updateOverlay()`, and `tickTimer()` (`millis() - lastTick >= INTERVAL`).

- [ ] **Step 3: Verify syntax/warnings, contract invariants, and PlatformIO/Wokwi build**

- Check grep invariants on `src/main.cpp` (zero `namespace`, `PLACEHOLDER`, `SIMULATE_WOKWI`, `====`, `YOUR_*`, or non-ASCII characters).
- Run syntax/type/warning check (`g++` against temporary scratch Arduino stubs outside the repo if `pio` is absent, and `pio run` + Wokwi simulation where PlatformIO/Wokwi is installed).
- Run two-axis `code-review` against baseline commit `94c598f` and commit clean `src/main.cpp` + updated plan to current branch.
