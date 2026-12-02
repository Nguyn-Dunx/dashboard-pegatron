# Hướng dẫn sử dụng dashboard PEGATRON

Dashboard chạy trên laptop Windows. File `run-dashboard.bat` mở backend FastAPI và broker aMQTT. Pico kết nối broker bằng IPv4 của laptop trên mạng LAN, cổng TCP mặc định `1883`. Trên laptop, mở giao diện tại [127.0.0.1:8000](http://127.0.0.1:8000/).

## 1. Mở dashboard

1. Lần đầu, cài **Python 3.12** và kết nối Internet để file `.bat` cài các gói vào `dashboard/.venv`.
2. Nhấp đúp **`run-dashboard.bat`** ở thư mục gốc.
3. Chọn **1** để chạy giả lập hoặc **2** để kết nối Pico thật qua Wi‑Fi. Ở câu hỏi cổng USB, nhấn **Enter** nếu chỉ dùng Wi‑Fi. Nếu muốn đọc log USB, nhập cổng của Pico trong Device Manager, ví dụ `COM6`.
4. Giữ cửa sổ launcher mở trong lúc dùng. Nhấn **Ctrl+C** trong cửa sổ đó để dừng.

Có thể chọn chế độ trực tiếp trong PowerShell tại thư mục gốc.

```powershell
.\run-dashboard.bat --sim
.\run-dashboard.bat --pico
.\run-dashboard.bat --pico --com COM6
```

Nếu dashboard đã mở đúng chế độ, launcher mở lại trang hiện có. Khi đổi giữa giả lập và Pico thật, dừng phiên đang chạy trước. Sau khi đã cài phụ thuộc, giả lập và dashboard hoạt động trong mạng nội bộ.

Nếu cần cài thủ công một lần:

```powershell
py -3.12 -m venv .\dashboard\.venv
.\dashboard\.venv\Scripts\python.exe -m pip install -r .\dashboard\requirements-test.txt
.\run-dashboard.bat --sim
```

## 2. Chạy một buổi phân loại

1. Trong **Tổng quan**, kiểm tra **Thiết bị trực tuyến** và **Broker đã kết nối**. Nhãn **GIẢ LẬP** trên thanh đầu trang phân biệt phiên thử với `pico-01`.
2. Đặt tên và bấm **Bắt đầu buổi chạy**. Đây là mốc bắt đầu ghi số đếm và thời gian.
3. Bấm **Bật phân loại**. Phản hồi bên dưới nút cho biết Pico đã thực hiện, từ chối hay chưa xác nhận. Lý do khóa nằm cạnh từng nút.
4. Theo dõi số S/M/L và hai trạm. **Trạm 1 gạt L**, **trạm 2 gạt S**, **M đi thẳng**. Số sản phẩm trên máy thật lấy từ bộ đếm firmware.
5. Bấm **Tạm dừng phân loại**, rồi **Kết thúc buổi chạy**. Vào **Lịch sử**, chọn buổi vừa chạy để xem số liệu và **Tải CSV**.

Khi giả lập báo cần cấp quyền lại, nhập `a` rồi Enter trong cửa sổ launcher. Sau đó có thể bấm **Bật phân loại** lần nữa.

**Thời gian phân loại** là thời gian ước tính từ các cặp mẫu telemetry liên tiếp trong buổi chạy khi máy ở chế độ phân loại. Đồng hồ bỏ qua khoảng ngắt kết nối và đứng khi máy tạm dừng. **Thời lượng buổi chạy** tính từ lúc mở đến lúc đóng buổi và bao gồm cả các lần dừng. Telemetry hiện có chưa cung cấp thời gian xử lý của từng hộp.

## 3. Nạp và kiểm tra Pico thật

1. Kết nối laptop vào mạng Pico sẽ dùng. Cấu hình đã thống nhất cho **Lab nghien cuu** dùng broker `192.168.0.200:1883`. Kiểm tra IPv4 của card Wi‑Fi bằng `ipconfig`. Nếu IP hiện tại khác, tạo UF2 theo mục 4.
2. Mở `run-dashboard.bat --pico` và kiểm tra **Broker đã kết nối** trong **Tổng quan**.
3. Giữ nút **BOOTSEL** khi cắm cáp USB dữ liệu của Pico vào laptop. Khi ổ **RP2350** xuất hiện, thả nút và chép `build-dashboard/BangTaiPhanLoai.uf2` vào ổ đó. Pico tự khởi động lại. `flash.bat` hiện lấy UF2 từ thư mục `build/` của CMake, nên với UF2 tải từ dashboard hãy chép đúng file ở `build-dashboard/`.
4. Chờ **Thiết bị trực tuyến** và số đo ToF cập nhật. Có thể rút USB nếu Pico có nguồn riêng. Nếu cần chẩn đoán từ USB, mở **Log & Build → Console Pico** rồi theo dõi `[NET]`, `[WIFI]` và `[MQTT]`.

Firmware tích hợp giữ cấu hình băng tải của nhánh `pegeatron/tung/02/12` (`4d71805`). Pico khởi động với phân loại tạm dừng, sử dụng nút START/STOP/E‑STOP tại máy và relay GP26. Trạm 1 gạt L, trạm 2 gạt S, M đi thẳng. Ngưỡng dùng để phân loại là số đo ToF sau hiệu chỉnh.

Trang **Cấu hình** lưu ngưỡng và thời gian đẩy trên laptop, rồi gửi `config/set` qua MQTT. Áp dụng các giá trị đó lên Pico cần serial bridge ở chế độ đầy đủ và Pico đang `IDLE`. Launcher mặc định chỉ thu log USB. Xác nhận giá trị trên Pico bằng `[CFG] OK` hoặc lệnh Serial `s`. [Tài liệu giao thức và điều khiển](dashboard.md)

## 4. Đổi sang mạng Wi‑Fi khác

1. Kết nối Windows vào mạng mới, rồi xem IPv4 của card **Wi‑Fi** bằng `ipconfig`. Điểm phát cần có băng tần **2,4 GHz** cho Pico 2 W, dùng WPA2‑Personal hoặc mạng mở. Hai thiết bị cần liên lạc được với nhau trong LAN.
2. Chạy `run-dashboard.bat --pico`. Mở **Wi‑Fi → Dùng chung Wi‑Fi máy tính** để tạo UF2 theo SSID và IPv4 của laptop. Nếu Windows báo không đọc được mật khẩu đã lưu, khi Pico ngoại tuyến chọn **Wi‑Fi → Quét lại**, chọn mạng mới, nhập mật khẩu rồi bấm **Kết nối**.
3. Đối chiếu địa chỉ broker hiển thị với IPv4 Wi‑Fi của laptop và cổng broker. Tải UF2 trong **Log & Build** rồi nạp theo mục 3. Dùng lại quy trình này nếu DHCP đổi IPv4 của laptop hoặc nếu đổi cổng MQTT.
4. Nếu Pico vẫn tới được **cùng địa chỉ và cổng broker** từ cả hai mạng, nút **Kết nối** khi Pico trực tuyến có thể đổi Wi‑Fi qua MQTT. Pico chỉ lưu mạng mới sau khi kết nối lại broker. Khi nạp UF2 với SSID, mật khẩu Wi‑Fi hoặc địa chỉ/cổng broker mới, Pico dùng cấu hình trong UF2. Bản này cũng dùng cấu hình trong UF2 ở lần nâng cấp từ định dạng lưu Wi‑Fi cũ.

### Cấu hình thủ công trước khi build

Nếu muốn nhập thông số bằng PowerShell và dùng nút **Log & Build → Build firmware**, đặt các biến này trong cùng cửa sổ trước khi chạy launcher. Dừng phiên dashboard đang chạy để phiên mới nhận các biến.

| Biến | Giá trị cần đặt |
| --- | --- |
| `PEGATRON_WIFI_SSID` | Tên mạng 2,4 GHz Pico sẽ dùng, đúng dấu cách và chữ hoa/thường. |
| `PEGATRON_WIFI_PASSWORD` | Mật khẩu Wi‑Fi mới. Để trống khi mạng mở. |
| `PEGATRON_BROKER_IPV4` | IPv4 LAN của máy chạy broker. Với launcher mặc định, dùng IPv4 Wi‑Fi của laptop. Khi đặt biến này, dashboard dùng IP đó cho các lượt tạo UF2 từ cửa sổ Wi‑Fi. |
| `PEGATRON_MQTT_PORT` | Cổng TCP của broker. Mặc định `1883`. Khi đổi cổng, dùng cùng giá trị cho launcher, firmware và Windows Firewall. |
| `PEGATRON_FIRMWARE_MQTT_PASSWORD` | Mật khẩu tài khoản MQTT `pico-01`. Để trống với broker aMQTT do launcher chạy. |

```powershell
$env:PEGATRON_WIFI_SSID = '<tên mạng mới>'
$pegatronWifiKey = Read-Host 'Mật khẩu Wi-Fi' -AsSecureString
$env:PEGATRON_WIFI_PASSWORD = [System.Net.NetworkCredential]::new('', $pegatronWifiKey).Password
$env:PEGATRON_BROKER_IPV4 = '<IPv4 laptop trên mạng mới>'
$env:PEGATRON_MQTT_PORT = '1883'
$env:PEGATRON_FIRMWARE_MQTT_PASSWORD = ''
.\run-dashboard.bat --pico
```

CMake tạo `pegatron_local_config.h` trong thư mục build từ các biến trên. `ENABLE_WIFI` mặc định là `1` và Pico khởi động phần mạng khi SSID có giá trị. UF2 đã cấu hình chứa thông tin truy cập Wi‑Fi, nên giữ trong nhóm vận hành.

Launcher đặt backend kết nối broker qua `127.0.0.1` và mở broker trên các địa chỉ IPv4 của laptop. Thiết bị giữ ID `pico-01` và topic `pegatron/v1/pico-01/…` khi đổi mạng. Nếu chạy Mosquitto riêng, cập nhật `listener` trong `dashboard/broker/mosquitto.conf` và đặt `PEGATRON_MQTT_HOST`, `PEGATRON_MQTT_PORT`, `PEGATRON_MQTT_USER`, `PEGATRON_MQTT_PASSWORD` cho backend theo broker đó. [Cấu hình Mosquitto](dashboard.md#32-broker)

Nếu `[WIFI]` đã báo `UP` mà MQTT chưa kết nối, từ một máy Windows khác trên cùng mạng chạy `Test-NetConnection <IPv4-laptop> -Port 1883`, thay IP và cổng bằng giá trị đang dùng. Kiểm tra quy tắc inbound TCP của broker trong Windows Firewall và tính năng cô lập thiết bị trên điểm phát nếu phép thử thất bại.

## 5. Log & Build

### Xem log USB

Mở **Log & Build → Console Pico**. Ô **Lọc dòng log** tìm trong 200 dòng gần nhất, ví dụ `[WIFI]`, `[MQTT]`, `TRAM1`, `LM393` hoặc `CFG`. Tắt **Bám cuối** để giữ vị trí khi đọc dòng cũ. Nếu console trống, kiểm tra đúng cổng COM và đóng Serial Monitor để nhả cổng cho launcher.

### Build firmware

1. Cài **Pico SDK 2.3.1**, toolchain ARM, **CMake** và **Ninja**. Dashboard nhận bộ công cụ đặt trong `build-dashboard/pico-toolchain/` theo cấu trúc của trình cài chính thức Raspberry Pi, hoặc bộ SDK của VS Code trong `~/.pico-sdk/`. CMake và Ninja trong `PATH` được ưu tiên. Với SDK tự cài, đặt `PICO_SDK_PATH` và nếu cần `PICO_TOOLCHAIN_PATH` trước khi mở launcher.
2. Vào **Log & Build → Build firmware** và bấm **Build firmware**. Có thể dùng nút này ngay trong chế độ giả lập và khi chưa cắm Pico.
3. Theo dõi trạng thái **Đang cấu hình**, **Đang biên dịch** và log CMake/Ninja. Nếu thiếu bộ công cụ hoặc CMake báo lỗi, sửa theo thông báo và bấm build lại.
4. Khi **Thành công**, chọn **Tải UF2** hoặc lấy `build-dashboard/BangTaiPhanLoai.uf2` trong repo. Để build kèm thông số mạng, dùng mục 4. Form **Cấu hình** trên web lưu giá trị vận hành riêng với thiết lập lúc biên dịch.

## Xử lý nhanh

| Hiện tượng | Cách kiểm tra |
| --- | --- |
| Launcher báo cổng bận | Dừng dashboard hoặc broker đang chạy. Các cổng mặc định là web `8000` và MQTT `1883`. |
| Broker đã kết nối, Pico ngoại tuyến | `[NET]` cho biết SSID và broker trong firmware. `[WIFI] AUTH_FAILED` gợi ý kiểm tra mật khẩu, `SSID_UNAVAILABLE` gợi ý kiểm tra SSID và băng tần 2,4 GHz. Khi `[WIFI] UP`, kiểm tra IP/cổng, firewall và log `[MQTT]`. |
| Có số liệu nhưng nút bị khóa | Đọc lý do ngay dưới nút, ví dụ dữ liệu cũ, điều kiện bảo trì hoặc quyền điều khiển tại máy. |
| Build báo thiếu công cụ | Cài bộ Pico SDK/CMake/Ninja rồi mở lại launcher để nhận `PATH` mới. |
| Build thất bại dù đã có UF2 cũ | Xem **Log CMake / Ninja**. Nút tải chỉ xuất hiện cho lượt build vừa thành công. |

## Kiểm thử tại máy phát triển

Từ thư mục gốc:

```powershell
Push-Location .\dashboard
.\.venv\Scripts\python.exe -m unittest discover -s tests -v
Pop-Location
```
