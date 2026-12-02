# Hiệu chỉnh ngưỡng phân loại theo số đo thực tế

Tài liệu này ghi lại số đo và thiết lập của bản thử ngày 01/12/2026. Firmware nhánh `pegeatron/tung/02/12` dùng mốc dự phòng 89 mm, tự đo mặt băng khi khởi động nếu thiếu mốc đã cấu hình và bắt đầu dải L ở 28 mm. Đọc các mốc thực tế từ log `[TRAM1]` và `[TRAM2]` trước khi hiệu chỉnh trên máy. [Cấu hình firmware hiện tại](../main.cpp#L103)

## H0 và chiều cao vật

`H0` là khoảng cách từ ToF đến mặt băng trống, đo riêng cho từng trạm. `d` là khoảng cách từ ToF đến bề mặt vật. Firmware bỏ 20% mẫu ở mỗi đầu phiên đo theo thứ tự thu mẫu, loại mẫu lỗi rồi lấy trung vị `d_med`. Với hệ số mặc định `k = 1` và `c = 0`, chiều cao dùng để phân loại là `h = H0 - d_med`. [Thuật toán đo và phân loại](../sorter_core.h)

| Trạm | Dải khoảng cách trong log tham chiếu | H0 trung bình | Độ lệch chuẩn mẫu | H0 trong bản build |
| --- | --- | --- | --- | --- |
| 1 | 103–111 mm | 107,47 mm | 2,72 mm | **107 mm** |
| 2 | 102–108 mm | 105,53 mm | 1,85 mm | **106 mm** |

Mỗi trạm có 15 số đo trong log tham chiếu. Độ lệch chuẩn biểu thị mức dao động của những số đo đó. Một phần log trạm 2 có `LM2=0(V)`. Riêng 9 dòng sau khi `LM2` báo trống có trung bình 105,89 mm, vẫn làm tròn thành 106 mm.

`DEFAULT_H0_MM = 105` là giá trị dự phòng khi chưa có mốc riêng cho trạm. Firmware tự đo H0 lúc khởi động nếu thiếu một trong hai mốc cấu hình.

## Ngưỡng phát hiện và nhả vật

ToF bắt đầu đo khi có một mẫu hợp lệ thỏa `d < H0 - DETECT_DELTA`. Hai mẫu hợp lệ liên tiếp thỏa `d ≥ H0 - CLEAR_DELTA_MM` xác nhận vật đã rời vùng đo. Điều kiện này cũng mở khóa nếu trạm đang ở `WAIT_CLR`.

| Thông số | Trạm 1 | Trạm 2 |
| --- | --- | --- |
| Delta phát hiện | `DETECT_DELTA_MM = 10,0 mm` | `DETECT_DELTA_TRAM2_MM = 5,5 mm` |
| Bắt đầu đo với H0 hiện tại | `d < 97 mm` | `d < 100,5 mm`, tức `d ≤ 100 mm` với mẫu nguyên |
| Delta nhả | `CLEAR_DELTA_MM = 5,0 mm` | `CLEAR_DELTA_MM = 5,0 mm` |
| Ngưỡng xác nhận đã rời vùng đo | `d ≥ 102 mm` | `d ≥ 101 mm` |
| Số mẫu hợp lệ tối thiểu mỗi phiên | `MIN_VALID_SAMPLES = 5` | `MIN_VALID_SAMPLES = 5` |

Ngưỡng phát hiện dùng số đo tức thời để mở phiên. Ngưỡng phân loại dùng trung vị để quyết định kích cỡ sau khi đủ mẫu. `INVALID [st=1]` báo phiên có quá ít mẫu hợp lệ hoặc quá ít mẫu giữ lại sau khi lọc.

## Ngưỡng phân loại và lệnh gạt

| Loại | Dải chiều cao `h` | Trạm 1 | Trạm 2 |
| --- | --- | --- | --- |
| S | `10 ≤ h < 18 mm` ở trạm 1. `6 ≤ h < 18 mm` ở trạm 2 | Đi qua | Đẩy |
| M | `18 ≤ h < 25 mm` | Đi qua | Đi qua |
| L | `25 ≤ h ≤ 90 mm` | Đẩy | Báo bỏ lỡ |

`S_HEIGHT_MIN_MM = 10` và `S_HEIGHT_MIN_TRAM2_MM = 6` đặt cận dưới của S. `M_HEIGHT_MIN_MM = 18` là biên S/M. `M_HEIGHT_MAX_MM` dùng chung giá trị với `L_HEIGHT_MIN_MM = 25`, và thuật toán ưu tiên L tại đúng 25 mm. `L_HEIGHT_MAX_MM = 90` là cận trên của L. Các mẫu nằm ngoài các dải trên bị đánh dấu không hợp lệ.

- **Trạm 1, mẫu L.** Log có 19 số đo `d = 72–81 mm`, tương ứng `h = 26–35 mm`. Ngưỡng L giảm từ 28 xuống 25 mm để nhận cả số đo ở đầu thấp của dải. Cần thử vật M thực tế để xác nhận chiều cao đo vẫn dưới 25 mm.
- **Trạm 2, mẫu S.** Log có 14 số đo `d = 92–100 mm`, tương ứng `h = 6–14 mm`. Ngưỡng phát hiện cũ chỉ mở phiên ở `d < 96 mm` và cận S cũ là 10 mm. Hai ngưỡng mới bao phủ cả mẫu `d = 100 mm`. Khoảng cách giữa số đo S lớn nhất và mốc nhả chỉ **1 mm**, nên cần kiểm tra lại khi băng chạy ở tốc độ vận hành.

Firmware bật `use_ranges` và dùng bảng dải chiều cao trên. `THRESHOLD_SM_MM = 7` và `THRESHOLD_ML_MM = 20` thuộc chế độ phân loại hai ngưỡng. `SOLENOID_MAX_ON_MS = 600`, `SOLENOID_MIN_OFF_MS = 120` và `SOLENOID_RATED_DUTY = 0,25` là giới hạn cho nhánh solenoid. Hai trạm trong cấu hình hiện tại dùng servo kích theo LM393. [Cấu hình trạm](../main.cpp#L1394)

## Kiểm tra trên băng tải

1. Để cả hai vùng ToF trống. Gửi `s` qua Serial để xem H0 hiện hành. Bản build này dùng `H0=(107.0, 106.0)`. Khi đổi vị trí ToF hoặc mặt băng, gửi `c` lúc cả hai trạm trống để đo lại H0. Lệnh `c` cập nhật H0 trong RAM. Để giữ mốc qua lần khởi động, cấu hình `PEGATRON_REFERENCE_1_MM` và `PEGATRON_REFERENCE_2_MM` khi build. [Cấu hình lúc build](../dashboard/firmware/configure.cmake)
2. Chạy từng vật S, M và L qua cảm biến ở tốc độ vận hành. Với vật S ở trạm 2 và vật L ở trạm 1, kiểm tra log có `SIZE S -> DAY (PUSH)` hoặc `SIZE L -> DAY (PUSH)`, tín hiệu `DO=0 -> CO VAT` tại LM393 và log servo đẩy. Lệnh phân loại có thể được chốt tại LM393 nếu phiên đã đủ mẫu.
3. Sau mỗi lượt, xác nhận ToF trở về vùng nhả và trạng thái về `IDLE`. Nếu trạm 2 vẫn `WAIT_CLR` khi băng trống, kiểm tra H0 đang dùng và xem ToF có đạt hai mẫu liên tiếp từ `H0 - 5 mm` trở lên hay không. Với H0 bằng 106 mm, ngưỡng này là 101 mm.

Kiểm tra phần mềm đã xác nhận mẫu S ở `d = 100 mm` được xếp lệnh đẩy, mẫu M mô phỏng đi thẳng và dải băng trống tham chiếu của trạm 2 không mở phiên đo. Cần xác nhận lại kết quả khi chạy vật thật. [Ghi chú kiểm chứng](conflicts-and-bugs.md)
