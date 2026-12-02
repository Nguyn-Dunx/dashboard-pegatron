# Dashboard điều khiển băng tải

Dashboard là trang web chạy trên laptop, theo dõi và điều khiển băng tải qua Wi‑Fi. Mã nguồn nằm ở thư mục `dashboard/`, firmware Pico nằm ở `main.cpp` và `dashboard/firmware/`. Các bước chạy `run-dashboard.bat`, nạp UF2 và đổi mạng có trong [hướng dẫn sử dụng dashboard](huong-dan-dashboard.md).

## 1. Cơ chế hoạt động

```
Trình duyệt ──HTTP──► FastAPI (app.py) ──MQTT──► Broker ◄──MQTT── Pico 2 W
 localhost:8000        + SQLite lưu lịch sử     laptop:1883       (lõi 1: mạng)
                                                                     │ hàng đợi
                                                                   Pico lõi 0: ToF, servo, relay
```

- **Pico lõi 0** đọc ToF và nút vật lý, phân loại, điều khiển servo và relay băng tải.
- **Pico lõi 1** chạy Wi‑Fi và MQTT. Nó nhận một bản sao trạng thái 100 ms/lần từ lõi 0 qua hàng đợi, gửi lên broker mỗi giây (và ngay khi chế độ/lỗi đổi).
- **Broker MQTT** chuyển tin giữa Pico và backend. Launcher chạy aMQTT. Nếu triển khai Mosquitto riêng, ACL giới hạn topic theo tài khoản.
- **Backend FastAPI** kiểm tra từng gói tin theo `dashboard/protocol.py`, lưu vào SQLite (`dashboard/data/<device>.sqlite3`), phục vụ giao diện và chuyển lệnh của bạn xuống Pico.
- Pico kiểm tra trạng thái máy và điều kiện từ nút vật lý trước khi thực hiện lệnh. START/STOP/E‑STOP tại máy hoạt động khi mạng gián đoạn.

### Topic MQTT (`pegatron/v1/pico-01/…`)

| Topic | Chiều | QoS | Nội dung |
| --- | --- | --- | --- |
| `availability` | Pico → web | 1, retain | `online`/`offline` kèm `link_id`. Last Will tự gửi `offline` khi mất kết nối |
| `telemetry` | Pico → web | 0 | Chế độ, khoảng cách ToF, số lần gạt, quyền điều khiển từng nút |
| `events` | Pico → web | 1 | Lỗi phát sinh/hết, đổi chế độ |
| `command` | web → Pico | 1 | Lệnh điều khiển |
| `wifi/request`, `wifi/result` | web ↔ Pico | 1 | Quét và đổi Wi‑Fi (mục 4) |
| `ack` | Pico → web | 1 | Kết quả lệnh: `executed` hoặc `rejected` kèm lý do |

Định dạng chính xác của từng trường: `dashboard/protocol.py`.

## 2. Điều khiển được gì

| Nút | Lệnh | Pico làm gì | Từ chối khi |
| --- | --- | --- | --- |
| Bật phân loại | `ENABLE_SORTING` | Bật chế độ phân loại và relay băng tải khi điều kiện tại máy cho phép | `ALREADY_SORTING`, `STOP_ACTIVE`, `ESTOP_ACTIVE` |
| Tạm dừng phân loại | `PAUSE_SORTING` | Đưa máy về tạm dừng, nhả relay, xóa hàng đợi gạt | `ALREADY_PAUSED` |
| Thử bộ đẩy 1/2 | `TEST_PUSHER` | Chạy thử một lần servo tại trạm | đang phân loại (`SORTING_ACTIVE`), ToF lỗi, trạm bận, STOP/E‑STOP tác động |
| Hiệu chỉnh ToF | `CALIBRATE_TOF` | Chưa hỗ trợ trên firmware C++ | luôn `NOT_SUPPORTED` |

Pico khởi động với phân loại tạm dừng (`AUTO_START_ON_BOOT=0`). Tạm dừng phân loại trước khi thử bộ đẩy.

### Các lớp kiểm tra một lệnh đi qua

1. Trình duyệt → backend: chỉ nhận cùng origin, host `localhost`/`127.0.0.1`.
2. Backend: telemetry còn mới (≤ 3 s), không bị khóa, quyền nút đang là `OK`, không có lệnh cùng loại đang chờ.
3. Với cấu hình Mosquitto ở mục 3.2, ACL cấp quyền ghi `command` cho `dashboard` và quyền nhận cho `pico-01`.
4. Pico lõi mạng: đúng `link_id` của phiên MQTT hiện tại, `control_epoch` khớp, lệnh không cũ quá 5 s theo uptime Pico, không trùng `request_id` đã xử lý.
5. Pico lõi điều khiển: kiểm tra lại quyền theo trạng thái thật rồi mới làm, sau đó gửi `ack` kèm chế độ đọc lại sau khi làm.

Nếu `ack` không về trong 5 s, lệnh hiển thị là không xác nhận. Đừng bấm lặp; xem trạng thái thật trên băng tải/Serial.

## 3. Kết nối từ đầu

Mục 3.1–3.4 dành cho triển khai Mosquitto riêng. Chế độ `run-dashboard.bat --pico` có broker aMQTT đi kèm. [Thao tác trên laptop Windows](huong-dan-dashboard.md#1-mở-dashboard)

### 3.1 Cài đặt một lần

- Python 3.12, Mosquitto (cung cấp `mosquitto` và `mosquitto_passwd`).
- Pico SDK 2.3.1 + toolchain ARM (VS Code Pico extension đã cài sẵn ở `~/.pico-sdk`).

```powershell
cd dashboard
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r requirements.txt
```

### 3.2 Broker

Tạo tài khoản (lần đầu dùng `-c`, các lần sau bỏ `-c`):

```powershell
mosquitto_passwd -c broker/passwords dashboard
mosquitto_passwd broker/passwords pico-01
```

Sửa `broker/mosquitto.conf`: đổi `listener 1883 127.0.0.1` thành `listener 1883 <IPv4 laptop>` (IP của laptop trên Wi‑Fi 2,4 GHz mà Pico dùng). Mở Windows Firewall cho TCP 1883 chỉ với subnet đó. Chạy từ thư mục `dashboard`:

```powershell
mosquitto -c broker/mosquitto.conf -v
```

`broker/acl` đã mở sẵn quyền `command`/`ack` cho `pico-01`.

### 3.3 Build và nạp firmware

Từ thư mục gốc của repo, đặt thông số Wi‑Fi và broker trong phiên PowerShell dùng để chạy CMake. Đặt `PEGATRON_MQTT_PASSWORD` theo tài khoản Pico khi build CMake trực tiếp. Nếu build trong dashboard, đặt mật khẩu đó qua `PEGATRON_FIRMWARE_MQTT_PASSWORD`. [Lệnh build bằng CMake](../dashboard/firmware/README.md#build-nạp-và-đổi-mạng)

```powershell
$env:PEGATRON_WIFI_SSID = '<tên Wi-Fi>'
$env:PEGATRON_WIFI_PASSWORD = '<mật khẩu Wi-Fi>'
$env:PEGATRON_BROKER_IPV4 = '<IPv4 laptop>'
$env:PEGATRON_MQTT_PORT = '1883'
$env:PEGATRON_MQTT_PASSWORD = '<mật khẩu pico-01 đã tạo ở 3.2>'
```

Chạy task **Compile Project** của VS Code (hoặc `cmake -S . -B build -G Ninja -DPICO_BOARD=pico2_w` rồi `cmake --build build`). Giữ BOOTSEL, cắm Pico, chép `build/BangTaiPhanLoai.uf2` vào ổ đĩa mới. Nếu `PEGATRON_WIFI_SSID` để trống, firmware chạy như bản cũ, không dùng mạng.

Nếu đã đo mặt băng trống, có thể cấu hình `-DPEGATRON_REFERENCE_1_MM=<mm> -DPEGATRON_REFERENCE_2_MM=<mm>`. Khi thiếu mốc, firmware hiệu chỉnh lúc khởi động.

### 3.4 Chạy backend và mở web

```powershell
cd dashboard
$env:PEGATRON_DEVICE_ID = 'pico-01'
$env:PEGATRON_MQTT_HOST = '<IPv4 laptop>'
$env:PEGATRON_MQTT_PORT = '1883'
$env:PEGATRON_MQTT_USER = 'dashboard'
$env:PEGATRON_MQTT_PASSWORD = '<mật khẩu dashboard>'
$env:PEGATRON_HARDWARE_CONTROL = '1'   # cho phép gửi lệnh tới máy thật
$env:PEGATRON_ESTOP_ABSENT = '0'       # máy có đầu vào E-STOP
.\.venv\Scripts\python.exe -m uvicorn app:app --host 127.0.0.1 --port 8000
```

Khi kết nối thành công, trang hiện **Thiết bị trực tuyến** và cập nhật số liệu ToF. [Mở dashboard](http://127.0.0.1:8000/)

| Biến môi trường | Ý nghĩa |
| --- | --- |
| `PEGATRON_DEVICE_ID` | `pico-01` cho máy thật, `sorter-sim` (mặc định) cho giả lập |
| `PEGATRON_MQTT_HOST` / `PORT` / `USER` / `PASSWORD` | Địa chỉ và tài khoản broker |
| `PEGATRON_HARDWARE_CONTROL` | `1` mới cho gửi lệnh tới máy thật; mặc định chỉ giám sát |
| `PEGATRON_ESTOP_ABSENT` | `0` cho máy hiện tại, backend yêu cầu firmware báo trạng thái E‑STOP |
| `PEGATRON_DB` | Tệp SQLite riêng |

### 3.5 Thử không cần phần cứng

```powershell
.\.venv\Scripts\python.exe broker/dev_broker.py          # cửa sổ 1
.\.venv\Scripts\python.exe -m uvicorn app:app --host 127.0.0.1 --port 8000   # cửa sổ 2
.\.venv\Scripts\python.exe simulator.py --interactive    # cửa sổ 3
```

Giả lập dùng `PEGATRON_DEVICE_ID=sorter-sim` (mặc định) và có nhãn **GIẢ LẬP** trên web. Kiểm thử tự động: `.\.venv\Scripts\python.exe -m unittest discover -s tests`.

## 4. Đổi Wi‑Fi của Pico từ web

Bấm biểu tượng Wi‑Fi ở góc phải thanh đầu trang: web nhờ Pico quét mạng, hiện danh sách theo độ mạnh tín hiệu, chọn mạng, nhập mật khẩu rồi bấm **Kết nối**. Mạng mở (không khóa) không cần mật khẩu.

Luồng chạy qua MQTT, topic `pegatron/v1/pico-01/wifi/request` (web → Pico) và `wifi/result` (Pico → web):

1. Quét: Pico quét ngay cả khi đang online, trả tối đa 12 mạng mạnh nhất, mỗi tên một dòng.
2. Kết nối: Pico nhớ mạng cũ, rời mạng, vào mạng mới rồi nối lại MQTT. Trong lúc này thiết bị ngoại tuyến vài giây.
3. Chỉ khi **MQTT online trên mạng mới** (tối đa 25 giây) Pico mới lưu tên mạng và mật khẩu vào flash (sector cuối). Pico giữ lựa chọn này qua các lần khởi động. Khi nạp UF2 có SSID, mật khẩu Wi‑Fi hoặc broker IP/cổng khác, firmware dùng thiết lập của UF2 mới.
4. Nếu sai mật khẩu (`WIFI_FAILED`) hoặc vào được mạng nhưng không thấy broker (`BROKER_UNREACHABLE`), Pico quay về mạng cũ và báo lỗi lên web. Flash không bị ghi.

**Điều kiện:**
- Đổi qua MQTT cần Pico đang online và truy cập được cùng địa chỉ broker từ mạng mới. Khi SSID hoặc địa chỉ broker đổi, có thể tạo UF2 mới ngay từ dashboard. [Các bước đổi mạng](huong-dan-dashboard.md#4-đổi-sang-mạng-wi-fi-khác)
- Chỉ WPA/WPA2‑PSK và mạng mở. Không hỗ trợ WPA3‑only hoặc mạng doanh nghiệp.
- Mật khẩu đi qua MQTT không mã hóa trong LAN và lưu nguyên văn trong flash Pico. Backend không ghi mật khẩu vào SQLite hay log.
- Lúc lưu, flash tạm dừng lõi điều khiển vài chục ms. Nên tạm dừng phân loại trước khi đổi mạng.
- Chế độ giả lập quét các mạng từ Windows.

## 5. Dùng dashboard

1. Bắt đầu một **buổi chạy** (đặt tên) để số S/M/L và lịch sử được ghi theo buổi.
2. **Bật phân loại**. Trạm 1 gạt L, trạm 2 gạt S, M đi thẳng.
3. **Tạm dừng phân loại** để dừng gạt; tải CSV của buổi chạy khi xong.
4. Số khay S/M/L lấy từ luồng đếm của firmware. Số lần gạt theo trạm lấy từ lượt tác động servo.

## 6. Xử lý sự cố

| Triệu chứng | Nguyên nhân thường gặp |
| --- | --- |
| Web báo **Ngoại tuyến**, LED Pico nháy | Sai SSID/mật khẩu, laptop và Pico khác mạng, Firewall chặn 1883, broker vẫn nghe `127.0.0.1` |
| Pico online nhưng nút xám `MONITOR_ONLY` | Chưa đặt `PEGATRON_HARDWARE_CONTROL=1` |
| Nút xám `ESTOP_UNKNOWN` | Firmware đang chạy chưa gửi trạng thái E‑STOP. Kiểm tra phiên bản UF2 và telemetry. |
| Lệnh bị `STALE_COMMAND` | Lệnh đến Pico sau hơn 5 s (theo uptime Pico) vì mạng trễ; bấm lại |
| Lệnh `LINK_MISMATCH` | Pico vừa nối lại MQTT; đợi telemetry mới rồi bấm lại |
| Không có `ack`, lệnh không xác nhận | Pico chưa subscribe `command` (ACL sai: kiểm tra `broker/acl` và khởi động lại Mosquitto) |
| Đổi Wi‑Fi báo `BROKER_UNREACHABLE` | Laptop chưa ở mạng mới, hoặc broker chưa nghe trên IP laptop của mạng đó |
| Không thấy khoảng cách ToF | Xem [debug-cam-bien.md](debug-cam-bien.md) |

## 7. Giới hạn đã biết

- HOME chưa có cảm biến xác nhận. Số đếm khay do firmware tính theo luồng phân loại.
- Hiệu chỉnh ToF diễn ra lúc khởi động hoặc dùng mốc mặt băng đã đo và cấu hình lúc build.
- MQTT chạy TCP thuần trong mạng LAN riêng, mật khẩu nằm trong file firmware. Không dùng trên mạng công cộng.
- Khoảng 100 ms trễ giữa trạng thái thật và telemetry; `ack` mang chế độ đọc lại ngay sau khi làm.
- Chưa thử trên phần cứng thật trong phiên này; build đã qua, logic lệnh chưa chạy trên Pico.
