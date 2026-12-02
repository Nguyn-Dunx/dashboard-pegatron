"""Run the repository's Pico firmware build in a separate output directory."""
from collections import deque
from dataclasses import dataclass, field
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
from tempfile import TemporaryDirectory
from threading import Lock, Thread
import time
from uuid import uuid4

TARGET = "BangTaiPhanLoai"
ARTIFACT = f"{TARGET}.uf2"
ACTIVE_STATES = {"queued", "configuring", "building"}
BUILD_TIMEOUT = 180
PROVISION_TIMEOUT = BUILD_TIMEOUT + 15


class BuildError(RuntimeError):
    pass


def build_commands(root: Path, directory: Path, env: dict[str, str]) -> list[list[str]]:
    local_tools = root / "build-dashboard" / "pico-toolchain"
    tools = local_tools if (local_tools / "sdk/2.3.1/pico_sdk_init.cmake").is_file() else Path.home() / ".pico-sdk"
    cmake = shutil.which("cmake") or tools / "cmake/v4.3.4/bin/cmake.exe"
    ninja = shutil.which("ninja") or tools / "ninja/v1.13.2/ninja.exe"
    sdk = Path(env.get("PICO_SDK_PATH") or tools / "sdk/2.3.1")
    missing = [name for name, path in (("CMake", cmake), ("Ninja", ninja),
                                       ("Pico SDK", sdk / "pico_sdk_init.cmake"))
               if not Path(path).is_file()]
    if missing:
        raise BuildError("Thiếu " + ", ".join(missing) + ". Xem mục Build firmware trong hướng dẫn.")
    toolchain = tools / "toolchain/15_2_Rel1"
    if toolchain.is_dir() and not (env.get("PICO_TOOLCHAIN_PATH") or env.get("PICO_ARM_TOOLCHAIN_PATH")):
        env["PICO_TOOLCHAIN_PATH"] = str(toolchain)
    configure = [str(cmake), "-S", str(root), "-B", str(directory), "-G", "Ninja",
                 f"-DCMAKE_MAKE_PROGRAM={ninja}", f"-DPICO_SDK_PATH={sdk}", "-DPICO_BOARD=pico2_w"]
    for name, package in (("pioasm_DIR", tools / "tools/2.3.1/pioasm"),
                          ("picotool_DIR", tools / "picotool/2.3.1/picotool")):
        if package.is_dir() and not env.get(name):
            configure.append(f"-D{name}={package}")
    return [
        configure,
        [str(cmake), "--build", str(directory), "--target", TARGET],
    ]


@dataclass
class BuildJob:
    id: str = field(default_factory=lambda: uuid4().hex)
    started_at: float = field(default_factory=time.time)
    state: str = "queued"
    message: str = "Đang chuẩn bị build…"
    finished_at: float | None = None
    revision: int = 0
    lines: deque[str] = field(default_factory=lambda: deque(maxlen=400))

    def snapshot(self):
        return {"id": self.id, "state": self.state, "message": self.message,
                "started_at": self.started_at, "finished_at": self.finished_at,
                "revision": self.revision, "lines": list(self.lines),
                "artifact": f"build-dashboard/{ARTIFACT}" if self.state == "success" else None}


class FirmwareBuilder:
    def __init__(self, root: Path):
        self.root = root
        self.output = root / "build-dashboard"
        self.artifact = self.output / ARTIFACT
        self.lock = Lock()
        self.job: BuildJob | None = None
        self.worker: Thread | None = None
        self.process: subprocess.Popen | None = None
        self.closed = False

    def start(self):
        started = self._start()
        if started is not None:
            with self.lock:
                return started[0].snapshot()
        return None

    def provision_wifi(self, ssid: str, password: str, broker_ipv4: str) -> tuple[bool, str]:
        broker_port = os.getenv("PEGATRON_MQTT_PORT", "").strip() or "1883"
        started = self._start({"PEGATRON_WIFI_SSID": ssid, "PEGATRON_WIFI_PASSWORD": password,
                               "PEGATRON_BROKER_IPV4": broker_ipv4, "PEGATRON_MQTT_PORT": broker_port})
        if started is None:
            return False, "BUILD_RUNNING"
        job, worker = started
        worker.join()
        if job.state != "success":
            return False, job.message[:256]
        endpoint = broker_ipv4 if broker_port == "1883" else f"{broker_ipv4}:{broker_port}"
        return True, f"PROVISIONED_UF2:{endpoint}"

    def _start(self, wifi: dict[str, str] | None = None):
        with self.lock:
            if self.closed or (self.job and self.job.state in ACTIVE_STATES):
                return None
            self.job = BuildJob()
            self.worker = Thread(target=self._build, args=(self.job, wifi), name="pico-build", daemon=True)
            self.worker.start()
            return self.job, self.worker

    def snapshot(self):
        with self.lock:
            return self.job.snapshot() if self.job else {"id": None, "state": "idle", "lines": [], "revision": 0}

    def _append(self, job: BuildJob, line: str):
        with self.lock:
            job.lines.append(line.rstrip()[:2500])
            job.revision += 1

    def _state(self, job: BuildJob, state: str, message: str):
        with self.lock:
            job.state, job.message = state, message
            if state not in ACTIVE_STATES:
                job.finished_at = time.time()
            job.revision += 1

    @staticmethod
    def _terminate(process):
        if process.poll() is not None:
            return
        try:
            if os.name == "nt":
                subprocess.run(["taskkill.exe", "/F", "/T", "/PID", str(process.pid)],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=4,
                               creationflags=subprocess.CREATE_NO_WINDOW)
            else:
                os.killpg(process.pid, signal.SIGKILL)
        except (OSError, subprocess.TimeoutExpired):
            pass
        if process.poll() is None:
            process.kill()

    def _run(self, job: BuildJob, command: list[str], env: dict[str, str], deadline: float):
        options = {"creationflags": subprocess.CREATE_NO_WINDOW} if os.name == "nt" else {"start_new_session": True}
        with self.lock:
            if self.closed:
                raise BuildError("Dashboard đã dừng.")
            process = subprocess.Popen(command, cwd=self.root, env=env, stdout=subprocess.PIPE,
                                       stderr=subprocess.STDOUT, encoding="utf-8", errors="replace", **options)
            self.process = process

        def read_output():
            passwords = tuple(env.get(key) for key in ("PEGATRON_WIFI_PASSWORD", "PEGATRON_MQTT_PASSWORD"))
            with process.stdout:
                for line in process.stdout:
                    for password in passwords:
                        if password:
                            line = line.replace(password, "[ẩn mật khẩu]")
                    self._append(job, line)

        reader = Thread(target=read_output, name="pico-build-output", daemon=True)
        reader.start()
        try:
            exit_code = process.wait(timeout=max(0, deadline - time.monotonic()))
        except subprocess.TimeoutExpired as error:
            self._terminate(process)
            process.wait()
            raise BuildError(f"Build quá {BUILD_TIMEOUT} giây.") from error
        finally:
            reader.join(timeout=2)
            with self.lock:
                self.process = None
        if exit_code:
            raise BuildError(f"CMake kết thúc với mã lỗi {exit_code}. Xem chi tiết trong log.")

    def _reference_flags(self):
        header = self.root / "build" / "pegatron_local_config.h"
        if not header.is_file():
            return []
        values = re.findall(r"^#define (PEGATRON_REFERENCE_[12]_MM)\s+(\d{1,4})\b",
                            header.read_text(encoding="utf-8"), re.MULTILINE)
        return [f"-D{name}={int(value)}" for name, value in values if int(value) <= 2000]

    def _build(self, job: BuildJob, wifi: dict[str, str] | None):
        deadline = time.monotonic() + BUILD_TIMEOUT
        try:
            env = os.environ.copy()
            # The broker account in the FastAPI process belongs to the dashboard.
            env["PEGATRON_MQTT_PASSWORD"] = env.get("PEGATRON_FIRMWARE_MQTT_PASSWORD", "")
            if wifi is not None:
                env.update(wifi)
                env["CXXFLAGS"] = (env.get("CXXFLAGS", "") + " -DENABLE_WIFI=1").strip()
            self.output.mkdir(exist_ok=True)
            with TemporaryDirectory(prefix="cmake-", dir=self.output) as work:
                directory = Path(work)
                self._state(job, "configuring", "Đang cấu hình CMake…")
                self._append(job, "Cấu hình Pico 2 W với CMake và Ninja")
                configure, compile_firmware = build_commands(self.root, directory, env)
                if wifi is not None:
                    configure.extend(self._reference_flags())
                self._run(job, configure, env, deadline)
                self._state(job, "building", "Đang biên dịch firmware…")
                self._append(job, f"Biên dịch target {TARGET}")
                self._run(job, compile_firmware, env, deadline)
                product = directory / ARTIFACT
                if not product.is_file() or product.stat().st_size == 0:
                    raise BuildError(f"Build kết thúc nhưng thiếu {ARTIFACT}.")
                product.replace(self.artifact)
            self._append(job, f"Đã tạo build-dashboard/{ARTIFACT}")
            self._state(job, "success", "Đã tạo firmware UF2.")
        except (BuildError, OSError) as error:
            self._append(job, str(error))
            self._state(job, "failed", str(error))

    def close(self):
        with self.lock:
            self.closed = True
            process, worker = self.process, self.worker
        if process is not None:
            self._terminate(process)
        if worker is not None:
            worker.join(timeout=3)
