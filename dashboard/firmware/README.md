# Tích hợp Pico 2 W với dashboard

Build firmware từ thư mục gốc của repo. Bản tích hợp dùng hai ToF VL53L1X, servo ở hai trạm và cụm nút START/STOP/E‑STOP với relay GP26 theo nhánh `pegeatron/tung/02/12`. Lõi 0 điều khiển máy. Lõi 1 xử lý kết nối Wi‑Fi và MQTT và nhận bản sao trạng thái qua hàng đợi. [Mã firmware](../../main.cpp) · [Nút nhấn và relay](../../control_panel.h)

`BangTaiPhanLoai.patch` lưu bản tích hợp giám sát thế hệ đầu. Hướng dẫn build bên dưới dùng mã nguồn đã tích hợp sẵn trong repo này.

## Build, nạp và đổi mạng

Trên Windows, dùng `run-dashboard.bat --pico` rồi tạo UF2 trong **Wi‑Fi** hoặc **Log & Build**. [Hướng dẫn nạp và đổi mạng Wi‑Fi](../../docs/huong-dan-dashboard.md)

Có thể build trực tiếp bằng Pico SDK 2.3.1 có CYW43/lwIP, toolchain ARM, CMake và Ninja. Chạy trong thư mục gốc của repo.

```powershell
$env:PICO_SDK_PATH = '<thư mục Pico SDK>'
$env:PEGATRON_WIFI_SSID = '<tên Wi-Fi 2,4 GHz>'
$pegatronWifiKey = Read-Host 'Mật khẩu Wi-Fi' -AsSecureString
$env:PEGATRON_WIFI_PASSWORD = [System.Net.NetworkCredential]::new('', $pegatronWifiKey).Password
$env:PEGATRON_BROKER_IPV4 = '<IPv4 LAN của broker>'
$env:PEGATRON_MQTT_PORT = '1883'
$env:PEGATRON_MQTT_PASSWORD = ''
cmake -S . -B build -G Ninja -DPICO_BOARD=pico2_w
cmake --build build
```

`PEGATRON_MQTT_PASSWORD` ở bước CMake là mật khẩu broker của tài khoản `pico-01`. Để trống nếu dùng aMQTT từ launcher. Khi build bằng dashboard, đặt cùng giá trị qua `PEGATRON_FIRMWARE_MQTT_PASSWORD` để tách tài khoản Pico và backend. CMake tạo `pegatron_local_config.h` trong thư mục build.

File đầu ra của các lệnh trên là `build/BangTaiPhanLoai.uf2`. Có thể thêm `-DPEGATRON_REFERENCE_1_MM=<mm>` và `-DPEGATRON_REFERENCE_2_MM=<mm>` khi configure nếu đã đo mốc mặt băng. Nếu thiếu mốc, firmware hiệu chỉnh lúc khởi động. Giữ file UF2 và header được tạo trong nhóm vận hành vì có chứa mật khẩu.

## MQTT v1

Topic gốc là `pegatron/v1/pico-01/`. Định dạng chính xác, đơn vị và trường bắt buộc được định nghĩa trong `../protocol.py`. Thiết bị phát `availability` QoS 1 retain, đăng ký Last Will offline cùng `link_id`. Telemetry dùng QoS 0 không retain, gửi khoảng một lần mỗi giây và khi chế độ/lỗi đổi. Các sự kiện dùng QoS 1 không retain. `boot_id` thay đổi khi Pico khởi động và `link_id` thay đổi khi MQTT kết nối lại.

Firmware nhận lệnh `ENABLE_SORTING`, `PAUSE_SORTING` và `TEST_PUSHER` trên `command`, xác thực `link_id`, `control_epoch`, tuổi lệnh (≤ 5 s theo uptime) và chống lặp `request_id` ở lõi mạng, rồi chuyển qua hàng đợi sang lõi điều khiển. Lõi điều khiển kiểm tra nút vật lý và trạng thái máy, sau đó trả `ack` kèm chế độ đọc lại. `CALIBRATE_TOF` trả `NOT_SUPPORTED`. Launcher ở chế độ Pico thật đặt `PEGATRON_HARDWARE_CONTROL=1` và `PEGATRON_ESTOP_ABSENT=0`. [Tài liệu điều khiển và MQTT](../../docs/dashboard.md)
