#include <SPI.h>
#include <SD.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#ifdef DISPLAY_REAL_ST7789
#include <Adafruit_ST7789.h>
#else
#include <Adafruit_ILI9341.h>
#endif
#include <Adafruit_BME280.h>
#include <RTClib.h>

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
constexpr uint8_t LED_G = 12;
constexpr uint8_t LED_B = 13;
constexpr uint8_t BUZZER = 14;
constexpr uint8_t RTC_CLK = 22;
constexpr uint8_t RTC_DAT = 24;
constexpr uint8_t RTC_RST = 26;

// RGB565 color palette
constexpr uint16_t COL_BG      = 0x0000; // Black
constexpr uint16_t COL_HEADER  = 0x1128; // Deep navy
constexpr uint16_t COL_PANEL   = 0x18E3; // Dark slate
constexpr uint16_t COL_SEL_BG  = 0x03EF; // Cyan accent
constexpr uint16_t COL_WHITE   = 0xFFFF;
constexpr uint16_t COL_MUTED   = 0xAD55;
constexpr uint16_t COL_CYAN    = 0x07FF;
constexpr uint16_t COL_GREEN   = 0x07E0;
constexpr uint16_t COL_YELLOW  = 0xFFE0;
constexpr uint16_t COL_ORANGE  = 0xFD20;
constexpr uint16_t COL_RED     = 0xF800;

#ifdef DISPLAY_REAL_ST7789
Adafruit_ST7789 tft(TFT_CS, TFT_DC, TFT_RST);

// Minimal 3-wire DS1302 RTC driver (CLK=22, DAT=24, RST=26)
class SimpleDS1302 {
  static uint8_t bcd2dec(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }
  static uint8_t dec2bcd(uint8_t v) { return ((v / 10) << 4) | (v % 10); }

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
    digitalWrite(RTC_RST, HIGH);
    delayMicroseconds(4);
    writeByte(cmd, true);
    uint8_t v = readByte();
    digitalWrite(RTC_RST, LOW);
    return v;
  }

  void writeReg(uint8_t cmd, uint8_t val) {
    digitalWrite(RTC_RST, HIGH);
    delayMicroseconds(4);
    writeByte(cmd);
    writeByte(val);
    digitalWrite(RTC_RST, LOW);
  }

public:
  bool begin() {
    pinMode(RTC_CLK, OUTPUT);
    pinMode(RTC_RST, OUTPUT);
    digitalWrite(RTC_CLK, LOW);
    digitalWrite(RTC_RST, LOW);

    // Check if DS1302 is connected and whether clock is halted or unset
    uint8_t secReg = readReg(0x81);
    uint8_t yrReg = readReg(0x8D);
    Serial.print(F("DS1302_RAW: sec=0x"));
    Serial.print(secReg, HEX);
    Serial.print(F(" yr=0x"));
    Serial.println(yrReg, HEX);
    if (secReg == 0xFF && yrReg == 0xFF) return false;

    if ((secReg & 0x80) || bcd2dec(yrReg) < 25) {
      DateTime compiled(F(__DATE__), F(__TIME__));
      writeReg(0x8E, 0x00); // Disable write-protect
      writeReg(0x80, dec2bcd(compiled.second()) & 0x7F);
      writeReg(0x82, dec2bcd(compiled.minute()));
      writeReg(0x84, dec2bcd(compiled.hour()) & 0x3F);
      writeReg(0x86, dec2bcd(compiled.day()));
      writeReg(0x88, dec2bcd(compiled.month()));
      writeReg(0x8C, dec2bcd(compiled.year() - 2000));
      writeReg(0x8E, 0x80); // Enable write-protect
    }
    return true;
  }

  DateTime now() {
    digitalWrite(RTC_RST, HIGH);
    delayMicroseconds(4);
    writeByte(0xBF, true); // Clock burst read
    uint8_t sec = bcd2dec(readByte() & 0x7F);
    uint8_t min = bcd2dec(readByte() & 0x7F);
    uint8_t hr  = bcd2dec(readByte() & 0x3F);
    uint8_t day = bcd2dec(readByte() & 0x3F);
    uint8_t mon = bcd2dec(readByte() & 0x1F);
    readByte(); // Day of week
    uint16_t yr = 2000 + bcd2dec(readByte());
    digitalWrite(RTC_RST, LOW);
    if (mon < 1 || mon > 12) mon = 1;
    if (day < 1 || day > 31) day = 1;
    return DateTime(yr, mon, day, hr, min, sec);
  }
} rtc;
#else
// Use synchronous GPIO SPI in Wokwi to prevent avr8js clock-event queue drops
// (which cause RGB565 byte shifts/rainbow stripes and missing glyph columns).
Adafruit_ILI9341 tft(TFT_CS, TFT_DC, TFT_MOSI, TFT_SCK, TFT_RST);
RTC_DS3231 rtc;
#endif

Adafruit_BME280 bme;

enum Screen : uint8_t {
  SCREEN_HOME,
  SCREEN_SYSTEM,
  SCREEN_WEATHER,
  SCREEN_LAUNCHER,
  SCREEN_MEDIA,
  SCREEN_LOGS,
  SCREEN_SETTINGS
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
  String condition = "Cloudy";
  String city = "Kyiv";
} weatherData;

struct RoomSensorData {
  float temperature = 23.0;
  float humidity = 48.0;
  float pressureHpa = 1013.0;
} roomData;

Screen currentScreen = SCREEN_HOME;
int8_t homeSelection = 0;
int8_t launcherSelection = 0;
int8_t settingsSelection = 0;
bool needsRedraw = true;
bool dynamicDataDirty = false;
bool sdReady = false;
bool rtcReady = false;
bool bmeReady = false;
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
unsigned long lastBmeRead = 0;
unsigned long lastLog = 0;
unsigned long lastPcPacket = 0;
unsigned long lastSdRetry = 0;
String serialLine;

const char * const homeItems[] = {
  "1. SYSTEM MONITOR",
  "2. WEATHER & ROOM",
  "3. APP LAUNCHER",
  "4. MULTIMEDIA",
  "5. SD CARD LOGS",
  "6. SETTINGS"
};

const char * const launcherItems[] = {
  "1. Web Browser",
  "2. Visual Studio Code",
  "3. Arduino IDE",
  "4. Discord",
  "5. Task Manager"
};

constexpr uint8_t HOME_COUNT = sizeof(homeItems) / sizeof(homeItems[0]);
constexpr uint8_t LAUNCHER_COUNT = sizeof(launcherItems) / sizeof(launcherItems[0]);

inline void selectTftBus() {
  digitalWrite(SD_CS, HIGH);
#ifndef DISPLAY_REAL_ST7789
  // Disable hardware SPI override on pins 51/52 while Wokwi synchronous SPI drives the TFT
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

void beep(uint16_t frequency = 2500, uint16_t duration = 90) {
  if (soundEnabled) tone(BUZZER, frequency, duration);
}

void setStatusColor(uint8_t red, uint8_t green, uint8_t blue) {
#ifdef DISPLAY_REAL_ST7789
  // LED RGB 140C05 module is common-anode (V = +5V), so invert PWM levels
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
  if (!rtcReady) {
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

void readBmeSensor() {
  if (!bmeReady) {
    bmeReady = bme.begin(0x76) || bme.begin(0x77);
    if (!bmeReady) return;
  }
  float t = bme.readTemperature();
  float h = bme.readHumidity();
  float p = bme.readPressure() / 100.0F;
  if (!isnan(t) && t > -40.0F && t < 85.0F) roomData.temperature = t;
  if (!isnan(h) && h >= 0.0F && h <= 100.0F) roomData.humidity = h;
  if (!isnan(p) && p > 300.0F && p < 1200.0F) roomData.pressureHpa = p;
}

void appendEvent(const String &eventType, const String &details) {
  if (!sdReady || !loggingEnabled) return;

  enableHardwareSpiForSd();
  File file = SD.open("EVENTS.CSV", FILE_WRITE);
  if (!file) {
    releaseSpiDevices();
    return;
  }
  file.print(timestamp());
  file.print(',');
  file.print(eventType);
  file.print(',');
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
      file.println(F("timestamp,cpu_load,cpu_temp,gpu_load,gpu_temp,ram_used,ram_total,disk_used,download_mbps,upload_mbps,room_temp,room_hum,room_hpa,pc_online"));
      file.close();
    }
  }

  if (!SD.exists("EVENTS.CSV")) {
    File file = SD.open("EVENTS.CSV", FILE_WRITE);
    if (file) {
      file.println(F("timestamp,event,details"));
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
  while (file.available()) Serial.write(file.read());
  file.close();
  Serial.print(F("LOG_END,"));
  Serial.println(filename);
  releaseSpiDevices();
}

void retrySdCard() {
  if (sdReady || millis() - lastSdRetry < 5000) return;
  lastSdRetry = millis();
  if (mountSdCard()) {
    appendEvent("SD", "CARD_CONNECTED");
    Serial.println(F("SD,READY"));
    dynamicDataDirty = true;
  }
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
    file.println(F("timestamp,cpu_load,cpu_temp,gpu_load,gpu_temp,ram_used,ram_total,disk_used,download_mbps,upload_mbps,room_temp,room_hum,room_hpa,pc_online"));
  }
  file.print(timestamp()); file.print(',');
  file.print(systemData.cpuLoad, 1); file.print(',');
  file.print(systemData.cpuTemp, 1); file.print(',');
  file.print(systemData.gpuLoad, 1); file.print(',');
  file.print(systemData.gpuTemp, 1); file.print(',');
  file.print(systemData.ramUsed, 1); file.print(',');
  file.print(systemData.ramTotal, 1); file.print(',');
  file.print(systemData.diskUsed, 1); file.print(',');
  file.print(systemData.downloadMbps, 1); file.print(',');
  file.print(systemData.uploadMbps, 1); file.print(',');
  file.print(roomData.temperature, 1); file.print(',');
  file.print(roomData.humidity, 0); file.print(',');
  file.print(roomData.pressureHpa, 0); file.print(',');
  file.println(pcOnline ? 1 : 0);
  file.close();
  releaseSpiDevices();
  logRecords++;
}

void sendCommand(const String &command) {
  Serial.print(F("CMD,"));
  Serial.println(command);
  appendEvent("COMMAND", command);
  beep();
}

//Pad text to fixed width for flicker-free overwrite with background color
String padRight(const String &s, uint8_t width) {
  if (s.length() >= width) return s.substring(0, width);
  String out = s;
  while (out.length() < width) out += ' ';
  return out;
}

void drawTextOpaque(int16_t x, int16_t y, const String &text, uint16_t fg,
                    uint16_t bg, uint8_t size = 2) {
  selectTftBus();
  tft.setCursor(x, y);
  tft.setTextColor(fg, bg);
  tft.setTextSize(size);
  tft.print(text);
}

void drawConnectionBadge() {
  selectTftBus();
  uint16_t dotColor = pcOnline ? COL_GREEN : (demoMode ? COL_YELLOW : COL_RED);
  tft.fillCircle(304, 14, 6, dotColor);
}

void drawHeader(const char *title) {
  selectTftBus();
  tft.fillScreen(COL_BG);
  tft.fillRect(0, 0, 320, 28, COL_HEADER);
  tft.drawFastHLine(0, 28, 320, COL_CYAN);
  drawTextOpaque(10, 6, title, COL_CYAN, COL_HEADER, 2);
  drawConnectionBadge();
}

void drawFooter() {
  selectTftBus();
  tft.drawFastHLine(0, 214, 320, COL_PANEL);
  String timeText = timestamp();
  String shortTime = timeText.length() >= 19 ? timeText.substring(11, 19) : timeText.substring(0, 8);
  drawTextOpaque(8, 220, padRight(shortTime, 9), COL_WHITE, COL_BG, 2);

  const char *modeStr = pcOnline ? "PC LINK" : (demoMode ? "DEMO   " : "OFFLINE");
  uint16_t modeCol = pcOnline ? COL_GREEN : (demoMode ? COL_YELLOW : COL_RED);
  drawTextOpaque(130, 220, modeStr, modeCol, COL_BG, 2);

  const char *sdStr = sdReady ? "SD:OK" : "NO SD";
  uint16_t sdCol = sdReady ? COL_CYAN : COL_ORANGE;
  drawTextOpaque(252, 220, sdStr, sdCol, COL_BG, 2);
}

void drawMenuRow(const char * const items[], uint8_t index, bool selected) {
  selectTftBus();
  int16_t y = 35 + index * 29;
  uint16_t bg = selected ? COL_SEL_BG : COL_PANEL;
  uint16_t fg = selected ? COL_BG : COL_WHITE;
  tft.fillRoundRect(10, y, 300, 25, 4, bg);
  drawTextOpaque(20, y + 5, items[index], fg, bg, 2);
}

void drawMenuList(const char * const items[], uint8_t count, uint8_t selected) {
  for (uint8_t i = 0; i < count; i++) {
    drawMenuRow(items, i, i == selected);
  }
}

void drawHome() {
  drawHeader("PC CONTROL PANEL");
  drawMenuList(homeItems, HOME_COUNT, homeSelection);
  drawFooter();
}

void drawBarMetric(uint8_t row, const char *label, int pct, const String &rightText, uint16_t barColor) {
  selectTftBus();
  int16_t y = 38 + row * 35;
  pct = constrain(pct, 0, 100);
  drawTextOpaque(8, y, label, COL_CYAN, COL_BG, 2);

  int16_t barX = 62;
  int16_t barW = 136;
  int16_t fillW = (pct * (barW - 4)) / 100;
  tft.drawRect(barX, y, barW, 16, COL_MUTED);
  if (fillW > 0) {
    tft.fillRect(barX + 2, y + 2, fillW, 12, barColor);
  }
  if (fillW < barW - 4) {
    tft.fillRect(barX + 2 + fillW, y + 2, (barW - 4) - fillW, 12, COL_BG);
  }
  drawTextOpaque(206, y, padRight(rightText, 9), COL_WHITE, COL_BG, 2);
}

void drawSystemValues() {
  int cpuPct = constrain(static_cast<int>(systemData.cpuLoad), 0, 100);
  int gpuPct = constrain(static_cast<int>(systemData.gpuLoad), 0, 100);
  int ramPct = systemData.ramTotal > 0 ? constrain(static_cast<int>(systemData.ramUsed * 100.0F / systemData.ramTotal), 0, 100) : 0;
  int dskPct = constrain(static_cast<int>(systemData.diskUsed), 0, 100);

  uint16_t cpuCol = systemData.cpuTemp >= 80 ? COL_RED : (cpuPct > 75 ? COL_ORANGE : COL_GREEN);
  uint16_t gpuCol = systemData.gpuTemp >= 83 ? COL_RED : (gpuPct > 75 ? COL_ORANGE : COL_CYAN);

  drawBarMetric(0, "CPU", cpuPct, String(cpuPct) + "% " + String(systemData.cpuTemp, 0) + "C", cpuCol);
  drawBarMetric(1, "GPU", gpuPct, String(gpuPct) + "% " + String(systemData.gpuTemp, 0) + "C", gpuCol);
  drawBarMetric(2, "RAM", ramPct, String(systemData.ramUsed, 1) + "/" + String(systemData.ramTotal, 0) + "G", COL_YELLOW);
  drawBarMetric(3, "DSK", dskPct, String(dskPct) + "% USED", COL_ORANGE);

  String netLine = "NET D:" + String(systemData.downloadMbps, 1) + " U:" + String(systemData.uploadMbps, 1) + "Mb";
  drawTextOpaque(8, 184, padRight(netLine, 25), COL_MUTED, COL_BG, 2);
}

void drawSystem() {
  drawHeader("SYSTEM MONITOR");
  drawSystemValues();
  drawFooter();
}

void drawWeatherValues() {
  selectTftBus();
  // Left panel: PC Weather
  drawTextOpaque(12, 42, padRight(weatherData.city, 11), COL_CYAN, COL_BG, 2);
  drawTextOpaque(12, 68, padRight(String(weatherData.temperature, 0) + "C", 5), COL_YELLOW, COL_BG, 3);
  drawTextOpaque(12, 104, padRight(weatherData.condition, 11), COL_WHITE, COL_BG, 2);
  drawTextOpaque(12, 132, padRight("Feel:" + String(weatherData.feelsLike, 0) + "C", 11), COL_MUTED, COL_BG, 2);
  drawTextOpaque(12, 160, padRight("H:" + String(weatherData.humidity) + "% W:" + String(weatherData.wind, 0), 11), COL_MUTED, COL_BG, 2);

  // Right panel: Local BME280 Room Sensor
  drawTextOpaque(170, 42, bmeReady ? "BME280 ROOM" : "BME280 SIM ", COL_GREEN, COL_BG, 2);
  drawTextOpaque(170, 68, padRight(String(roomData.temperature, 1) + "C", 6), COL_GREEN, COL_BG, 3);
  drawTextOpaque(170, 104, padRight("Hum: " + String(roomData.humidity, 0) + "%", 11), COL_WHITE, COL_BG, 2);
  drawTextOpaque(170, 132, padRight(String(roomData.pressureHpa, 0) + " hPa", 11), COL_CYAN, COL_BG, 2);
  int mmHg = static_cast<int>(roomData.pressureHpa * 0.75006F);
  drawTextOpaque(170, 160, padRight(String(mmHg) + " mmHg", 11), COL_MUTED, COL_BG, 2);
}

void drawWeather() {
  drawHeader("WEATHER & BME280");
  selectTftBus();
  tft.drawFastVLine(156, 36, 170, COL_PANEL);
  drawWeatherValues();
  drawFooter();
}

void drawLauncher() {
  drawHeader("APP LAUNCHER");
  drawMenuList(launcherItems, LAUNCHER_COUNT, launcherSelection);
  drawFooter();
}

void drawMedia() {
  drawHeader("MULTIMEDIA");
  selectTftBus();
  const char * const btnLabels[] = {"M1:PREV", "M2:PLAY", "M3:NEXT", "M4:MUTE"};
  for (uint8_t i = 0; i < 4; i++) {
    int16_t x = 12 + (i % 2) * 152;
    int16_t y = 44 + (i / 2) * 64;
    tft.fillRoundRect(x, y, 144, 52, 6, COL_PANEL);
    tft.drawRoundRect(x, y, 144, 52, 6, COL_CYAN);
    drawTextOpaque(x + 18, y + 18, btnLabels[i], COL_WHITE, COL_PANEL, 2);
  }
  drawTextOpaque(16, 182, "ENCODER: VOLUME UP/DOWN", COL_YELLOW, COL_BG, 2);
  drawFooter();
}

void drawLogsValues() {
  drawTextOpaque(18, 48,  padRight(String("SD STATUS: ") + (sdReady ? "READY" : "ERROR"), 22),
                 sdReady ? COL_GREEN : COL_RED, COL_BG, 2);
  drawTextOpaque(18, 82,  padRight(String("LOGGING:   ") + (loggingEnabled ? "ENABLED" : "PAUSED"), 22),
                 loggingEnabled ? COL_CYAN : COL_ORANGE, COL_BG, 2);
  drawTextOpaque(18, 116, padRight(String("INTERVAL:  ") + String(logIntervalSec) + " sec", 22),
                 COL_WHITE, COL_BG, 2);
  drawTextOpaque(18, 150, padRight(String("RECORDS:   ") + String(logRecords), 22),
                 COL_YELLOW, COL_BG, 2);
  drawTextOpaque(18, 184, "FILES: SYSTEM & EVENTS", COL_MUTED, COL_BG, 2);
}

void drawLogs() {
  drawHeader("MICROSD LOGS");
  drawLogsValues();
  drawFooter();
}

void drawSettingsRow(uint8_t index, bool selected) {
  selectTftBus();
  const char * const labels[] = {"Log Interval", "Demo Mode", "Buzzer Sound", "SD Logging"};
  String val;
  switch (index) {
    case 0: val = String(logIntervalSec) + "s"; break;
    case 1: val = demoMode ? "ON" : "OFF"; break;
    case 2: val = soundEnabled ? "ON" : "OFF"; break;
    default: val = loggingEnabled ? "ON" : "OFF"; break;
  }
  int16_t y = 40 + index * 40;
  uint16_t bg = selected ? COL_SEL_BG : COL_PANEL;
  uint16_t fg = selected ? COL_BG : COL_WHITE;
  uint16_t valCol = selected ? COL_BG : COL_YELLOW;
  tft.fillRoundRect(10, y, 300, 32, 5, bg);
  drawTextOpaque(20, y + 8, labels[index], fg, bg, 2);
  drawTextOpaque(245, y + 8, padRight(val, 4), valCol, bg, 2);
}

void drawSettings() {
  drawHeader("SETTINGS");
  for (uint8_t i = 0; i < 4; i++) {
    drawSettingsRow(i, i == settingsSelection);
  }
  drawFooter();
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
  }
  needsRedraw = false;
  dynamicDataDirty = false;
  lastFooterDraw = millis();
}

void refreshDynamicContent() {
  selectTftBus();
  switch (currentScreen) {
    case SCREEN_SYSTEM: drawSystemValues(); break;
    case SCREEN_WEATHER: drawWeatherValues(); break;
    case SCREEN_LOGS: drawLogsValues(); break;
    default: break;
  }
  drawConnectionBadge();
  drawFooter();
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
    pcOnline = true;
    lastPcPacket = millis();
    if (currentScreen == SCREEN_SYSTEM) dynamicDataDirty = true;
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
    if (currentScreen == SCREEN_WEATHER) dynamicDataDirty = true;
  } else if (line == "PING") {
    Serial.println(F("PONG"));
    pcOnline = true;
    lastPcPacket = millis();
  } else if (line == "SD,STATUS") {
    sendSdStatus();
  } else if (line == "LOGS,READ,SYSTEM.CSV") {
    streamLogFile("SYSTEM.CSV");
  } else if (line == "LOGS,READ,EVENTS.CSV") {
    streamLogFile("EVENTS.CSV");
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

#ifdef DISPLAY_REAL_ST7789
volatile int8_t encAccum = 0;
volatile unsigned long lastEncMs = 0;

void isrEncoder() {
  unsigned long now = millis();
  if (now - lastEncMs > 30) {
    encAccum++;
    lastEncMs = now;
  }
}

int8_t readEncoderDelta() {
  noInterrupts();
  int8_t steps = encAccum;
  encAccum = 0;
  interrupts();
  return steps > 0 ? 1 : 0;
}
#else
volatile int8_t encAccum = 0;
volatile uint8_t encPrevState = 0x03;

void isrEncoder() {
  static const int8_t quadTable[16] = {
    0, -1,  1,  0,
    1,  0,  0, -1,
   -1,  0,  0,  1,
    0,  1, -1,  0
  };
  uint8_t curr = (digitalRead(ENC_CLK) << 1) | digitalRead(ENC_DT);
  uint8_t idx = (encPrevState << 2) | curr;
  encAccum += quadTable[idx];
  encPrevState = curr;
}

int8_t readEncoderDelta() {
  noInterrupts();
  int8_t acc = encAccum;
  int8_t steps = acc / 2;
  if (steps != 0) {
    encAccum = acc - steps * 2;
  }
  interrupts();
  return steps;
}
#endif

bool pressed(uint8_t pin) {
  static uint8_t lastState[70];
  static unsigned long changedAt[70];
  uint8_t current = digitalRead(pin);
  if (current != lastState[pin] && millis() - changedAt[pin] > 25) {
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
  } else if (currentScreen == SCREEN_LAUNCHER) {
    sendCommand(String("LAUNCH=") + launcherSelection);
  } else if (currentScreen == SCREEN_SETTINGS) {
    switch (settingsSelection) {
      case 0:
        logIntervalSec = logIntervalSec == 1 ? 5 : (logIntervalSec == 5 ? 10 : (logIntervalSec == 10 ? 60 : 1));
        break;
      case 1: demoMode = !demoMode; break;
      case 2: soundEnabled = !soundEnabled; break;
      case 3: loggingEnabled = !loggingEnabled; break;
    }
    appendEvent("SETTING", String(settingsSelection));
    drawSettingsRow(settingsSelection, true);
  }
  beep();
}

#ifdef DISPLAY_REAL_ST7789
uint8_t potBucketWithHysteresis(int val, uint8_t current, uint8_t count) {
  int32_t span = 1024L / count;
  uint8_t target = static_cast<uint8_t>(constrain((static_cast<int32_t>(val) * count) / 1024L, 0, count - 1));
  if (target > current && val >= (static_cast<int32_t>(current + 1) * span + 14)) return target;
  if (target < current && val <= (static_cast<int32_t>(current) * span - 14)) return target;
  return current;
}

void handlePotentiometer() {
  static unsigned long lastSample = 0;
  static int filtered = -1;
  static int lastMediaVal = -1;
  if (millis() - lastSample < 25) return;
  lastSample = millis();

  int raw = analogRead(A0);
  if (filtered < 0) {
    filtered = raw;
    lastMediaVal = raw;
  } else {
    filtered = (filtered * 3 + raw) / 4;
  }

  if (currentScreen == SCREEN_HOME) {
    int8_t next = static_cast<int8_t>(potBucketWithHysteresis(filtered, homeSelection, HOME_COUNT));
    if (next != homeSelection) {
      int8_t prev = homeSelection;
      homeSelection = next;
      drawMenuRow(homeItems, prev, false);
      drawMenuRow(homeItems, homeSelection, true);
    }
  } else if (currentScreen == SCREEN_LAUNCHER) {
    int8_t next = static_cast<int8_t>(potBucketWithHysteresis(filtered, launcherSelection, LAUNCHER_COUNT));
    if (next != launcherSelection) {
      int8_t prev = launcherSelection;
      launcherSelection = next;
      drawMenuRow(launcherItems, prev, false);
      drawMenuRow(launcherItems, launcherSelection, true);
    }
  } else if (currentScreen == SCREEN_SETTINGS) {
    int8_t next = static_cast<int8_t>(potBucketWithHysteresis(filtered, settingsSelection, 4));
    if (next != settingsSelection) {
      int8_t prev = settingsSelection;
      settingsSelection = next;
      drawSettingsRow(prev, false);
      drawSettingsRow(settingsSelection, true);
    }
  } else if (currentScreen == SCREEN_MEDIA) {
    if (filtered - lastMediaVal >= 45) {
      sendCommand("VOLUME=UP");
      lastMediaVal = filtered;
    } else if (lastMediaVal - filtered >= 45) {
      sendCommand("VOLUME=DOWN");
      lastMediaVal = filtered;
    }
  }
}
#endif

void handleInput() {
#ifdef DISPLAY_REAL_ST7789
  handlePotentiometer();
#endif
  int8_t delta = readEncoderDelta();
  if (delta) {
    if (currentScreen == SCREEN_HOME) {
      int8_t prev = homeSelection;
      homeSelection = (homeSelection + delta + HOME_COUNT) % HOME_COUNT;
      if (prev != homeSelection) {
        drawMenuRow(homeItems, prev, false);
        drawMenuRow(homeItems, homeSelection, true);
      }
    } else if (currentScreen == SCREEN_LAUNCHER) {
      int8_t prev = launcherSelection;
      launcherSelection = (launcherSelection + delta + LAUNCHER_COUNT) % LAUNCHER_COUNT;
      if (prev != launcherSelection) {
        drawMenuRow(launcherItems, prev, false);
        drawMenuRow(launcherItems, launcherSelection, true);
      }
    } else if (currentScreen == SCREEN_SETTINGS) {
      int8_t prev = settingsSelection;
      settingsSelection = (settingsSelection + delta + 4) % 4;
      if (prev != settingsSelection) {
        drawSettingsRow(prev, false);
        drawSettingsRow(settingsSelection, true);
      }
    } else if (currentScreen == SCREEN_MEDIA) {
      sendCommand(delta > 0 ? "VOLUME=UP" : "VOLUME=DOWN");
    }
  }

#ifdef DISPLAY_REAL_ST7789
  if (pressed(ENC_SW) || pressed(BTN_BACK)) enterSelected();
  if (pressed(BTN_HOME)) {
    if (currentScreen != SCREEN_HOME) {
      currentScreen = SCREEN_HOME;
      beep();
      needsRedraw = true;
    }
  }
#else
  if (pressed(ENC_SW)) enterSelected();
  if (pressed(BTN_BACK) || pressed(BTN_HOME)) {
    if (currentScreen != SCREEN_HOME) {
      currentScreen = SCREEN_HOME;
      beep();
      needsRedraw = true;
    }
  }
#endif

  if (pressed(BTN_M1)) sendCommand(currentScreen == SCREEN_MEDIA ? "MEDIA=PREVIOUS" : "LAUNCH=0");
  if (pressed(BTN_M2)) sendCommand(currentScreen == SCREEN_MEDIA ? "MEDIA=PLAY_PAUSE" : "LAUNCH=1");
  if (pressed(BTN_M3)) sendCommand(currentScreen == SCREEN_MEDIA ? "MEDIA=NEXT" : "LAUNCH=2");
  if (pressed(BTN_M4)) sendCommand(currentScreen == SCREEN_MEDIA ? "MEDIA=MUTE" : "LAUNCH=3");
}

void updateDemoData() {
  if (millis() - lastBmeRead >= 1000) {
    lastBmeRead = millis();
    readBmeSensor();
    if (currentScreen == SCREEN_WEATHER) dynamicDataDirty = true;
  }

  if (!demoMode || pcOnline || millis() - lastDemoUpdate < 1000) return;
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
  if (currentScreen == SCREEN_SYSTEM) dynamicDataDirty = true;
}

void updateStatus() {
  if (pcOnline && millis() - lastPcPacket > 5000) {
    pcOnline = false;
    appendEvent("CONNECTION", "PC_DISCONNECTED");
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

  pinMode(SD_CS, OUTPUT);
  digitalWrite(SD_CS, HIGH);
  pinMode(TFT_CS, OUTPUT);
  digitalWrite(TFT_CS, HIGH);
  pinMode(TFT_DC, OUTPUT);
  pinMode(TFT_RST, OUTPUT);
  SPI.begin();

  const uint8_t inputPins[] = {ENC_CLK, ENC_DT, ENC_SW, BTN_BACK, BTN_HOME, BTN_M1, BTN_M2, BTN_M3, BTN_M4};
  for (uint8_t pin : inputPins) pinMode(pin, INPUT_PULLUP);
#ifdef DISPLAY_REAL_ST7789
  attachInterrupt(digitalPinToInterrupt(ENC_CLK), isrEncoder, FALLING);
  attachInterrupt(digitalPinToInterrupt(ENC_DT), isrEncoder, FALLING);
#else
  encPrevState = (digitalRead(ENC_CLK) << 1) | digitalRead(ENC_DT);
  attachInterrupt(digitalPinToInterrupt(ENC_CLK), isrEncoder, CHANGE);
  attachInterrupt(digitalPinToInterrupt(ENC_DT), isrEncoder, CHANGE);
#endif
  pinMode(LED_R, OUTPUT);
  pinMode(LED_G, OUTPUT);
  pinMode(LED_B, OUTPUT);
  pinMode(BUZZER, OUTPUT);
  beep(2500, 120);

  Wire.begin();

#ifdef DISPLAY_REAL_ST7789
  tft.init(240, 320);
  tft.setSPISpeed(4000000UL);
  tft.setRotation(1);
#else
  tft.begin(4000000UL);
  tft.setRotation(3);
#endif

  tft.fillScreen(COL_BG);
  drawTextOpaque(34, 85, "PC CONTROL PANEL", COL_CYAN, COL_BG, 2);
  drawTextOpaque(70, 125, "Starting...", COL_WHITE, COL_BG, 2);

  rtcReady = rtc.begin();
  Serial.print(F("RTC_READY="));
  Serial.println(rtcReady ? 1 : 0);
  bmeReady = bme.begin(0x76) || bme.begin(0x77);
  Serial.print(F("BME_READY="));
  Serial.println(bmeReady ? 1 : 0);
  Serial.print(F("I2C_FOUND="));
  for (uint8_t addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      Serial.print(F("0x"));
      Serial.print(addr, HEX);
      Serial.print(' ');
    }
  }
  Serial.println();
  if (bmeReady) readBmeSensor();

  if (mountSdCard()) {
    appendEvent("BOOT", "PANEL_STARTED");
  }
  Serial.println(F("READY,protocol=1,baud=115200"));
  sendSdStatus();
  delay(700);
  needsRedraw = true;
}

void loop() {
  readSerial();
  handleInput();
  updateDemoData();
  updateStatus();
  retrySdCard();

  if (loggingEnabled && millis() - lastLog >= static_cast<unsigned long>(logIntervalSec) * 1000UL) {
    lastLog = millis();
    appendSystemLog();
    if (currentScreen == SCREEN_LOGS) dynamicDataDirty = true;
  }

  if (needsRedraw) {
    drawCurrentScreen();
  } else if (dynamicDataDirty) {
    refreshDynamicContent();
  } else if (millis() - lastFooterDraw >= 1000) {
    drawConnectionBadge();
    drawFooter();
    lastFooterDraw = millis();
  }
}
