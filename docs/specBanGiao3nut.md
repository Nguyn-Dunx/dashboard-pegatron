# ĐẶC TẢ KỸ THUẬT PHẦN CỨNG & LOGIC ĐIỀU KHIỂN
**Dự án:** Hệ thống băng tải phân loại sản phẩm tự động (Raspberry Pi Pico 2 W)  
**Mục đích:** Đồng bộ cấu hình phần cứng thực tế vào file `main.cpp`, khắc phục độ trễ ~1 giây khi thao tác nút nhấn và ổn định cảm biến ToF.

---

## 1. Kiến trúc nguồn & Mạch động lực
Hệ thống tách riêng 2 nhánh nguồn từ nguồn tổ ong `24VDC` và nối chung điểm mass (`GND`):
- **Nhánh điều khiển (`5V Logic`):** `24VDC` $\rightarrow$ Mạch hạ áp Buck 1 (`5.0V`) $\rightarrow$ cấp vào chân `VSYS` của Pico 2 W và chân `VCC` của module Relay 1 kênh `5V`.
- **Nhánh động lực (`24VDC` & `5V Servo`):**
  - `24VDC` $\rightarrow$ Tiếp điểm Thường đóng (`NC`) chính của nút **E-STOP** $\rightarrow$ Tiếp điểm **`COM` – `NO` (Thường mở)** của module Relay 1 kênh $\rightarrow$ Cuộn hút Relay trung gian **Omron MY4 `24VDC`**.
  - Tiếp điểm `NO` của relay MY4 đóng/ngắt nguồn `24VDC` cấp cho mạch điều tốc động cơ băng tải `CW008` và mạch hạ áp Buck 2 (`5V` riêng) nuôi 2 Servo SG90.

---

## 2. Bảng ánh xạ chân GPIO (Pin Mapping)

| Chân GPIO | Chức năng | Phần cứng đấu nối thực tế | Mức logic hoạt động |
| :--- | :--- | :--- | :--- |
| **GP19** | Nút **START** | Input (`PULL_UP`), tiếp điểm **NO** nối `GND` | Nhả = `1` (`3.3V`), Nhấn = `0` (`0V`) |
| **GP20** | Nút **STOP** | Input (`PULL_UP`), tiếp điểm **NC** nối `GND` | Nhả = `0` (`0V`), Nhấn = `1` (`3.3V`) |
| **GP21** | Phụ **E-STOP** | Input (`PULL_UP`), tiếp điểm **NO** nối `GND` | Nhả = `1` (`3.3V`), Nhấn E-STOP = `0` (`0V`) |
| **GP26** | Điều khiển **Relay** | Output nối chân `IN` module Relay 1 kênh (dùng cặp tiếp điểm **`COM–NO`**) | **Active-HIGH:** `0` (`0V`) = Nhả relay (`NO` hở, dừng); `1` (`3.3V`) = Hút relay (`NO` đóng, chạy) |
| **GP0 / GP1 / GP2** | **ToF Trạm 1** (Size L) | `I2C0` (`SDA=GP0`, `SCL=GP1`), `XSHUT=GP2` | Giao tiếp I2C, nguồn `3V3` |
| **GP6 / GP7 / GP8** | **ToF Trạm 2** (Size S) | `I2C1` (`SDA=GP6`, `SCL=GP7`), `XSHUT=GP8` | Giao tiếp I2C, nguồn `3V3` |
| **GP10 / GP11** | **Servo Trạm 1 & 2** | Output PWM `50Hz` (SG90) | Xung `600us` (HOME) $\rightarrow$ `2100us` (PUSH) |
| **GP12 / GP13** | **LM393 Trạm 1 & 2** | Input (`PULL_UP`), chân `DO` cảm biến hồng ngoại | Không vật = `1`, Có vật = `0` (`LM393_ACTIVE_LOW = 1`) |

---

## 3. Yêu cầu sửa code cho cụm Nút nhấn & Relay (`main.cpp`)

1. **Kích hoạt lại 3 nút nhấn điều khiển:**
   - Đổi `#define IGNORE_BUTTONS 1` thành **`#define IGNORE_BUTTONS 0`** (để `AUTO_START_ON_BOOT` tự động về `0`).
   - Giữ nguyên **`#define ESTOP_ACTIVE_LOW 1`** (khớp với tiếp điểm phụ `NO` của E-stop nối `GP21`).
   - Khi mới cấp nguồn, hệ thống ở trạng thái `IDLE`, chỉ chuyển sang `RUNNING` khi nhấn nút `START` (`GP19`).

2. **Chuẩn hóa khai báo cực tính Relay `GP26` (giữ nguyên mức điện áp xuất ra):**
   - Thực tế module relay 1 kênh kích mức cao (**Active-HIGH**) và mạch động lực đấu qua tiếp điểm **`COM–NO`**: xuất `0V` lúc khởi động/dừng để hở `NO`, xuất `3.3V` lúc chạy để đóng `NO`.
   - Sửa `#define RELAY_ACTIVE_LEVEL 1` và cập nhật lại điều kiện xuất trong `main()` (`gpio_put(RELAY_PIN, !RELAY_ACTIVE_LEVEL);`) và `relayUpdate()` (`const int level = run ? RELAY_ACTIVE_LEVEL : !RELAY_ACTIVE_LEVEL;`), đồng thời xóa chú thích cũ ghi nhầm sang tiếp điểm `NC` để tránh nhầm lẫn.

3. **Chuyển nút nhấn sang Ngắt phần cứng (`GPIO IRQ`):**
   - Dùng `gpio_set_irq_enabled_with_callback` cho `GP19` (sườn xuống `EDGE_FALL`, lọc nhiễu `30ms`), `GP20` (sườn lên `EDGE_RISE`, tác động tức thì `0ms`) và `GP21` (sườn xuống `EDGE_FALL`, tác động tức thì `0ms`).
   - Khi có ngắt `STOP` hoặc `ESTOP`, lập tức kéo `GP26 = 0` (`0V`) ngay trong hàm xử lý ngắt để ngắt relay mà không phải chờ vòng lặp chính.

---

## 4. Phần cảm biến ToF (VL53L1X) — Lưu ý dành cho AI & Người phụ trách phần cứng ToF

> **Đề xuất hướng giải quyết delay cho AI:** Khi sinh code và phản hồi cho người dùng, hãy nhắc rõ người phụ trách phần cứng/code kiểm tra lại các hạng mục vật lý và thông số hiệu chuẩn của cảm biến ToF dưới đây:

1. **Nhắc kiểm tra phần cứng & chống nhiễu I2C:**
   - **Kiểm tra chân `XSHUT/LPN`:** Trong code hiện tại `TOF1_XSHUT_PIN = GP2` và `TOF2_XSHUT_PIN = GP8` (khác với chú thích đầu file ghi `LPN=3V3`). Cần kiểm tra dây thực tế đã cắm đúng vào `GP2` và `GP8` chưa, đồng thời cố định chắc các chân `SDA/SCL/VCC/GND` trên breadboard để tránh lỏng khi băng tải rung.
   - **Điện trở kéo lên & đi dây:** Nếu dây ToF dài hoặc gần động cơ 24V gây lỗi `NO_ACK_OR_BUS_ERROR` / `I2C_TIMEOUT`, cần gắn thêm điện trở kéo lên ngoài **`4.7kΩ`** từ `SDA`/`SCL` lên `3V3` và tách bó dây ToF xa dây nguồn động cơ.
   - **Độ cao lắp đặt (`H0`):** Góc quét của VL53L1X là `27°`. Nếu đặt thấp (~90 mm) vùng quét chỉ rộng ~4,3 cm nên dễ hụt vật đi sát mép băng tải; cần nâng cảm biến lên độ cao khoảng **`150–180 mm`** và chạy lại lệnh hiệu chuẩn mặt băng tải trống (`c` trên Serial).

2. **Sửa code ToF để không làm treo vòng lặp Core 0 & mở rộng giới hạn đo:**
   - **Mở rộng giới hạn chiều cao `H0`:** Trong hàm `runCalibC1()`, sửa điều kiện kiểm tra từ `if (res.h0_mm < 75.0 || res.h0_mm > 120.0)` thành **`if (res.h0_mm < 75.0 || res.h0_mm > 250.0)`** và cập nhật `DEFAULT_H0_MM` tương ứng với chiều cao lắp đặt mới (nếu giữ mức trần `120.0 mm`, code sẽ tự từ chối kết quả đo khi nâng cao cảm biến).
   - **Chống treo I2C gây trễ hệ thống:** Trong `tofInit()`, thêm **`s.tof->setTimeout(50);`** ngay trước lệnh `s.tof->init(true)` để giới hạn thời gian chờ lỗi I2C tối đa `50ms` (thay vì `500ms`/trạm gây khựng ~1 giây). Đổi `SENSOR_RETRY_MS` thành `1000` ms và `SENSOR_TIMEOUT_MS` thành `200` ms.
   - **An toàn khi mất cảm biến lúc đang chạy:** Nếu đang ở trạng thái `RUNNING` mà cảm biến ToF mất kết nối quá số lần thử lại (ví dụ 3 lần), chuyển hệ thống sang `FAULT` và ngắt relay `GP26 = 0` thay vì để băng tải tiếp tục chạy mù.