# Plan: Phân hệ dashboard điều khiển firmware (chỉnh thông số → build → nạp → giám sát)

Ngày lập: 2026-12-01 · Căn cứ: [phan-tich-thiet-ke-he-thong.md](phan-tich-thiet-ke-he-thong.md) §6–§8, [dashboard.md](dashboard.md), `main.cpp`, `flash.bat`, `dashboard/app.py`.

## 0. Bắt buộc với người code: làm trên nhánh riêng, không đụng code phần cứng

Code phần cứng (`main.cpp`, `sorter_core.h`, `station1_servo_trial*`, `vl53l4cd.*`, `CMakeLists.txt`, `dashboard/serial_bridge.py`) đang được sửa trên nhánh `1/12` và còn nhiều thay đổi chưa commit. Phân hệ này phải làm độc lập:

```powershell
cd D:\workspace\Pegatron\BangTaiPhanLoai
git fetch origin
# Nhánh feat/dashboard-fw-control đã được tạo sẵn từ commit chứa plan này.
# Dùng worktree riêng để KHÔNG checkout đè lên thư mục đang làm phần cứng:
git worktree add ..\BangTaiPhanLoai-dashboard feat/dashboard-fw-control
cd ..\BangTaiPhanLoai-dashboard
```

Quy tắc trên nhánh:

| Quy tắc | Lý do |
| --- | --- |
| Chỉ sửa trong `dashboard/` (trừ `serial_bridge.py`), thêm `docs/` của phân hệ, và `.gitignore` | Tránh conflict với nhánh phần cứng |
| Không sửa `main.cpp`, trừ **một** commit riêng ở Giai đoạn 1 (chỉ thêm `#ifndef`), tách PR riêng, merge vào nhánh phần cứng trước | Thay đổi nhỏ, cơ học, dễ review; nhánh phần cứng rebase một lần là xong |
| Không sửa `serial_bridge.py` cho tới khi nhánh phần cứng commit file này | Đang có thay đổi chưa commit, chắc chắn conflict |
| Build vào thư mục `build-dashboard/`, không dùng `build/` | `build/` là của người làm phần cứng; dùng chung sẽ ghi đè UF2 của nhau |
| Không commit `build-dashboard/`, `*.uf2`, `dashboard/data/*.sqlite3`, log, ảnh chụp | Quy ước repo, xem `.gitignore` |
| `git add <file cụ thể>`, kiểm tra `git diff --staged --stat` trước khi commit | Không lẫn file phần cứng |
| Rebase lên `1/12` (hoặc `main`) mỗi khi nhánh phần cứng có commit mới | Phát hiện conflict sớm |

## 1. Mục tiêu và phạm vi

Từ trình duyệt, người vận hành có thể:

1. **Chỉnh thông số chạy ngay (không build)**: khoảng L/M, thời gian đẩy, `min_off`. Đã có sẵn qua lệnh serial `k …` / MQTT `config` (`main.cpp:1215`, `serial_bridge.format_config_command`). Firmware chỉ nhận khi IDLE (D-18). Phân hệ chỉ cần hiển thị đúng và không làm lại.
2. **Chỉnh thông số biên dịch (`#define` trong `main.cpp:98-140`)**: xung servo, thời gian đẩy/thu, LM393, timeout cảm biến, `BELT_CLEAR_MIN_MM`, `DEBOUNCE_COUNT`, `DEFAULT_H0_MM`, `IGNORE_BUTTONS`, `ENABLE_WIFI`… Sau đó **build** và **nạp** thẳng xuống Pico từ web.
3. **Xem dữ liệu**: telemetry/phân loại hiện có, cộng thêm trạng thái job build/nạp, log build trực tiếp, và *xác minh firmware trên Pico đúng bộ thông số vừa nạp*.

Ngoài phạm vi: sửa thuật toán, sửa source `main.cpp` bằng regex hoặc chỉnh text tự do, nạp từ xa qua Wi‑Fi (OTA), đăng nhập nhiều người dùng (§7.4 thiết kế gốc). Dashboard chỉ chạy trên laptop nối USB với Pico.

## 2. Kiến trúc

```
Trình duyệt ──HTTP/SSE──► FastAPI app.py ──► dashboard/firmware_job.py
                                               │ 1. kiểm tra JSON theo whitelist (min/max)
                                               │ 2. sinh build-dashboard/dashboard_params.h
                                               │ 3. cmake --build build-dashboard --target BangTaiPhanLoai
                                               │ 4. đóng cổng COM của serial bridge
                                               │ 5. picotool load -f -x   (lỗi → objcopy UF2 + copy ổ BOOTSEL)
                                               │ 6. mở lại COM, chờ dòng "[PARAMS] hash=…"
                                               ▼
                                        Pico 2 W (main.cpp)
```

**Không sửa text `main.cpp` từ web.** Web chỉ sinh một header ghi đè; `main.cpp` giữ giá trị mặc định:

```c
// main.cpp — commit duy nhất của phân hệ vào code phần cứng (Giai đoạn 1)
#if __has_include("dashboard_params.h")
#include "dashboard_params.h"      // sinh bởi dashboard, chỉ có trong build-dashboard/
#endif
#ifndef SERVO1_PUSH_US
#define SERVO1_PUSH_US 2100
#endif
// … lặp cho từng tham số trong whitelist
#ifndef DASHBOARD_PARAMS_HASH
#define DASHBOARD_PARAMS_HASH "default"
#endif
// trong main(), sau stdio_init_all():
printf("[PARAMS] hash=%s\n", DASHBOARD_PARAMS_HASH);
```

Build trong `build/` của người làm phần cứng không có header này nên chạy đúng như cũ. `build-dashboard/` được cấu hình với `-DCMAKE_C_FLAGS/CXX_FLAGS=-I<build-dashboard>`, hoặc ghi header vào thư mục build đã nằm trong include path. Kiểm tra lại khi làm.

Tái sử dụng có sẵn, không viết lại:

| Có sẵn | Dùng cho |
| --- | --- |
| `_provision_local_uf2` trong `app.py` (sinh header vào thư mục build rồi gọi ninja) | Mẫu cho bước 2–3. Gom chung vào `firmware_job.py` |
| `flash.bat` (đường dẫn SDK, fallback objcopy khi Device Guard chặn picotool, copy BOOTSEL) | Bước 3–5. Gọi `flash.bat` với biến môi trường `BUILD_DIR`, hoặc port đúng các bước sang Python. Không viết lại logic UF2 thứ ba |
| Lệnh `k` / `o` qua serial, MQTT `config` | Tham số chạy ngay |
| `protocol.py`, SQLite `storage.py` | Ghi lịch sử job build/nạp |

## 3. Danh sách tham số (whitelist)

Một nguồn duy nhất: dict `PARAMS` trong `dashboard/firmware_job.py`. Web lấy danh sách qua `GET /api/firmware/params`, nên UI tự hiện đúng các ô. Thêm tham số = thêm một dòng ở đây và một khối `#ifndef` trong `main.cpp`.

| Tham số | Mặc định | Min | Max | Loại | Ghi chú |
| --- | --- | --- | --- | --- | --- |
| SERVO1_HOME_US / SERVO2_HOME_US | 600 | 500 | 2500 | int | Phải nằm trong `SERVO_MIN_US..SERVO_MAX_US` |
| SERVO1_PUSH_US / SERVO2_PUSH_US | 2100 | 500 | 2500 | int | ≠ HOME |
| SERVO_PUSH_MS / SERVO_RECOVER_MS | 300 | 100 | 1000 | int | |
| LM393_CLEAR_MS | 30 | 5 | 500 | int | |
| LM393_STABLE_MS | 10 | 1 | 200 | int | |
| LM393_WAIT_LIMIT_MS | 4000 | 500 | 10000 | int | |
| BELT_CLEAR_MIN_MM | 80 | 40 | 200 | int | < DEFAULT_H0_MM |
| DEBOUNCE_COUNT / CLEAR_COUNT | 2 / 1 | 1 | 10 | int | |
| SENSOR_TIMEOUT_MS | 800 | 100 | 5000 | int | |
| SENSOR_STUCK_MS | 2000 | 500 | 10000 | int | > SENSOR_TIMEOUT_MS |
| DEFAULT_H0_MM | 106.5 | 50 | 200 | float | |
| SOLENOID_MAX_ON_MS | 600 | 50 | 1000 | int | Giới hạn an toàn, chỉ admin |
| IGNORE_BUTTONS | 1 | 0 | 1 | bool | Cảnh báo đỏ khi =1 |
| ENABLE_WIFI | 0 | 0 | 1 | bool | |

Lấy giá trị min/max từ người làm phần cứng (ghi vào `docs/decisions.md` dưới dạng một D-xx). Bảng trên chỉ là đề xuất. **Không** đưa chân GPIO, địa chỉ I²C, `QUEUE_SIZE`, `ESTOP_*`, `RELAY_ACTIVE_LEVEL` lên web: đổi sai mấy giá trị này là hỏng dây hoặc mất an toàn.

Kiểm tra tại backend: bỏ khóa lạ (`extra="forbid"`), ép kiểu, kiểm tra min/max và ràng buộc chéo. Header được sinh **chỉ** từ giá trị đã ép kiểu số; không bao giờ chèn chuỗi người dùng vào C.

## 4. API mới

| Phương thức | Đường dẫn | Mục đích |
| --- | --- | --- |
| GET | `/api/firmware/params` | Whitelist + giá trị đang dùng (lần nạp thành công gần nhất) |
| POST | `/api/firmware/jobs` | Body `{params, action: "build" \| "build_flash"}` → 202 + `job_id`. Từ chối 409 nếu đang có job chạy |
| GET | `/api/firmware/jobs/{id}` | Trạng thái: `queued → building → flashing → verifying → done/failed`, kèm mã lỗi |
| GET | `/api/firmware/jobs/{id}/log` | SSE, log build/nạp theo thời gian thực |
| GET | `/api/firmware/jobs` | Lịch sử (SQLite): thời gian, hash, params, kết quả |

Áp dụng cùng chốt bảo vệ như các lệnh hiện có (`local_write`): chỉ chấp nhận `localhost`/`127.0.0.1` và cùng origin.

## 5. An toàn khi nạp

1. Chỉ cho `build_flash` khi telemetry báo **IDLE / không phân loại** và còn mới (≤ 3 s). Nếu không có telemetry, web bắt người dùng tích xác nhận “đã ngắt nguồn động lực (relay/MY4)”.
2. Mỗi lần chỉ chạy một job (khóa trong tiến trình). Timeout: build 180 s, nạp 60 s.
3. Trước khi nạp phải đóng cổng COM mà `serial_bridge` đang giữ, rồi mở lại sau đó. Lỗi “cổng COM bị chiếm” là lỗi thường gặp nhất (xem `flash.bat`).
4. Build lỗi thì không nạp. UF2 cũ không bao giờ được nạp thay (progress 2026-11-28).
5. Xác minh sau khi nạp: trong 10 s phải đọc được `[PARAMS] hash=<hash job>` qua serial. Sai hoặc không có dòng này thì job `failed: VERIFY_MISMATCH`.
6. Hash = SHA-256 rút gọn 12 ký tự của JSON params đã chuẩn hóa (sắp khóa).

## 6. Giao diện

Thêm **một** tab “Firmware” vào `dashboard/static/` hiện có, không tạo SPA mới:

- Bảng tham số sinh từ `/api/firmware/params`: ô nhập kèm min/max, giá trị mặc định, đánh dấu ô đã đổi, nút “Khôi phục mặc định”.
- Hai nút: **Build thử** và **Build + Nạp** (bị vô hiệu hóa khi chưa IDLE, có hộp xác nhận).
- Khung log SSE, thanh trạng thái job, dòng “Firmware trên Pico: hash … (khớp/không khớp)”.
- Bảng lịch sử job; bấm vào để nạp lại bộ params cũ.
- Các ô ngưỡng L/M đang có giữ nguyên ở tab cũ (chạy ngay, không build).

## 7. Các giai đoạn và tiêu chí nghiệm thu

| GĐ | Việc | Nghiệm thu (AC) |
| --- | --- | --- |
| 1 | PR riêng vào nhánh phần cứng: thêm `#ifndef` + `[PARAMS] hash` vào `main.cpp`. Không đổi giá trị nào | Build `build/` cũ ra UF2 giống hệt về hành vi; boot log có `[PARAMS] hash=default`; người làm phần cứng duyệt |
| 2 | `firmware_job.py`: whitelist, kiểm tra, sinh header, hash | `pytest dashboard/tests/test_firmware_job.py` đạt: giá trị ngoài khoảng → lỗi; khóa lạ → lỗi; header chứa đúng `#define`; cùng params → cùng hash |
| 3 | Build vào `build-dashboard/` | `action=build` trên máy có Pico SDK tạo được `build-dashboard/BangTaiPhanLoai.uf2`; `build/` không đổi mtime |
| 4 | Nạp + xác minh | Trên bàn thử (ngắt nguồn động lực): nạp thành công, log có hash khớp. Rút USB giữa chừng → `failed`, lần sau nạp lại được |
| 5 | Tab UI + lịch sử + SSE | Kiểm tra thủ công trên trình duyệt: đổi `SERVO_PUSH_MS`, build + nạp, servo chạy theo giá trị mới |
| 6 | Docs | Cập nhật `docs/dashboard.md` (mục Firmware), thêm D-xx vào `docs/decisions.md`, ghi lỗi gặp phải vào `docs/conflicts-and-bugs.md` |

Kiểm thử độc lập, không cần phần cứng: GĐ 2 chạy bằng pytest. GĐ 3 dùng `FIRMWARE_JOB_DRY_RUN=1` để giả lập lệnh build/nạp (trả log mẫu) cho UI. Chỉ GĐ 4–5 cần Pico thật.

## 8. Rủi ro đã biết

| Rủi ro | Xử lý |
| --- | --- |
| Windows Device Guard chặn `picotool.exe` (4551) | Fallback objcopy + copy ổ BOOTSEL như `flash.bat`; báo người dùng nhấn BOOTSEL nếu không thấy ổ |
| Conflict với nhánh phần cứng | Worktree riêng, không đụng file phần cứng, GĐ 1 merge sớm |
| `main.cpp` thêm `#define` mới mà không có `#ifndef` | Tham số đó không chỉnh được từ web (không hỏng gì); test GĐ 2 so whitelist với `#ifndef` trong `main.cpp` để phát hiện lệch |
| Topic MQTT ở tài liệu thiết kế (`vmu/unknow/sorter/...`) khác code (`pegatron/v1/...`) | Giữ theo code (`protocol.py`); phân hệ này không thêm topic mới |
| Nạp khi băng đang chạy | Chặn theo §5.1 |

## 9. Bàn giao khi xong

```powershell
git add dashboard/firmware_job.py dashboard/app.py dashboard/static/<file sửa> dashboard/tests/test_firmware_job.py docs/dashboard.md .gitignore
git diff --staged --stat
git commit -m "feat(dashboard): firmware params build & flash"
git push -u origin feat/dashboard-fw-control
```

Mở PR vào `main` sau khi PR GĐ 1 đã được merge. Ghi vào mô tả PR kết quả pytest và ảnh log xác minh hash. Ảnh chỉ để trong PR, không commit vào repo.
