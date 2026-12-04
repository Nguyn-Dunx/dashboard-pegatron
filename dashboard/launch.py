"""Start and monitor the local dashboard, broker, and selected data source."""
import argparse
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import time
from urllib.request import urlopen
import webbrowser


def listening(port):
    with socket.socket() as connection:
        connection.settimeout(0.4)
        return connection.connect_ex(("127.0.0.1", port)) == 0


def probe(url):
    try:
        with urlopen(url + "/api/status", timeout=0.6) as response:
            status = json.load(response)
        return status if isinstance(status, dict) and status.get("device_id") else None
    except (OSError, ValueError):
        return None


def main():
    parser = argparse.ArgumentParser(description="Chạy dashboard PEGATRON.")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--sim", action="store_true", help="Chạy giả lập.")
    modes.add_argument("--pico", action="store_true", help="Kết nối Pico thật.")
    parser.add_argument("--com", default="COM6", help="Cổng USB của Pico (mặc định COM6).")
    parser.add_argument("--no-browser", action="store_true", help="Chỉ chạy máy chủ.")
    args = parser.parse_args()
    physical = args.pico
    if not (args.sim or args.pico):
        print("1. Giả lập\n2. Pico thật")
        choice = input("Chọn chế độ [1]: ").strip()
        if choice not in ("", "1", "2"):
            parser.error("Chọn 1 hoặc 2.")
        physical = choice == "2"
        if physical:
            args.com = input(f"Cổng USB [{args.com}]: ").strip() or args.com

    device = "pico-01" if physical else "sorter-sim"
    web_port = int(os.getenv("PEGATRON_WEB_PORT", "8000"))
    mqtt_port = int(os.getenv("PEGATRON_MQTT_PORT", "1883"))
    if not (1 <= web_port <= 65535 and 1 <= mqtt_port <= 65535):
        raise ValueError("PEGATRON_WEB_PORT và PEGATRON_MQTT_PORT phải nằm trong khoảng 1–65535.")
    url = f"http://127.0.0.1:{web_port}"
    open_url = f"{url}/?v=12"
    current = probe(url)
    if current:
        if current["device_id"] != device:
            raise RuntimeError(f"Dashboard đang chạy với {current['device_id']}. Hãy dừng phiên đó để đổi chế độ.")
        print(f"Dashboard đang mở tại {url}", flush=True)
        if not args.no_browser:
            webbrowser.open(open_url)
        return
    for port in (web_port, mqtt_port):
        if listening(port):
            raise RuntimeError(f"Cổng {port} đang được sử dụng. Hãy dừng tiến trình cũ hoặc đổi cổng.")

    env = os.environ | {
        "PEGATRON_DEVICE_ID": device, "PEGATRON_MQTT_HOST": "127.0.0.1",
        "PEGATRON_MQTT_PORT": str(mqtt_port), "PEGATRON_HARDWARE_CONTROL": "1" if physical else "0",
        "PEGATRON_ESTOP_ABSENT": "0", "PYTHONUTF8": "1", "PYTHONUNBUFFERED": "1",
    }
    source = ["serial_bridge.py", "--logs-only", "--port", args.com, "--device", device,
              "--port-mqtt", str(mqtt_port)] if physical else ["simulator.py"]
    interactive_sim = not physical and sys.stdin.isatty()
    if interactive_sim:
        source.append("--interactive")
    children = {}

    def start(name, command, interactive=False):
        children[name] = subprocess.Popen([sys.executable, *command], cwd=Path(__file__).parent, env=env,
                                          stdin=None if interactive else subprocess.DEVNULL)

    def verify_children():
        for name, process in children.items():
            if (code := process.poll()) is not None:
                raise RuntimeError(f"{name} đã dừng (mã {code}). Xem log phía trên.")

    try:
        start("Broker", ["broker/dev_broker.py", "--port", str(mqtt_port), "--bind",
                         "0.0.0.0" if physical else "127.0.0.1"])
        start("Dashboard", ["-m", "uvicorn", "app:app", "--host", "127.0.0.1", "--port", str(web_port)])
        deadline = time.monotonic() + 25
        while time.monotonic() < deadline:
            verify_children()
            if (status := probe(url)) and status["device_id"] == device and status.get("broker_connected"):
                break
            time.sleep(0.25)
        else:
            raise RuntimeError("Dashboard chưa kết nối được broker. Xem log phía trên.")

        start("USB Console" if physical else "Simulator", source, interactive_sim)
        print(f"\nPEGATRON • {url} • {device}\nNhấn Ctrl+C để dừng.\n", flush=True)
        if not args.no_browser:
            webbrowser.open(open_url)
        while True:
            verify_children()
            time.sleep(0.5)
    except KeyboardInterrupt:
        print("\nĐang dừng dashboard…", flush=True)
        # Ctrl+C also reaches children sharing the launcher console.
        time.sleep(0.8)
    finally:
        for process in reversed(list(children.values())):
            if process.poll() is None:
                process.terminate()
        for process in children.values():
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
    except (OSError, ValueError, RuntimeError) as error:
        print(error, file=sys.stderr)
        sys.exit(1)
