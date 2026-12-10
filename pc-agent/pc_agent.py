"""Windows companion agent for the Arduino Mega PC Control Panel."""

from __future__ import annotations

import asyncio
import ctypes
import json
import os
import queue
import shutil
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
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

try:
    import comtypes
    from pycaw.pycaw import AudioUtilities
except ImportError:
    comtypes = None
    AudioUtilities = None

try:
    from winrt.windows.media.control import (
        GlobalSystemMediaTransportControlsSessionManager as MediaManager,
    )
except ImportError:
    MediaManager = None


ROOT = Path(__file__).resolve().parent
CONFIG_PATH = ROOT / "config.json"
DOWNLOADS_PATH = ROOT / "downloads"
ARDUINO_VIDS = {0x2341, 0x2A03, 0x1A86}

KEYEVENTF_EXTENDEDKEY = 0x0001
KEYEVENTF_KEYUP = 0x0002
VOLUME_STEP = 0.05  # 5% per step

# WMO Weather interpretation codes -> Ukrainian labels (<= 13 chars for TFT)
WMO_CONDITIONS: dict[int, str] = {
    0: "Ясно",
    1: "Перев. ясно",
    2: "Мінл. хмарно",
    3: "Похмуро",
    45: "Туман",
    48: "Паморозь",
    51: "Легка мряка",
    53: "Мряка",
    55: "Сильна мряка",
    56: "Криж. мряка",
    57: "Криж. мряка",
    61: "Невел. дощ",
    63: "Дощ",
    65: "Сильний дощ",
    66: "Криж. дощ",
    67: "Криж. дощ",
    71: "Невел. сніг",
    73: "Сніг",
    75: "Сильний сніг",
    77: "Сніж. крупа",
    80: "Злива",
    81: "Злива",
    82: "Сильна злива",
    85: "Снігопад",
    86: "Снігопад",
    95: "Гроза",
    96: "Гроза з градом",
    99: "Гроза з градом",
}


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


class MediaController:
    """Controls Windows master audio (Core Audio / pycaw) and media sessions (WinRT GSMTC)."""

    FALLBACK_VK: dict[str, int] = {
        "VOLUME=UP": 0xAF,
        "VOLUME=DOWN": 0xAE,
        "MEDIA=MUTE": 0xAD,
        "MEDIA=PLAY_PAUSE": 0xB3,
        "MEDIA=NEXT": 0xB0,
        "MEDIA=PREVIOUS": 0xB1,
    }

    def __init__(self) -> None:
        self._endpoint = None

    def _get_volume_endpoint(self):
        if AudioUtilities is None:
            return None
        if self._endpoint is None:
            if comtypes is not None:
                try:
                    comtypes.CoInitialize()
                except OSError:
                    pass
            speakers = AudioUtilities.GetSpeakers()
            self._endpoint = speakers.EndpointVolume
        return self._endpoint

    def _adjust_volume(self, delta: float) -> bool:
        try:
            vol = self._get_volume_endpoint()
            if vol is None:
                return False
            current = float(vol.GetMasterVolumeLevelScalar())
            target = max(0.0, min(1.0, current + delta))
            vol.SetMasterVolumeLevelScalar(target, None)
            if delta > 0 and vol.GetMute():
                vol.SetMute(0, None)
            print(f"[MEDIA] Гучність: {round(target * 100)}%")
            return True
        except Exception as err:
            self._endpoint = None
            print(f"[WARN] CoreAudio помилка гучності: {err}")
            return False

    def _toggle_mute(self) -> bool:
        try:
            vol = self._get_volume_endpoint()
            if vol is None:
                return False
            new_mute = 0 if vol.GetMute() else 1
            vol.SetMute(new_mute, None)
            state = "вимкнено (Mute)" if new_mute else "увімкнено"
            print(f"[MEDIA] Звук {state}")
            return True
        except Exception as err:
            self._endpoint = None
            print(f"[WARN] CoreAudio помилка Mute: {err}")
            return False

    @staticmethod
    async def _winrt_transport(action: str) -> tuple[bool, str]:
        mgr = await MediaManager.request_async()
        session = mgr.get_current_session()
        if session is None:
            sessions = mgr.get_sessions()
            if sessions and len(sessions) > 0:
                session = sessions[0]
        if session is None:
            return False, "немає активного плеєра/браузера з медіа"

        app_name = str(session.source_app_user_model_id or "media")
        if action == "MEDIA=PLAY_PAUSE":
            ok = await session.try_toggle_play_pause_async()
            return bool(ok), f"Відтворення/Пауза ({app_name})"
        if action == "MEDIA=NEXT":
            ok = await session.try_skip_next_async()
            return bool(ok), f"Наступний трек ({app_name})"
        if action == "MEDIA=PREVIOUS":
            ok = await session.try_skip_previous_async()
            return bool(ok), f"Попередній трек ({app_name})"
        return False, action

    def _control_transport(self, action: str) -> bool:
        if MediaManager is None:
            return False
        try:
            ok, info = asyncio.run(self._winrt_transport(action))
            if ok:
                print(f"[MEDIA] {info}")
                return True
            print(f"[INFO] Медіа ({action}): {info}")
            return False
        except Exception as err:
            print(f"[WARN] WinRT Media помилка ({action}): {err}")
            return False

    def _fallback_vk(self, action: str) -> bool:
        vk = self.FALLBACK_VK.get(action)
        if vk is None or os.name != "nt":
            return False
        try:
            user32 = ctypes.windll.user32
            user32.keybd_event(vk, 0, KEYEVENTF_EXTENDEDKEY, 0)
            user32.keybd_event(vk, 0, KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP, 0)
            return True
        except Exception:
            return False

    def handle(self, action: str) -> bool:
        if action not in self.FALLBACK_VK:
            return False
        if action == "VOLUME=UP":
            if not self._adjust_volume(+VOLUME_STEP):
                self._fallback_vk(action)
            return True
        if action == "VOLUME=DOWN":
            if not self._adjust_volume(-VOLUME_STEP):
                self._fallback_vk(action)
            return True
        if action == "MEDIA=MUTE":
            if not self._toggle_mute():
                self._fallback_vk(action)
            return True
        if not self._control_transport(action):
            self._fallback_vk(action)
        return True


class WeatherProvider:
    """Asynchronous Open-Meteo weather fetcher (no API key required)."""

    def __init__(self, weather_cfg: dict) -> None:
        raw_city = str(weather_cfg.get("city", "Рівне")).replace(",", " ").strip()
        self.city = (raw_city or "Рівне")[:10]
        self.latitude = float(weather_cfg.get("latitude", 50.6199))
        self.longitude = float(weather_cfg.get("longitude", 26.2516))
        self.interval = max(60.0, float(weather_cfg.get("update_interval_seconds", 600)))
        self._lock = threading.Lock()
        self._packet: str | None = None
        self._version = 0
        self._force_event = threading.Event()
        threading.Thread(target=self._worker, daemon=True).start()

    def fetch_once(self) -> str | None:
        params = urllib.parse.urlencode({
            "latitude": f"{self.latitude:.4f}",
            "longitude": f"{self.longitude:.4f}",
            "current": (
                "temperature_2m,relative_humidity_2m,apparent_temperature,"
                "surface_pressure,wind_speed_10m,weather_code"
            ),
            "wind_speed_unit": "ms",
        })
        url = f"https://api.open-meteo.com/v1/forecast?{params}"
        req = urllib.request.Request(url, headers={"User-Agent": "ArduinoMegaPCControlPanel/1.0"})
        with urllib.request.urlopen(req, timeout=8) as resp:
            payload = json.loads(resp.read().decode("utf-8"))

        cur = payload["current"]
        temp = float(cur.get("temperature_2m", 0.0))
        feels = float(cur.get("apparent_temperature", temp))
        humidity = int(round(float(cur.get("relative_humidity_2m", 0))))
        pressure = int(round(float(cur.get("surface_pressure", 1013))))
        wind = float(cur.get("wind_speed_10m", 0.0))
        code = int(cur.get("weather_code", 0))
        condition = WMO_CONDITIONS.get(code, "Хмарно")

        return (
            f"WEATHER,temp={temp:.1f},feels={feels:.1f},humidity={humidity},"
            f"pressure={pressure},wind={wind:.1f},condition={condition},city={self.city}\n"
        )

    def _worker(self) -> None:
        while True:
            try:
                pkt = self.fetch_once()
                if pkt:
                    with self._lock:
                        self._packet = pkt
                        self._version += 1
                    print(f"[WEATHER] Оновлено ({self.city}): {pkt.strip()}")
            except (urllib.error.URLError, TimeoutError, KeyError, ValueError, OSError) as err:
                print(f"[WARN] Не вдалося оновити погоду ({self.city}): {err}")

            self._force_event.wait(timeout=self.interval)
            self._force_event.clear()

    def trigger_refresh(self) -> None:
        self._force_event.set()

    def latest(self) -> tuple[str | None, int]:
        with self._lock:
            return self._packet, self._version


class SystemMonitor:
    def __init__(self, disk_path: str) -> None:
        self.disk_path = os.path.expandvars(disk_path)
        self.previous_network = psutil.net_io_counters()
        self.previous_network_time = time.monotonic()
        self.lhm = None
        self.lhm_http_url = "http://127.0.0.1:8085/data.json"
        self.lhm_http_available = False
        self.last_lhm_attempt = 0.0
        self.last_http_attempt = 0.0
        self.reported_hw_source = ""
        self.nvidia_smi_path = shutil.which("nvidia-smi")
        psutil.cpu_percent(interval=None)

    @staticmethod
    def _parse_lhm_number(raw: object) -> float | None:
        if raw is None:
            return None
        text = str(raw).strip().replace(",", ".")
        token = text.split()[0] if text else ""
        try:
            return float(token)
        except ValueError:
            return None

    def _walk_lhm_json(
        self,
        node: dict,
        hw_kind: str,
        section: str,
        cpu_temps: list[float],
        gpu_temps: list[float],
        gpu_loads: list[float],
    ) -> None:
        text = str(node.get("Text", "") or "")
        low = text.lower()
        img = str(node.get("ImageURL", "") or "").lower()

        if "cpu" in img or any(k in low for k in ("intel core", "amd ryzen", "xeon", "pentium", "celeron")):
            hw_kind = "cpu"
        elif any(k in img for k in ("nvidia", "ati", "gpu", "intel_gpu")) or any(
            k in low for k in ("geforce", "radeon", "rtx ", "gtx ", "uhd graphics", "iris ")
        ):
            hw_kind = "gpu"

        if low in ("temperatures", "температури"):
            section = "temp"
        elif low in ("load", "навантаження"):
            section = "load"
        elif low in ("clocks", "powers", "voltages", "fans", "controls", "data", "throughput", "levels"):
            section = low

        children = node.get("Children") or []
        if not children:
            val = self._parse_lhm_number(node.get("Value"))
            if val is None or val <= 0.0:
                return
            if hw_kind == "cpu" and section == "temp":
                if "distance" not in low:
                    cpu_temps.append(val)
            elif hw_kind == "gpu" and section == "temp":
                if "memory" not in low and "hot spot" not in low:
                    gpu_temps.append(val)
            elif hw_kind == "gpu" and section == "load":
                if any(k in low for k in ("gpu core", "d3d 3d", "render", "3d")):
                    gpu_loads.append(val)
            return

        for child in children:
            if isinstance(child, dict):
                self._walk_lhm_json(child, hw_kind, section, cpu_temps, gpu_temps, gpu_loads)

    def _read_lhm_http(self) -> tuple[float, float, float] | None:
        now = time.monotonic()
        if not self.lhm_http_available and now - self.last_http_attempt < 10.0:
            return None
        self.last_http_attempt = now
        try:
            req = urllib.request.Request(self.lhm_http_url, headers={"User-Agent": "ArduinoMegaPCControlPanel/1.0"})
            with urllib.request.urlopen(req, timeout=0.45) as resp:
                data = json.loads(resp.read().decode("utf-8", errors="replace"))
            cpu_temps: list[float] = []
            gpu_temps: list[float] = []
            gpu_loads: list[float] = []
            self._walk_lhm_json(data, "", "", cpu_temps, gpu_temps, gpu_loads)
            self.lhm_http_available = True
            if self.reported_hw_source != "lhm_http":
                print("[OK] LibreHardwareMonitor (HTTP :8085) підключено: температури CPU/GPU доступні.")
                self.reported_hw_source = "lhm_http"
            return (
                max(cpu_temps, default=0.0),
                max(gpu_loads, default=0.0),
                max(gpu_temps, default=0.0),
            )
        except Exception:
            self.lhm_http_available = False
            return None

    def _read_nvidia_smi(self) -> tuple[float, float]:
        if not self.nvidia_smi_path:
            return 0.0, 0.0
        try:
            flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
            out = subprocess.check_output(
                [
                    self.nvidia_smi_path,
                    "--query-gpu=utilization.gpu,temperature.gpu",
                    "--format=csv,noheader,nounits",
                ],
                stderr=subprocess.DEVNULL,
                timeout=1.0,
                creationflags=flags,
            ).decode("utf-8", errors="replace").strip()
            first = out.splitlines()[0] if out else ""
            parts = [p.strip() for p in first.split(",")]
            if len(parts) >= 2:
                return float(parts[0]), float(parts[1])
        except Exception:
            pass
        return 0.0, 0.0

    def connect_lhm(self) -> None:
        if wmi is None or self.lhm is not None or time.monotonic() - self.last_lhm_attempt < 10:
            return
        self.last_lhm_attempt = time.monotonic()
        for ns in (r"root\LibreHardwareMonitor", r"root\OpenHardwareMonitor"):
            try:
                self.lhm = wmi.WMI(namespace=ns)
                if self.reported_hw_source != "lhm_wmi":
                    print(f"[OK] {ns} підключено: температури та GPU доступні.")
                    self.reported_hw_source = "lhm_wmi"
                return
            except Exception:
                self.lhm = None

    @staticmethod
    def _sensor_identity(sensor) -> str:
        return " ".join(
            str(getattr(sensor, field, "") or "")
            for field in ("Name", "Identifier", "Parent")
        ).lower()

    def hardware_values(self) -> tuple[float, float, float]:
        # 1. Try LibreHardwareMonitor Remote Web Server (works on all .NET 8/9 & .NET 4.7.2 versions!)
        http_vals = self._read_lhm_http()
        if http_vals is not None:
            cpu_t, gpu_l, gpu_t = http_vals
            if gpu_t <= 0.0 and self.nvidia_smi_path:
                nv_l, nv_t = self._read_nvidia_smi()
                if gpu_l <= 0.0:
                    gpu_l = nv_l
                if gpu_t <= 0.0:
                    gpu_t = nv_t
            return cpu_t, gpu_l, gpu_t

        # 2. Try legacy WMI namespace (LibreHardwareMonitor .NET 4.7.2 / OpenHardwareMonitor)
        self.connect_lhm()
        cpu_t, gpu_l, gpu_t = 0.0, 0.0, 0.0
        if self.lhm is not None:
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
                    if "cpu" in identity and sensor_type == "temperature" and "distance" not in identity:
                        cpu_temperatures.append(numeric_value)
                    elif "gpu" in identity and sensor_type == "temperature" and "memory" not in identity:
                        gpu_temperatures.append(numeric_value)
                    elif "gpu" in identity and sensor_type == "load" and any(
                        name in identity for name in ("gpu core", "render", "3d", "d3d")
                    ):
                        gpu_loads.append(numeric_value)
                cpu_t = max(cpu_temperatures, default=0.0)
                gpu_l = max(gpu_loads, default=0.0)
                gpu_t = max(gpu_temperatures, default=0.0)
            except Exception:
                self.lhm = None

        # 3. Always enrich GPU load & temp from nvidia-smi when available
        if (gpu_t <= 0.0 or gpu_l <= 0.0) and self.nvidia_smi_path:
            nv_l, nv_t = self._read_nvidia_smi()
            if gpu_l <= 0.0:
                gpu_l = nv_l
            if gpu_t <= 0.0:
                gpu_t = nv_t
            if self.reported_hw_source not in ("lhm_http", "lhm_wmi", "nvidia_only"):
                print("[INFO] GPU (NVIDIA) підключено. Для температури CPU увімкніть у LibreHardwareMonitor: Options -> Remote Web Server -> Run.")
                self.reported_hw_source = "nvidia_only"
        elif self.lhm is None and not self.reported_hw_source:
            print("[INFO] Для температур CPU/GPU увімкніть у LibreHardwareMonitor: Options -> Remote Web Server -> Run.")
            self.reported_hw_source = "none"

        return cpu_t, gpu_l, gpu_t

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


def resolve_command_with_fallbacks(item: dict) -> list[str]:
    candidates = [item["command"], *item.get("fallbacks", [])]
    for candidate in candidates:
        cmd = expanded_command(candidate)
        if Path(cmd[0]).is_file():
            return cmd
    return expanded_command(item["command"])


def launch_program(program_id: str, programs: dict) -> None:
    try:
        programs = load_config().get("programs", programs)
    except Exception:
        pass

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
            command = resolve_command_with_fallbacks(item)
            if os.name == "nt" and len(command) == 1:
                os.startfile(command[0])
            elif (
                os.name == "nt"
                and len(command) == 2
                and Path(command[0]).stem.lower() == "explorer"
                and command[1].lower().startswith("shell:")
            ):
                os.startfile(command[1])
            else:
                exe_path = Path(command[0])
                workdir = str(exe_path.parent) if exe_path.is_file() else None
                subprocess.Popen(command, shell=False, close_fds=True, cwd=workdir)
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
        self.lines: list[str] = []

    def process(self, line: str) -> bool:
        if line.startswith("LOG_BEGIN,"):
            self.close()
            self.filename = Path(line.split(",", 1)[1]).name
            DOWNLOADS_PATH.mkdir(exist_ok=True)
            stamp = datetime.now().strftime("%Y%m%d-%H%M%S")
            self.path = DOWNLOADS_PATH / f"{Path(self.filename).stem}-{stamp}.csv"
            self.file = self.path.open("w", encoding="utf-8-sig", newline="")
            self.lines = []
            print(f"[INFO] Завантаження журналу {self.filename}...")
            return True

        if line.startswith("LOG_END,"):
            saved_path = self.path
            preview = self.lines[-8:]
            total = len(self.lines)
            self.close()
            if saved_path:
                print(f"[OK] Журнал збережено ({total} рядків): {saved_path}")
                if preview:
                    print("----- Останні записи -----")
                    for row in preview:
                        print("  " + row.replace(";", " | "))
                    print("--------------------------")
            return True

        if self.file:
            clean = line.lstrip("\ufeff")
            self.file.write(clean + "\n")
            if clean:
                self.lines.append(clean)
            return True
        return False

    def close(self) -> None:
        if self.file:
            self.file.close()
        self.file = None
        self.filename = ""
        self.path = None
        self.lines = []


def console_reader(commands: queue.Queue[str], weather: WeatherProvider) -> None:
    help_text = "Команди: logs, events, clear, sd, time, weather, help, quit"
    print(f"[INFO] {help_text}")
    while True:
        try:
            command = input("> ").strip().lower()
        except (EOFError, KeyboardInterrupt):
            return
        mapping = {
            "logs": "LOGS,READ,SYSTEM.CSV\n",
            "events": "LOGS,READ,EVENTS.CSV\n",
            "clear": "LOGS,CLEAR\n",
            "sd": "SD,STATUS\n",
        }
        if command in mapping:
            commands.put(mapping[command])
        elif command == "time":
            commands.put(f"TIME,{datetime.now():%Y-%m-%d %H:%M:%S}\n")
        elif command == "weather":
            weather.trigger_refresh()
            commands.put("__SEND_WEATHER__")
        elif command == "help":
            print(f"[INFO] {help_text}")
        elif command in {"quit", "exit"}:
            commands.put("__QUIT__")
            return
        elif command:
            print(f"[WARN] Невідома команда. {help_text}")


def process_line(line: str, programs: dict, logs: LogReceiver, media: MediaController) -> None:
    if logs.process(line):
        return
    if line == "PONG" or line.startswith("DS1302_RAW:"):
        return
    if line == "LOGS,CLEARED":
        print("[OK] Старі файли логів на MicroSD очищено та перестворено у новому форматі.")
        return
    print(f"[ARDUINO] {line}")
    if line.startswith("CMD,"):
        action = line[4:].strip()
        if action.startswith("LAUNCH="):
            launch_program(action[len("LAUNCH="):].strip(), programs)
        elif not media.handle(action):
            print(f"[WARN] Невідома команда панелі: {action}")


def open_serial_connection(port: str, baud_rate: int):
    if "://" in port:
        return serial.serial_for_url(port, baudrate=baud_rate, timeout=0.2)
    device = serial.Serial(port=port, baudrate=baud_rate, timeout=0.2)
    device.dtr = True
    time.sleep(2.0)
    return device


def run() -> None:
    config = load_config()
    baud_rate = int(config.get("baud_rate", 115200))
    ping_interval = float(config.get("ping_interval_seconds", 2))
    monitor_interval = float(config.get("monitor_interval_seconds", 1))
    monitor = SystemMonitor(str(config.get("disk_path", "C:\\")))
    weather = WeatherProvider(config.get("weather", {}))
    media = MediaController()
    commands: queue.Queue[str] = queue.Queue()
    threading.Thread(target=console_reader, args=(commands, weather), daemon=True).start()
    logs = LogReceiver()

    while True:
        try:
            port = find_serial_port(str(config.get("serial_port", "auto")))
            print(f"[INFO] Підключення до {port} на {baud_rate} бод...")
            with open_serial_connection(port, baud_rate) as device:
                print("[OK] Панель підключена. Натисніть Ctrl+C для виходу.")
                device.write(f"TIME,{datetime.now():%Y-%m-%d %H:%M:%S}\n".encode("ascii"))
                last_time_sync = time.monotonic()
                last_ping = time.monotonic()
                last_monitor_update = time.monotonic()
                last_weather_resend = 0.0
                sent_weather_version = -1

                while True:
                    raw = device.readline()
                    if raw:
                        process_line(
                            raw.decode("utf-8", errors="replace").strip(),
                            config["programs"],
                            logs,
                            media,
                        )

                    try:
                        command = commands.get_nowait()
                        if command == "__QUIT__":
                            logs.close()
                            return
                        if command == "__SEND_WEATHER__":
                            sent_weather_version = -1
                        else:
                            device.write(command.encode("ascii"))
                    except queue.Empty:
                        pass

                    if logs.file is None:
                        now = time.monotonic()
                        if now - last_monitor_update >= monitor_interval:
                            device.write(monitor.packet().encode("ascii"))
                            last_monitor_update = now
                        if now - last_ping >= ping_interval:
                            device.write(b"PING\n")
                            last_ping = now
                        if now - last_time_sync >= 600:
                            device.write(f"TIME,{datetime.now():%Y-%m-%d %H:%M:%S}\n".encode("ascii"))
                            last_time_sync = now

                        weather_pkt, weather_ver = weather.latest()
                        if weather_pkt and (
                            weather_ver != sent_weather_version
                            or now - last_weather_resend >= 30.0
                        ):
                            device.write(weather_pkt.encode("utf-8"))
                            sent_weather_version = weather_ver
                            last_weather_resend = now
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
