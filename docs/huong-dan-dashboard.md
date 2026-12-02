# Hướng dẫn sử dụng dashboard PEGATRON

Dashboard chạy trên laptop Windows. File `run-dashboard.bat` mở backend FastAPI, broker aMQTT và nguồn dữ liệu đã chọn. Trình duyệt mở tại [127.0.0.1:8000](http://127.0.0.1:8000/), còn Pico và backend dùng broker trên laptop qua TCP cổng `1883`.

## 1. Mở dashboard

1. Lần đầu, cài **Python 3.12** và kết nối Internet để file `.bat` cài các gói vào `dashboard/.venv`.
2. Nhấp đúp **`run-dashboard.bat`** ở thư mục gốc.
3. Nhấn **Enter** hoặc chọn **1** để chạy giả lập. Chọn **2** để chạy Pico thật, rồi nhập cổng USB trong Device Manager, ví dụ `COM6`.
4. Giữ cửa sổ launcher mở trong lúc dùng. Nhấn **Ctrl+C** trong cửa sổ đó để dừng.

Có thể chọn chế độ trực tiếp trong PowerShell tại thư mục gốc:

```powershell
.\run-dashboard.bat --sim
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

## 3. Kết nối máy thật

- Laptop và Pico cần cùng mạng Wi-Fi 2,4 GHz. Firmware phải bật `ENABLE_WIFI=1` và dùng IPv4 LAN của laptop làm địa chỉ broker. Launcher cấu hình broker aMQTT cho mạng demo và giữ trang dashboard trên localhost.
- USB dùng để đọc **Console Pico**. Wi-Fi/MQTT dùng cho trạng thái thiết bị và lệnh web. Có log USB trong lúc trạng thái báo ngoại tuyến thường có nghĩa là Pico chưa kết nối broker.
- Dùng **Wi-Fi** trên thanh đầu trang để xem nguồn quét hiện tại. Ở chế độ giả lập, danh sách đến từ card Wi-Fi Windows.
- **Dùng chung Wi-Fi máy tính** tạo UF2 có bật Wi-Fi để nạp vào Pico. Nút này dùng cùng bộ công cụ với **Log & Build** và đặt đầu ra trong `build-dashboard/`. Với Pico đã vào mạng và đang báo **Thiết bị trực tuyến**, có thể vận hành ngay từ **Tổng quan**.
- Trang **Cấu hình** lưu ngưỡng và thời gian đẩy trên laptop, rồi gửi `config/set` qua MQTT. Đường áp dụng hiện có cần serial bridge ở chế độ đầy đủ và Pico đang `IDLE`. Launcher mặc định mở Console ở chế độ thu log. Dùng `[CFG] OK` hoặc lệnh Serial `s` để xác nhận giá trị trên Pico.

Xem thêm [cấu hình MQTT cho máy thật](dashboard.md) và [hiệu chỉnh ngưỡng theo số đo](hieu-chinh-nguong-phan-loai.md).

## 4. Log & Build

### Xem log USB

Mở **Log & Build → Console Pico**. Ô **Lọc dòng log** tìm trong 200 dòng gần nhất, ví dụ `TRAM1`, `LM393` hoặc `CFG`. Tắt **Bám cuối** để giữ vị trí khi đọc dòng cũ. Nếu console trống, kiểm tra đúng cổng COM và đóng Serial Monitor để nhả cổng cho launcher.

### Build firmware

1. Cài **Pico SDK 2.3.1**, toolchain ARM, **CMake** và **Ninja**. Dashboard nhận bộ công cụ đặt trong `build-dashboard/pico-toolchain/` theo cấu trúc của trình cài chính thức Raspberry Pi, hoặc bộ SDK của VS Code trong `~/.pico-sdk/`. CMake và Ninja trong `PATH` được ưu tiên. Với SDK tự cài, đặt `PICO_SDK_PATH` và nếu cần `PICO_TOOLCHAIN_PATH` trước khi mở launcher.
2. Vào **Log & Build → Build firmware** và bấm **Build firmware**. Có thể dùng nút này ngay trong chế độ giả lập và khi chưa cắm Pico.
3. Theo dõi trạng thái **Đang cấu hình**, **Đang biên dịch** và log CMake/Ninja. Nếu thiếu bộ công cụ hoặc CMake báo lỗi, sửa theo thông báo và bấm build lại.
4. Khi **Thành công**, chọn **Tải UF2** hoặc lấy `build-dashboard/BangTaiPhanLoai.uf2` trong repo. Muốn nạp file này, đưa Pico vào BOOTSEL và chép UF2 vào ổ của Pico. `flash.bat` hiện dùng đầu ra ở thư mục `build/`.

Build trong dashboard dùng mã nguồn và thiết lập build hiện tại. Form ngưỡng trên web lưu **cấu hình lúc chạy** riêng. Nếu cần cấp cấu hình Wi-Fi cho firmware lúc build, đặt các biến `PEGATRON_WIFI_SSID`, `PEGATRON_WIFI_PASSWORD`, `PEGATRON_BROKER_IPV4` và `PEGATRON_FIRMWARE_MQTT_PASSWORD` trong cùng phiên PowerShell đã mở launcher. Trường mật khẩu dành cho firmware là của tài khoản Pico. Mã nguồn hiện mặc định `ENABLE_WIFI=0`.

## Xử lý nhanh

| Hiện tượng | Cách kiểm tra |
| --- | --- |
| Launcher báo cổng bận | Dừng dashboard hoặc broker đang chạy. Các cổng mặc định là web `8000` và MQTT `1883`. |
| Broker đã kết nối, Pico ngoại tuyến | Kiểm tra Wi-Fi, địa chỉ IPv4 laptop trong firmware, `ENABLE_WIFI` và cổng `1883` trong Windows Firewall. |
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
