"""Windows companion agent for the Arduino Mega PC Control Panel."""

from __future__ import annotations

import json
import os
import queue
import shutil
import subprocess
import sys
import threading
import time
import webbrowser
from datetime import datetime
from pathlib import Path

import psutil
import serial
from serial.tools import list_ports

try:
    import wmi
except ImportError:
    wmi = None


ROOT = Path(__file__).resolve().parent
CONFIG_PATH = ROOT / "config.json"
DOWNLOADS_PATH = ROOT / "downloads"
ARDUINO_VIDS = {0x2341, 0x2A03, 0x1A86}


def load_config() -> dict:
    with CONFIG_PATH.open("r", encoding="utf-8") as file:
        return json.load(file)


def find_serial_port(configured_port: str) -> str:
    if "://" in configured_port:
        return configured_port
    if configured_port.lower() != "auto":
        return configured_port

    ports = list(list_ports.comports())
    if not ports:
        raise RuntimeError("Не знайдено жодного COM-порту")

    likely = [port for port in ports if port.vid in ARDUINO_VIDS]
    if not likely:
        likely = [
            port for port in ports
            if any(word in (port.description or "").lower()
                   for word in ("arduino", "mega", "ch340", "usb serial"))
        ]

    if len(likely) == 1:
        return likely[0].device
    if len(ports) == 1:
        return ports[0].device

    choices = ", ".join(f"{port.device} ({port.description})" for port in ports)
    raise RuntimeError(
        "Не вдалося однозначно визначити Arduino. "
        f"Вкажіть serial_port у config.json. Доступні: {choices}"
    )


def expanded_command(command: list[str]) -> list[str]:
    result = [os.path.expandvars(item) for item in command]
    executable = result[0]
    if not Path(executable).is_file():
        found = shutil.which(executable)
        if found:
            result[0] = found
    return result


class SystemMonitor:
    def __init__(self, disk_path: str) -> None:
        self.disk_path = os.path.expandvars(disk_path)
        self.previous_network = psutil.net_io_counters()
        self.previous_network_time = time.monotonic()
        self.lhm = None
        self.last_lhm_attempt = 0.0
        self.reported_lhm_error = False
        psutil.cpu_percent(interval=None)

    def connect_lhm(self) -> None:
        if wmi is None or time.monotonic() - self.last_lhm_attempt < 10:
            return
        self.last_lhm_attempt = time.monotonic()
        try:
            self.lhm = wmi.WMI(namespace=r"root\LibreHardwareMonitor")
            if self.reported_lhm_error:
                print("[OK] LibreHardwareMonitor підключено: температури та GPU доступні.")
            self.reported_lhm_error = False
        except Exception:
            self.lhm = None
            if not self.reported_lhm_error:
                print("[INFO] LibreHardwareMonitor не знайдено: температури та GPU будуть 0.")
                self.reported_lhm_error = True

    @staticmethod
    def _sensor_identity(sensor) -> str:
        return " ".join(
            str(getattr(sensor, field, "") or "")
            for field in ("Name", "Identifier", "Parent")
        ).lower()

    def hardware_values(self) -> tuple[float, float, float]:
        self.connect_lhm()
        if self.lhm is None:
            return 0.0, 0.0, 0.0

        cpu_temperatures: list[float] = []
        gpu_temperatures: list[float] = []
        gpu_loads: list[float] = []
        try:
            for sensor in self.lhm.Sensor():
                value = getattr(sensor, "Value", None)
                if value is None:
                    continue
                identity = self._sensor_identity(sensor)
                sensor_type = str(getattr(sensor, "SensorType", "")).lower()
                numeric_value = float(value)
                if "cpu" in identity and sensor_type == "temperature":
                    cpu_temperatures.append(numeric_value)
                elif "gpu" in identity and sensor_type == "temperature" and "memory" not in identity:
                    gpu_temperatures.append(numeric_value)
                elif "gpu" in identity and sensor_type == "load" and any(
                    name in identity for name in ("gpu core", "render", "3d", "d3d")
                ):
                    gpu_loads.append(numeric_value)
        except Exception:
            self.lhm = None
            return 0.0, 0.0, 0.0

        return (
            max(cpu_temperatures, default=0.0),
            max(gpu_loads, default=0.0),
            max(gpu_temperatures, default=0.0),
        )

    def packet(self) -> str:
        cpu_load = psutil.cpu_percent(interval=None)
        memory = psutil.virtual_memory()
        disk = psutil.disk_usage(self.disk_path)
        network = psutil.net_io_counters()
        now = time.monotonic()
        elapsed = max(now - self.previous_network_time, 0.001)
        download = max(0, network.bytes_recv - self.previous_network.bytes_recv) * 8 / elapsed / 1_000_000
        upload = max(0, network.bytes_sent - self.previous_network.bytes_sent) * 8 / elapsed / 1_000_000
        self.previous_network = network
        self.previous_network_time = now

        cpu_temp, gpu_load, gpu_temp = self.hardware_values()
        gib = 1024 ** 3
        ram_used = (memory.total - memory.available) / gib
        ram_total = memory.total / gib
        uptime = max(0, int(time.time() - psutil.boot_time()))

        return (
            f"SYS,cpu={cpu_load:.1f},ct={cpu_temp:.1f},"
            f"gpu={gpu_load:.1f},gt={gpu_temp:.1f},"
            f"ram={ram_used:.2f},ramtotal={ram_total:.2f},"
            f"disk={disk.percent:.1f},down={download:.2f},up={upload:.2f},"
            f"uptime={uptime}\n"
        )


def launch_program(program_id: str, programs: dict) -> None:
    item = programs.get(program_id)
    if not item:
        print(f"[WARN] Невідомий ID програми: {program_id}")
        return

    name = item.get("name", f"ID {program_id}")
    kind = item.get("type", "command")

    try:
        if kind == "url":
            if not webbrowser.open(item["target"]):
                raise RuntimeError("Windows не підтвердила відкриття браузера")
        elif kind == "command":
            command = expanded_command(item["command"])
            subprocess.Popen(command, shell=False, close_fds=True)
        else:
            raise ValueError(f"непідтримуваний тип: {kind}")
        print(f"[OK] Запущено: {name}")
    except (FileNotFoundError, KeyError, OSError, ValueError, RuntimeError) as error:
        print(f"[ERROR] Не вдалося запустити {name}: {error}")
        print("        Перевірте шлях у pc-agent/config.json")


class LogReceiver:
    def __init__(self) -> None:
        self.file = None
        self.filename = ""
        self.path: Path | None = None

    def process(self, line: str) -> bool:
        if line.startswith("LOG_BEGIN,"):
            self.close()
            self.filename = Path(line.split(",", 1)[1]).name
            DOWNLOADS_PATH.mkdir(exist_ok=True)
            stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
            self.path = DOWNLOADS_PATH / f"{Path(self.filename).stem}-{stamp}.csv"
            self.file = self.path.open("w", encoding="utf-8", newline="")
            print(f"[INFO] Отримання {self.filename}...")
            return True

        if line.startswith("LOG_END,"):
            saved_path = self.path
            self.close()
            if saved_path:
                print(f"[OK] Лог збережено: {saved_path}")
            return True

        if self.file:
            self.file.write(line + "\n")
            return True
        return False

    def close(self) -> None:
        if self.file:
            self.file.close()
        self.file = None
        self.filename = ""
        self.path = None


def console_reader(commands: queue.Queue[str]) -> None:
    help_text = "Команди: logs, events, sd, help, quit"
    print(f"[INFO] {help_text}")
    while True:
        try:
            command = input("> ").strip().lower()
        except (EOFError, KeyboardInterrupt):
            return
        mapping = {
            "logs": "LOGS,READ,SYSTEM.CSV\n",
            "events": "LOGS,READ,EVENTS.CSV\n",
            "sd": "SD,STATUS\n",
        }
        if command in mapping:
            commands.put(mapping[command])
        elif command == "help":
            print(f"[INFO] {help_text}")
        elif command in {"quit", "exit"}:
            commands.put("__QUIT__")
            return
        elif command:
            print(f"[WARN] Невідома команда. {help_text}")


def process_line(line: str, programs: dict, logs: LogReceiver) -> None:
    if logs.process(line):
        return
    if line == "PONG":
        return
    print(f"[ARDUINO] {line}")
    prefix = "CMD,LAUNCH="
    if line.startswith(prefix):
        launch_program(line[len(prefix):].strip(), programs)


def open_serial_connection(port: str, baud_rate: int):
    if "://" in port:
        return serial.serial_for_url(port, baudrate=baud_rate, timeout=0.2)
    device = serial.Serial(baudrate=baud_rate, timeout=0.2)
    device.port = port
    device.dtr = False
    device.rts = False
    device.open()
    return device


def run() -> None:
    config = load_config()
    baud_rate = int(config.get("baud_rate", 115200))
    ping_interval = float(config.get("ping_interval_seconds", 2))
    monitor_interval = float(config.get("monitor_interval_seconds", 1))
    monitor = SystemMonitor(str(config.get("disk_path", "C:\\")))
    commands: queue.Queue[str] = queue.Queue()
    threading.Thread(target=console_reader, args=(commands,), daemon=True).start()
    logs = LogReceiver()

    while True:
        try:
            port = find_serial_port(str(config.get("serial_port", "auto")))
            print(f"[INFO] Підключення до {port} на {baud_rate} бод...")
            with open_serial_connection(port, baud_rate) as device:
                print("[OK] Панель підключена. Натисніть Ctrl+C для виходу.")
                last_ping = time.monotonic()
                last_monitor_update = time.monotonic()
                while True:
                    raw = device.readline()
                    if raw:
                        process_line(
                            raw.decode("utf-8", errors="replace").strip(),
                            config["programs"],
                            logs,
                        )

                    try:
                        command = commands.get_nowait()
                        if command == "__QUIT__":
                            logs.close()
                            return
                        device.write(command.encode("ascii"))
                    except queue.Empty:
                        pass

                    now = time.monotonic()
                    if now - last_monitor_update >= monitor_interval:
                        device.write(monitor.packet().encode("ascii"))
                        last_monitor_update = now
                    if now - last_ping >= ping_interval:
                        device.write(b"PING\n")
                        last_ping = now
        except KeyboardInterrupt:
            logs.close()
            print("\n[INFO] Агент зупинено.")
            return
        except (OSError, serial.SerialException, RuntimeError, KeyError, json.JSONDecodeError) as error:
            print(f"[ERROR] {error}")
            print("[INFO] Повторне підключення через 3 секунди...")
            time.sleep(3)


if __name__ == "__main__":
    if os.name != "nt":
        print("[WARN] Цей профіль запуску налаштований для Windows.")
    try:
        run()
    except FileNotFoundError:
        sys.exit(f"Не знайдено файл налаштувань: {CONFIG_PATH}")
