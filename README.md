# Smart Study Station (Pomodoro-Watcher)

Hệ thống IoT **Trạm Giám sát Học tập Thông minh** kết hợp đồng hồ **Pomodoro** trên **ESP32 DevKit V1** (hoặc mô phỏng **Wokwi**) với giao diện web **Node-RED Dashboard 2.0**.

Hệ thống đồng bộ hai chiều qua **EMQX Cloud (MQTT TLS port 8883)**, lưu trữ lịch sử/cảm biến trên **Firebase Realtime Database**, gửi thông báo đẩy qua **ntfy.sh**, và gửi email tổng kết qua **Gmail SMTP**.

---

## 1. Tính năng chính

- **Quản lý thời gian Pomodoro:** phát hiện người ngồi (`HC-SR04 < 50 cm`) để bật LCD chào, thiết lập tổng thời gian học / chu kỳ học / thời gian nghỉ (`<= 10` phút) qua Keypad 4x4.
- **Đèn bàn học thông minh:** tự bật khi đang học và trời tối (`LDR > 2000`), chỉnh độ sáng PWM qua biến trở Dimmer; hỗ trợ bật/tắt/tự động từ web.
- **Giám sát tập trung:** đếm số lần rời bàn (`>= 3s`) và cảnh báo tiếng ồn (`> 2500` liên tục `>= 5s`) trong pha học.
- **Theo dõi môi trường:** đo nhiệt độ và độ ẩm qua DHT22, xem nhanh trên LCD bằng phím `C` (độ ồn) và `D` (nhiệt độ/độ ẩm).
- **Cảnh báo cháy 24/7:** cảm biến MQ-2 kích hoạt còi báo động khi `gas >= 3200` liên tục `1.5s`, khóa phím & lệnh phiên học từ xa, tự tắt khi `gas < 2600`.
- **Điều khiển từ xa & Thông báo:** tạo/tạm dừng/kết thúc phiên học, bật/tắt đèn, gửi lời nhắn lên LCD 16x2 từ Node-RED Dashboard 2.0; gửi Push qua `ntfy.sh` và Email HTML khi hoàn tất buổi học.

---

## 2. Cấu trúc thư mục

```text
Pomodoro-Watcher/
├── src/main.cpp              # Firmware ESP32 (Arduino / PlatformIO)
├── platformio.ini            # Cấu hình board esp32doit-devkit-v1 & 5 thư viện C++
├── diagram.json              # Sơ đồ mạch mô phỏng Wokwi
├── wokwi.toml                # Trỏ firmware.bin & firmware.elf cho Wokwi
├── requirements.txt          # Dependency Python (PlatformIO CLI)
└── nodered/
    ├── flows.json            # Flow Node-RED Dashboard 2.0 & MQTT/Firebase/Email
    ├── flows_cred.json       # Credential được mã hóa của Node-RED
    ├── package.json          # Plugin @flowfuse/node-red-dashboard & node-red-node-email
    └── settings.js           # Cấu hình runtime Node-RED (mặc định port 1880)
```

---

## 3. Yêu cầu môi trường (Prerequisites)

- **Python 3.x** *(cần nếu cài PlatformIO bằng CLI / `.venv`).*
- **Node.js & npm** *(dùng để cài và chạy Node-RED Dashboard 2.0).*
- **VS Code** kèm extension:
  - **Wokwi Simulator** (`wokwi.wokwi-vscode`) — để chạy mô phỏng ngay trong VS Code *(không cần nếu chạy trên web `wokwi.com`)*.
  - **PlatformIO IDE** (`platformio.platformio-ide`) — *(tùy chọn, dùng khi muốn build/nạp trực tiếp bằng giao diện VS Code thay cho CLI).*

> **Lưu ý:** Firmware mặc định dùng Wi-Fi `Wokwi-GUEST` và 5 thư viện C++ trong [platformio.ini](platformio.ini) (`LiquidCrystal_I2C`, `Keypad`, `DHT sensor library`, `PubSubClient`, `ArduinoJson`), sẽ được PlatformIO tự tải khi build.

---

## 4. Cài đặt

Mở PowerShell tại thư mục gốc của dự án (`Pomodoro-Watcher`).

### 4.1. Cài PlatformIO *(chọn 1 trong 2 cách)*

#### Cách A: Cài PlatformIO CLI qua `.venv` (khuyên dùng, độc lập với IDE)
```powershell
python -m venv .venv
.\.venv\Scripts\python -m pip install -r requirements.txt
```

#### Cách B: Cài PlatformIO IDE trong VS Code (không cần tạo `.venv`)
1. Mở **Extensions** (`Ctrl + Shift + X`) trong VS Code, tìm và cài **PlatformIO IDE** (`platformio.platformio-ide`).
2. Đợi PlatformIO cài xong toolchain trong thanh thông báo góc dưới, sau đó **khởi động lại VS Code**.

---

### 4.2. Cài Node-RED & các plugin

**Bước 1 (bắt buộc):** Cài 2 plugin Dashboard 2.0 và Email vào `nodered/node_modules` (nếu thư mục này chưa có hoặc vừa clone mới):

```powershell
cd nodered
npm install
cd ..
```

**Bước 2 (chọn 1 trong 2 cách):** Cài `node-red` runtime để chạy giao diện web:

#### Cách A: Cài global (khuyên dùng nếu chạy nhiều lần)
```powershell
npm install -g node-red
```

#### Cách B: Không cài global (chạy trực tiếp bằng `npx`)
Không cần cài đặt thêm — ở bước chạy hệ thống (Mục 6.1), dùng lệnh `npx node-red -u .\nodered`.

---

## 5. Build Firmware ESP32

> **Bắt buộc trước khi chạy Wokwi trong VS Code:** Thư mục `.pio/` được loại trừ khỏi Git trong [.gitignore](.gitignore) để giữ repo gọn nhẹ, nên sau khi clone (hoặc mỗi khi sửa `src/main.cpp`), bạn **cần build firmware** để tạo file `.bin`/`.elf` cho [wokwi.toml](wokwi.toml).

Chọn cách build tương ứng với cách cài PlatformIO ở Mục 4.1 *(lần đầu build sẽ mất vài phút để tải toolchain ESP32 và 5 thư viện về `%USERPROFILE%\.platformio`)*.

#### Cách A: Build bằng PlatformIO CLI (`.venv`)
```powershell
.\.venv\Scripts\pio run
```
*(Nếu đã cài sẵn qua VS Code Extension nhưng muốn chạy từ terminal, dùng `& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run`.)*

#### Cách B: Build bằng PlatformIO IDE trong VS Code
1. Mở thư mục `Pomodoro-Watcher` trong VS Code.
2. Bấm biểu tượng **Build (`✓`)** trên thanh trạng thái dưới cùng *(hoặc mở tab **PlatformIO** ở sidebar → `esp32doit-devkit-v1` → `General` → `Build`)*.

Khi build báo `SUCCESS`, 2 file dùng cho Wokwi sẽ được tạo/cập nhật tại:
- `.pio/build/esp32doit-devkit-v1/firmware.bin`
- `.pio/build/esp32doit-devkit-v1/firmware.elf`

---

## 6. Cách chạy hệ thống

### 6.1. Khởi động Node-RED Dashboard 2.0 *(chọn theo Mục 4.2)*

Mở PowerShell tại thư mục gốc dự án (`Pomodoro-Watcher`):

#### Cách A: Đã cài Node-RED global
```powershell
node-red -u .\nodered
```

#### Cách B: Chạy không cần cài global qua `npx`
```powershell
npx node-red -u .\nodered
```

> **Lưu ý:** Bắt buộc truyền cờ `-u .\nodered` để Node-RED nạp đúng `flows.json`, `flows_cred.json`, `settings.js` và plugin trong `nodered/node_modules`.

Sau khi khởi động, mở trình duyệt:
- **Dashboard giám sát & điều khiển:** `http://localhost:1880/dashboard/page1`
- **Node-RED Flow Editor:** `http://localhost:1880`

---

### 6.2. Chạy mô phỏng ESP32 trên Wokwi *(chọn 1 trong 2 cách)*

#### Cách A: Chạy trong VS Code (khuyên dùng)
1. Cài extension **Wokwi Simulator** (`wokwi.wokwi-vscode`) và **bắt buộc build firmware ở Mục 5 trước** *(vì `.pio/` không được lưu sẵn trên Git)*.
2. Nếu gặp thông báo `Missing Wokwi license key!`, bấm **Get your License Key** (hoặc mở `https://wokwi.com/vscode/license`), đăng nhập để lấy key miễn phí rồi kích hoạt.
3. Mở file [diagram.json](diagram.json) và bấm **Start Simulation** (nút Play).

#### Cách B: Chạy trực tiếp trên web `wokwi.com` (không cần cài IDE/PlatformIO)
1. Tạo một project **ESP32** mới trên `wokwi.com`.
2. Copy nội dung [diagram.json](diagram.json) và [src/main.cpp](src/main.cpp) vào project.
3. Thêm 5 thư viện trong [platformio.ini](platformio.ini) vào tab **Library Manager** (`libraries.txt`):
   - `LiquidCrystal_I2C`
   - `Keypad`
   - `DHT sensor library`
   - `PubSubClient`
   - `ArduinoJson`
4. Bấm **Start Simulation**.

---

### 6.3. Tùy chọn: Nạp lên mạch ESP32 thật

1. Sửa `WIFI_SSID` và `WIFI_PASS` ở đầu file [src/main.cpp](src/main.cpp) sang mạng Wi-Fi **2.4 GHz** của bạn *(nếu dùng cảm biến mic KY-037 thật ngoài Wokwi, lưu ý có thể cần đọc biên độ đỉnh-đỉnh thay vì 1 mẫu ADC đơn).*
2. Đấu dây đúng sơ đồ chân ở Mục 7 *(cảm biến MQ-2 thật thường dùng nguồn 5V nên cần mạch phân áp xuống `<= 3.3V` trước khi nối vào `GPIO 39`).*
3. Cắm ESP32 qua USB và nạp theo 1 trong 2 cách:

#### Cách A: Nạp qua PlatformIO CLI (`.venv`)
```powershell
.\.venv\Scripts\pio run -t upload
.\.venv\Scripts\pio device monitor -b 115200
```

#### Cách B: Nạp qua PlatformIO IDE trong VS Code
1. Bấm biểu tượng **Upload (`→`)** trên thanh trạng thái dưới cùng để biên dịch và nạp vào ESP32.
2. Bấm biểu tượng **Serial Monitor** (phích cắm) để theo dõi log `115200` baud.

---

## 7. Sơ đồ chân phần cứng (Pinout)

| Linh kiện | Chân linh kiện | Chân ESP32 | Ghi chú |
| :--- | :--- | :--- | :--- |
| LCD 16x2 I2C (`0x27`) | `SDA` / `SCL` | `GPIO 21` / `GPIO 22` | Nguồn `5V` |
| Siêu âm HC-SR04 | `TRIG` / `ECHO` | `GPIO 5` / `GPIO 35` | Nguồn `5V`, `< 50 cm` có người ngồi |
| Quang trở LDR | `AO` | `GPIO 34` | `> 2000`: trời tối |
| Biến trở Dimmer | `SIG` | `GPIO 32` | Chỉnh độ sáng LED PWM |
| Cảm biến tiếng ồn / Noise Sim | `AO` / `SIG` | `GPIO 36` (`VP`) | `> 2500`: ồn |
| Cảm biến khí Gas MQ-2 | `AOUT` | `GPIO 39` (`VN`) | `>= 3200` báo cháy, `< 2600` tắt |
| DHT22 | `SDA` | `GPIO 23` | Nhiệt độ & độ ẩm (~2.1s/lần) |
| Đèn LED (+ 220Ω) | Anode (`+`) | `GPIO 2` | Điều khiển bằng `analogWrite()` |
| Còi Buzzer | Dương (`+`) | `GPIO 4` | `tone()` / `noTone()` |
| Keypad 4x4 (Hàng) | `R1–R4` | `13, 18, 14, 27` | Né chân boot `12, 15` |
| Keypad 4x4 (Cột) | `C1–C4` | `26, 25, 33, 19` | |

---

## 8. Phím tắt Keypad & MQTT Topics

### Phím bấm trên Keypad 4x4
- Khi chào: `#` bắt đầu cài đặt.
- Khi nhập số: `*` xóa ký tự / quay lại bước trước, `#` xác nhận.
- Khi đang chạy phiên: `A` (Tạm dừng / Tiếp tục), `B` (Kết thúc sớm), `C` (Xem độ ồn 4s), `D` (Xem nhiệt độ & độ ẩm 4s).

### MQTT Topics (`study_desk/*`)
| Topic | Hướng | Mục đích |
| :--- | :--- | :--- |
| `study_desk/telemetry` | ESP32 → Node-RED | Dữ liệu cảm biến & trạng thái phiên học mỗi 3s |
| `study_desk/event` | ESP32 → Node-RED | Sự kiện rời bàn (`leave_desk`) / ồn (`noise_alert`) |
| `study_desk/notify` | ESP32 → Node-RED | Thông báo chuyển pha học/nghỉ (đẩy qua `ntfy.sh`) |
| `study_desk/alarm` | ESP32 → Node-RED | Cảnh báo cháy khẩn cấp 24/7 |
| `study_desk/email` | ESP32 → Node-RED | Tổng kết buổi học (lưu lịch sử + gửi Gmail) |
| `study_desk/command` | Node-RED → ESP32 | Lệnh từ xa: `start_session`, `toggle_pause`, `stop_session`, `set_lamp`, `lcd_message` |

---

## 9. Ghi chú cấu hình & Xử lý lỗi thường gặp

- **Cấu hình dịch vụ Cloud riêng:** Các thông số EMQX Cloud (`MQTT_*`), Firebase (`FIREBASE_*`) nằm ở đầu file [src/main.cpp](src/main.cpp); kênh Push `ntfy.sh` (`NTFY_TOPIC`) và cấu hình Gmail SMTP nằm trong Node-RED Editor (`http://localhost:1880`). Hãy thay bằng thông tin tài khoản của bạn nếu muốn tách riêng môi trường.
- **Mới bật mô phỏng Wokwi đã kêu báo cháy:** Click trực tiếp vào cảm biến khí Gas (`gas1` / MQ-2) trên sơ đồ mạch và kéo thanh trượt xuống mức thấp (`< 2600` ADC), đợi 1–2 giây còi sẽ tự tắt.
- **Lỗi `Missing Wokwi license key!`:** Bấm nút lấy key miễn phí trên thông báo (hoặc truy cập `https://wokwi.com/vscode/license`), đăng nhập và dán key qua `Ctrl + Shift + P` → `Wokwi: Manually Enter License Key`.
- **Lỗi `Error loading webview: ... Failed to register a ServiceWorker: InvalidStateError`:** Đóng hẳn IDE (tắt cả tiến trình nền trong Task Manager), xóa các thư mục cache `Service Worker`, `Cache`, `Code Cache`, `CachedData`, `GPUCache` trong `%APPDATA%\Code` (hoặc `%APPDATA%\Antigravity IDE` nếu dùng Antigravity IDE), rồi mở lại. Nếu vẫn gặp trên fork IDE, mở dự án bằng **VS Code** chính thức hoặc chạy trên `wokwi.com`.
- **Lỗi Wokwi báo thiếu `firmware.bin` / `firmware.elf`:** Chạy build lại ở Mục 5 (`.\.venv\Scripts\pio run` hoặc nút Build trong VS Code) để tạo thư mục `.pio/build/esp32doit-devkit-v1/`.
- **Lỗi `pio is not recognized`:** Chạy trực tiếp bằng `.\.venv\Scripts\pio run` hoặc `.\.venv\Scripts\python -m platformio run` (hoặc `& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run` nếu cài qua VS Code Extension).
