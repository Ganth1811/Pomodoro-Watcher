# PROJECT HANDOFF: SMART STUDY STATION (POMODORO IoT)

> **Mục đích tài liệu:** Cung cấp đầy đủ ngữ cảnh kỹ thuật, yêu cầu, kiến trúc phần cứng/phần mềm, tiến độ hiện tại và danh sách công việc tiếp theo để AI Agent có thể tiếp quản và phát triển tiếp dự án ngay lập tức.

---

## 1. Tổng quan & Ý tưởng dự án
Xây dựng **Trạm Giám sát Học tập Thông minh (Smart Study Station)** sử dụng **ESP32 DevKit V1** kết hợp **Node-RED Dashboard 2.0** và **EMQX Cloud (MQTT TLS)**. Hệ thống hỗ trợ quản lý thời gian học theo phương pháp Pomodoro, tự động bật/chỉnh sáng đèn học, giám sát mức độ tập trung (rời bàn, tiếng ồn), theo dõi môi trường (nhiệt độ, độ ẩm), cảnh báo cháy 24/7 và đồng bộ dữ liệu lên web/điện thoại/email.

---

## 2. Yêu cầu chức năng (Requirements)

### 2.1. Phần cứng & Firmware (ESP32)
1. **Nhận diện người dùng & Màn hình chào:**
   * Khi hệ thống ở trạng thái chờ (`IDLE`) và cảm biến siêu âm phát hiện người ngồi (`< 50 cm`), LCD bật đèn nền và hiển thị lời chào: `CHAO MUNG DA DEN / BAM # DE BAT DAU`.
2. **Thiết lập chu kỳ học qua Keypad 4x4:**
   * Bấm `#` để vào chế độ nhập lần lượt: **Tổng thời gian học (phút)** -> **Độ dài chu kỳ học (phút)** -> **Thời gian nghỉ (phút)**.
   * Phím `*`: Xóa ký tự hoặc quay lại bước trước. Phím `#`: Xác nhận.
   * **Ràng buộc:** Thời gian nghỉ tối đa **10 phút** (`> 10` báo lỗi `NGHI TOI DA 10P` và bíp 2 tiếng). Nhập hợp lệ -> bíp 1 tiếng và bắt đầu chạy.
3. **Hiển thị & Phím chức năng trong chu kỳ:**
   * LCD hiển thị trạng thái (`DANG HOC` / `NGHI` / `TAM DUNG`) và thời gian (`MM:SS/MM:00`).
   * Phím `A`: Tạm dừng / Tiếp tục.
   * Phím `B`: Kết thúc sớm buổi học.
   * Phím `C`: Xem trực tiếp độ ồn hiện tại (tự thoát sau 4s hoặc bấm `C` lại).
   * Phím `D`: Xem trực tiếp nhiệt độ & độ ẩm hiện tại (tự thoát sau 4s hoặc bấm `D` lại).
4. **Đèn trợ sáng thông minh:**
   * Khi đang trong phiên học/tạm dừng, nếu trời tối (`LDR > 2000`), tự động bật đèn LED.
   * Độ sáng đèn (PWM `25–255`) được điều chỉnh mượt mà qua **núm vặn biến trở (Dimmer)**.
5. **Giám sát tập trung & Báo hiệu:**
   * **Rời bàn:** Trong chu kỳ `DANG HOC`, nếu không có người liên tục `>= 3s` -> tăng biến đếm rời bàn và gửi event lên web.
   * **Tiếng ồn:** Trong chu kỳ `DANG HOC`, nếu độ ồn vượt ngưỡng (`> 2500`) liên tục `>= 5s` -> tăng biến đếm vi phạm tiếng ồn và gửi event.
   * **Đổi chu kỳ:** Bíp 1 tiếng + gửi Push Notification về điện thoại.
   * **Hoàn tất buổi học:** Bíp 3 tiếng dài + gửi Email chúc mừng + lưu lịch sử lên web.
6. **An toàn cháy nổ (24/7):**
   * Cảm biến MQ-2 hoạt động mọi lúc (kể cả khi `IDLE`). Khi `gas >= 2200`, còi hú báo động ngắt quãng (non-blocking), LCD hiện cảnh báo cháy, khóa phím tạm thời và bắn cảnh báo khẩn cấp qua MQTT. Tự tắt báo động khi `gas < 1800`.

### 2.2. Phần Web & IoT (Node-RED + EMQX Cloud)
1. **Dashboard thời gian thực:** Hiển thị các thông số môi trường (Nhiệt độ, Độ ẩm, Độ ồn, Khí Gas) bằng Gauge/Chart và trạng thái phiên học/số lần rời bàn bằng Text.
2. **Thống kê & Lưu trữ lịch sử:** Bảng lịch sử các buổi học (Thời gian, Thời lượng, Số lần rời bàn, Cảnh báo ồn, Đánh giá tập trung), có lưu xuống file `study_history.json` để không mất khi tắt server.
3. **Thông báo & Email:**
   * Gửi **Push Notification** về điện thoại qua `ntfy.sh` khi đổi chu kỳ hoặc có báo cháy khẩn cấp.
   * Gửi **Email chúc mừng** qua Gmail SMTP khi hoàn tất buổi học.

---

## 3. Kiến trúc Phần cứng & Sơ đồ chân (Pinout)

* **Nền tảng phát triển:** PlatformIO (VS Code) + Wokwi Simulator.
* **Bo mạch:** `esp32doit-devkit-v1` (mô phỏng Wokwi dùng `board-esp32-devkit-c-v4`).
* **Lưu ý ESP32 Core 3.x:** Không dùng `ledcSetup`/`ledcAttachPin` (đã bị xóa). Dùng `analogWrite(PIN_LED, pwmVal)` cho PWM.

| Linh kiện | Chân linh kiện | Chân ESP32 | Ghi chú |
| :--- | :--- | :--- | :--- |
| **LCD 16x2 (I2C `0x27`)** | `SDA` / `SCL` | `GPIO 21` / `GPIO 22` | Nguồn `5V` |
| **Siêu âm HC-SR04** | `TRIG` / `ECHO` | `GPIO 5` / `GPIO 35` | Nguồn `5V` |
| **Quang trở (LDR)** | `AO` | `GPIO 34` | Nguồn `3V3`, trời tối -> ADC tăng (`> 2000`) |
| **Biến trở Dimmer** | `SIG` | `GPIO 32` | Nguồn `3V3`, chỉnh độ sáng LED |
| **Cảm biến tiếng ồn** | `AO` / `SIG` | `GPIO 36` (`VP`) | Wokwi giả lập bằng biến trở (`SIMULATE_WOKWI = true`), mạch thật dùng KY-037 |
| **Cảm biến Gas/Khói MQ-2** | `AOUT` | `GPIO 39` (`VN`) | Wokwi dùng `wokwi-gas-sensor` (`3V3`). Mạch thật cần nguồn `5V` + phân áp |
| **DHT22 (Nhiệt độ/Độ ẩm)** | `SDA` | `GPIO 23` | Nguồn `3V3`, đọc chu kỳ `~2.1s` |
| **Đèn trợ sáng (LED + 220Ω)** | Anode (`+`) | `GPIO 2` | Điều khiển bằng `analogWrite()` |
| **Còi Buzzer** | Dương (`+`) | `GPIO 4` | Điều khiển bằng `tone()` / `noTone()` |
| **Keypad 4x4 (Hàng)** | `R1, R2, R3, R4` | `13, 18, 14, 27` | Đã né các chân boot `12, 15` |
| **Keypad 4x4 (Cột)** | `C1, C2, C3, C4` | `26, 25, 33, 19` | |

---

## 4. Kiến trúc Firmware & Giao thức MQTT

### 4.1. Cấu trúc Firmware hiện tại
* **File chính:** `src/main.cpp` (gộp 1 file duy nhất, phân tách module rõ ràng bằng `namespace`: `WebComm`, `Hardware`, `Display`).
* **Thư viện (`platformio.ini`):**
  * `marcoschwartz/LiquidCrystal_I2C @ ^1.1.4`
  * `chris--a/Keypad @ ^3.1.1`
  * `adafruit/DHT sensor library @ ^1.4.6`
* **Bug đã xử lý:** Đã fix lỗi tràn số ngược (`unsigned long` underflow) trong `loop()` khi bấm phím `C`/`D` bằng cách `return;` ngay sau khi xử lý phím và kiểm tra `now >= lastTick` trước khi trừ.

### 4.2. Thông số kết nối EMQX Cloud
* **Host:** `y1f77411.ala.asia-southeast1.emqxsl.com`
* **Port:** `8883` (TLS/SSL)
* **Username:** `ESP` (Password lưu riêng ở môi trường người dùng)

### 4.3. Quy ước MQTT Topics & JSON Payloads
| Topic | Payload JSON mẫu | Mục đích |
| :--- | :--- | :--- |
| `study_desk/telemetry` | `{"state":5,"dist":35.2,"ldr":2400,"noise":1200,"gas":400,"temp":28.5,"hum":65.0,"lamp":180,"leaves":1,"noise_alerts":0}` | Cập nhật Dashboard mỗi 3s |
| `study_desk/event` | `{"event":"leave_desk","count":1}` hoặc `{"event":"noise_alert","count":1,"level":2800}` | Log sự kiện mất tập trung |
| `study_desk/notify` | `{"notify":"Het chu ky hoc! Hay nghi ngoi thu gian."}` | Bắn Push Notification (`ntfy.sh`) |
| `study_desk/alarm` | `{"event":"fire_detected","gas":2600,"temp":45.0,"msg":"KHAN CAP! Phat hien khoi/chay tai ban hoc!"}` | Cảnh báo cháy khẩn cấp |
| `study_desk/email` | `{"event":"session_complete","study_min":50,"leaves":2,"noise_alerts":1}` | Lưu lịch sử + Gửi Gmail |

---

## 5. Tiến độ hiện tại (Current Progress)

### Đã hoàn thành (Done)
* [x] Sơ đồ mạch `diagram.json` đầy đủ toàn bộ linh kiện (LCD, Keypad, HC-SR04, LDR, Dimmer, Noise Sim, DHT22, MQ-2, LED, Buzzer).
* [x] Firmware `src/main.cpp` chạy ổn định trên Wokwi (ESP32 Core 3.x), đầy đủ logic Pomodoro, đèn thông minh, cảm biến tiếng ồn, DHT22, báo cháy 24/7 và các phím `A`/`B`/`C`/`D`.
* [x] Cài đặt Node-RED + `@flowfuse/node-red-dashboard` (Dashboard 2.0) + `node-red-node-email`.
* [x] Kết nối thành công Node-RED với EMQX Cloud (Port 8883 TLS).
* [x] **Node-RED Flow 1 (Một phần):** Đã cấu hình và test thành công Gauge Nhiệt độ (`study_desk/telemetry`) qua MQTT Explorer.
* [x] **Node-RED Flow 2 (Lịch sử):** Đã cấu hình `ui-table` (chế độ `Replace`, lưu RAM qua `flow.set("study_history")`) và fix lỗi lặp dòng cũ.

### Chưa hoàn thành / Việc cần làm tiếp (TODOs)
1. **Tích hợp MQTT thật vào ESP32 (`src/main.cpp`):**
   * Thêm thư viện `knolleary/PubSubClient` vào `platformio.ini`.
   * Kết nối Wi-Fi (dùng `Wokwi-GUEST` không mật khẩu khi mô phỏng trên Wokwi) và `WiFiClientSecure` (`setInsecure()` để test nhanh TLS cổng 8883).
   * Thay thế các hàm `Serial.printf` placeholder trong `namespace WebComm` bằng lệnh `mqttClient.publish(topic, payload)` thật, kèm cơ chế tự động `reconnect()` không chặn (non-blocking) trong `loop()`.
2. **Hoàn thiện Node-RED Dashboard 2.0 (Flow 1):**
   * Mở rộng node `function` thành 6 outputs để nối thêm các widget còn lại: Gauge Độ ẩm, Gauge/Chart Độ ồn, Gauge Khí Gas, Chart Nhiệt độ, Text Trạng thái & Thống kê phiên học.
3. **Lưu trữ ổ cứng cho Node-RED (Flow 2):**
   * Gắn thêm node `file` (ghi `study_history.json`) và luồng `inject -> file in -> json -> function -> ui-table` để giữ lại lịch sử khi tắt/mở lại Node-RED.
4. **Cấu hình Thông báo & Email (Flow 3):**
   * Nối `study_desk/notify` & `study_desk/alarm` -> `function` -> `http request` (`POST` tới `https://ntfy.sh/<ten_kenh>`).
   * Nối `study_desk/email` -> `function` -> `e-mail` (Gmail SMTP Port 465 + App Password 16 ký tự).
5. **Kiểm thử toàn trình (End-to-End Test):**
   * Chạy mô phỏng Wokwi -> bắn dữ liệu thật qua EMQX Cloud -> kiểm tra đồng bộ lên Node-RED Dashboard, điện thoại (ntfy) và Gmail.