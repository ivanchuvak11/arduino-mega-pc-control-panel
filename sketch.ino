#include <SPI.h>
#include <SD.h>
#include <Wire.h>
#include <avr/pgmspace.h>
#include <Adafruit_GFX.h>
#ifdef DISPLAY_REAL_ST7789
#include <Adafruit_ST7789.h>
#else
#include <Adafruit_ILI9341.h>
#endif
#include <RTClib.h>
#include "app_icons.h"
#include "uk_font.h"

// Arduino Mega 2560 hardware SPI: MISO=50, MOSI=51, SCK=52.
// TFT signals routed through CD4050BE (5V -> 3.3V):
//   52 -> IN1(3)/OUT1(2) -> SCL/SCK
//   51 -> IN2(5)/OUT2(4) -> SDA/MOSI
//   53 -> IN3(7)/OUT3(6) -> CS
//   49 -> IN4(9)/OUT4(10) -> DC
//   48 -> IN5(11)/OUT5(12) -> RST
constexpr uint8_t TFT_CS = 53;
constexpr uint8_t TFT_DC = 49;
constexpr uint8_t TFT_RST = 48;
constexpr uint8_t TFT_MOSI = 51;
constexpr uint8_t TFT_SCK = 52;
constexpr uint8_t SD_CS = 47;

constexpr uint8_t ENC_CLK = 2;
constexpr uint8_t ENC_DT = 3;
constexpr uint8_t ENC_SW = 4;
constexpr uint8_t BTN_BACK = 5;
constexpr uint8_t BTN_HOME = 6;
constexpr uint8_t BTN_M1 = 7;
constexpr uint8_t BTN_M2 = 8;
constexpr uint8_t BTN_M3 = 9;
constexpr uint8_t BTN_M4 = 10;
constexpr uint8_t LED_R = 11;
constexpr uint8_t LED_G = 13;
constexpr uint8_t LED_B = 12;
constexpr uint8_t BUZZER = 14;
constexpr uint8_t RTC_CLK = 22;
constexpr uint8_t RTC_DAT = 24;
constexpr uint8_t RTC_RST = 26;

// Dark Forest Green Cockpit + Retro Oscilloscope RGB565 color palette
constexpr uint16_t COL_BG       = 0x0902; // Deep dark forest green (#082010)
constexpr uint16_t COL_HEADER   = 0x11E4; // Rich dark pine header/footer bar (#103C20)
constexpr uint16_t COL_CARD_HDR = 0x1163; // Dark forest card header band (#102C18)
constexpr uint16_t COL_TAB_IDLE = 0x11A3; // Dark moss idle dock tab (#103418)
constexpr uint16_t COL_TRACK    = 0x19E4; // Dark green progress bar track (#183C20)
constexpr uint16_t COL_PANEL    = 0x0902; // Zero-overdraw card body
constexpr uint16_t COL_BORDER   = 0x2347; // Forest emerald card border (#206838)
constexpr uint16_t COL_GRID     = 0x1A04; // Dark phosphor green oscilloscope grid (#184020)
constexpr uint16_t COL_SEL_BG   = 0x1BE8; // Rich dark-emerald active tab/pill fill (#187C40)
constexpr uint16_t COL_WHITE    = 0xF7BE; // Crisp off-white (#F0F6FC)
constexpr uint16_t COL_MUTED    = 0x9593; // Soft sage-grey (#90B098)
constexpr uint16_t COL_CYAN     = 0x4ECF; // Bright emerald-jade primary highlight (#48D878)
constexpr uint16_t COL_AQUA     = 0x3696; // Turquoise-aqua for GPU & weather drops (#30D0B0)
constexpr uint16_t COL_GREEN    = 0x3DC9; // Emerald indicator green (#3FB950)
constexpr uint16_t COL_GREEN_BG = 0x1244; // Dark emerald ON-pill fill (#104820)
constexpr uint16_t COL_YELLOW   = 0xF66C; // Warm gold (#F2CC60)
constexpr uint16_t COL_AMBER    = 0xFB60; // Retro oscilloscope amber (#FFB000)
constexpr uint16_t COL_TEAL     = 0x05B6; // Arduino turquoise (#00B5B0)
constexpr uint16_t COL_BLUE_VSC = 0x1C9F; // VS Code azure (#1F9CF0)
constexpr uint16_t COL_ORANGE   = 0xFD20; // Warning orange
constexpr uint16_t COL_RED      = 0xFAAA; // Alert crimson (#F85149)
constexpr uint16_t COL_RED_BG   = 0x3082; // Dark crimson OFF-pill fill

enum UkFontSize : uint8_t {
  FONT_MD = 0, // 9x14 intermediate smooth UI font (golden middle between 6x8 and 12x16!)
  FONT_LG = 1, // 10x16 smooth header/title font
  FONT_XL = 2  // 15x24 smooth hero digits (0-9 : . - + ° C %)
};

#ifdef DISPLAY_REAL_ST7789
Adafruit_ST7789 tft(TFT_CS, TFT_DC, TFT_RST);

// Minimal 3-wire DS1302 RTC driver (CLK=22, DAT=24, RST=26)
class SimpleDS1302 {
  DateTime lastValid{2026, 1, 1, 0, 0, 0};
  unsigned long lastValidMs = 0;
  bool hasLastValid = false;

  static uint8_t bcd2dec(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
  static uint8_t dec2bcd(uint8_t v) { return ((v / 10) << 4) | (v % 10); }

  static bool validBcd(uint8_t v, uint8_t maxDec) {
    uint8_t hi = v >> 4;
    uint8_t lo = v & 0x0F;
    if (hi > 9 || lo > 9) return false;
    return (hi * 10 + lo) <= maxDec;
  }

  void resetBus() {
    digitalWrite(RTC_RST, LOW);
    digitalWrite(RTC_CLK, LOW);
    delayMicroseconds(6);
  }

  void writeByte(uint8_t val, bool releaseBus = false) {
    pinMode(RTC_DAT, OUTPUT);
    for (uint8_t i = 0; i < 8; i++) {
      digitalWrite(RTC_DAT, (val & 1) ? HIGH : LOW);
      delayMicroseconds(4);
      digitalWrite(RTC_CLK, HIGH);
      delayMicroseconds(4);
      if (releaseBus && i == 7) {
        pinMode(RTC_DAT, INPUT);
      }
      digitalWrite(RTC_CLK, LOW);
      delayMicroseconds(4);
      val >>= 1;
    }
  }

  uint8_t readByte() {
    uint8_t val = 0;
    pinMode(RTC_DAT, INPUT);
    for (uint8_t i = 0; i < 8; i++) {
      if (digitalRead(RTC_DAT) == HIGH) val |= (1 << i);
      digitalWrite(RTC_CLK, HIGH);
      delayMicroseconds(4);
      digitalWrite(RTC_CLK, LOW);
      delayMicroseconds(4);
    }
    return val;
  }

  uint8_t readReg(uint8_t cmd) {
    resetBus();
    digitalWrite(RTC_RST, HIGH);
    delayMicroseconds(5);
    writeByte(cmd, true);
    uint8_t v = readByte();
    digitalWrite(RTC_RST, LOW);
    delayMicroseconds(5);
    return v;
  }

  void writeReg(uint8_t cmd, uint8_t val) {
    resetBus();
    digitalWrite(RTC_RST, HIGH);
    delayMicroseconds(5);
    writeByte(cmd);
    writeByte(val);
    digitalWrite(RTC_RST, LOW);
    delayMicroseconds(5);
  }

  bool readBurstOnce(DateTime &out) {
    resetBus();
    digitalWrite(RTC_RST, HIGH);
    delayMicroseconds(5);
    writeByte(0xBF, true);
    uint8_t rawSec = readByte();
    uint8_t rawMin = readByte();
    uint8_t rawHr  = readByte();
    uint8_t rawDay = readByte();
    uint8_t rawMon = readByte();
    readByte();
    uint8_t rawYr  = readByte();
    digitalWrite(RTC_RST, LOW);
    delayMicroseconds(5);

    if (rawSec == 0xFF || (rawSec & 0x80)) return false;
    uint8_t bcdSec = rawSec & 0x7F;
    uint8_t bcdMin = rawMin & 0x7F;
    uint8_t bcdHr  = rawHr & 0x3F;
    uint8_t bcdDay = rawDay & 0x3F;
    uint8_t bcdMon = rawMon & 0x1F;
    if (!validBcd(bcdSec, 59) || !validBcd(bcdMin, 59) || !validBcd(bcdHr, 23) ||
        !validBcd(bcdDay, 31) || !validBcd(bcdMon, 12) || !validBcd(rawYr, 99)) {
      return false;
    }
    uint8_t day = bcd2dec(bcdDay);
    uint8_t mon = bcd2dec(bcdMon);
    uint16_t yr = 2000 + bcd2dec(rawYr);
    if (day < 1 || mon < 1 || yr < 2025) return false;

    out = DateTime(yr, mon, day, bcd2dec(bcdHr), bcd2dec(bcdMin), bcd2dec(bcdSec));
    return true;
  }

public:
  void setSoftwareTime(const DateTime &dt) {
    lastValid = dt;
    lastValidMs = millis();
    hasLastValid = true;
  }

  bool hasSyncedTime() const { return hasLastValid; }

  uint8_t debugReadReg(uint8_t cmd) { return readReg(cmd); }

  void setDateTime(const DateTime &dt) {
    pinMode(RTC_CLK, OUTPUT);
    pinMode(RTC_RST, OUTPUT);
    resetBus();
    writeReg(0x8E, 0x00);
    writeReg(0x80, dec2bcd(dt.second()) & 0x7F);
    writeReg(0x82, dec2bcd(dt.minute()));
    writeReg(0x84, dec2bcd(dt.hour()) & 0x3F);
    writeReg(0x86, dec2bcd(dt.day()));
    writeReg(0x88, dec2bcd(dt.month()));
    writeReg(0x8A, dec2bcd((dt.dayOfTheWeek() % 7) + 1));
    writeReg(0x8C, dec2bcd(dt.year() >= 2000 ? (dt.year() - 2000) : 26));
    writeReg(0x8E, 0x80);
    setSoftwareTime(dt);
  }

  bool begin() {
    pinMode(RTC_CLK, OUTPUT);
    pinMode(RTC_RST, OUTPUT);
    resetBus();
    delay(15);

    uint8_t secReg = 0xFF;
    uint8_t yrReg = 0xFF;
    uint8_t monReg = 0xFF;
    bool busOk = false;

    for (uint8_t attempt = 0; attempt < 5; attempt++) {
      secReg = readReg(0x81);
      monReg = readReg(0x89);
      yrReg  = readReg(0x8D);
      bool allZero = (secReg == 0x00 && monReg == 0x00 && yrReg == 0x00);
      bool allHigh = (secReg == 0xFF && monReg == 0xFF && yrReg == 0xFF);
      if (!allZero && !allHigh) {
        busOk = true;
        break;
      }
      delay(8);
    }

    Serial.print(F("DS1302_RAW: sec=0x"));
    Serial.print(secReg, HEX);
    Serial.print(F(" mon=0x"));
    Serial.print(monReg, HEX);
    Serial.print(F(" yr=0x"));
    Serial.println(yrReg, HEX);

    if (!busOk) {
      // Try writing once in case fresh chip powered up with 0x00 registers
      DateTime seed = hasLastValid ? now() : DateTime(F(__DATE__), F(__TIME__));
      setDateTime(seed);
      DateTime verify;
      if (!readBurstOnce(verify)) {
        return false;
      }
      setSoftwareTime(verify);
      return true;
    }

    if ((secReg & 0x80) || !validBcd(yrReg, 99) || bcd2dec(yrReg) < 25) {
      DateTime seed = hasLastValid ? now() : DateTime(F(__DATE__), F(__TIME__));
      setDateTime(seed);
    }

    DateTime verify;
    if (readBurstOnce(verify) || readBurstOnce(verify)) {
      setSoftwareTime(verify);
      return true;
    }
    return false;
  }

  DateTime now() {
    DateTime dt;
    if (readBurstOnce(dt) || readBurstOnce(dt)) {
      setSoftwareTime(dt);
      return dt;
    }
    if (hasLastValid) {
      uint32_t elapsedSec = (millis() - lastValidMs) / 1000UL;
      return DateTime(lastValid.unixtime() + elapsedSec);
    }
    DateTime fallback(F(__DATE__), F(__TIME__));
    return DateTime(fallback.unixtime() + (millis() / 1000UL));
  }
} rtc;
#else
Adafruit_ILI9341 tft(TFT_CS, TFT_DC, TFT_MOSI, TFT_SCK, TFT_RST);
RTC_DS3231 rtc;
#endif

enum Screen : uint8_t {
  SCREEN_HOME,
  SCREEN_SYSTEM,
  SCREEN_WEATHER,
  SCREEN_LAUNCHER,
  SCREEN_MEDIA,
  SCREEN_LOGS,
  SCREEN_SETTINGS,
  SCREEN_NONE
};

struct SystemData {
  float cpuLoad = 34;
  float cpuTemp = 52;
  float gpuLoad = 47;
  float gpuTemp = 61;
  float ramUsed = 8.2;
  float ramTotal = 16.0;
  float diskUsed = 68;
  float downloadMbps = 12.4;
  float uploadMbps = 1.7;
  unsigned long uptimeSec = 18320;
} systemData;

struct WeatherData {
  float temperature = 14;
  float feelsLike = 12;
  int humidity = 68;
  int pressure = 1013;
  float wind = 3.8;
  String condition = "Хмарно";
  String city = "Рівне";
} weatherData;

constexpr uint8_t HIST_LEN = 48;
uint8_t cpuHistory[HIST_LEN];
uint8_t gpuHistory[HIST_LEN];
uint8_t drawnCpuY[HIST_LEN];
uint8_t drawnGpuY[HIST_LEN];
bool graphTraceValid = false;

char cachedHHMM[6] = "";
char cachedSS[4] = "";
char cachedDate[12] = "";
int8_t cachedLinkMode = -1;
int8_t cachedSdState = -1;
int16_t cachedBarFill[4] = {-1, -1, -1, -1};
bool homeWeatherDirty = true;
bool subChromeValid = false;

Screen currentScreen = SCREEN_HOME;
Screen renderedScreen = SCREEN_NONE;
int8_t homeSelection = 0;
int8_t launcherSelection = 0;
int8_t settingsSelection = 0;
bool needsRedraw = true;
bool dynamicDataDirty = false;
bool sdReady = false;
bool rtcReady = false;
bool pcOnline = false;
bool demoMode = true;
bool soundEnabled = true;
bool loggingEnabled = true;
uint16_t logIntervalSec = 5;
uint32_t logRecords = 0;
uint8_t sdErrorCode = 0;
uint8_t sdErrorData = 0;

unsigned long lastFooterDraw = 0;
unsigned long lastDemoUpdate = 0;
unsigned long lastHistorySample = 0;
unsigned long lastLog = 0;
unsigned long lastPcPacket = 0;
unsigned long lastSdRetry = 0;
unsigned long lastRtcRetry = 0;
bool launchOverlayActive = false;
unsigned long launchOverlayUntil = 0;
String serialLine;

const char * const dockTabs[] = {
  "МОН",
  "ПОГ",
  "ПРОГ",
  "МЕД",
  "ЛОГ",
  "НАЛ"
};

const char * const launcherTitles[] = {
  "Google Chrome",
  "VS Code",
  "Arduino IDE",
  "NitroSense"
};

const char * const launcherLine1[] = {
  "Google",
  "VS Code",
  "Arduino",
  "Nitro"
};

const char * const launcherLine2[] = {
  "Chrome",
  "",
  "IDE",
  "Sense"
};

constexpr uint8_t HOME_COUNT = sizeof(dockTabs) / sizeof(dockTabs[0]);
constexpr uint8_t LAUNCHER_COUNT = sizeof(launcherTitles) / sizeof(launcherTitles[0]);

inline void selectTftBus() {
  digitalWrite(SD_CS, HIGH);
#ifndef DISPLAY_REAL_ST7789
  SPCR &= ~_BV(SPE);
  pinMode(TFT_SCK, OUTPUT);
  pinMode(TFT_MOSI, OUTPUT);
#endif
}

inline void enableHardwareSpiForSd() {
  digitalWrite(TFT_CS, HIGH);
#ifndef DISPLAY_REAL_ST7789
  SPCR |= _BV(SPE) | _BV(MSTR);
#endif
}

inline void releaseSpiDevices() {
  digitalWrite(SD_CS, HIGH);
  digitalWrite(TFT_CS, HIGH);
#ifndef DISPLAY_REAL_ST7789
  SPCR &= ~_BV(SPE);
#endif
}

void resetUiCaches() {
  cachedHHMM[0] = '\0';
  cachedSS[0] = '\0';
  cachedDate[0] = '\0';
  cachedLinkMode = -1;
  cachedSdState = -1;
  for (uint8_t i = 0; i < 4; i++) cachedBarFill[i] = -1;
  homeWeatherDirty = true;
  graphTraceValid = false;
}

void beep(uint16_t frequency = 2500, uint16_t duration = 90) {
  if (soundEnabled) tone(BUZZER, frequency, duration);
}

void setStatusColor(uint8_t red, uint8_t green, uint8_t blue) {
#ifdef DISPLAY_REAL_ST7789
  analogWrite(LED_R, 255 - red);
  analogWrite(LED_G, 255 - green);
  analogWrite(LED_B, 255 - blue);
#else
  analogWrite(LED_R, red);
  analogWrite(LED_G, green);
  analogWrite(LED_B, blue);
#endif
}

String timestamp() {
#ifdef DISPLAY_REAL_ST7789
  if (!rtcReady && !rtc.hasSyncedTime()) {
#else
  if (!rtcReady) {
#endif
    char fallback[18];
    unsigned long seconds = millis() / 1000;
    snprintf(fallback, sizeof(fallback), "UPTIME %02lu:%02lu:%02lu",
             seconds / 3600, (seconds / 60) % 60, seconds % 60);
    return String(fallback);
  }

  DateTime now = rtc.now();
  char text[20];
  snprintf(text, sizeof(text), "%04d-%02d-%02d %02d:%02d:%02d",
           now.year(), now.month(), now.day(), now.hour(), now.minute(), now.second());
  return String(text);
}

String shortTimeString(const String &ts) {
  if (ts.length() >= 19) return ts.substring(11, 19);
  if (ts.startsWith("UPTIME ")) return ts.substring(7, 15);
  return ts.substring(0, 8);
}

void pushHistorySample() {
  for (uint8_t i = 0; i < HIST_LEN - 1; i++) {
    cpuHistory[i] = cpuHistory[i + 1];
    gpuHistory[i] = gpuHistory[i + 1];
  }
  cpuHistory[HIST_LEN - 1] = static_cast<uint8_t>(constrain(static_cast<int>(systemData.cpuLoad + 0.5F), 0, 100));
  gpuHistory[HIST_LEN - 1] = static_cast<uint8_t>(constrain(static_cast<int>(systemData.gpuLoad + 0.5F), 0, 100));
}

void writeUtf8Bom(File &file) {
  file.write(static_cast<uint8_t>(0xEF));
  file.write(static_cast<uint8_t>(0xBB));
  file.write(static_cast<uint8_t>(0xBF));
}

void writeSystemCsvHeader(File &file) {
  writeUtf8Bom(file);
  file.println(F("Дата і час;CPU (%);Темп. CPU (°C);GPU (%);Темп. GPU (°C);ОЗП (ГБ);Диск (%);Мережа (Мбіт/с);Погода (°C);Статус ПК"));
}

void writeEventsCsvHeader(File &file) {
  writeUtf8Bom(file);
  file.println(F("Дата і час;Категорія;Опис події"));
}

void appendEvent(const String &eventType, const String &details) {
  if (!sdReady || !loggingEnabled) return;

  enableHardwareSpiForSd();
  File file = SD.open("EVENTS.CSV", FILE_WRITE);
  if (!file) {
    releaseSpiDevices();
    return;
  }
  if (file.size() == 0) {
    writeEventsCsvHeader(file);
  }
  file.print(timestamp());
  file.print(';');
  file.print(eventType);
  file.print(';');
  file.println(details);
  file.close();
  releaseSpiDevices();
}

bool initializeLogFiles() {
  if (!sdReady) return false;

  enableHardwareSpiForSd();
  if (!SD.exists("SYSTEM.CSV")) {
    File file = SD.open("SYSTEM.CSV", FILE_WRITE);
    if (file) {
      writeSystemCsvHeader(file);
      file.close();
    }
  }

  if (!SD.exists("EVENTS.CSV")) {
    File file = SD.open("EVENTS.CSV", FILE_WRITE);
    if (file) {
      writeEventsCsvHeader(file);
      file.close();
    }
  }
  bool ok = SD.exists("SYSTEM.CSV") && SD.exists("EVENTS.CSV");
  releaseSpiDevices();
  return ok;
}

bool mountSdCard() {
  enableHardwareSpiForSd();
  SD.end();
  digitalWrite(SD_CS, HIGH);
  delay(2);
  sdReady = SD.begin(4000000UL, SD_CS);
  if (sdReady) {
    sdErrorCode = 0;
    sdErrorData = 0;
    initializeLogFiles();
  } else {
    sdErrorCode = 1;
    sdErrorData = 0;
  }
  releaseSpiDevices();
  return sdReady;
}

bool clearLogFiles() {
  if (!sdReady && !mountSdCard()) return false;
  enableHardwareSpiForSd();
  if (SD.exists("SYSTEM.CSV")) SD.remove("SYSTEM.CSV");
  if (SD.exists("EVENTS.CSV")) SD.remove("EVENTS.CSV");
  releaseSpiDevices();
  logRecords = 0;
  bool ok = initializeLogFiles();
  if (ok) {
    appendEvent("ЖУРНАЛ", "Файли логів очищено та створено наново");
  }
  dynamicDataDirty = true;
  return ok;
}

void sendSdStatus() {
  Serial.print(F("SD,"));
  Serial.print(sdReady ? F("READY") : F("ERROR"));
  Serial.print(F(",records="));
  Serial.print(logRecords);
  Serial.print(F(",code="));
  Serial.print(sdErrorCode, HEX);
  Serial.print(F(",data="));
  Serial.println(sdErrorData, HEX);
}

void streamLogFile(const char *filename) {
  if (!sdReady && !mountSdCard()) {
    Serial.print(F("LOG_ERROR,SD_NOT_READY,code="));
    Serial.print(sdErrorCode, HEX);
    Serial.print(F(",data="));
    Serial.println(sdErrorData, HEX);
    return;
  }

  enableHardwareSpiForSd();
  File file = SD.open(filename, FILE_READ);
  if (!file) {
    initializeLogFiles();
    enableHardwareSpiForSd();
    file = SD.open(filename, FILE_READ);
  }
  if (!file) {
    Serial.print(F("LOG_ERROR,OPEN_FAILED,"));
    Serial.print(filename);
    Serial.print(F(",code="));
    Serial.print(sdErrorCode, HEX);
    Serial.print(F(",data="));
    Serial.println(sdErrorData, HEX);
    releaseSpiDevices();
    return;
  }

  Serial.print(F("LOG_BEGIN,"));
  Serial.println(filename);
  uint8_t lastByte = '\n';
  while (file.available()) {
    uint8_t b = static_cast<uint8_t>(file.read());
    if (b == 0) continue; // skip corrupted NUL bytes from old sectors
    Serial.write(b);
    lastByte = b;
  }
  file.close();
  if (lastByte != '\n') Serial.println();
  Serial.print(F("LOG_END,"));
  Serial.println(filename);
  releaseSpiDevices();
}

void retrySdCard() {
  if (sdReady || millis() - lastSdRetry < 5000) return;
  lastSdRetry = millis();
  if (mountSdCard()) {
    appendEvent("MICROSD", "Карту пам'яті підключено");
    Serial.println(F("SD,READY"));
    dynamicDataDirty = true;
  }
}

void retryRtc() {
  if (rtcReady || millis() - lastRtcRetry < 3000) return;
  lastRtcRetry = millis();
  if (rtc.begin()) {
    rtcReady = true;
    Serial.println(F("RTC,READY"));
    dynamicDataDirty = true;
  }
}

bool syncRtcFromIso(const String &iso) {
  if (iso.length() < 19 || iso.charAt(4) != '-' || iso.charAt(7) != '-' ||
      (iso.charAt(10) != ' ' && iso.charAt(10) != 'T') ||
      iso.charAt(13) != ':' || iso.charAt(16) != ':') {
    return false;
  }
  int yr  = iso.substring(0, 4).toInt();
  int mon = iso.substring(5, 7).toInt();
  int day = iso.substring(8, 10).toInt();
  int hr  = iso.substring(11, 13).toInt();
  int min = iso.substring(14, 16).toInt();
  int sec = iso.substring(17, 19).toInt();
  if (yr < 2025 || yr > 2099 || mon < 1 || mon > 12 || day < 1 || day > 31 ||
      hr < 0 || hr > 23 || min < 0 || min > 59 || sec < 0 || sec > 59) {
    return false;
  }
  DateTime dt(static_cast<uint16_t>(yr), static_cast<uint8_t>(mon), static_cast<uint8_t>(day),
              static_cast<uint8_t>(hr), static_cast<uint8_t>(min), static_cast<uint8_t>(sec));
#ifdef DISPLAY_REAL_ST7789
  rtc.setDateTime(dt);
  rtcReady = rtc.begin();
  dynamicDataDirty = true;
  return true;
#else
  if (!rtcReady) rtcReady = rtc.begin();
  if (rtcReady) rtc.adjust(dt);
#endif
  dynamicDataDirty = true;
  return rtcReady;
}

void appendSystemLog() {
  if (!sdReady || !loggingEnabled) return;

  enableHardwareSpiForSd();
  File file = SD.open("SYSTEM.CSV", FILE_WRITE);
  if (!file) {
    releaseSpiDevices();
    return;
  }

  if (file.size() == 0) {
    writeSystemCsvHeader(file);
  }
  file.print(timestamp()); file.print(';');
  file.print(systemData.cpuLoad, 1); file.print(F("%;"));
  file.print(systemData.cpuTemp, 1); file.print(F("°C;"));
  file.print(systemData.gpuLoad, 1); file.print(F("%;"));
  file.print(systemData.gpuTemp, 1); file.print(F("°C;"));
  file.print(systemData.ramUsed, 1); file.print(F(" / "));
  file.print(systemData.ramTotal, 1); file.print(F(" ГБ;"));
  file.print(systemData.diskUsed, 1); file.print(F("%;"));
  file.print(F("Пр ")); file.print(systemData.downloadMbps, 1);
  file.print(F(" / Від ")); file.print(systemData.uploadMbps, 1); file.print(';');
  file.print(weatherData.city); file.print(' ');
  file.print(weatherData.temperature, 1); file.print(F("°C;"));
  file.println(pcOnline ? F("ОНЛАЙН") : (demoMode ? F("ДЕМО") : F("АВТОНОМНО")));
  file.close();
  releaseSpiDevices();
  logRecords++;
}

String describeCommandForLog(const String &command) {
  if (command.startsWith("LAUNCH=")) {
    int idx = command.substring(7).toInt();
    if (idx >= 0 && idx < LAUNCHER_COUNT) {
      return String(launcherTitles[idx]) + " [M" + String(idx + 1) + "]";
    }
    return String("Програма #") + String(idx);
  }
  if (command == "MEDIA=PREVIOUS") return "Попередній трек [M1]";
  if (command == "MEDIA=PLAY_PAUSE") return "Пуск / Пауза [M2]";
  if (command == "MEDIA=NEXT") return "Наступний трек [M3]";
  if (command == "MEDIA=MUTE") return "Вимкнути / увімкнути звук [M4]";
  return command;
}

void sendCommand(const String &command) {
  Serial.print(F("CMD,"));
  Serial.println(command);
  if (command.startsWith("VOLUME=")) {
    beep(2800, 18);
  } else {
    String category = command.startsWith("LAUNCH=") ? "ЗАПУСК ПРОГРАМИ" : (command.startsWith("MEDIA=") ? "МЕДІА" : "КОМАНДА");
    appendEvent(category, describeCommandForLog(command));
    beep();
  }
}

// ============================================================================
// UTF-8 UKRAINIAN + ASCII 2-BIT ANTI-ALIASED BURST FONT ENGINE
// ============================================================================
uint16_t nextUtf8Codepoint(const char *&p) {
  uint8_t c0 = static_cast<uint8_t>(*p);
  if (!c0) return 0;
  p++;
  if (c0 < 0x80) return c0;
  if ((c0 & 0xE0) == 0xC0) {
    uint8_t c1 = static_cast<uint8_t>(*p);
    if ((c1 & 0xC0) == 0x80) {
      p++;
      return (static_cast<uint16_t>(c0 & 0x1F) << 6) | (c1 & 0x3F);
    }
  } else if ((c0 & 0xF0) == 0xE0) {
    uint8_t c1 = static_cast<uint8_t>(p[0]);
    uint8_t c2 = static_cast<uint8_t>(p[1]);
    if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80) {
      p += 2;
      return (static_cast<uint16_t>(c0 & 0x0F) << 12) |
             (static_cast<uint16_t>(c1 & 0x3F) << 6) | (c2 & 0x3F);
    }
  }
  return '?';
}

uint8_t utf8CharCount(const char *s) {
  uint8_t n = 0;
  const char *p = s;
  while (nextUtf8Codepoint(p)) n++;
  return n;
}

uint8_t glyphIndexUk(uint16_t cp) {
  if (cp >= 0x20 && cp <= 0x7E) return static_cast<uint8_t>(cp - 0x20);
  if (cp >= 0x0410 && cp <= 0x044F) return static_cast<uint8_t>(95 + (cp - 0x0410));
  switch (cp) {
    case 0x0406: return 159; // І
    case 0x0456: return 160; // і
    case 0x0407: return 161; // Ї
    case 0x0457: return 162; // ї
    case 0x0404: return 163; // Є
    case 0x0454: return 164; // є
    case 0x0490: return 165; // Ґ
    case 0x0491: return 166; // ґ
    case 0x00B0: return 167; // °
    case 0x2022: return 168; // •
    case 0x0401: return static_cast<uint8_t>(95 + (0x0415 - 0x0410));
    case 0x0451: return static_cast<uint8_t>(95 + (0x0435 - 0x0410));
    default:     return static_cast<uint8_t>('?' - 0x20);
  }
}

uint8_t glyphIndexXl(uint16_t cp) {
  if (cp >= '0' && cp <= '9') return static_cast<uint8_t>(cp - '0');
  switch (cp) {
    case ':':    return 10;
    case '.':    return 11;
    case '-':    return 12;
    case '+':    return 13;
    case 0x00B0: return 14; // °
    case 'C':    return 15;
    case '%':    return 16;
    default:     return 17; // space
  }
}

uint16_t blendRgb565(uint16_t bg, uint16_t fg, uint8_t alpha255) {
  uint16_t br = (bg >> 11) & 0x1F;
  uint16_t bg6 = (bg >> 5) & 0x3F;
  uint16_t bb = bg & 0x1F;

  uint16_t fr = (fg >> 11) & 0x1F;
  uint16_t fg6 = (fg >> 5) & 0x3F;
  uint16_t fb = fg & 0x1F;

  uint16_t inv = 255 - alpha255;
  uint16_t r = (br * inv + fr * alpha255 + 127) / 255;
  uint16_t g = (bg6 * inv + fg6 * alpha255 + 127) / 255;
  uint16_t b = (bb * inv + fb * alpha255 + 127) / 255;
  return (r << 11) | (g << 5) | b;
}

// Fast opaque anti-aliased UTF-8 string renderer with optional fixed-column padding (left or right aligned)
void drawUkText(int16_t x, int16_t y, const String &text, uint16_t fg, uint16_t bg,
                UkFontSize sz = FONT_MD, uint8_t fixedCols = 0, bool rightAlign = false) {
  selectTftBus();

  uint8_t cw, ch, stride;
  const uint8_t *fontBase;
  if (sz == FONT_XL) {
    cw = UK_XL_W; ch = UK_XL_H; stride = UK_XL_STRIDE; fontBase = UK_FONT_XL;
  } else if (sz == FONT_LG) {
    cw = UK_LG_W; ch = UK_LG_H; stride = UK_LG_STRIDE; fontBase = UK_FONT_LG;
  } else {
    cw = UK_MD_W; ch = UK_MD_H; stride = UK_MD_STRIDE; fontBase = UK_FONT_MD;
  }

  uint8_t glyphs[38];
  uint8_t len = 0;
  const char *p = text.c_str();
  uint8_t maxOut = (fixedCols > 0 && fixedCols <= 36) ? fixedCols : 36;
  while (len < 36) {
    uint16_t cp = nextUtf8Codepoint(p);
    if (!cp) break;
    glyphs[len++] = (sz == FONT_XL) ? glyphIndexXl(cp) : glyphIndexUk(cp);
  }

  uint8_t spaceIdx = (sz == FONT_XL) ? 17 : 0;
  uint8_t totalCols = (fixedCols > 0) ? maxOut : len;
  uint8_t padBefore = 0;
  if (fixedCols > 0 && rightAlign && len < totalCols) {
    padBefore = totalCols - len;
  }

  uint16_t pal[4] = {
    bg,
    blendRgb565(bg, fg, 85),
    blendRgb565(bg, fg, 172),
    fg
  };

  uint16_t cellBuf[360]; // max 15 * 24 = 360 pixels
  uint16_t totalPx = static_cast<uint16_t>(cw) * ch;

  tft.startWrite();
  for (uint8_t col = 0; col < totalCols; col++) {
    uint8_t gIdx;
    if (col < padBefore) {
      gIdx = spaceIdx;
    } else {
      uint8_t srcIdx = col - padBefore;
      gIdx = (srcIdx < len) ? glyphs[srcIdx] : spaceIdx;
    }

    const uint8_t *gPtr = fontBase + static_cast<uint16_t>(gIdx) * stride;
    uint16_t pxIdx = 0;
    for (uint8_t bIdx = 0; bIdx < stride && pxIdx < totalPx; bIdx++) {
      uint8_t packed = pgm_read_byte(gPtr + bIdx);
      cellBuf[pxIdx++] = pal[(packed >> 6) & 0x03];
      if (pxIdx < totalPx) cellBuf[pxIdx++] = pal[(packed >> 4) & 0x03];
      if (pxIdx < totalPx) cellBuf[pxIdx++] = pal[(packed >> 2) & 0x03];
      if (pxIdx < totalPx) cellBuf[pxIdx++] = pal[packed & 0x03];
    }

    tft.setAddrWindow(x + static_cast<int16_t>(col) * cw, y, cw, ch);
    tft.writePixels(cellBuf, totalPx);
  }
  tft.endWrite();
}

// Clean Cockpit card with subtle rounded outline
void drawCardFrame(int16_t x, int16_t y, int16_t w, int16_t h,
                   uint16_t borderCol = COL_BORDER) {
  selectTftBus();
  tft.drawRoundRect(x, y, w, h, 5, borderCol);
}

// Glossy progress bar with visible dark-slate track and bright top edge highlight
void drawProgressBarCached(uint8_t slot, int16_t x, int16_t y, int16_t w, int16_t h, int pct, uint16_t fillCol) {
  selectTftBus();
  pct = constrain(pct, 0, 100);
  int16_t innerW = w - 2;
  int16_t fillW = (static_cast<int32_t>(pct) * innerW) / 100;
  int16_t prevW = cachedBarFill[slot];
  uint16_t hiCol = blendRgb565(fillCol, COL_WHITE, 90);

  if (prevW < 0) {
    tft.drawRoundRect(x, y, w, h, 2, COL_BORDER);
    if (fillW > 0) {
      tft.fillRect(x + 1, y + 1, fillW, 1, hiCol);
      tft.fillRect(x + 1, y + 2, fillW, h - 3, fillCol);
    }
    if (fillW < innerW) {
      tft.fillRect(x + 1 + fillW, y + 1, innerW - fillW, h - 2, COL_TRACK);
    }
  } else if (fillW > prevW) {
    tft.fillRect(x + 1 + prevW, y + 1, fillW - prevW, 1, hiCol);
    tft.fillRect(x + 1 + prevW, y + 2, fillW - prevW, h - 3, fillCol);
  } else if (fillW < prevW) {
    tft.fillRect(x + 1 + fillW, y + 1, prevW - fillW, h - 2, COL_TRACK);
  }
  cachedBarFill[slot] = fillW;
}

void drawProgmemIcon(int16_t x, int16_t y, const uint16_t *progmemBmp, uint8_t w, uint8_t h) {
  selectTftBus();
  uint16_t rowBuf[48];
  tft.startWrite();
  tft.setAddrWindow(x, y, w, h);
  for (uint8_t row = 0; row < h; row++) {
    memcpy_P(rowBuf, progmemBmp + static_cast<uint16_t>(row) * w, w * sizeof(uint16_t));
    tft.writePixels(rowBuf, w);
  }
  tft.endWrite();
}

void drawConnectionBadge() {
  selectTftBus();
  int8_t linkMode = pcOnline ? 2 : (demoMode ? 1 : 0);
  uint16_t dotColor = pcOnline ? COL_GREEN : (demoMode ? COL_YELLOW : COL_RED);
  if (currentScreen == SCREEN_HOME) {
    tft.fillCircle(143, 16, 4, dotColor);
    tft.drawCircle(143, 16, 6, COL_BORDER);
  } else {
    tft.fillCircle(305, 13, 4, dotColor);
    tft.drawCircle(305, 13, 6, COL_BORDER);
  }
  cachedLinkMode = linkMode;
}

void prepareSubscreen(const char *title) {
  selectTftBus();
  resetUiCaches();
  if (!subChromeValid) {
    tft.fillRect(0, 0, 320, 26, COL_HEADER);
    tft.fillRect(4, 5, 3, 16, COL_CYAN);
    tft.drawFastHLine(0, 26, 320, COL_BORDER);
    tft.fillRect(0, 27, 320, 189, COL_BG);
    tft.fillRect(0, 216, 320, 24, COL_HEADER);
    tft.drawFastHLine(0, 216, 320, COL_BORDER);
    tft.fillRoundRect(264, 219, 50, 18, 4, COL_TAB_IDLE);
    tft.drawRoundRect(264, 219, 50, 18, 4, COL_CYAN);
    drawUkText(271, 221, "ДІМ", COL_CYAN, COL_TAB_IDLE, FONT_MD);
    subChromeValid = true;
  } else {
    tft.fillRect(0, 27, 320, 189, COL_BG);
  }
  drawUkText(13, 5, title, COL_WHITE, COL_HEADER, FONT_LG, 27, false);
  drawConnectionBadge();
}

void drawSubscreenFooter() {
  selectTftBus();
  String shortTime = shortTimeString(timestamp());
  if (strncmp(cachedSS, shortTime.c_str() + 5, 3) != 0 || strncmp(cachedHHMM, shortTime.c_str(), 5) != 0) {
    strncpy(cachedHHMM, shortTime.c_str(), 5);
    cachedHHMM[5] = '\0';
    strncpy(cachedSS, shortTime.c_str() + 5, 3);
    cachedSS[3] = '\0';
    drawUkText(8, 221, shortTime, COL_WHITE, COL_HEADER, FONT_MD, 8, false);
  }

  int8_t modeNow = pcOnline ? 2 : (demoMode ? 1 : 0);
  int8_t sdNow = sdReady ? 1 : 0;
  if (modeNow != cachedLinkMode || sdNow != cachedSdState) {
    const char *modeStr = pcOnline ? "ПК:ОНЛАЙН" : (demoMode ? "ДЕМО-РЕЖ" : "ОФЛАЙН");
    uint16_t modeCol = pcOnline ? COL_GREEN : (demoMode ? COL_YELLOW : COL_RED);
    drawUkText(94, 221, modeStr, modeCol, COL_HEADER, FONT_MD, 9, false);

    const char *sdStr = sdReady ? "SD:ОК" : "БЕЗ SD";
    uint16_t sdCol = sdReady ? COL_CYAN : COL_ORANGE;
    drawUkText(194, 221, sdStr, sdCol, COL_HEADER, FONT_MD, 6, false);
    drawConnectionBadge();
    cachedSdState = sdNow;
  }
}

void drawScopeReticles(int16_t x, int16_t y, int16_t w, int16_t h) {
  // Sci-fi HUD corner brackets on oscilloscope frame
  tft.writeFastHLine(x, y, 6, COL_CYAN);
  tft.writeFastVLine(x, y, 6, COL_CYAN);
  tft.writeFastHLine(x + w - 6, y, 6, COL_CYAN);
  tft.writeFastVLine(x + w - 1, y, 6, COL_CYAN);
  tft.writeFastHLine(x, y + h - 1, 6, COL_AMBER);
  tft.writeFastVLine(x, y + h - 6, 6, COL_AMBER);
  tft.writeFastHLine(x + w - 6, y + h - 1, 6, COL_AMBER);
  tft.writeFastVLine(x + w - 1, y + h - 6, 6, COL_AMBER);
}

void renderOscilloscope(int16_t plotX, int16_t plotY, int16_t plotW, int16_t plotH,
                        uint8_t sampleCount, uint8_t stepX, bool showGpu) {
  selectTftBus();
  if (sampleCount > HIST_LEN) sampleCount = HIST_LEN;
  uint8_t startIdx = HIST_LEN - sampleCount;
  int16_t baseBottom = plotY + plotH - 3;
  int16_t usableH = plotH - 6;

  uint8_t nextCpuY[HIST_LEN];
  uint8_t nextGpuY[HIST_LEN];
  for (uint8_t i = 0; i < sampleCount; i++) {
    nextCpuY[i] = static_cast<uint8_t>(baseBottom - (static_cast<int32_t>(cpuHistory[startIdx + i]) * usableH) / 100);
    nextGpuY[i] = static_cast<uint8_t>(baseBottom - (static_cast<int32_t>(gpuHistory[startIdx + i]) * usableH) / 100);
  }

  uint16_t cpuTraceCol = systemData.cpuTemp >= 80 ? COL_RED : COL_AMBER;
  int16_t g1 = plotY + plotH / 4;
  int16_t g2 = plotY + plotH / 2;
  int16_t g3 = plotY + (plotH * 3) / 4;
  int16_t lastX = plotX + 2 + static_cast<int16_t>(sampleCount - 1) * stepX;

  tft.startWrite();
  if (!graphTraceValid) {
    tft.writeFastHLine(plotX, plotY, plotW, COL_BORDER);
    tft.writeFastHLine(plotX, plotY + plotH - 1, plotW, COL_BORDER);
    tft.writeFastVLine(plotX, plotY, plotH, COL_BORDER);
    tft.writeFastVLine(plotX + plotW - 1, plotY, plotH, COL_BORDER);
    drawScopeReticles(plotX, plotY, plotW, plotH);
  } else {
    // Erase previous leading dots
    tft.writeFillRect(lastX - 1, drawnCpuY[sampleCount - 1] - 1, 3, 4, COL_BG);
    if (showGpu) {
      tft.writeFillRect(lastX - 1, drawnGpuY[sampleCount - 1] - 1, 3, 3, COL_BG);
    }
    for (uint8_t i = 0; i < sampleCount - 1; i++) {
      int16_t x0 = plotX + 2 + static_cast<int16_t>(i) * stepX;
      int16_t x1 = x0 + stepX;
      if (drawnCpuY[i] != nextCpuY[i] || drawnCpuY[i + 1] != nextCpuY[i + 1]) {
        tft.writeLine(x0, drawnCpuY[i], x1, drawnCpuY[i + 1], COL_BG);
        tft.writeLine(x0, drawnCpuY[i] + 1, x1, drawnCpuY[i + 1] + 1, COL_BG);
      }
      if (showGpu && (drawnGpuY[i] != nextGpuY[i] || drawnGpuY[i + 1] != nextGpuY[i + 1])) {
        tft.writeLine(x0, drawnGpuY[i], x1, drawnGpuY[i + 1], COL_BG);
      }
    }
  }

  tft.writeFastHLine(plotX + 1, g1, plotW - 2, COL_GRID);
  tft.writeFastHLine(plotX + 1, g2, plotW - 2, COL_GRID);
  tft.writeFastHLine(plotX + 1, g3, plotW - 2, COL_GRID);

  if (showGpu) {
    for (uint8_t i = 0; i < sampleCount - 1; i++) {
      int16_t x0 = plotX + 2 + static_cast<int16_t>(i) * stepX;
      tft.writeLine(x0, nextGpuY[i], x0 + stepX, nextGpuY[i + 1], COL_AQUA);
    }
    tft.writeFillRect(lastX - 1, nextGpuY[sampleCount - 1] - 1, 3, 3, COL_AQUA);
  }
  // Bold 2px retro-amber CPU curve + bright white-tipped live cursor dot!
  for (uint8_t i = 0; i < sampleCount - 1; i++) {
    int16_t x0 = plotX + 2 + static_cast<int16_t>(i) * stepX;
    tft.writeLine(x0, nextCpuY[i], x0 + stepX, nextCpuY[i + 1], cpuTraceCol);
    tft.writeLine(x0, nextCpuY[i] + 1, x0 + stepX, nextCpuY[i + 1] + 1, cpuTraceCol);
  }
  tft.writeFillRect(lastX - 1, nextCpuY[sampleCount - 1] - 1, 3, 3, COL_WHITE);
  drawScopeReticles(plotX, plotY, plotW, plotH);
  tft.endWrite();

  for (uint8_t i = 0; i < sampleCount; i++) {
    drawnCpuY[i] = nextCpuY[i];
    drawnGpuY[i] = nextGpuY[i];
  }
  graphTraceValid = true;
}

// Mini weather glyph for Home Cockpit Weather card
void drawMiniWeatherGlyph(int16_t cx, int16_t cy, const String &cond) {
  selectTftBus();
  tft.fillRect(cx - 12, cy - 8, 25, 18, COL_CARD_HDR);
  bool isClear = (cond.indexOf("Ясно") >= 0) || (cond.indexOf("ясно") >= 0 && cond.indexOf("Мінл") < 0);
  if (isClear) {
    tft.fillCircle(cx, cy, 5, COL_YELLOW);
    tft.drawPixel(cx, cy - 8, COL_AMBER);
    tft.drawPixel(cx, cy + 8, COL_AMBER);
    tft.drawPixel(cx - 8, cy, COL_AMBER);
    tft.drawPixel(cx + 8, cy, COL_AMBER);
    return;
  }
  tft.fillCircle(cx - 4, cy + 1, 4, COL_MUTED);
  tft.fillCircle(cx + 1, cy - 2, 5, COL_WHITE);
  tft.fillCircle(cx + 6, cy + 1, 4, COL_MUTED);
  tft.fillRect(cx - 5, cy + 1, 12, 4, COL_WHITE);
  if (cond.indexOf("Сніг") >= 0 || cond.indexOf("сніг") >= 0) {
    tft.fillRect(cx - 4, cy + 7, 2, 2, COL_CYAN);
    tft.fillRect(cx + 3, cy + 7, 2, 2, COL_CYAN);
  } else if (cond.indexOf("Дощ") >= 0 || cond.indexOf("дощ") >= 0 || cond.indexOf("Злив") >= 0 || cond.indexOf("Мряк") >= 0) {
    tft.drawLine(cx - 3, cy + 6, cx - 5, cy + 9, COL_CYAN);
    tft.drawLine(cx + 3, cy + 6, cx + 1, cy + 9, COL_CYAN);
  }
}

// ============================================================================
// SCREEN 0: ALL-IN-ONE COCKPIT + LIVE MINI OSCILLOSCOPE (POLISHED!)
// ============================================================================
void drawDockTab(uint8_t index, bool selected) {
  selectTftBus();
  int16_t x = 6 + index * 52;
  int16_t y = 208;
  // Each tab is tiny (48x26 = 1248 px -> 1.5 ms!), so solid-filled active pill is instant & high-contrast!
  uint16_t bg = selected ? COL_SEL_BG : COL_TAB_IDLE;
  uint16_t border = selected ? COL_CYAN : COL_BORDER;
  uint16_t fg = selected ? COL_WHITE : COL_MUTED;
  tft.fillRoundRect(x, y, 48, 26, 5, bg);
  tft.drawRoundRect(x, y, 48, 26, 5, border);
  uint8_t chars = utf8CharCount(dockTabs[index]);
  int16_t tx = x + (48 - static_cast<int16_t>(chars * UK_MD_W)) / 2;
  drawUkText(tx, y + 6, dockTabs[index], fg, bg, FONT_MD);
}

void drawHomeClockValues() {
  String ts = timestamp();
  String hhmmss = shortTimeString(ts);
  String hhmm = hhmmss.substring(0, 5);
  String ss = hhmmss.substring(5, 8);

  if (strncmp(cachedHHMM, hhmm.c_str(), 5) != 0) {
    strncpy(cachedHHMM, hhmm.c_str(), 5);
    cachedHHMM[5] = '\0';
    drawUkText(13, 12, hhmm, COL_WHITE, COL_BG, FONT_XL, 5, false);
  }
  if (strncmp(cachedSS, ss.c_str(), 3) != 0) {
    strncpy(cachedSS, ss.c_str(), 3);
    cachedSS[3] = '\0';
    drawUkText(90, 19, ss, COL_CYAN, COL_BG, FONT_LG, 3, false);
  }

  String ddmm = (ts.length() >= 10 && !ts.startsWith("UPTIME"))
                    ? (ts.substring(8, 10) + "." + ts.substring(5, 7))
                    : String("ЧАС  ");
  if (strncmp(cachedDate, ddmm.c_str(), 5) != 0) {
    strncpy(cachedDate, ddmm.c_str(), 6);
    cachedDate[6] = '\0';
    drawUkText(13, 53, ddmm, COL_MUTED, COL_CARD_HDR, FONT_MD, 5, false);
  }

  int8_t modeNow = pcOnline ? 2 : (demoMode ? 1 : 0);
  int8_t sdNow = sdReady ? 1 : 0;
  if (modeNow != cachedLinkMode || sdNow != cachedSdState) {
    const char *linkStr = pcOnline ? "ПК:ОК" : (demoMode ? "ДЕМО" : "ОФЛН");
    uint16_t linkCol = pcOnline ? COL_GREEN : (demoMode ? COL_YELLOW : COL_RED);
    drawUkText(65, 53, linkStr, linkCol, COL_CARD_HDR, FONT_MD, 5, false);
    drawUkText(118, 53, sdReady ? "SD+" : "SD-", sdReady ? COL_CYAN : COL_ORANGE, COL_CARD_HDR, FONT_MD, 3, false);
    drawConnectionBadge();
    cachedSdState = sdNow;
  }
}

void drawHomeWeatherValues() {
  if (!homeWeatherDirty) return;
  drawUkText(169, 8, weatherData.city, COL_CYAN, COL_CARD_HDR, FONT_LG, 6, false);
  drawMiniWeatherGlyph(244, 16, weatherData.condition);

  int tempRounded = static_cast<int>(weatherData.temperature >= 0 ? weatherData.temperature + 0.5F : weatherData.temperature - 0.5F);
  String tempStr = String(tempRounded) + "°C";
  drawUkText(258, 8, tempStr, COL_YELLOW, COL_CARD_HDR, FONT_LG, 5, true);

  drawUkText(169, 34, weatherData.condition, COL_WHITE, COL_BG, FONT_MD, 15, false);

  int mmHg = static_cast<int>(weatherData.pressure * 0.75006F);
  String sub = "Вол:" + String(weatherData.humidity) + "% • " + String(mmHg) + "мм";
  drawUkText(169, 55, sub, COL_MUTED, COL_BG, FONT_MD, 15, false);
  homeWeatherDirty = false;
}

void drawHomeTelemetryValues() {
  int cpuPct = constrain(static_cast<int>(systemData.cpuLoad + 0.5F), 0, 100);
  int gpuPct = constrain(static_cast<int>(systemData.gpuLoad + 0.5F), 0, 100);
  int ramPct = systemData.ramTotal > 0 ? constrain(static_cast<int>(systemData.ramUsed * 100.0F / systemData.ramTotal), 0, 100) : 0;
  int dskPct = constrain(static_cast<int>(systemData.diskUsed + 0.5F), 0, 100);

  uint16_t cpuCol = systemData.cpuTemp >= 80 ? COL_RED : (cpuPct > 75 ? COL_ORANGE : COL_GREEN);
  uint16_t gpuCol = systemData.gpuTemp >= 83 ? COL_RED : (gpuPct > 75 ? COL_ORANGE : COL_AQUA);

  String cpuVal = systemData.cpuTemp > 0.5F
                      ? (String(cpuPct) + "% " + String(systemData.cpuTemp, 0) + "°C")
                      : (String(cpuPct) + "%");
  String gpuVal = systemData.gpuTemp > 0.5F
                      ? (String(gpuPct) + "% " + String(systemData.gpuTemp, 0) + "°C")
                      : (String(gpuPct) + "%");
  String ramVal = String(systemData.ramUsed, 1) + "/" + String(systemData.ramTotal, 0) + "ГБ";
  String dskVal = String(dskPct) + "% SSD";

  String vals[4] = {cpuVal, gpuVal, ramVal, dskVal};
  int pcts[4] = {cpuPct, gpuPct, ramPct, dskPct};
  uint16_t cols[4] = {cpuCol, gpuCol, COL_YELLOW, COL_AMBER};

  for (uint8_t i = 0; i < 4; i++) {
    int16_t ry = 88 + i * 29;
    drawUkText(48, ry, vals[i], COL_WHITE, COL_BG, FONT_MD, 11, true);
    drawProgressBarCached(i, 12, ry + 16, 135, 7, pcts[i], cols[i]);
  }

  String netShort = String(systemData.downloadMbps, 1) + "Мб";
  drawUkText(234, 88, netShort, COL_GREEN, COL_BG, FONT_MD, 8, true);
  renderOscilloscope(156, 106, 150, 90, 36, 4, true);
}

void drawHome() {
  selectTftBus();
  subChromeValid = false;
  resetUiCaches();
  tft.fillScreen(COL_BG);

  // Clock Card with subtle bottom status band
  tft.fillRect(8, 48, 146, 28, COL_CARD_HDR);
  drawCardFrame(6, 4, 150, 75, COL_BORDER);
  tft.drawFastHLine(8, 47, 146, COL_BORDER);

  // Weather Card with subtle top header band
  tft.fillRect(164, 6, 148, 22, COL_CARD_HDR);
  drawCardFrame(162, 4, 152, 75, COL_BORDER);
  tft.drawFastHLine(164, 28, 148, COL_BORDER);

  // Middle Telemetry + Oscilloscope Card with vertical separator
  drawCardFrame(6, 83, 308, 120, COL_BORDER);
  tft.drawFastVLine(151, 90, 106, COL_BORDER);

  const char * const rowNames[4] = {"CPU", "GPU", "ОЗП", "ДСК"};
  const uint16_t rowNameCols[4] = {COL_AMBER, COL_AQUA, COL_YELLOW, COL_GREEN};
  for (uint8_t i = 0; i < 4; i++) {
    drawUkText(12, 88 + i * 29, rowNames[i], rowNameCols[i], COL_BG, FONT_MD);
  }

  // Colored legend dots above mini-oscilloscope
  tft.fillRect(157, 92, 5, 5, COL_AMBER);
  drawUkText(165, 88, "CPU", COL_AMBER, COL_BG, FONT_MD);
  tft.fillRect(197, 92, 5, 5, COL_AQUA);
  drawUkText(205, 88, "GPU", COL_AQUA, COL_BG, FONT_MD);

  drawHomeClockValues();
  drawHomeWeatherValues();
  drawHomeTelemetryValues();

  for (uint8_t i = 0; i < HOME_COUNT; i++) {
    drawDockTab(i, i == homeSelection);
  }
}

// ============================================================================
// SCREEN 1: FULL-WIDTH OSCILLOSCOPE & SYSTEM TELEMETRY
// ============================================================================
void drawSystemValues() {
  int cpuPct = constrain(static_cast<int>(systemData.cpuLoad + 0.5F), 0, 100);
  int gpuPct = constrain(static_cast<int>(systemData.gpuLoad + 0.5F), 0, 100);
  int ramPct = systemData.ramTotal > 0 ? constrain(static_cast<int>(systemData.ramUsed * 100.0F / systemData.ramTotal), 0, 100) : 0;
  int dskPct = constrain(static_cast<int>(systemData.diskUsed + 0.5F), 0, 100);

  String cpuHeader = systemData.cpuTemp > 0.5F
                         ? ("CPU: " + String(cpuPct) + "% " + String(systemData.cpuTemp, 0) + "°C")
                         : ("CPU: " + String(cpuPct) + "%");
  String gpuHeader = systemData.gpuTemp > 0.5F
                         ? ("GPU: " + String(gpuPct) + "% " + String(systemData.gpuTemp, 0) + "°C")
                         : ("GPU: " + String(gpuPct) + "%");
  drawUkText(14, 33, cpuHeader, COL_AMBER, COL_BG, FONT_MD, 15, false);
  drawUkText(170, 33, gpuHeader, COL_AQUA, COL_BG, FONT_MD, 15, true);

  renderOscilloscope(14, 51, 292, 78, 48, 6, true);

  drawUkText(52, 143, String(systemData.ramUsed, 1) + "/" + String(systemData.ramTotal, 0) + " ГБ", COL_WHITE, COL_BG, FONT_MD, 10, true);
  drawProgressBarCached(0, 14, 161, 134, 6, ramPct, COL_YELLOW);

  drawUkText(60, 175, String(dskPct) + "% зайн.", COL_WHITE, COL_BG, FONT_MD, 9, true);
  drawProgressBarCached(1, 14, 193, 134, 6, dskPct, COL_AMBER);

  drawUkText(170, 143, "Пр: " + String(systemData.downloadMbps, 1) + " Мб/с", COL_GREEN, COL_BG, FONT_MD, 15, false);
  drawUkText(170, 164, "Від: " + String(systemData.uploadMbps, 1) + " Мб/с", COL_CYAN, COL_BG, FONT_MD, 15, false);
  unsigned long hrs = systemData.uptimeSec / 3600UL;
  unsigned long mins = (systemData.uptimeSec / 60UL) % 60UL;
  drawUkText(170, 185, "Час: " + String(hrs) + "г " + String(mins) + "хв", COL_MUTED, COL_BG, FONT_MD, 15, false);
}

void drawSystem() {
  prepareSubscreen("МОНІТОРИНГ СИСТЕМИ");
  drawCardFrame(6, 29, 308, 105, COL_BORDER);
  tft.fillRect(8, 37, 4, 5, COL_AMBER);
  tft.fillRect(308, 37, 4, 5, COL_AQUA);

  drawCardFrame(6, 138, 150, 73, COL_BORDER);
  drawUkText(14, 143, "ОЗП", COL_YELLOW, COL_BG, FONT_MD);
  drawUkText(14, 175, "ДИСК", COL_AMBER, COL_BG, FONT_MD);

  drawCardFrame(162, 138, 152, 73, COL_BORDER);

  drawSystemValues();
  drawSubscreenFooter();
}

// ============================================================================
// SCREEN 2: WEATHER (ПОГОДА • РІВНЕ)
// ============================================================================
void drawWeatherIcon(int16_t cx, int16_t cy, const String &cond) {
  selectTftBus();
  tft.fillRect(cx - 34, cy - 22, 68, 46, COL_BG);
  String c = cond;
  c.toLowerCase();

  bool isClear = (c.indexOf("clear") >= 0 && c.indexOf("part") < 0) ||
                 (cond.indexOf("Ясно") >= 0) || (cond.indexOf("ясно") >= 0 && cond.indexOf("Мінл") < 0);
  if (isClear) {
    tft.fillCircle(cx, cy, 13, COL_YELLOW);
    for (int8_t dx = -19; dx <= 19; dx += 19) {
      for (int8_t dy = -19; dy <= 19; dy += 19) {
        if (dx != 0 || dy != 0) tft.drawLine(cx, cy, cx + dx, cy + dy, COL_AMBER);
      }
    }
    tft.fillCircle(cx, cy, 11, COL_YELLOW);
    return;
  }

  tft.fillCircle(cx - 11, cy + 1, 9, COL_MUTED);
  tft.fillCircle(cx + 2, cy - 5, 12, COL_WHITE);
  tft.fillCircle(cx + 14, cy + 2, 8, COL_MUTED);
  tft.fillRoundRect(cx - 16, cy + 1, 34, 10, 4, COL_WHITE);

  if (c.indexOf("snow") >= 0 || cond.indexOf("Сніг") >= 0 || cond.indexOf("сніг") >= 0) {
    const int8_t flakes[5][2] = {{-10, 15}, {0, 18}, {10, 14}, {-5, 22}, {6, 22}};
    for (uint8_t i = 0; i < 5; i++) {
      tft.fillRect(cx + flakes[i][0], cy + flakes[i][1], 3, 3, COL_CYAN);
    }
  } else if (c.indexOf("rain") >= 0 || c.indexOf("drizz") >= 0 || c.indexOf("shower") >= 0 ||
             cond.indexOf("Дощ") >= 0 || cond.indexOf("дощ") >= 0 || cond.indexOf("Мряк") >= 0 ||
             cond.indexOf("мряк") >= 0 || cond.indexOf("Злив") >= 0 || cond.indexOf("злив") >= 0) {
    for (int8_t rx = -10; rx <= 10; rx += 10) {
      tft.drawLine(cx + rx, cy + 14, cx + rx - 4, cy + 22, COL_CYAN);
    }
  } else if (c.indexOf("thunder") >= 0 || c.indexOf("storm") >= 0 || cond.indexOf("Гроз") >= 0) {
    tft.drawLine(cx + 2, cy + 12, cx - 4, cy + 18, COL_YELLOW);
    tft.drawLine(cx - 4, cy + 18, cx + 2, cy + 18, COL_YELLOW);
    tft.drawLine(cx + 2, cy + 18, cx - 3, cy + 24, COL_YELLOW);
  }
}

void drawWeatherValues() {
  drawUkText(16, 37, weatherData.city, COL_CYAN, COL_BG, FONT_LG, 12, false);
  drawWeatherIcon(82, 80, weatherData.condition);

  String tStr = String(weatherData.temperature, 1) + "°C";
  drawUkText(18, 112, tStr, COL_YELLOW, COL_BG, FONT_XL, 7, false);
  drawUkText(16, 146, weatherData.condition, COL_WHITE, COL_BG, FONT_MD, 14, false);
  drawUkText(16, 168, "Відчув: " + String(weatherData.feelsLike, 1) + "°C", COL_MUTED, COL_BG, FONT_MD, 14, false);
  drawUkText(16, 189, pcOnline ? "Open-Meteo ПК" : "Автономні дані",
             pcOnline ? COL_GREEN : COL_MUTED, COL_BG, FONT_MD, 14, false);

  int mmHg = static_cast<int>(weatherData.pressure * 0.75006F);
  drawUkText(172, 45, "Волог: " + String(weatherData.humidity) + "%", COL_CYAN, COL_BG, FONT_MD, 14, false);
  drawUkText(172, 90, "Вітер: " + String(weatherData.wind, 1) + "м/с", COL_GREEN, COL_BG, FONT_MD, 14, false);
  drawUkText(172, 135, "Тиск: " + String(weatherData.pressure) + "гПа", COL_WHITE, COL_BG, FONT_MD, 14, false);
  drawUkText(172, 180, "Стовп: " + String(mmHg) + " мм", COL_YELLOW, COL_BG, FONT_MD, 14, false);
}

void drawWeather() {
  prepareSubscreen("ПОГОДА • РІВНЕ");
  drawCardFrame(8, 31, 148, 179, COL_BORDER);

  const uint16_t wAccents[4] = {COL_CYAN, COL_GREEN, COL_WHITE, COL_YELLOW};
  for (uint8_t i = 0; i < 4; i++) {
    int16_t cy = 31 + i * 45;
    drawCardFrame(164, cy, 148, 42, COL_BORDER);
    tft.fillRect(166, cy + 12, 3, 18, wAccents[i]);
  }

  drawWeatherValues();
  drawSubscreenFooter();
}

// ============================================================================
// HIGH-RESOLUTION ANTI-ALIASED RGB565 PROGMEM ICONS & LAUNCH OVERLAY
// ============================================================================
void drawAppIcon(uint8_t index, int16_t x, int16_t y, bool large) {
  if (large) {
    const uint16_t *bmp = ICON_CHROME_48;
    if (index == 1) bmp = ICON_VSCODE_48;
    else if (index == 2) bmp = ICON_ARDUINO_48;
    else if (index == 3) bmp = ICON_NITRO_48;
    drawProgmemIcon(x, y, bmp, 48, 48);
  } else {
    const uint16_t *bmp = ICON_CHROME_32;
    if (index == 1) bmp = ICON_VSCODE_32;
    else if (index == 2) bmp = ICON_ARDUINO_32;
    else if (index == 3) bmp = ICON_NITRO_32;
    drawProgmemIcon(x, y, bmp, 32, 32);
  }
}

void drawLaunchOverlay(uint8_t index) {
  if (index >= LAUNCHER_COUNT) return;
  selectTftBus();

  tft.fillRoundRect(24, 36, 272, 160, 7, COL_BG);
  tft.drawRoundRect(24, 36, 272, 160, 7, COL_CYAN);
  tft.drawRoundRect(26, 38, 268, 156, 6, COL_WHITE);

  drawAppIcon(index, 136, 48, true);

  String tag = String("ЗАПУСК НА ПК [M") + String(index + 1) + String("]");
  int16_t tagX = 160 - static_cast<int16_t>(utf8CharCount(tag.c_str()) * UK_MD_W) / 2;
  drawUkText(tagX, 108, tag, COL_GREEN, COL_BG, FONT_MD);

  String name = launcherTitles[index];
  int16_t nameX = 160 - static_cast<int16_t>(utf8CharCount(name.c_str()) * UK_LG_W) / 2;
  if (nameX < 32) nameX = 32;
  drawUkText(nameX, 134, name, COL_WHITE, COL_BG, FONT_LG);

  tft.drawRect(56, 172, 208, 8, COL_BORDER);
  tft.fillRect(58, 174, 204, 4, COL_CYAN);
}

void triggerAppLaunch(uint8_t index) {
  if (index >= LAUNCHER_COUNT) return;
  sendCommand(String("LAUNCH=") + index);
  drawLaunchOverlay(index);
  launchOverlayActive = true;
  launchOverlayUntil = millis() + 1250UL;
}

// ============================================================================
// SCREEN 3: 2x2 BENTO APP LAUNCHER WITH BRAND ACCENT BARS & PILL BADGES
// ============================================================================
void setLauncherTileSelected(uint8_t index, bool selected) {
  selectTftBus();
  const uint16_t brandCols[4] = {COL_YELLOW, COL_BLUE_VSC, COL_TEAL, COL_RED};
  int16_t x = 8 + (index % 2) * 156;
  int16_t y = 34 + (index / 2) * 88;
  uint16_t outerCol = selected ? COL_CYAN : COL_BORDER;
  uint16_t innerCol = selected ? COL_WHITE : COL_BG;
  tft.drawRoundRect(x, y, 148, 80, 5, outerCol);
  tft.drawRoundRect(x + 1, y + 1, 146, 78, 4, innerCol);

  uint16_t pillBg = selected ? COL_SEL_BG : COL_TAB_IDLE;
  uint16_t pillFg = selected ? COL_WHITE : brandCols[index];
  tft.fillRoundRect(x + 104, y + 6, 36, 18, 4, pillBg);
  String shortTag = String("M") + String(index + 1);
  drawUkText(x + 113, y + 8, shortTag, pillFg, pillBg, FONT_MD);
}

void drawLauncherTileFull(uint8_t index, bool selected) {
  int16_t x = 8 + (index % 2) * 156;
  int16_t y = 34 + (index / 2) * 88;
  tft.drawRoundRect(x + 8, y + 22, 36, 36, 5, COL_BORDER);
  drawAppIcon(index, x + 10, y + 24, false);
  if (strlen(launcherLine2[index]) > 0) {
    drawUkText(x + 50, y + 28, launcherLine1[index], COL_WHITE, COL_BG, FONT_LG);
    drawUkText(x + 50, y + 48, launcherLine2[index], COL_WHITE, COL_BG, FONT_LG);
  } else {
    drawUkText(x + 50, y + 38, launcherLine1[index], COL_WHITE, COL_BG, FONT_LG);
  }
  setLauncherTileSelected(index, selected);
}

void drawLauncher() {
  prepareSubscreen("ЗАПУСК ПРОГРАМ");
  for (uint8_t i = 0; i < LAUNCHER_COUNT; i++) {
    drawLauncherTileFull(i, i == launcherSelection);
  }
  drawSubscreenFooter();
}

// ============================================================================
// SCREEN 4: MULTIMEDIA DECK (УКРАЇНСЬКОЮ + СТИЛІЗОВАНІ ПЛАШКИ)
// ============================================================================
void drawMedia() {
  prepareSubscreen("ЗВУК І МЕДІА");
  tft.fillRect(10, 34, 300, 38, COL_CARD_HDR);
  drawCardFrame(8, 32, 304, 42, COL_BORDER);
  drawUkText(22, 46, "Ручка A0: Гучність +/- 5%", COL_YELLOW, COL_CARD_HDR, FONT_MD);

  const char * const mKeys[] = {"M1", "M2", "M3", "M4"};
  const char * const mRoles[] = {"Трек", "Плеєр", "Трек", "Звук"};
  const char * const mLabels[] = {"|<< Назад", "Пуск/Пауза", "Далі >>|", "Без звуку"};
  const uint16_t mCols[] = {COL_CYAN, COL_GREEN, COL_CYAN, COL_RED};
  for (uint8_t i = 0; i < 4; i++) {
    int16_t x = 8 + (i % 2) * 156;
    int16_t y = 82 + (i / 2) * 65;
    drawCardFrame(x, y, 148, 58, i == 1 ? COL_GREEN : COL_BORDER);
    tft.fillRoundRect(x + 10, y + 7, 30, 18, 4, COL_TAB_IDLE);
    drawUkText(x + 16, y + 9, mKeys[i], mCols[i], COL_TAB_IDLE, FONT_MD);
    drawUkText(x + 48, y + 9, mRoles[i], COL_MUTED, COL_BG, FONT_MD);
    drawUkText(x + 12, y + 33, mLabels[i], i == 1 ? COL_GREEN : COL_WHITE, COL_BG, FONT_LG);
  }
  drawSubscreenFooter();
}

// ============================================================================
// SCREEN 5: MICROSD LOGS (УКРАЇНСЬКОЮ)
// ============================================================================
void drawLogsValues() {
  drawUkText(186, 44, sdReady ? "ГОТОВА" : "ПОМИЛКА", sdReady ? COL_GREEN : COL_RED, COL_BG, FONT_MD, 12, true);
  drawUkText(186, 89, loggingEnabled ? "АКТИВНИЙ" : "ПАУЗА", loggingEnabled ? COL_CYAN : COL_ORANGE, COL_BG, FONT_MD, 12, true);
  drawUkText(186, 134, String(logIntervalSec) + " сек", COL_WHITE, COL_BG, FONT_MD, 12, true);
  drawUkText(186, 179, String(logRecords), COL_YELLOW, COL_BG, FONT_MD, 12, true);
}

void drawLogs() {
  prepareSubscreen("ЖУРНАЛ MICROSD");
  const char * const titles[4] = {"Карта пам'яті", "Запис журналу", "Період запису", "Записано рядків"};
  const uint16_t lCols[4] = {COL_GREEN, COL_CYAN, COL_WHITE, COL_YELLOW};
  for (uint8_t i = 0; i < 4; i++) {
    int16_t y = 31 + i * 45;
    drawCardFrame(8, y, 304, 41);
    tft.fillRect(10, y + 11, 3, 19, lCols[i]);
    drawUkText(20, y + 13, titles[i], COL_MUTED, COL_BG, FONT_MD);
  }
  drawLogsValues();
  drawSubscreenFooter();
}

// ============================================================================
// SCREEN 6: SETTINGS WITH COLORED TOGGLE PILLS!
// ============================================================================
void drawSettingsValue(uint8_t index) {
  selectTftBus();
  String val;
  bool isOn = true;
  if (index == 0) {
    val = String(logIntervalSec) + " с";
  } else {
    isOn = loggingEnabled; val = isOn ? "УВІМК" : "ВИМК";
  }

  int16_t y = 35 + index * 43;
  uint16_t pillBg = (index == 0) ? COL_TAB_IDLE : (isOn ? COL_GREEN_BG : COL_RED_BG);
  uint16_t pillBorder = (index == 0) ? COL_CYAN : (isOn ? COL_GREEN : COL_RED);
  uint16_t pillFg = (index == 0) ? COL_YELLOW : (isOn ? COL_GREEN : COL_RED);

  tft.fillRoundRect(232, y + 8, 68, 21, 5, pillBg);
  tft.drawRoundRect(232, y + 8, 68, 21, 5, pillBorder);
  uint8_t chars = utf8CharCount(val.c_str());
  int16_t tx = 232 + (68 - static_cast<int16_t>(chars * UK_MD_W)) / 2;
  drawUkText(tx, y + 12, val, pillFg, pillBg, FONT_MD);
}

void setSettingsRowSelected(uint8_t index, bool selected) {
  selectTftBus();
  int16_t y = 35 + index * 43;
  tft.drawRoundRect(8, y, 304, 37, 5, selected ? COL_CYAN : COL_BORDER);
  tft.drawRoundRect(9, y + 1, 302, 35, 4, selected ? COL_WHITE : COL_BG);
  tft.fillRect(13, y + 8, 3, 21, selected ? COL_CYAN : COL_BG);
}

void drawSettings() {
  prepareSubscreen("НАЛАШТУВАННЯ");
  if (settingsSelection >= 2) settingsSelection = 0;
  const char * const labels[] = {"Період запису", "Запис на SD"};
  for (uint8_t i = 0; i < 2; i++) {
    int16_t y = 35 + i * 43;
    drawUkText(22, y + 12, labels[i], COL_WHITE, COL_BG, FONT_MD);
    drawSettingsValue(i);
    setSettingsRowSelected(i, i == settingsSelection);
  }
  drawSubscreenFooter();
}

void drawCurrentScreen() {
  selectTftBus();
  switch (currentScreen) {
    case SCREEN_HOME: drawHome(); break;
    case SCREEN_SYSTEM: drawSystem(); break;
    case SCREEN_WEATHER: drawWeather(); break;
    case SCREEN_LAUNCHER: drawLauncher(); break;
    case SCREEN_MEDIA: drawMedia(); break;
    case SCREEN_LOGS: drawLogs(); break;
    case SCREEN_SETTINGS: drawSettings(); break;
    default: break;
  }
  renderedScreen = currentScreen;
  needsRedraw = false;
  dynamicDataDirty = false;
  lastFooterDraw = millis();
}

void refreshDynamicContent() {
  selectTftBus();
  if (currentScreen == SCREEN_HOME) {
    drawHomeClockValues();
    drawHomeWeatherValues();
    drawHomeTelemetryValues();
  } else {
    switch (currentScreen) {
      case SCREEN_SYSTEM: drawSystemValues(); break;
      case SCREEN_WEATHER: drawWeatherValues(); break;
      case SCREEN_LOGS: drawLogsValues(); break;
      default: break;
    }
    drawSubscreenFooter();
  }
  dynamicDataDirty = false;
  lastFooterDraw = millis();
}

String valueForKey(const String &line, const String &key) {
  String token = key + "=";
  int start = line.indexOf(token);
  if (start < 0) return "";
  start += token.length();
  int end = line.indexOf(',', start);
  if (end < 0) end = line.length();
  return line.substring(start, end);
}

void updateFloat(const String &line, const String &key, float &target) {
  String value = valueForKey(line, key);
  if (value.length()) target = value.toFloat();
}

void processSerialLine(String line) {
  line.trim();
  if (!line.length()) return;

  if (line.startsWith("SYS,")) {
    updateFloat(line, "cpu", systemData.cpuLoad);
    updateFloat(line, "ct", systemData.cpuTemp);
    updateFloat(line, "gpu", systemData.gpuLoad);
    updateFloat(line, "gt", systemData.gpuTemp);
    updateFloat(line, "ram", systemData.ramUsed);
    updateFloat(line, "ramtotal", systemData.ramTotal);
    updateFloat(line, "disk", systemData.diskUsed);
    updateFloat(line, "down", systemData.downloadMbps);
    updateFloat(line, "up", systemData.uploadMbps);
    String uptime = valueForKey(line, "uptime");
    if (uptime.length()) systemData.uptimeSec = uptime.toInt();
    if (!pcOnline) {
      pcOnline = true;
      appendEvent("ЗВ'ЯЗОК", "ПК підключено");
    }
    lastPcPacket = millis();
  } else if (line.startsWith("WEATHER,")) {
    updateFloat(line, "temp", weatherData.temperature);
    updateFloat(line, "feels", weatherData.feelsLike);
    updateFloat(line, "wind", weatherData.wind);
    String value = valueForKey(line, "humidity");
    if (value.length()) weatherData.humidity = value.toInt();
    value = valueForKey(line, "pressure");
    if (value.length()) weatherData.pressure = value.toInt();
    value = valueForKey(line, "condition");
    if (value.length()) weatherData.condition = value;
    value = valueForKey(line, "city");
    if (value.length()) weatherData.city = value;
    lastPcPacket = millis();
    pcOnline = true;
    homeWeatherDirty = true;
    if (currentScreen == SCREEN_WEATHER || currentScreen == SCREEN_HOME) dynamicDataDirty = true;
  } else if (line == "PING") {
    Serial.println(F("PONG"));
    if (!pcOnline) {
      pcOnline = true;
      appendEvent("ЗВ'ЯЗОК", "ПК підключено");
    }
    lastPcPacket = millis();
  } else if (line == "SD,STATUS") {
    sendSdStatus();
  } else if (line == "LOGS,READ,SYSTEM.CSV") {
    streamLogFile("SYSTEM.CSV");
  } else if (line == "LOGS,READ,EVENTS.CSV") {
    streamLogFile("EVENTS.CSV");
  } else if (line == "LOGS,CLEAR") {
    Serial.println(clearLogFiles() ? F("LOGS,CLEARED") : F("LOG_ERROR,CLEAR_FAILED"));
  } else if (line.startsWith("TIME,")) {
    if (syncRtcFromIso(line.substring(5))) {
      Serial.print(F("TIME,OK,"));
      Serial.println(timestamp());
    } else {
      Serial.println(F("TIME,ERROR"));
    }
  } else if (line == "DIAG") {
    Serial.print(F("DIAG,A0="));
    Serial.print(analogRead(A0));
    Serial.print(F(",CLK="));
    Serial.print(digitalRead(ENC_CLK));
    Serial.print(F(",DT="));
    Serial.print(digitalRead(ENC_DT));
    Serial.print(F(",SW="));
    Serial.print(digitalRead(ENC_SW));
    Serial.print(F(",RTC="));
    Serial.print(rtcReady ? 1 : 0);
#ifdef DISPLAY_REAL_ST7789
    Serial.print(F(",SEC=0x"));
    Serial.print(rtc.debugReadReg(0x81), HEX);
    Serial.print(F(",YR=0x"));
    Serial.print(rtc.debugReadReg(0x8D), HEX);
#endif
    Serial.print(F(",TS="));
    Serial.println(timestamp());
  }
}

void readSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n') {
      processSerialLine(serialLine);
      serialLine = "";
    } else if (c != '\r' && serialLine.length() < 220) {
      serialLine += c;
    }
  }
}

// Bounce-proof Ben Buxton 7-state rotary encoder decoder
constexpr uint8_t R_START     = 0x00;
constexpr uint8_t R_CW_FINAL  = 0x01;
constexpr uint8_t R_CW_BEGIN  = 0x02;
constexpr uint8_t R_CW_NEXT   = 0x03;
constexpr uint8_t R_CCW_BEGIN = 0x04;
constexpr uint8_t R_CCW_FINAL = 0x05;
constexpr uint8_t R_CCW_NEXT  = 0x06;
constexpr uint8_t DIR_CW      = 0x10;
constexpr uint8_t DIR_CCW     = 0x20;

volatile uint8_t encState = R_START;
volatile int8_t encStepQueue = 0;
uint8_t encPrevState = 0x03;

void isrEncoder() {
  static const uint8_t ttable[7][4] = {
    // R_START
    {R_START,    R_CW_BEGIN,  R_CCW_BEGIN, R_START},
    // R_CW_FINAL
    {R_CW_NEXT,  R_START,     R_CW_FINAL,  R_START | DIR_CW},
    // R_CW_BEGIN
    {R_CW_NEXT,  R_CW_BEGIN,  R_START,     R_START},
    // R_CW_NEXT
    {R_CW_NEXT,  R_CW_BEGIN,  R_CW_FINAL,  R_START},
    // R_CCW_BEGIN
    {R_CCW_NEXT, R_START,     R_CCW_BEGIN, R_START},
    // R_CCW_FINAL
    {R_CCW_NEXT, R_CCW_FINAL, R_START,     R_START | DIR_CCW},
    // R_CCW_NEXT
    {R_CCW_NEXT, R_CCW_FINAL, R_CCW_BEGIN, R_START},
  };
  uint8_t pinState = (digitalRead(ENC_DT) << 1) | digitalRead(ENC_CLK);
  encState = ttable[encState & 0x0F][pinState];
  uint8_t result = encState & 0x30;
  if (result == DIR_CW) {
    if (encStepQueue < 4) encStepQueue++;
  } else if (result == DIR_CCW) {
    if (encStepQueue > -4) encStepQueue--;
  }
}

int8_t readEncoderDelta() {
  static unsigned long lastStepMs = 0;
  noInterrupts();
  int8_t q = encStepQueue;
  if (q == 0) {
    interrupts();
    return 0;
  }
  if (millis() - lastStepMs < 18) {
    interrupts();
    return 0;
  }
  int8_t step = (q > 0) ? 1 : -1;
  encStepQueue -= step;
  interrupts();
  lastStepMs = millis();
  return step;
}

bool pressed(uint8_t pin) {
  static uint8_t lastState[70];
  static unsigned long changedAt[70];
  static bool initialized = false;
  if (!initialized) {
    for (uint8_t i = 0; i < 70; i++) lastState[i] = HIGH;
    initialized = true;
  }
  uint8_t current = digitalRead(pin);
  if (current != lastState[pin] && millis() - changedAt[pin] > 20) {
    changedAt[pin] = millis();
    lastState[pin] = current;
    return current == LOW;
  }
  return false;
}

void enterSelected() {
  if (currentScreen == SCREEN_HOME) {
    currentScreen = static_cast<Screen>(homeSelection + 1);
    needsRedraw = true;
    beep();
  } else if (currentScreen == SCREEN_LAUNCHER) {
    triggerAppLaunch(static_cast<uint8_t>(launcherSelection));
  } else if (currentScreen == SCREEN_SETTINGS) {
    String settingDesc;
    switch (settingsSelection) {
      case 0:
        logIntervalSec = logIntervalSec == 1 ? 5 : (logIntervalSec == 5 ? 10 : (logIntervalSec == 10 ? 60 : 1));
        settingDesc = String("Період запису: ") + String(logIntervalSec) + " сек";
        break;
      case 1:
        loggingEnabled = !loggingEnabled;
        settingDesc = String("Запис на SD: ") + (loggingEnabled ? "УВІМК" : "ВИМК");
        break;
    }
    appendEvent("НАЛАШТУВАННЯ", settingDesc);
    drawSettingsValue(settingsSelection);
    beep();
  }
}

#ifdef DISPLAY_REAL_ST7789
constexpr int POT_MIN_ACTIVE = 45;   // Trims left mechanical end-cap deadzone
constexpr int POT_MAX_ACTIVE = 978;  // Trims right mechanical end-cap deadzone
constexpr int POT_HYST       = 8;    // Anti-bounce hysteresis at bucket borders
constexpr int POT_VOL_STEP   = 36;   // ~10 deg per volume step on Media screen

uint8_t potBucketTrimmed(int val, uint8_t current, uint8_t count) {
  int32_t activeRange = POT_MAX_ACTIVE - POT_MIN_ACTIVE;
  int32_t clamped = constrain(val, POT_MIN_ACTIVE, POT_MAX_ACTIVE) - POT_MIN_ACTIVE;
  int32_t span = activeRange / count;
  uint8_t target = static_cast<uint8_t>(constrain((clamped * count) / activeRange, 0, count - 1));
  if (target > current && clamped >= (static_cast<int32_t>(current + 1) * span + POT_HYST)) {
    return target;
  }
  if (target < current && clamped <= (static_cast<int32_t>(current) * span - POT_HYST)) {
    return target;
  }
  return current;
}

int gPotFiltered = -1;
int gPotLastActiveAdc = -1;
bool gPotEngaged = false;

void disengagePotentiometer() {
  gPotEngaged = false;
  if (gPotFiltered >= 0) gPotLastActiveAdc = gPotFiltered;
}

void handlePotentiometer() {
  static unsigned long lastSample = 0;
  static int mediaAnchor = -1;
  static Screen lastPotScreen = SCREEN_NONE;

  if (millis() - lastSample < 8) return;
  lastSample = millis();

  // 4x oversampled ADC read eliminates jumper/supply spikes
  int sum = analogRead(A0) + analogRead(A0) + analogRead(A0) + analogRead(A0);
  int raw = sum >> 2;

  if (gPotFiltered < 0) {
    gPotFiltered = raw;
    gPotLastActiveAdc = raw;
    mediaAnchor = raw;
    gPotEngaged = true; // Sync initial knob position cleanly on boot
    lastPotScreen = currentScreen;
  } else {
    gPotFiltered = (gPotFiltered * 2 + raw * 2) >> 2;
  }

  if (currentScreen != lastPotScreen) {
    gPotLastActiveAdc = gPotFiltered;
    mediaAnchor = gPotFiltered;
    gPotEngaged = false; // Wait for deliberate knob twist after screen change
    lastPotScreen = currentScreen;
    return;
  }

  if (launchOverlayActive) {
    gPotLastActiveAdc = gPotFiltered;
    return;
  }

  // Only engage potentiometer when user actually turns it (>= 16 ADC units), so KY-040 is never overridden
  if (!gPotEngaged) {
    if (abs(gPotFiltered - gPotLastActiveAdc) >= 16) {
      gPotEngaged = true;
    } else {
      return;
    }
  }

  bool canDrawPartial = (!needsRedraw && renderedScreen == currentScreen);

  if (currentScreen == SCREEN_HOME) {
    int8_t next = static_cast<int8_t>(potBucketTrimmed(gPotFiltered, homeSelection, HOME_COUNT));
    if (next != homeSelection) {
      int8_t prev = homeSelection;
      homeSelection = next;
      gPotLastActiveAdc = gPotFiltered;
      if (canDrawPartial) {
        drawDockTab(prev, false);
        drawDockTab(homeSelection, true);
      }
    }
  } else if (currentScreen == SCREEN_LAUNCHER) {
    int8_t next = static_cast<int8_t>(potBucketTrimmed(gPotFiltered, launcherSelection, LAUNCHER_COUNT));
    if (next != launcherSelection) {
      int8_t prev = launcherSelection;
      launcherSelection = next;
      gPotLastActiveAdc = gPotFiltered;
      if (canDrawPartial) {
        setLauncherTileSelected(prev, false);
        setLauncherTileSelected(launcherSelection, true);
      }
    }
  } else if (currentScreen == SCREEN_SETTINGS) {
    int8_t next = static_cast<int8_t>(potBucketTrimmed(gPotFiltered, settingsSelection, 2));
    if (next != settingsSelection) {
      int8_t prev = settingsSelection;
      settingsSelection = next;
      gPotLastActiveAdc = gPotFiltered;
      if (canDrawPartial) {
        setSettingsRowSelected(prev, false);
        setSettingsRowSelected(settingsSelection, true);
      }
    }
  } else if (currentScreen == SCREEN_MEDIA) {
    if (gPotFiltered - mediaAnchor >= POT_VOL_STEP) {
      sendCommand("VOLUME=UP");
      mediaAnchor = gPotFiltered;
    } else if (mediaAnchor - gPotFiltered >= POT_VOL_STEP) {
      sendCommand("VOLUME=DOWN");
      mediaAnchor = gPotFiltered;
    }
  }
}
#endif

void handleInput() {
  int8_t delta = readEncoderDelta();
  if (delta && !launchOverlayActive) {
#ifdef DISPLAY_REAL_ST7789
    disengagePotentiometer();
#endif
    if (currentScreen == SCREEN_HOME) {
      int8_t prev = homeSelection;
      homeSelection = (homeSelection + delta + HOME_COUNT) % HOME_COUNT;
      if (prev != homeSelection) {
        drawDockTab(prev, false);
        drawDockTab(homeSelection, true);
      }
    } else if (currentScreen == SCREEN_LAUNCHER) {
      int8_t prev = launcherSelection;
      launcherSelection = (launcherSelection + delta + LAUNCHER_COUNT) % LAUNCHER_COUNT;
      if (prev != launcherSelection) {
        setLauncherTileSelected(prev, false);
        setLauncherTileSelected(launcherSelection, true);
      }
    } else if (currentScreen == SCREEN_SETTINGS) {
      int8_t prev = settingsSelection;
      settingsSelection = (settingsSelection + delta + 2) % 2;
      if (prev != settingsSelection) {
        setSettingsRowSelected(prev, false);
        setSettingsRowSelected(settingsSelection, true);
      }
    } else if (currentScreen == SCREEN_MEDIA) {
      sendCommand(delta > 0 ? "VOLUME=UP" : "VOLUME=DOWN");
    }
  }
#ifdef DISPLAY_REAL_ST7789
  if (!delta) handlePotentiometer();
#endif

#ifdef DISPLAY_REAL_ST7789
  if (pressed(ENC_SW) || pressed(BTN_BACK)) enterSelected();
  if (pressed(BTN_HOME)) {
    if (currentScreen != SCREEN_HOME || launchOverlayActive) {
      launchOverlayActive = false;
      currentScreen = SCREEN_HOME;
      beep();
      needsRedraw = true;
    }
  }
#else
  if (pressed(ENC_SW)) enterSelected();
  if (pressed(BTN_BACK) || pressed(BTN_HOME)) {
    if (currentScreen != SCREEN_HOME || launchOverlayActive) {
      launchOverlayActive = false;
      currentScreen = SCREEN_HOME;
      beep();
      needsRedraw = true;
    }
  }
#endif

  if (pressed(BTN_M1)) {
    if (currentScreen == SCREEN_MEDIA) sendCommand("MEDIA=PREVIOUS");
    else triggerAppLaunch(0);
  }
  if (pressed(BTN_M2)) {
    if (currentScreen == SCREEN_MEDIA) sendCommand("MEDIA=PLAY_PAUSE");
    else triggerAppLaunch(1);
  }
  if (pressed(BTN_M3)) {
    if (currentScreen == SCREEN_MEDIA) sendCommand("MEDIA=NEXT");
    else triggerAppLaunch(2);
  }
  if (pressed(BTN_M4)) {
    if (currentScreen == SCREEN_MEDIA) sendCommand("MEDIA=MUTE");
    else triggerAppLaunch(3);
  }
}

void updateTelemetryAndHistory() {
  if (demoMode && !pcOnline && millis() - lastDemoUpdate >= 1000) {
    lastDemoUpdate = millis();
    float phase = (millis() / 1000) % 60;
    systemData.cpuLoad = 35 + 25 * sin(phase * 0.22);
    systemData.cpuTemp = 50 + systemData.cpuLoad * 0.18;
    systemData.gpuLoad = 48 + 32 * sin(phase * 0.15 + 1.4);
    systemData.gpuTemp = 52 + systemData.gpuLoad * 0.20;
    systemData.ramUsed = 7.5 + 0.8 * sin(phase * 0.08);
    systemData.downloadMbps = 8 + 7 * sin(phase * 0.31);
    systemData.uploadMbps = 1.2 + 0.8 * sin(phase * 0.27);
    systemData.uptimeSec++;
  }

  if (millis() - lastHistorySample >= 1000) {
    lastHistorySample = millis();
    pushHistorySample();
    if (currentScreen == SCREEN_HOME || currentScreen == SCREEN_SYSTEM) {
      dynamicDataDirty = true;
    }
  }
}

void updateStatus() {
  if (pcOnline && millis() - lastPcPacket > 5000) {
    pcOnline = false;
    appendEvent("ЗВ'ЯЗОК", "Втрачено зв'язок із ПК");
    dynamicDataDirty = true;
  }

  if (systemData.cpuTemp >= 85 || systemData.gpuTemp >= 88) {
    setStatusColor(255, 0, 0);
  } else if (!sdReady) {
    setStatusColor(255, 90, 0);
  } else if (pcOnline) {
    setStatusColor(0, 180, 0);
  } else {
    setStatusColor(0, 40, 180);
  }
}

void setup() {
  Serial.begin(115200);
  serialLine.reserve(224);

  for (uint8_t i = 0; i < HIST_LEN; i++) {
    cpuHistory[i] = 34;
    gpuHistory[i] = 47;
  }

  pinMode(SD_CS, OUTPUT);
  digitalWrite(SD_CS, HIGH);
  pinMode(TFT_CS, OUTPUT);
  digitalWrite(TFT_CS, HIGH);
  pinMode(TFT_DC, OUTPUT);
  pinMode(TFT_RST, OUTPUT);
#ifdef DISPLAY_REAL_ST7789
  pinMode(RTC_CLK, OUTPUT);
  pinMode(RTC_RST, OUTPUT);
  digitalWrite(RTC_CLK, LOW);
  digitalWrite(RTC_RST, LOW);
#endif
  SPI.begin();

  const uint8_t inputPins[] = {ENC_CLK, ENC_DT, ENC_SW, BTN_BACK, BTN_HOME, BTN_M1, BTN_M2, BTN_M3, BTN_M4};
  for (uint8_t pin : inputPins) pinMode(pin, INPUT_PULLUP);
  encPrevState = (digitalRead(ENC_CLK) << 1) | digitalRead(ENC_DT);
  attachInterrupt(digitalPinToInterrupt(ENC_CLK), isrEncoder, CHANGE);
  attachInterrupt(digitalPinToInterrupt(ENC_DT), isrEncoder, CHANGE);
  pinMode(LED_R, OUTPUT);
  pinMode(LED_G, OUTPUT);
  pinMode(LED_B, OUTPUT);
  pinMode(BUZZER, OUTPUT);
  beep(2500, 120);

#ifndef DISPLAY_REAL_ST7789
  Wire.begin();
#endif

#ifdef DISPLAY_REAL_ST7789
  digitalWrite(TFT_RST, HIGH);
  delay(250);
  tft.init(240, 320);
  tft.setSPISpeed(2000000UL);
  tft.sendCommand(ST77XX_SLPOUT);
  delay(120);
  uint8_t colmod = 0x55;
  tft.sendCommand(ST77XX_COLMOD, &colmod, 1);
  delay(10);
  tft.sendCommand(ST77XX_INVON);
  delay(10);
  tft.sendCommand(ST77XX_NORON);
  delay(10);
  tft.sendCommand(ST77XX_DISPON);
  delay(20);
  tft.setRotation(3);
  tft.setSPISpeed(4000000UL);
#else
  tft.begin(4000000UL);
  tft.setRotation(3);
#endif

  tft.fillScreen(COL_BG);
  drawCardFrame(26, 68, 268, 102, COL_CYAN);
  drawUkText(55, 92, "ПАНЕЛЬ КЕРУВАННЯ ПК", COL_CYAN, COL_BG, FONT_LG);
  drawUkText(96, 126, "Завантаження...", COL_MUTED, COL_BG, FONT_MD);

  rtcReady = rtc.begin();
  Serial.print(F("RTC_READY="));
  Serial.println(rtcReady ? 1 : 0);

  if (mountSdCard()) {
    appendEvent("СТАРТ", "Панель керування запущено");
  }
  Serial.println(F("READY,protocol=1,baud=115200"));
  sendSdStatus();
  delay(300);
  needsRedraw = true;
}

void loop() {
  readSerial();
  handleInput();
  updateTelemetryAndHistory();
  updateStatus();
  retrySdCard();
  retryRtc();

  if (loggingEnabled && pcOnline && millis() - lastLog >= static_cast<unsigned long>(logIntervalSec) * 1000UL) {
    lastLog = millis();
    appendSystemLog();
    if (currentScreen == SCREEN_LOGS) dynamicDataDirty = true;
  }

  if (launchOverlayActive) {
    if (needsRedraw || millis() >= launchOverlayUntil) {
      launchOverlayActive = false;
      needsRedraw = true;
    }
  }

  if (!launchOverlayActive) {
    if (needsRedraw) {
      drawCurrentScreen();
    } else if (dynamicDataDirty) {
      refreshDynamicContent();
    } else if (millis() - lastFooterDraw >= 1000) {
      if (currentScreen == SCREEN_HOME) {
        drawHomeClockValues();
      } else {
        drawSubscreenFooter();
      }
      lastFooterDraw = millis();
    }
  }
}
