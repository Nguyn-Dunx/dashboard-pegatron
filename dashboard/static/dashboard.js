"use strict";

const $ = id => document.getElementById(id);
const trays = ["S", "M", "L"];
const modes = { idle: "Tạm dừng", sorting: "Đang phân loại", maintenance: "Bảo trì", fault: "Đã khóa do lỗi" };
const reasons = {
  OFFLINE: "Chưa có kết nối thiết bị đang hoạt động.",
  MONITOR_ONLY: "Máy thật đang ở chế độ chỉ giám sát.",
  ESTOP_UNKNOWN: "Chưa xác nhận được trạng thái dừng khẩn tại máy.",
  ESTOP: "Dừng khẩn đang tác động.",
  ESTOP_ACTIVE: "Dừng khẩn đang tác động hoặc cần xác nhận lại tại máy.",
  STOP_ACTIVE: "Nút STOP đang nhấn hoặc mạch STOP bị hở.",
  RELAY_UNCONFIGURED: "Chưa xác nhận mức kích relay; không thể chạy.",
  FAULT_LOCKED: "Xử lý và xóa lỗi tại máy.",
  FAULT_ACTIVE: "Hệ thống đang có lỗi; xử lý và xóa lỗi tại máy.",
  BAD_STATION: "Trạm không hợp lệ.",
  LOCAL_ARM_REQUIRED: "Cần cấp quyền điều khiển tại máy.",
  IDLE_AND_HOME_REQUIRED: "Cần tạm dừng và xác nhận cả hai cánh ở HOME.",
  MAINTENANCE_REQUIRED: "Cần chuyển sang bảo trì tại máy.",
  HOME_REQUIRED: "Cánh gạt chưa về HOME.",
  HOME_TIMEOUT_1: "Cánh gạt trạm 1 không về HOME đúng hạn.",
  HOME_TIMEOUT_2: "Cánh gạt trạm 2 không về HOME đúng hạn.",
  TOF_UNAVAILABLE_1: "Trạm 1 chưa đọc được cảm biến ToF.",
  TOF_UNAVAILABLE_2: "Trạm 2 chưa đọc được cảm biến ToF.",
  COMMAND_PENDING: "Đang chờ lệnh trước hoàn tất.",
  ALREADY_SORTING: "Máy đang phân loại.",
  ALREADY_PAUSED: "Phân loại đang tạm dừng.",
  SORTING_ACTIVE: "Tạm dừng phân loại trước khi thực hiện.",
  NOT_IDLE: "Pico đang chạy băng tải (cần bấm Tạm dừng trước khi đổi cấu hình).",
  BAD_CONFIG: "Thông số cấu hình không hợp lệ hoặc vượt giới hạn firmware.",
  FLASH_ERROR: "Pico không ghi được cấu hình vào Flash.",
  BUSY: "Hàng đợi cấu hình trên Pico đang bận.",
  NOT_SUPPORTED: "Firmware hiện tại chưa hỗ trợ thao tác này qua web.",
  STATION_BUSY: "Trạm đang xử lý một nhịp.",
  TOF_UNAVAILABLE: "Trạm chưa đọc được cảm biến ToF.",
  STALE_COMMAND: "Lệnh đến Pico sau thời hạn.",
  LINK_MISMATCH: "Pico vừa kết nối lại. Chờ dữ liệu mới.",
  EPOCH_MISMATCH: "Điều kiện điều khiển đã thay đổi.",
  WAITING_ACK: "Đang chờ Pico.",
  ACK_TIMEOUT: "Đã quá thời gian chờ Pico. Hãy kiểm tra trạng thái thực tế.",
  BACKEND_RESTART: "Máy chủ đã khởi động lại trước khi nhận xác nhận.",
  MQTT_SEND_UNCONFIRMED: "Chưa xác nhận đã gửi được qua MQTT.",
  LOCAL_OVERRIDE: "Điều kiện điều khiển tại máy đã thay đổi.",
  LINK_LOST: "Kết nối thiết bị đã mất.",
  EXPIRED: "Lệnh đã hết hạn.",
  PAUSED: "Thao tác bị hủy do lệnh tạm dừng.",
  CALIBRATED: "Đã cập nhật mốc mặt băng.",
  TOO_FEW_SAMPLES: "Thiếu mẫu hợp lệ.",
  UNSTABLE_SURFACE: "Mặt băng trống chưa ổn định.",
  REFERENCE_OUT_OF_RANGE: "Mốc mới vượt giới hạn hiệu chuẩn.",
  RUN_OPEN: "Kết thúc buổi đang mở trước khi bắt đầu buổi mới.",
  RUN_NOT_OPEN: "Buổi chạy đã kết thúc.",
  NETWORK_ERROR: "Mất kết nối với máy chủ dashboard.",
  OK: "Pico đã xác nhận."
};
const actionNames = {
  ENABLE_SORTING: "Bật phân loại", PAUSE_SORTING: "Tạm dừng phân loại",
  TEST_PUSHER: "Thử một nhịp gạt", CALIBRATE_TOF: "Hiệu chuẩn ToF",
  SET_REFERENCE: "Đặt mốc mặt băng"
};
const results = {pending: "Đang chờ Pico", executed: "Đã thực hiện", rejected: "Bị từ chối", unknown: "Chưa xác nhận"};
const kinds = {fault_raised: "Lỗi", fault_cleared: "Xóa lỗi", mode_changed: "Chế độ", calibrated: "Hiệu chuẩn"};
const numbers = new Intl.NumberFormat("vi-VN", {maximumFractionDigits: 2});
const clock = new Intl.DateTimeFormat("vi-VN", {hour: "2-digit", minute: "2-digit", second: "2-digit", hour12: false});
const dateTime = new Intl.DateTimeFormat("vi-VN", {dateStyle: "short", timeStyle: "medium", hour12: false});
const describe = code => reasons[code] || code;
const value = (n, unit = "") => n == null ? "—" : numbers.format(n) + unit;
function duration(seconds) {
  if (!Number.isFinite(seconds)) return "—";
  const total = Math.max(0, Math.floor(seconds));
  return [Math.floor(total / 3600), Math.floor(total / 60) % 60, total % 60]
    .map(part => String(part).padStart(2, "0")).join(":");
}

let state = null;
let requestOffline = false;
let controlStatus = null;
let selectedRun = "";
let runsSignature = "";
let commandVersion = 0;
let runSaving = false;
let currentView = "tong-quan";
let renderedLive = false;

function write(id, text) {
  const node = $(id);
  if (node.textContent !== text) node.textContent = text;
}

for (const i of [1, 2]) {
  const targetSize = i === 1 ? "L" : "S";
  const targetClass = i === 1 ? "l" : "s";
  $("stations").insertAdjacentHTML("beforeend", `
    <article class="station">
      <div class="station-head"><h3>Trạm ${i} · <span class="${targetClass}">Gạt ${targetSize}</span></h3><span class="badge neutral" id="home-${i}">HOME chưa rõ</span></div>
      <dl class="station-values">
        <div class="measurement"><dt>Chiều cao đo</dt><dd class="metric-big" id="height-${i}">—</dd><dd class="sample" id="valid-${i}">Chờ mẫu ToF</dd></div>
        <div><dt>Khoảng cách ToF</dt><dd class="metric-sub" id="distance-${i}">—</dd></div>
        <div><dt>Nhịp gạt</dt><dd id="push-${i}">—</dd></div>
        <div><dt>Mốc mặt băng</dt><dd id="reference-${i}">—</dd></div>
      </dl>
    </article>`);
}
for (const [tray, label] of [["S", "Nhỏ"], ["M", "Vừa"], ["L", "Lớn"]]) {
  $("counts").insertAdjacentHTML("beforeend", `
    <div class="tray-card tray-card-${tray}">
      <dt><span class="tray tray-${tray}">${tray}</span>${label}</dt>
      <dd id="tray-${tray}">—</dd>
      <dd class="share-bar" aria-hidden="true"><div class="share-fill share-${tray}" id="share-${tray}"></div></dd>
    </div>`);
}

let calibGroup = null;
const refInputDirty = {1: false, 2: false};
const refControls = [];

const controls = [
  [null, [["ENABLE_SORTING", null], ["PAUSE_SORTING", null]]],
  ["Thử cơ cấu gạt", [["TEST_PUSHER", 1], ["TEST_PUSHER", 2]]],
  ["Hiệu chuẩn mốc mặt băng", [["CALIBRATE_TOF", 1], ["CALIBRATE_TOF", 2]]]
].flatMap(([title, items]) => {
  let group = $("sorting-controls");
  if (title) {
    group = document.createElement("div");
    group.className = "control-group";
    group.innerHTML = `<h3>${title}</h3>`;
    $("controls").append(group);
    if (title === "Hiệu chuẩn mốc mặt băng") calibGroup = group;
  }
  return items.map(([action, station]) => {
    const row = document.createElement("div");
    row.className = "control-item";
    const button = document.createElement("button");
    const help = document.createElement("small");
    help.id = `why-${action}-${station || 0}`;
    help.textContent = reasons.OFFLINE;
    button.type = "button";
    button.disabled = true;
    button.className = action === "ENABLE_SORTING" ? "" : action === "PAUSE_SORTING" ? "stop" : "secondary";
    button.textContent = station ? `${actionNames[action]} · Trạm ${station}` : actionNames[action];
    button.setAttribute("aria-describedby", help.id);
    button.addEventListener("click", () => sendCommand(action, station));
    row.append(button, help);
    group.append(row);
    return {action, station, button, help};
  });
});

if (calibGroup) {
  const manual = document.createElement("div");
  manual.className = "ref-manual-section";
  manual.innerHTML = `
    <h4>Chỉnh tay mốc mặt băng (mm)</h4>
    <p class="helper ref-hint">Nhập khoảng cách từ mắt ToF xuống mặt băng trống (50–250 mm) để cố định thủ công.</p>
    <div class="ref-rows" id="ref-manual-rows"></div>`;
  calibGroup.append(manual);
  const rowsHost = manual.querySelector("#ref-manual-rows");
  for (const station of [1, 2]) {
    const targetClass = station === 1 ? "l" : "s";
    const targetLabel = station === 1 ? "Gạt L" : "Gạt S";
    const item = document.createElement("div");
    item.className = "ref-row";
    item.innerHTML = `
      <label for="ref-input-${station}">Trạm ${station} · <span class="${targetClass}">${targetLabel}</span></label>
      <div class="field-row">
        <input id="ref-input-${station}" type="number" step="0.1" min="50" max="250" inputmode="decimal" placeholder="Ví dụ: 97" disabled>
        <button id="ref-save-${station}" type="button" class="secondary" disabled>Đặt mốc</button>
      </div>
      <small id="why-SET_REFERENCE-${station}" class="helper">${reasons.OFFLINE}</small>`;
    rowsHost.append(item);
    const input = item.querySelector(`#ref-input-${station}`);
    const button = item.querySelector(`#ref-save-${station}`);
    const help = item.querySelector(`#why-SET_REFERENCE-${station}`);
    input.setAttribute("aria-describedby", help.id);
    input.addEventListener("input", () => {
      refInputDirty[station] = true;
    });
    input.addEventListener("blur", () => {
      if (input.value.trim() === "") refInputDirty[station] = false;
    });
    const submitRef = () => {
      const mm = Number(input.value);
      if (!Number.isFinite(mm) || mm < 50 || mm > 250) {
        write("maintenance-feedback", "Mốc mặt băng phải nằm trong khoảng 50–250 mm.");
        input.focus();
        return;
      }
      sendCommand("SET_REFERENCE", station, Math.round(mm * 10) / 10);
    };
    input.addEventListener("keydown", event => {
      if (event.key === "Enter") {
        event.preventDefault();
        if (!button.disabled) submitRef();
      }
    });
    button.addEventListener("click", submitRef);
    refControls.push({station, input, button, help});
  }
}

async function api(url, body) {
  const options = {cache: "no-store", signal: AbortSignal.timeout(1800)};
  if (body !== undefined) Object.assign(options, {
    method: "POST", headers: {"Content-Type": "application/json"}, body: JSON.stringify(body)
  });
  let response;
  try {
    response = await fetch(url, options);
  } catch {
    throw new Error("NETWORK_ERROR");
  }
  const data = await response.json().catch(() => null);
  if (!data) throw new Error("NETWORK_ERROR");
  if (!response.ok) throw new Error(typeof data.detail === "string" ? data.detail : "Dữ liệu gửi chưa hợp lệ.");
  return data;
}

function isLive() {
  return !requestOffline && state?.online && Date.now() - state.received_at * 1000 < 3000;
}

function connection() {
  const live = Boolean(isLive());
  const connected = $("connection");
  connected.className = "badge " + (live ? "good" : state || requestOffline ? "warning" : "neutral");
  write("connection", live ? "Thiết bị trực tuyến" : requestOffline ? "Dashboard mất kết nối" :
    state ? "Thiết bị ngoại tuyến" : "Đang kết nối thiết bị");
  $("broker-state").className = "badge " + (!state || requestOffline ? "neutral" : state.broker_connected ? "good" : "warning");
  write("broker-state", !state || requestOffline ? "Broker MQTT" : state.broker_connected ? "Broker đã kết nối" : "Broker mất kết nối");
  $("stale-warning").hidden = live || !state?.snapshot;
  write("rate", live ? value(state?.confirmed_per_second, " sp/s") : "—");
  $("start-run").disabled = !live || Boolean(state?.active_run) || runSaving;
  for (const item of controls) {
    const rule = state?.controls?.[item.action];
    const reason = live ? (item.station ? rule?.[item.station] : rule) : "OFFLINE";
    const busy = controlStatus && (item.action !== "PAUSE_SORTING" || controlStatus === "PAUSE_SORTING");
    item.button.disabled = reason !== null || Boolean(busy);
    const detail = reason === "LOCAL_ARM_REQUIRED" && state?.simulated
      ? "Nhập a rồi Enter trong cửa sổ launcher để cấp quyền lại."
      : describe(reason);
    write(item.help.id, reason ? detail : busy ? reasons.COMMAND_PENDING : "Sẵn sàng gửi lệnh.");
  }
  for (const item of refControls) {
    const rule = state?.controls?.SET_REFERENCE;
    const reason = live ? rule?.[item.station] : "OFFLINE";
    const busy = Boolean(controlStatus);
    item.input.disabled = reason !== null || busy;
    item.button.disabled = reason !== null || busy;
    const detail = reason === "LOCAL_ARM_REQUIRED" && state?.simulated
      ? "Nhập a rồi Enter trong cửa sổ launcher để cấp quyền lại."
      : describe(reason);
    write(item.help.id, reason ? detail : busy ? reasons.COMMAND_PENDING : "Sẵn sàng đặt mốc.");
  }
}

function renderBeltSpeed(live, sample) {
  const badge = $("belt-speed-badge");
  const belt = sample?.belt;
  const fmtCm = mmPerS => value(mmPerS / 10, " cm/s");
  const fmtMm = mmPerS => value(mmPerS, " mm/s");

  if (!belt) {
    badge.className = "badge neutral";
    write("belt-speed-badge", live ? "Chưa hỗ trợ" : "Chờ dữ liệu");
    write("belt-speed-cm", "—");
    write("belt-speed-mm", "");
    write("belt-speed-meta", "");
    return;
  }

  const lastNote = belt.last_mm_s != null ? `Gần nhất: ${fmtCm(belt.last_mm_s)}` : "Chưa có lần đo";
  if (!live) {
    badge.className = "badge warning";
    write("belt-speed-badge", "Ngoại tuyến");
    write("belt-speed-cm", "—");
    write("belt-speed-mm", "");
    write("belt-speed-meta", lastNote);
    return;
  }

  if (belt.source === "stopped" || sample.mode !== "sorting") {
    badge.className = "badge neutral";
    write("belt-speed-badge", "Băng đang dừng");
    write("belt-speed-cm", "0 cm/s");
    write("belt-speed-mm", "(0 mm/s)");
    write("belt-speed-meta", belt.calibrated ? `${lastNote} · Đã hiệu chuẩn 29 cm` : lastNote);
    return;
  }

  if (belt.source === "waiting" || belt.speed_mm_s == null) {
    badge.className = "badge neutral";
    write("belt-speed-badge", "Chờ phôi qua trạm");
    write("belt-speed-cm", "—");
    write("belt-speed-mm", "");
    write("belt-speed-meta", belt.last_mm_s != null
      ? `${lastNote} · Đang chờ phôi mới`
      : "Chờ phôi qua ToF 1 → LM393 / ToF 2 (29 cm)");
    return;
  }

  write("belt-speed-cm", fmtCm(belt.speed_mm_s));
  write("belt-speed-mm", `(${fmtMm(belt.speed_mm_s)})`);
  const effText = belt.effective_lm_mm != null ? `d_eff LM393: ${fmtMm(belt.effective_lm_mm)}` : "";
  const countText = `${belt.sample_count || 0} mẫu`;
  if (belt.source === "tof_pair") {
    badge.className = "badge good";
    write("belt-speed-badge", "Chuẩn 2 ToF · 29 cm");
    write("belt-speed-meta", [effText, countText].filter(Boolean).join(" · "));
  } else {
    badge.className = "badge " + (belt.calibrated ? "good" : "warning");
    write("belt-speed-badge", belt.calibrated ? "Nhanh ToF1–LM393 (đã hiệu chuẩn)" : "Ước lượng ToF1–LM393");
    const extra = belt.calibrated ? "" : "Chờ S/M qua ToF 2 để hiệu chuẩn";
    write("belt-speed-meta", [effText, countText, extra].filter(Boolean).join(" · "));
  }
}

function renderStatus() {
  const sample = state?.snapshot;
  const source = $("source");
  source.hidden = !state;
  source.className = "badge " + (state?.simulated ? "warning" : "neutral");
  write("source", state?.simulated ? "GIẢ LẬP" : state?.device_id || "");
  const live = Boolean(isLive());
  renderedLive = live;
  write("updated", state?.received_at ? "Dữ liệu lúc " + dateTime.format(state.received_at * 1000) : "Đang chờ dữ liệu thiết bị");
  write("mode", live && sample ? modes[sample.mode] : state || requestOffline ? "Ngoại tuyến" : "Đang chờ dữ liệu");
  const modeNode = $("mode");
  modeNode.className = "mode " + (live && sample ? (sample.mode === "sorting" ? "mode-sorting" :
    sample.mode === "fault" ? "mode-fault" : "mode-idle") : "mode-offline");
  write("estop", sample?.estop == null ? "Chưa có dữ liệu" : sample.estop ? "Đang tác động" : "Không tác động");
  write("faults", sample ? sample.faults.map(describe).join(" · ") || "Không có lỗi" : "—");
  $("faults").className = sample?.faults?.length ? "fault-active" : "";
  renderBeltSpeed(live, sample);
  renderConfigSync();
  for (const i of [1, 2]) {
    const station = sample?.[`station_${i}`];
    const home = station?.home;
    $(`home-${i}`).className = "badge " + (home == null ? "neutral" : home ? "good" : "warning");
    write(`home-${i}`, home == null ? "HOME chưa rõ" : home ? "Đã về HOME" : "Ngoài HOME");
    const displayHeight = station?.height_mm == null ? null : Math.max(0, station.height_mm);
    write(`height-${i}`, value(displayHeight, " mm"));
    write(`distance-${i}`, value(station?.distance_mm, " mm"));
    write(`valid-${i}`, station ? station.sample_valid ? "Mẫu ToF hợp lệ" : "Mẫu ToF không hợp lệ" : "Chờ mẫu ToF");
    write(`push-${i}`, value(station?.push_count));
    write(`reference-${i}`, value(station?.reference_mm, " mm"));
    const refInput = $(`ref-input-${i}`);
    if (refInput && !refInputDirty[i] && document.activeElement !== refInput && station?.reference_mm != null) {
      refInput.value = String(station.reference_mm);
    }
    const active = live && station?.sample_valid && displayHeight > (i === 1 ? 10 : 5.5);
    $(`belt-node-${i}`)?.classList.toggle("active", active);
  }
  const run = state?.active_run;
  write("count-scope", run ? `Theo buổi · ${run.name}` : "Cộng dồn theo phiên thiết bị");
  const countMap = run ? state.run_counts : sample?.trays;
  const totalCount = trays.reduce((sum, tray) => sum + (Number(countMap?.[tray]) || 0), 0);
  for (const tray of trays) {
    const n = countMap?.[tray];
    const missing = Boolean(sample) && n == null;
    $(`tray-${tray}`).classList.toggle("missing", missing);
    write(`tray-${tray}`, missing ? "Chưa xác nhận" : value(n));
    const sharePct = totalCount > 0 && n != null ? Math.round((Number(n) / totalCount) * 100) : 0;
    $(`share-${tray}`).style.width = `${sharePct}%`;
  }
  write("sorting-time", duration(state?.run_sorting_seconds));
  write("run-time", duration(state?.run_elapsed_seconds));
  write("timing-basis", run ? (live ? "Ước tính theo dữ liệu Pico" : "Đã dừng cộng thời gian · Mất tín hiệu") : "Chưa mở buổi chạy");
  write("run-status", run ? "Đang mở" : "Chưa mở");
  $("run-status").className = "badge " + (run ? "good" : "neutral");
  $("current-run-name").hidden = !run;
  write("current-run-name", run?.name || "");
  $("run-name-field").hidden = Boolean(run);
  $("run-name").disabled = Boolean(run) || runSaving;
  $("start-run").hidden = Boolean(run);
  $("end-run").hidden = !run;
  $("end-run").disabled = runSaving;
  connection();
}

async function sendCommand(action, station, referenceMm) {
  const version = ++commandVersion;
  controlStatus = action;
  connection();
  const feedback = station ? "maintenance-feedback" : "command-feedback";
  write(feedback, reasons.WAITING_ACK);
  try {
    const payload = referenceMm === undefined ? {action, station} : {action, station, reference_mm: referenceMm};
    let result = await api("/api/commands", payload);
    while (version === commandVersion) {
      if (result.state === "executed" && result.reason === "OK" && action === "SET_REFERENCE" && station) {
        refInputDirty[station] = false;
      }
      write(feedback, result.state === "executed" && result.reason === "OK"
        ? `Pico đã xác nhận lệnh ${actionNames[action].toLocaleLowerCase("vi")}${station ? ` tại trạm ${station}` : ""}.`
        : `${results[result.state]} · ${describe(result.reason)}`);
      if (result.state !== "pending") break;
      await new Promise(resolve => setTimeout(resolve, 250));
      result = await api(`/api/commands/${result.request_id}`);
    }
  } catch (error) {
    if (version === commandVersion) write(feedback, error.message === "NETWORK_ERROR"
      ? `Chưa xác nhận · ${describe(error.message)}` : describe(error.message));
  } finally {
    if (version === commandVersion) {
      controlStatus = null;
      connection();
    }
  }
}

const svgNS = "http://www.w3.org/2000/svg";
function svg(tag, attrs, text) {
  const node = document.createElementNS(svgNS, tag);
  for (const [key, val] of Object.entries(attrs)) node.setAttribute(key, val);
  if (text) node.textContent = text;
  return node;
}

let chartData;
function draw(data) {
  chartData = data;
  const chart = $("chart");
  const width = Math.max(280, chart.clientWidth);
  const height = Math.max(170, chart.clientHeight);
  chart.setAttribute("viewBox", `0 0 ${width} ${height}`);
  const {points} = data;
  chart.replaceChildren();
  const real = points.filter(point => !point.gap && trays.some(tray => point.counts[tray] != null));
  if (!real.length) {
    chart.append(svg("text", {x: width / 2, y: height / 2, "text-anchor": "middle", fill: "#4d6172"}, "Đang chờ số đếm đã xác nhận"));
    chart.setAttribute("aria-label", "Chưa có dữ liệu biểu đồ.");
    return;
  }
  chart.setAttribute("aria-label", "Số sản phẩm S, M và L theo lần cập nhật. Chi tiết số đếm có trong CSV.");
  const first = points[0].at;
  const last = points.at(-1).at;
  const end = Math.max(last, first + 1);
  const peak = Math.max(3, ...real.map(point => Math.max(...trays.map(tray => point.counts[tray] || 0))));
  const left = 38;
  const right = width - 35;
  const bottom = height - 37;
  const x = at => left + (at - first) / (end - first) * (right - left);
  const y = n => bottom - n / peak * (bottom - 20);
  const font = {"font-size": 13, fill: "#4d6172"};
  for (const tick of [0, Math.round(peak / 3), Math.round(peak * 2 / 3), peak]) {
    chart.append(svg("line", {x1: left, x2: right, y1: y(tick), y2: y(tick), stroke: "#ccd8e1"}));
    chart.append(svg("text", {x: left - 8, y: y(tick) + 4, "text-anchor": "end", ...font}, numbers.format(tick)));
  }
  const intervals = Math.max(1, Math.min(width < 480 ? 2 : 4, Math.floor(end - first)));
  for (let i = 0; i <= intervals; i++) {
    const at = first + i / intervals * (end - first);
    chart.append(svg("text", {x: x(at), y: bottom + 23, "text-anchor": "middle", ...font}, clock.format(at * 1000)));
  }
  for (const [i, tray] of trays.entries()) {
    let path = "";
    let connected = false;
    const attrs = {stroke: `var(--${tray.toLowerCase()})`, "stroke-width": 2.2, fill: "none",
                   "stroke-dasharray": ["none", "6 3", "2 4"][i]};
    for (const point of points) {
      const n = point.counts[tray];
      if (point.gap || n == null) {
        connected = false;
      } else {
        const position = `${x(point.at).toFixed(2)},${y(n).toFixed(2)}`;
        path += (connected ? "L" : "M") + position;
        if (!connected) chart.append(svg("circle", {cx: x(point.at), cy: y(n), r: 2, fill: attrs.stroke}));
        connected = true;
      }
    }
    chart.append(svg("path", {...attrs, d: path, "vector-effect": "non-scaling-stroke"}));
  }
}

function renderHistory(data) {
  draw(data);
  $("history-timing").hidden = !data.run;
  write("history-duration", data.run ? duration(data.end - data.start) : "—");
  write("history-sorting", duration(data.sorting_seconds));
  const rows = $("history-rows");
  const entries = [
    ...data.events.map(entry => [entry.at, kinds[entry.kind], entry.station ? `Trạm ${entry.station} · ${describe(entry.message)}` :
      (entry.kind === "mode_changed" ? modes[entry.message] : describe(entry.message)), value(entry.reference_mm, " mm")]),
    ...data.commands.map(entry => [entry.at, "Lệnh", actionNames[entry.action] + (entry.station ? ` · Trạm ${entry.station}` : ""),
      `${results[entry.state]} · ${describe(entry.reason)}`])
  ].sort((a, b) => b[0] - a[0]).slice(0, 100);
  rows.replaceChildren();
  if (!entries.length) {
    const empty = rows.insertRow().insertCell();
    empty.colSpan = 4;
    empty.textContent = "Chưa có sự kiện trong khoảng đã chọn.";
  }
  for (const [at, ...values] of entries) {
    const row = rows.insertRow();
    for (const item of [dateTime.format(at * 1000), ...values]) row.insertCell().textContent = item;
  }
  write("chart-note", data.points.length === 300
    ? "Hiện tối đa 300 điểm gần nhất. CSV chứa dữ liệu đầy đủ của khoảng đã chọn."
    : "Khoảng trống đánh dấu dữ liệu gián đoạn hoặc chưa xác nhận.");
}

function filter() {
  return selectedRun ? "run_id=" + encodeURIComponent(selectedRun) + "&" : "";
}

let historyVersion = 0;
async function refreshHistory() {
  const version = ++historyVersion;
  const url = `/api/history?${filter()}`;
  $("export").href = url + "format=csv";
  try {
    const [list, data] = await Promise.all([api("/api/runs"), api(url)]);
    if (version !== historyVersion) return;
    const signature = JSON.stringify(list);
    if (signature !== runsSignature) {
      const options = [new Option("5 phút gần nhất", ""), ...list.map(run => new Option(
        `${run.name} · ${dateTime.format(run.started_at * 1000)}`, run.id))];
      $("run-filter").replaceChildren(...options);
      runsSignature = signature;
    }
    $("run-filter").value = selectedRun;
    renderHistory(data);
  } catch (error) {
    if (version === historyVersion) write("chart-note", describe(error.message));
  }
}

async function runAction(url, data, success) {
  if (runSaving) return;
  runSaving = true;
  renderStatus();
  try {
    const run = await api(url, data);
    selectedRun = String(run.id);
    $("run-name").value = "";
    write("run-feedback", success);
    await refreshStatus();
  } catch (error) {
    write("run-feedback", describe(error.message));
  } finally {
    runSaving = false;
    renderStatus();
  }
}

$("run-form").addEventListener("submit", event => {
  event.preventDefault();
  if (isLive() && !state.active_run) runAction("/api/runs", {name: $("run-name").value}, "Đã tạo mốc đầu buổi chạy.");
});
$("end-run").addEventListener("click", () => {
  if (state?.active_run) runAction(`/api/runs/${state.active_run.id}/end`, {}, "Đã kết thúc buổi chạy.");
});
$("run-filter").addEventListener("change", event => {
  selectedRun = event.target.value;
  refreshHistory();
});

let savedConfig = null;
let configSaving = false;
const editingStation = {1: false, 2: false};
const stationFieldIds = {
  1: ["cfg-l-min", "cfg-l-max", "cfg-s1-on"],
  2: ["cfg-m-min", "cfg-m-max", "cfg-s2-on"],
};

function applyStationInputs(station, cfg) {
  if (!cfg) return;
  if (station === 1) {
    $("cfg-l-min").value = cfg.l_min_mm;
    $("cfg-l-max").value = cfg.l_max_mm;
    $("cfg-s1-on").value = cfg.station_1_on_ms;
  } else {
    $("cfg-m-min").value = cfg.m_min_mm;
    $("cfg-m-max").value = cfg.m_max_mm;
    $("cfg-s2-on").value = cfg.station_2_on_ms;
  }
}

function setStationEditing(station, editing) {
  const allow = Boolean(editing && savedConfig);
  editingStation[station] = allow;
  for (const id of stationFieldIds[station]) $(id).disabled = !allow;
  $(`cfg-box-${station}`).classList.toggle("editing", allow);
  const btn = $(`cfg-edit-${station}`);
  btn.textContent = allow ? "Hủy sửa" : "Sửa";
  btn.setAttribute("aria-pressed", String(allow));
  if (!allow && savedConfig) applyStationInputs(station, savedConfig);
  updateConfigPreview();
}

function configsEqual(a, b) {
  if (!a || !b) return false;
  const keys10 = ["l_min_mm", "l_max_mm", "m_min_mm", "m_max_mm"];
  for (const key of keys10) {
    if (Math.round(Number(a[key]) * 10) !== Math.round(Number(b[key]) * 10)) return false;
  }
  const intKeys = ["station_1_on_ms", "station_1_delay_ms", "station_2_on_ms", "station_2_delay_ms", "min_off_ms"];
  for (const key of intKeys) {
    if (Math.round(Number(a[key] ?? 0)) !== Math.round(Number(b[key] ?? 0))) return false;
  }
  return true;
}

function renderConfigSync() {
  const box = $("cfg-sync");
  if (!box) return;
  const active = state?.snapshot?.config ?? null;
  const laptop = savedConfig ?? state?.station_config ?? null;
  const ack = state?.config_ack ?? null;
  const pending = Boolean(state?.config_pending);
  const live = Boolean(isLive());

  box.classList.remove("synced", "invalid");
  if (!state) {
    write("cfg-sync", "Đang kiểm tra kết nối với máy chủ dashboard.");
    return;
  }
  if (!state.broker_connected) {
    write("cfg-sync", "Chưa kết nối MQTT broker. Khi kết nối lại, dashboard sẽ tự đẩy cấu hình đang lưu xuống Pico.");
    return;
  }
  if (!live) {
    write("cfg-sync", "Pico ngoại tuyến — cấu hình đã giữ trên laptop & broker và sẽ tự đồng bộ + lưu Flash ngay khi Pico kết nối.");
    return;
  }
  if (ack && ack.ok === false) {
    box.classList.add("invalid");
    const activeNote = active
      ? ` Pico vẫn đang dùng L ${numbers.format(active.l_min_mm)}–${numbers.format(active.l_max_mm)} mm, M ${numbers.format(active.m_min_mm)}–${numbers.format(active.m_max_mm)} mm.`
      : "";
    write("cfg-sync", `Pico từ chối áp dụng: ${describe(ack.reason)}${activeNote}`);
    return;
  }
  if (pending) {
    write("cfg-sync", "Đã gửi cấu hình qua MQTT — đang chờ Pico xác nhận áp dụng & lưu Flash…");
    return;
  }
  if (active && laptop && configsEqual(active, laptop)) {
    box.classList.add("synced");
    if (ack && ack.ok && configsEqual(ack.config, laptop)) {
      write(
        "cfg-sync",
        `Đã đồng bộ với Pico & lưu Flash (lúc ${clock.format(ack.at * 1000)}): ` +
        `L ${numbers.format(active.l_min_mm)}–${numbers.format(active.l_max_mm)} mm · ` +
        `S 5–<${numbers.format(active.m_min_mm)} mm · M ${numbers.format(active.m_min_mm)}–${numbers.format(active.m_max_mm)} mm.`
      );
    } else {
      write(
        "cfg-sync",
        `Pico đang chạy đúng cấu hình này: L ${numbers.format(active.l_min_mm)}–${numbers.format(active.l_max_mm)} mm · ` +
        `S 5–<${numbers.format(active.m_min_mm)} mm · M ${numbers.format(active.m_min_mm)}–${numbers.format(active.m_max_mm)} mm ` +
        `(đẩy ${active.station_1_on_ms}/${active.station_2_on_ms} ms).`
      );
    }
    return;
  }
  if (active && laptop) {
    box.classList.add("invalid");
    write(
      "cfg-sync",
      `Cấu hình hiện tại trên Pico (L ${numbers.format(active.l_min_mm)}–${numbers.format(active.l_max_mm)}, ` +
      `M ${numbers.format(active.m_min_mm)}–${numbers.format(active.m_max_mm)}, đẩy ${active.station_1_on_ms}/${active.station_2_on_ms} ms) ` +
      `khác bản lưu trên laptop.`
    );
    return;
  }
  write("cfg-sync", "Pico trực tuyến (telemetry chưa có trường cấu hình).");
}

function readConfigInputs() {
  const lMin = Number($("cfg-l-min").value);
  const lMax = Number($("cfg-l-max").value);
  const mMin = Number($("cfg-m-min").value);
  const mMax = Number($("cfg-m-max").value);
  return {
    lMin,
    lMax,
    mMin,
    mMax,
    s1On: Number($("cfg-s1-on").value),
    s2On: Number($("cfg-s2-on").value),
    payload: {
      l_min_mm: Math.round(lMin * 10) / 10,
      l_max_mm: Math.round(lMax * 10) / 10,
      m_min_mm: Math.round(mMin * 10) / 10,
      m_max_mm: Math.round(mMax * 10) / 10,
      station_1_on_ms: Math.round(Number($("cfg-s1-on").value)),
      station_1_delay_ms: 0,
      station_2_on_ms: Math.round(Number($("cfg-s2-on").value)),
      station_2_delay_ms: 0,
      min_off_ms: savedConfig?.min_off_ms ?? 120,
    },
  };
}

function configIssue({lMin, lMax, mMin, mMax, s1On, s2On}) {
  if (!Number.isFinite(lMin) || !Number.isFinite(lMax) || lMin < 0 || lMin >= lMax || lMax > 300)
    return "Chiều cao L: cận dưới phải nhỏ hơn cận trên và trong khoảng 0–300 mm.";
  if (!Number.isFinite(mMin) || !Number.isFinite(mMax) || mMin <= 5 || mMin >= mMax || mMax > 300)
    return "Chiều cao M: firmware yêu cầu cận dưới lớn hơn 5 mm và nhỏ hơn cận trên.";
  if (!Number.isFinite(s1On) || s1On < 50 || s1On > 600 || !Number.isFinite(s2On) || s2On < 50 || s2On > 600)
    return "Thời gian đẩy phải nằm trong khoảng 50–600 ms.";
  return null;
}

function updateConfigPreview() {
  if (!savedConfig) return;
  const values = readConfigInputs();
  const {lMin, lMax, mMin, mMax} = values;
  const issue = configIssue(values);
  $("cfg-preview").classList.toggle("invalid", Boolean(issue));
  $("cfg-save").disabled = configSaving || (!editingStation[1] && !editingStation[2]) || Boolean(issue);
  if (Number.isFinite(lMin) && Number.isFinite(lMax)) {
    write("cfg-s1-summary", `L: ${numbers.format(lMin)} – ${numbers.format(lMax)} mm`);
  }
  if (Number.isFinite(mMin) && Number.isFinite(mMax)) {
    write("cfg-s2-summary", `S: 5 – <${numbers.format(mMin)} mm · M: ${numbers.format(mMin)} – ${numbers.format(mMax)} mm`);
  }
  if (issue) {
    write("cfg-preview", issue);
    return;
  }
  let boundary = "M đi thẳng.";
  if (mMax < lMin) boundary = "Có khe giữa hai khoảng M và L. Số đo trong khe bị coi là ngoài khoảng.";
  if (mMax > lMin) boundary = "Hai khoảng M và L chồng nhau. Firmware ưu tiên L.";
  const lockedNote = !editingStation[1] && !editingStation[2]
    ? " Đang khóa chỉnh sửa — bấm \"Sửa\" ở Trạm 1 hoặc Trạm 2 để thay đổi."
    : "";
  write("cfg-preview", `Trạm 1 gạt L từ ${numbers.format(lMin)} đến ${numbers.format(lMax)} mm. ` +
    `Trạm 2 gạt S từ 5 mm đến dưới ${numbers.format(mMin)} mm. ${boundary}${lockedNote}`);
}

async function loadConfig() {
  try {
    const cfg = await api("/api/config");
    savedConfig = cfg;
    $("cfg-edit-1").disabled = false;
    $("cfg-edit-2").disabled = false;
    applyStationInputs(1, cfg);
    applyStationInputs(2, cfg);
    setStationEditing(1, false);
    setStationEditing(2, false);
    write("cfg-feedback", "");
    updateConfigPreview();
    renderConfigSync();
  } catch (error) {
    write("cfg-feedback", describe(error.message));
  }
}

for (const station of [1, 2]) {
  $(`cfg-edit-${station}`).addEventListener("click", () => {
    const next = !editingStation[station];
    setStationEditing(station, next);
    if (next) {
      write("cfg-feedback", "");
      $(stationFieldIds[station][0]).focus();
    }
  });
}

$("config-form").addEventListener("input", updateConfigPreview);
$("config-form").addEventListener("submit", async event => {
  event.preventDefault();
  if (!editingStation[1] && !editingStation[2]) return;
  const values = readConfigInputs();
  const issue = configIssue(values);
  if (issue) {
    write("cfg-feedback", issue);
    return;
  }
  configSaving = true;
  $("cfg-save").disabled = true;
  write("cfg-feedback", "Đang lưu cấu hình…");
  try {
    const res = await api("/api/config", values.payload);
    savedConfig = res.config;
    setStationEditing(1, false);
    setStationEditing(2, false);
    write(
      "cfg-feedback",
      res.published ? "Đã lưu trên laptop và gửi MQTT xuống Pico. Đang chờ xác nhận."
        : "Đã lưu trên laptop. Broker chưa nhận cấu hình."
    );
    await refreshStatus();
  } catch (error) {
    write("cfg-feedback", describe(error.message));
  } finally {
    configSaving = false;
    updateConfigPreview();
  }
});

let statusVersion = 0;
async function refreshStatus() {
  const version = ++statusVersion;
  try {
    const latest = await api("/api/status");
    if (version !== statusVersion) return;
    state = latest;
    requestOffline = false;
  } catch {
    if (version !== statusVersion) return;
    requestOffline = true;
  }
  renderStatus();
}

async function poll() {
  const started = performance.now();
  await refreshStatus();
  setTimeout(poll, Math.max(150, 1000 - (performance.now() - started)));
}

new ResizeObserver(() => {
  if (chartData && currentView === "lich-su") draw(chartData);
}).observe($("chart"));

const views = Array.from(document.querySelectorAll(".view"));
const viewLinks = Array.from(document.querySelectorAll("[data-view]"));
function showView(focusHeading = false) {
  const requested = location.hash.slice(1);
  if (requested === "main") return;
  currentView = views.some(view => view.id === requested) ? requested : "tong-quan";
  for (const view of views) view.hidden = view.id !== currentView;
  for (const link of viewLinks) {
    if (link.hash === "#" + currentView) link.setAttribute("aria-current", "page");
    else link.removeAttribute("aria-current");
  }
  if (focusHeading) {
    $(currentView).querySelector("h1").focus({preventScroll: true});
    window.scrollTo(0, 0);
  }
  if (currentView === "lich-su") refreshHistory();
  if (currentView === "cau-hinh" && !savedConfig) loadConfig();
  document.dispatchEvent(new CustomEvent("pegatron:view", {detail: currentView}));
}
window.addEventListener("hashchange", () => showView(true));
showView();
poll();
setInterval(() => {
  if (currentView === "lich-su" && !document.hidden) refreshHistory();
}, 3000);
setInterval(() => {
  if (Boolean(isLive()) !== renderedLive) renderStatus();
}, 250);

