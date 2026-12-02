"use strict";

(() => {
  const buildUrl = "/api/firmware/build";
  const activeStates = new Set(["queued", "configuring", "building"]);
  const labels = {
    idle: ["Chưa build", "neutral"],
    queued: ["Đang chờ", "neutral"],
    configuring: ["Đang cấu hình", "neutral"],
    building: ["Đang biên dịch", "warning"],
    success: ["Thành công", "good"],
    failed: ["Thất bại", "error"],
  };
  const buildErrors = {
    BUILD_RUNNING: "Đã có một lượt build đang chạy.",
    LOCAL_BUILD_ONLY: "Mở dashboard tại localhost trên laptop để build.",
  };
  let job = null;
  let stream = null;
  let starting = false;
  let readingBuild = false;
  let readingConsole = false;
  let consoleLines = [];

  function visible() {
    return !$("log-build").hidden && !document.hidden;
  }

  function replaceLog(name, text) {
    const log = $(name + "-log");
    const previous = log.scrollTop;
    write(log.id, text);
    log.scrollTop = $(name + "-follow").checked ? log.scrollHeight : previous;
  }

  for (const name of ["build", "console"]) {
    $(name + "-follow").addEventListener("change", event => {
      const log = $(name + "-log");
      if (event.target.checked) log.scrollTop = log.scrollHeight;
    });
  }

  function renderBuildTime() {
    const elapsed = job?.started_at == null ? null : (job.finished_at ?? Date.now() / 1000) - job.started_at;
    write("build-time", duration(elapsed));
  }

  function stopStream() {
    stream?.close();
    stream = null;
  }

  function renderBuild(data) {
    job = data;
    const [label, tone] = labels[data.state];
    $("build-state").className = `badge ${tone}`;
    write("build-state", label);
    $("build-start").disabled = starting || activeStates.has(data.state);
    write("build-message", data.message || "Tạo file UF2 trên laptop. Có thể build khi chưa cắm Pico.");
    replaceLog("build", data.lines.length ? data.lines.join("\n") : "Chờ lệnh build.");
    $("build-output").hidden = !data.artifact;
    write("build-path", data.artifact || "");
    if (data.artifact) {
      $("build-download").href = `${buildUrl}/${encodeURIComponent(data.id)}/uf2`;
    } else {
      $("build-download").removeAttribute("href");
    }
    renderBuildTime();
  }

  function followBuild() {
    if (stream || !visible() || !activeStates.has(job?.state)) return;
    const events = new EventSource(`${buildUrl}/${encodeURIComponent(job.id)}/events`);
    stream = events;
    events.onmessage = event => {
      if (stream !== events) return;
      renderBuild(JSON.parse(event.data));
      if (!activeStates.has(job.state)) stopStream();
    };
    events.onerror = () => {
      if (stream !== events) return;
      stopStream();
      write("build-message", "Đang kết nối lại luồng log build…");
    };
  }

  async function refreshBuild() {
    if (readingBuild || starting || stream) return;
    readingBuild = true;
    try {
      const data = await api(buildUrl);
      if (starting) return;
      renderBuild(data);
      followBuild();
    } catch (error) {
      write("build-message", buildErrors[error.message] || describe(error.message));
    } finally {
      readingBuild = false;
    }
  }

  $("build-start").addEventListener("click", async () => {
    if (starting) return;
    starting = true;
    $("build-start").disabled = true;
    write("build-message", "Đang gửi yêu cầu build…");
    try {
      const started = await api(buildUrl, {});
      starting = false;
      renderBuild(started);
      followBuild();
    } catch (error) {
      starting = false;
      $("build-start").disabled = activeStates.has(job?.state);
      write("build-message", buildErrors[error.message] || describe(error.message));
    }
  });

  function renderConsole() {
    const search = $("console-filter").value.trim().toLocaleLowerCase("vi");
    const lines = consoleLines.filter(line => line.message.toLocaleLowerCase("vi").includes(search));
    write("console-count", `${numbers.format(lines.length)} dòng`);
    const empty = consoleLines.length ? "Không tìm thấy dòng log khớp." : "Chưa có log USB.";
    replaceLog("console", lines.length ? lines.map(line => `[${dateTime.format(line.at * 1000)}] ${line.message}`).join("\n") : empty);
  }

  async function refreshConsole() {
    if (readingConsole) return;
    readingConsole = true;
    try {
      consoleLines = await api("/api/logs?limit=200");
      renderConsole();
      write("console-hint", consoleLines.length
        ? "Thời điểm dashboard nhận log."
        : "Mở với chế độ Pico thật để nhận log qua cổng COM.");
    } catch {
      write("console-hint", "Dashboard chưa đọc được log USB. Đang giữ các dòng đã nhận.");
    } finally {
      readingConsole = false;
    }
  }

  function refreshWorkspace() {
    if (visible()) {
      refreshBuild();
      refreshConsole();
    } else {
      stopStream();
    }
  }

  $("console-filter").addEventListener("input", renderConsole);
  document.addEventListener("pegatron:view", refreshWorkspace);
  document.addEventListener("visibilitychange", refreshWorkspace);
  refreshWorkspace();
  setInterval(refreshWorkspace, 2000);
  setInterval(() => {
    if (visible() && activeStates.has(job?.state)) renderBuildTime();
  }, 500);
})();
