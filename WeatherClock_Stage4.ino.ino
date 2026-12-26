#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <ArduinoOTA.h>
#include <WiFiClient.h>
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <U8g2lib.h>
#include <time.h>
#include <math.h>

// ==================== DISPLAY ====================
U8G2_SSD1306_128X32_UNIVISION_F_HW_I2C u8g2(U8G2_R0, 16, 5, 4);

// ==================== BUTTON ====================
const int buttonPin = D3;
const int buzzerPin = 14; // D5
bool lastButtonRaw = HIGH;
bool stableButton  = HIGH;
unsigned long lastDebounceMs = 0;
const unsigned long DEBOUNCE_MS = 50;

// ==================== ENUMS (must be early) ====================
enum WeatherIcon {
  WI_SUN = 0, 
  WI_PARTLY, 
  WI_CLOUD, 
  WI_FOG, 
  WI_RAIN, 
  WI_SNOW, 
  WI_THUNDER
};

enum DisplayMode {
  MODE_HOME = 0,
  MODE_ALARM, 
  MODE_FORECAST, 
  MODE_AIR,
  MODE_DETAILS, 
  MODE_ASTRO, 
  MODE_WORLD_1, 
  MODE_WORLD_2, 
  MODE_WORLD_3,
  MODE_NETWORK, 
  MODE_COUNT
};

// ==================== MELODIES ====================
struct MelodyNote {
  uint16_t freq;   // Hz, 0 = пауза
  uint16_t dur;    // ms
};

// RTTTL: Nokia:d=4,o=5,b=225:8e6,8d6,f#,g#,8c#6,8b,d,e,8b,8a,c#,e,2a
static const MelodyNote MEL_NOKIA[] PROGMEM = {
  {1319, 133}, {1175, 133}, {740,  267}, {831,  267},
  {1109, 133}, {988,  133}, {587,  267}, {659,  267},
  {988,  133}, {880,  133}, {554,  267}, {659,  267},
  {880,  533}, 
  {0, 2000},     // 2 секунди тиші
};

// RTTTL: Fate:d=4,o=5,b=120:8g,8g,8g,4d#,8f,8f,8f,4d
static const MelodyNote MEL_FATE[] PROGMEM = {
  {784, 250}, {784, 250}, {784, 250}, {622, 500},
  {698, 250}, {698, 250}, {698, 250}, {587, 500},
};

// RTTTL: StarWars:d=4,o=5,b=90:32d,32d,32d,8g6,... (21 нота)
static const MelodyNote MEL_STARWARS[] PROGMEM = {
  {587,  83}, {587,  83}, {587,  83}, {1568, 333},
  {587,  83}, {587,  83}, {587,  83}, {1568, 333},
  {587,  83}, {587,  83}, {587,  83}, {1568, 333},
  {587,  667}, {784,  667}, {880,  667}, {988, 667},
  {880,  667}, {784,  667}, {587,  667}, {659, 667},
  {523,  667},
};

// RTTTL: Mario:d=4,o=5,b=125:16e,16e,16p,16e,16p,16c,16e,16p,16g,4p,16g,4p
static const MelodyNote MEL_MARIO[] PROGMEM = {
  {659, 120}, {659, 120}, {0, 120}, {659, 120}, {0, 120},
  {523, 120}, {659, 120}, {0, 120}, {784, 120}, {0, 480},
  {784, 120}, {0, 480},
};

// RTTTL: Twinkle:d=4,o=5,b=120:c,c,g,g,a,a,g,2p,f,f,e,e,d,d,c,2p
static const MelodyNote MEL_TWINKLE[] PROGMEM = {
  {523, 500}, {523, 500}, {784, 500}, {784, 500},
  {880, 500}, {880, 500}, {784, 500}, {0,  1000},
  {698, 500}, {698, 500}, {659, 500}, {659, 500},
  {587, 500}, {587, 500}, {523, 500}, {0,  1000},
};

struct MelodyDef {
  const MelodyNote* notes;
  uint8_t len;
};

static const MelodyDef MELODIES[] = {
  { nullptr,      0 },
  { MEL_NOKIA,    sizeof(MEL_NOKIA)    / sizeof(MEL_NOKIA[0]) },
  { MEL_FATE,     sizeof(MEL_FATE)     / sizeof(MEL_FATE[0]) },
  { MEL_STARWARS, sizeof(MEL_STARWARS) / sizeof(MEL_STARWARS[0]) },
  { MEL_MARIO,    sizeof(MEL_MARIO)    / sizeof(MEL_MARIO[0]) },
  { MEL_TWINKLE,  sizeof(MEL_TWINKLE)  / sizeof(MEL_TWINKLE[0]) },
};
#define MELODY_COUNT 6

// ==================== STRUCTS ====================
struct Config {
  char ssid[32];
  char password[64];
  char timezone[64];
  char ntpServer1[64];
  char ntpServer2[64];
  uint16_t syncIntervalSec;
  float latitude;
  float longitude;
  uint16_t weatherIntervalMin;
  bool nightModeEnabled;
  uint8_t nightStartHour;
  uint8_t nightEndHour;
  uint8_t dayContrast;
  uint8_t nightContrast;
  bool autoRotate;
  uint16_t autoRotateSec;
  bool alarmEnabled;
  uint8_t alarmHour;
  uint8_t alarmMinute;
  uint8_t alarmMelody; // 0 = beep, 1 = melody1 (поки що тільки beep)
  uint8_t alarmDays;   // бітова маска: bit0=Mon ... bit6=Sun
};

struct Weather {
  bool valid = false;
  time_t lastFetch = 0;
  float tempC = 0;
  float feelsLikeC = 0;
  int weatherCode = 0;
  int humidity = 0;
  float windKph = 0;
  float pressureHpa = 0;
  int dailyCode[3] = {0, 0, 0};
  float dailyMax[3] = {0, 0, 0};
  float dailyMin[3] = {0, 0, 0};
  char sunrise[6] = "--:--";
  char sunset[6]  = "--:--";
};

struct AirQuality {
  bool valid = false;
  time_t lastFetch = 0;
  int aqi = 0;
  float pm25 = 0;
  float pm10 = 0;
};

// ==================== GLOBALS ====================
Config cfg;
Weather weather;

AirQuality air;
static char airJsonBuf[512];
const char* AIR_CACHE = "/air.json";
const char* AIR_HOST  = "air-quality-api.open-meteo.com";

const char* CONFIG_PATH   = "/config.json";
const char* WEATHER_CACHE = "/weather.json";
const char* WEATHER_HOST  = "api.open-meteo.com";

static char weatherJsonBuf[3072];

unsigned long lastWeatherAttemptMs = 0;
const unsigned long WEATHER_RETRY_MS = 60000UL;

DisplayMode currentMode = MODE_HOME;
unsigned long lastNtpSyncMs = 0;

uint8_t currentContrast = 128;
unsigned long lastRotateMs = 0;
unsigned long lastRenderMs = 0;
const unsigned long RENDER_INTERVAL_MS      = 1000UL; // звичайний режим
const unsigned long RENDER_INTERVAL_FAST_MS = 200UL;  // під час дзвінка будильника

bool alarmRinging = false;
unsigned long alarmStartMs = 0;
int lastAlarmTriggeredMinute = -1;
unsigned long lastBeepToggleMs = 0;
bool beepState = false;
const unsigned long ALARM_MAX_MS = 120000UL; // авто-вимкнення через 2 хв

int8_t cityDst[4] = {0, 0, 0, 0};
unsigned long lastDstUpdateMs = 0;

bool displayOff = false;
unsigned long buttonDownMs = 0;
bool longPressHandled = false;
const unsigned long LONG_PRESS_MS = 3000UL;
bool clickPending = false;
unsigned long clickPendingMs = 0;
const unsigned long DOUBLE_CLICK_MS = 500UL;

char ipStr[16]   = "0.0.0.0";
char timeBuf[16] = "--:--:--";
char dateBuf[16] = "--.--.----";

// ==================== BATTERY ====================
// Штатний дільник на платі: 220k (A0->TOUT) + 100k (TOUT->GND) => 0.3125.
// Максимум на A0 без насичення АЦП = 1.0 / 0.3125 = 3.2 В.
// Варіанти:
//   1) Без змін у залізі: BAT_MULTIPLIER = 3.2f (міряє до 3.2 В; вище — насичення)
//   2) Доданий резистор 100k послідовно між BAT+ і A0 (верхнє плече 320k):
//      BAT_MULTIPLIER = 4.2f — тоді 4.2 В на батареї => 1.0 В на TOUT.
const float BAT_MULTIPLIER = 5.51f; // після додавання резистора 246k

uint16_t batRaw = 0;           // сире значення АЦП (0..1024)
float    batToutVoltage = 0;   // напруга на TOUT (0..1.0 В)
float    batA0Voltage = 0;     // напруга на піні A0 (після дільника)
float    batVoltage = 0.0f;    // розрахункова напруга АКБ
uint8_t  batPercent = 0;
bool     batPresent = false;
bool     batSaturated = false; // raw >= 1020 -> АЦП у межі
unsigned long lastBatReadMs = 0;
bool     lowBatAlerted = false;
unsigned long lastLowBatBeepMs = 0;
const unsigned long BAT_READ_MS      = 5000UL;   // 5 с для веб-моніторингу
const unsigned long LOW_BAT_BEEP_MS  = 600000UL; // попередження раз на 10 хв

// ============ WEB / OTA / AP ============
ESP8266WebServer server(80);
const char* AP_SSID = "WeatherClock-Setup";
const char* AP_PASS = "12345678";
bool apMode = false;

const char PAGE_HEAD[] PROGMEM =
  "<!DOCTYPE html><html><head><meta charset=utf-8><title>WeatherClock</title>"
  "<meta name=viewport content='width=device-width,initial-scale=1'>"
  "<style>body{font-family:sans-serif;margin:20px;max-width:500px}"
  "input,button{padding:8px;margin:4px 0;width:100%;box-sizing:border-box}"
  "button{background:#2196F3;color:#fff;border:none;cursor:pointer}"
  "a{color:#2196F3}label{display:block;margin-top:8px;font-size:14px}"
  "h2{margin-top:20px;border-bottom:1px solid #ccc;padding-bottom:4px}"
  "</style></head><body>";

// ============================================================
// CONFIG
// ============================================================
void loadDefaults() {
  cfg.ssid[0]     = '\0';
  cfg.password[0] = '\0';
  strlcpy(cfg.timezone,   "EET-2EEST,M3.5.0/3,M10.5.0/4",  sizeof(cfg.timezone));
  strlcpy(cfg.ntpServer1, "pool.ntp.org",                   sizeof(cfg.ntpServer1));
  strlcpy(cfg.ntpServer2, "time.nist.gov",                  sizeof(cfg.ntpServer2));
  cfg.syncIntervalSec    = 3600;
  cfg.latitude           = 50.4501f;
  cfg.longitude          = 30.5234f;
  cfg.weatherIntervalMin = 15;
  cfg.nightModeEnabled = true;
  cfg.nightStartHour   = 22;
  cfg.nightEndHour     = 7;
  cfg.dayContrast      = 255;
  cfg.nightContrast    = 40;
  cfg.autoRotate       = false;
  cfg.autoRotateSec    = 10; 
  cfg.alarmEnabled = false;
  cfg.alarmHour    = 7;
  cfg.alarmMinute  = 0;
  cfg.alarmMelody  = 0;   
  cfg.alarmDays = 0x7F; // усі дні
}

bool loadConfig() {
  File file = LittleFS.open(CONFIG_PATH, "r");
  if (!file) {
    Serial.println(F("[CFG] not found, using defaults"));
    loadDefaults();
    return false;
  }
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, file);
  file.close();
  if (err) {
    Serial.printf("[CFG] JSON: %s\n", err.c_str());
    loadDefaults();
    return false;
  }
  strlcpy(cfg.ssid,       doc["ssid"]       | "",                               sizeof(cfg.ssid));
  strlcpy(cfg.password,   doc["password"]   | "",                               sizeof(cfg.password));
  strlcpy(cfg.timezone,   doc["timezone"]   | "EET-2EEST,M3.5.0/3,M10.5.0/4",   sizeof(cfg.timezone));
  strlcpy(cfg.ntpServer1, doc["ntpServer1"] | "pool.ntp.org",                   sizeof(cfg.ntpServer1));
  strlcpy(cfg.ntpServer2, doc["ntpServer2"] | "time.nist.gov",                  sizeof(cfg.ntpServer2));
  cfg.syncIntervalSec    = doc["syncIntervalSec"]    | 3600;
  cfg.latitude           = doc["latitude"]           | 50.4501f;
  cfg.longitude          = doc["longitude"]          | 30.5234f;
  cfg.weatherIntervalMin = doc["weatherIntervalMin"] | 15;
  cfg.alarmEnabled = doc["alarmEnabled"] | false;
  cfg.alarmHour    = doc["alarmHour"]    | 7;
  cfg.alarmMinute  = doc["alarmMinute"]  | 0;
  cfg.alarmMelody  = doc["alarmMelody"]  | 0;
  cfg.alarmDays = doc["alarmDays"] | 0x7F;
  cfg.nightModeEnabled = doc["nightModeEnabled"] | true;
  cfg.nightStartHour   = doc["nightStartHour"]   | 22;
  cfg.nightEndHour     = doc["nightEndHour"]     | 7;
  cfg.dayContrast      = doc["dayContrast"]      | 255;
  cfg.nightContrast    = doc["nightContrast"]    | 40;
  cfg.autoRotate       = doc["autoRotate"]       | false;
  cfg.autoRotateSec    = doc["autoRotateSec"]    | 10;  
  Serial.println(F("[CFG] loaded"));
  return true;
}

bool saveConfig() {
  File file = LittleFS.open(CONFIG_PATH, "w");
  if (!file) return false;
  JsonDocument doc;
  doc["ssid"]               = cfg.ssid;
  doc["password"]           = cfg.password;
  doc["timezone"]           = cfg.timezone;
  doc["ntpServer1"]         = cfg.ntpServer1;
  doc["ntpServer2"]         = cfg.ntpServer2;
  doc["syncIntervalSec"]    = cfg.syncIntervalSec;
  doc["latitude"]           = cfg.latitude;
  doc["longitude"]          = cfg.longitude;
  doc["weatherIntervalMin"] = cfg.weatherIntervalMin;
  doc["alarmEnabled"]       = cfg.alarmEnabled;
  doc["alarmHour"]          = cfg.alarmHour;
  doc["alarmMinute"]        = cfg.alarmMinute;
  doc["alarmMelody"]        = cfg.alarmMelody;
  doc["alarmDays"] = cfg.alarmDays;
  doc["nightModeEnabled"] = cfg.nightModeEnabled;
  doc["nightStartHour"]   = cfg.nightStartHour;
  doc["nightEndHour"]     = cfg.nightEndHour;
  doc["dayContrast"]      = cfg.dayContrast;
  doc["nightContrast"]    = cfg.nightContrast;
  doc["autoRotate"]       = cfg.autoRotate;
  doc["autoRotateSec"]    = cfg.autoRotateSec;  
  size_t n = serializeJson(doc, file);
  file.close();
  Serial.printf("[CFG] saved %u bytes\n", (unsigned)n);
  return n > 0;
}

// ============================================================
// TIME
// ============================================================
bool timeIsValid() {
  return time(nullptr) > 1700000000;
}

void applyTimezone() {
  setenv("TZ", cfg.timezone, 1);
  tzset();
}

void startNtp() {
  configTime(0, 0, cfg.ntpServer1, cfg.ntpServer2, "time.google.com");
  applyTimezone();
  lastNtpSyncMs = millis();
}

void updateTimeBuffers() {
  time_t nowEpoch = time(nullptr);
  if (nowEpoch < 1700000000) return;
  struct tm tmLocal;
  localtime_r(&nowEpoch, &tmLocal);
  snprintf(timeBuf, sizeof(timeBuf), "%02d:%02d:%02d",
           tmLocal.tm_hour, tmLocal.tm_min, tmLocal.tm_sec);
  snprintf(dateBuf, sizeof(dateBuf), "%02d.%02d.%04d",
           tmLocal.tm_mday, tmLocal.tm_mon + 1, tmLocal.tm_year + 1900);
}

// ============================================================
// WEATHER CACHE
// ============================================================
bool loadWeatherCache() {
  File f = LittleFS.open(WEATHER_CACHE, "r");
  if (!f) return false;
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  if (err) return false;

  weather.tempC       = doc["t"]  | 0.0f;
  weather.feelsLikeC  = doc["f"]  | 0.0f;
  weather.weatherCode = doc["c"]  | 0;
  weather.humidity    = doc["h"]  | 0;
  weather.windKph     = doc["w"]  | 0.0f;
  weather.pressureHpa = doc["p"]  | 0.0f;
  weather.lastFetch   = doc["ts"] | (time_t)0;

  JsonArray dc  = doc["dc"];
  JsonArray dmx = doc["dmx"];
  JsonArray dmn = doc["dmn"];
  for (int i = 0; i < 3; i++) {
    weather.dailyCode[i] = (i < (int)dc.size())  ? dc[i].as<int>()    : 0;
    weather.dailyMax[i]  = (i < (int)dmx.size()) ? dmx[i].as<float>() : 0.0f;
    weather.dailyMin[i]  = (i < (int)dmn.size()) ? dmn[i].as<float>() : 0.0f;
  }

  strlcpy(weather.sunrise, doc["sr"] | "--:--", sizeof(weather.sunrise));
  strlcpy(weather.sunset,  doc["ss"] | "--:--", sizeof(weather.sunset));

  weather.valid = true;
  Serial.printf("[WX] cache loaded ts=%ld\n", (long)weather.lastFetch);
  return true;
}

void saveWeatherCache() {
  File f = LittleFS.open(WEATHER_CACHE, "w");
  if (!f) return;
  JsonDocument doc;
  doc["t"]  = weather.tempC;
  doc["f"]  = weather.feelsLikeC;
  doc["c"]  = weather.weatherCode;
  doc["h"]  = weather.humidity;
  doc["w"]  = weather.windKph;
  doc["p"]  = weather.pressureHpa;
  doc["ts"] = (long)weather.lastFetch;
  doc["sr"] = weather.sunrise;
  doc["ss"] = weather.sunset;

  JsonArray dc  = doc["dc"].to<JsonArray>();
  JsonArray dmx = doc["dmx"].to<JsonArray>();
  JsonArray dmn = doc["dmn"].to<JsonArray>();
  for (int i = 0; i < 3; i++) {
    dc.add(weather.dailyCode[i]);
    dmx.add(weather.dailyMax[i]);
    dmn.add(weather.dailyMin[i]);
  }
  serializeJson(doc, f);
  f.close();
}

// ============================================================
// WEATHER FETCH
// ============================================================
bool fetchWeather() {
  if (WiFi.status() != WL_CONNECTED) return false;

  WiFiClient client;
  client.setTimeout(8000);
  if (!client.connect(WEATHER_HOST, 80)) {
    Serial.println(F("[WX] connect failed"));
    return false;
  }

  char url[300];
  snprintf(url, sizeof(url),
    "/v1/forecast?latitude=%.4f&longitude=%.4f"
    "&current=temperature_2m,apparent_temperature,weather_code,"
    "relative_humidity_2m,pressure_msl,wind_speed_10m"
    "&daily=weather_code,temperature_2m_max,temperature_2m_min,sunrise,sunset"
    "&timezone=auto&forecast_days=3",
    cfg.latitude, cfg.longitude);

  client.print(F("GET "));
  client.print(url);
  client.println(F(" HTTP/1.0"));
  client.print(F("Host: "));
  client.println(WEATHER_HOST);
  client.println(F("Connection: close"));
  client.println();

  unsigned long waitStart = millis();
  while (!client.available() && millis() - waitStart < 8000) delay(10);
  if (!client.available()) { client.stop(); Serial.println(F("[WX] no resp")); return false; }

  // Skip headers: status + Content-Length
  char line[96];
  char statusLine[48] = "";
  long contentLength = -1;
  int  lineLen = 0;
  bool headersDone = false;
  bool httpOk = false;
  bool firstLine = true;
  unsigned long hdrStart = millis();

  while (millis() - hdrStart < 8000) {
    if (!client.available()) {
      if (!client.connected()) break;
      delay(5); continue;
    }
    char c = client.read();
    if (c == '\n') {
      line[lineLen] = '\0';
      if (lineLen > 0 && line[lineLen - 1] == '\r') line[--lineLen] = '\0';
      if (firstLine) {
        strlcpy(statusLine, line, sizeof(statusLine));
        httpOk = (strstr(line, " 200") != nullptr);
        firstLine = false;
      } else if (strncasecmp(line, "Content-Length:", 15) == 0) {
        contentLength = atol(line + 15);
      }
      if (lineLen == 0) { headersDone = true; break; }
      lineLen = 0;
    } else if (lineLen < (int)sizeof(line) - 1) {
      line[lineLen++] = c;
    }
  }
  if (!headersDone) { client.stop(); Serial.println(F("[WX] hdr fail")); return false; }
  if (!httpOk) {
    client.stop();
    Serial.printf("[WX] HTTP status not 200: %s\n", statusLine);
    return false;
  }

  // Read body: до Content-Length, якщо відомий, інакше до закриття
  size_t idx = 0;
  unsigned long bodyStart = millis();
  while (idx < sizeof(weatherJsonBuf) - 1 && millis() - bodyStart < 10000) {
    if (contentLength > 0 && (long)idx >= contentLength) break;
    if (client.available()) {
      int c = client.read();
      if (c < 0) break;
      weatherJsonBuf[idx++] = (char)c;
      bodyStart = millis();
    } else if (!client.connected()) {
      break;
    } else {
      delay(5);
    }
  }
  weatherJsonBuf[idx] = '\0';
  client.stop();
  Serial.printf("[WX] body %u bytes (cl=%ld)\n", (unsigned)idx, contentLength);

  if (contentLength > 0 && (long)idx < contentLength) {
    Serial.println(F("[WX] truncated body"));
    return false;
  }
  if (idx < 20) return false;

  // Parse with filter
  JsonDocument filter;
  filter["current"]["temperature_2m"]        = true;
  filter["current"]["apparent_temperature"]  = true;
  filter["current"]["weather_code"]          = true;
  filter["current"]["relative_humidity_2m"]  = true;
  filter["current"]["pressure_msl"]          = true;
  filter["current"]["wind_speed_10m"]        = true;
  filter["daily"] = true;

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, weatherJsonBuf,
                                             DeserializationOption::Filter(filter));
  if (err) {
    Serial.printf("[WX] JSON: %s\n", err.c_str());
    return false;
  }

  weather.tempC       = doc["current"]["temperature_2m"]       | 0.0f;
  weather.feelsLikeC  = doc["current"]["apparent_temperature"] | 0.0f;
  weather.weatherCode = doc["current"]["weather_code"]         | 0;
  weather.humidity    = doc["current"]["relative_humidity_2m"] | 0;
  weather.windKph     = doc["current"]["wind_speed_10m"]       | 0.0f;
  weather.pressureHpa = doc["current"]["pressure_msl"]         | 0.0f;

  JsonArray dc  = doc["daily"]["weather_code"];
  JsonArray dmx = doc["daily"]["temperature_2m_max"];
  JsonArray dmn = doc["daily"]["temperature_2m_min"];
  for (int i = 0; i < 3; i++) {
    weather.dailyCode[i] = (i < (int)dc.size())  ? dc[i].as<int>()    : 0;
    weather.dailyMax[i]  = (i < (int)dmx.size()) ? dmx[i].as<float>() : 0.0f;
    weather.dailyMin[i]  = (i < (int)dmn.size()) ? dmn[i].as<float>() : 0.0f;
  }

  JsonArray srArr = doc["daily"]["sunrise"];
  JsonArray ssArr = doc["daily"]["sunset"];
  if (srArr.size() > 0) {
    const char* sr = srArr[0] | "";
    if (sr && strlen(sr) >= 16) strlcpy(weather.sunrise, sr + 11, sizeof(weather.sunrise));
  }
  if (ssArr.size() > 0) {
    const char* ss = ssArr[0] | "";
    if (ss && strlen(ss) >= 16) strlcpy(weather.sunset, ss + 11, sizeof(weather.sunset));
  }

  weather.lastFetch = time(nullptr);
  weather.valid     = true;
  return true;
}

bool weatherIsStale() {
  if (!weather.valid) return true;
  time_t nowEpoch = time(nullptr);
  if (nowEpoch < 1700000000) return true;
  return (nowEpoch - weather.lastFetch) > 3600;
}

bool shouldFetchWeather() {
  if (WiFi.status() != WL_CONNECTED) return false;
  if (!timeIsValid()) return false;

  // Завжди поважаємо retry-інтервал — навіть після невдачі
  if (lastWeatherAttemptMs != 0 &&
      (millis() - lastWeatherAttemptMs) < WEATHER_RETRY_MS) {
    return false;
  }

  time_t nowEpoch = time(nullptr);
  if (!weather.valid || weather.lastFetch == 0) return true;
  if ((nowEpoch - weather.lastFetch) < (long)cfg.weatherIntervalMin * 60L) return false;
  return true;
}

// ============================================================
// ICONS
// ============================================================
WeatherIcon codeToIcon(int code) {
  if (code <= 1) return WI_SUN;
  if (code == 2) return WI_PARTLY;
  if (code == 3) return WI_CLOUD;
  if (code == 45 || code == 48) return WI_FOG;
  if (code >= 51 && code <= 67) return WI_RAIN;
  if (code >= 71 && code <= 77) return WI_SNOW;
  if (code >= 80 && code <= 82) return WI_RAIN;
  if (code >= 85 && code <= 86) return WI_SNOW;
  if (code >= 95) return WI_THUNDER;
  return WI_CLOUD;
}

const char* weatherDescShort(int code) {
  if (code <= 1) return "Clear";
  if (code == 2) return "Partly";
  if (code == 3) return "Cloudy";
  if (code == 45 || code == 48) return "Fog";
  if (code >= 51 && code <= 57) return "Drizz";
  if (code >= 61 && code <= 67) return "Rain";
  if (code >= 71 && code <= 77) return "Snow";
  if (code >= 80 && code <= 82) return "Shower";
  if (code >= 85 && code <= 86) return "Snow";
  if (code >= 95) return "Storm";
  return "---";
}

void drawWeatherIcon(int cx, int cy, WeatherIcon icon) {
  switch (icon) {
    case WI_SUN:
      u8g2.drawDisc(cx, cy, 4);
      u8g2.drawLine(cx, cy - 6, cx, cy - 9);
      u8g2.drawLine(cx, cy + 6, cx, cy + 9);
      u8g2.drawLine(cx - 6, cy, cx - 9, cy);
      u8g2.drawLine(cx + 6, cy, cx + 9, cy);
      break;
    case WI_PARTLY:
      u8g2.drawDisc(cx + 4, cy - 3, 3);
      u8g2.drawDisc(cx - 3, cy + 2, 4);
      u8g2.drawDisc(cx + 2, cy + 1, 5);
      u8g2.drawBox(cx - 7, cy + 2, 14, 4);
      break;
    case WI_CLOUD:
      u8g2.drawDisc(cx - 4, cy - 1, 4);
      u8g2.drawDisc(cx,     cy - 3, 5);
      u8g2.drawDisc(cx + 4, cy - 1, 4);
      u8g2.drawBox(cx - 8, cy - 1, 16, 5);
      break;
    case WI_FOG:
      u8g2.drawDisc(cx - 3, cy - 3, 4);
      u8g2.drawDisc(cx + 2, cy - 3, 4);
      u8g2.drawBox(cx - 7, cy - 3, 14, 4);
      u8g2.drawHLine(cx - 6, cy + 3, 12);
      u8g2.drawHLine(cx - 4, cy + 5, 8);
      u8g2.drawHLine(cx - 6, cy + 7, 10);
      break;
    case WI_RAIN:
      u8g2.drawDisc(cx - 3, cy - 4, 4);
      u8g2.drawDisc(cx + 2, cy - 4, 4);
      u8g2.drawBox(cx - 7, cy - 4, 14, 4);
      u8g2.drawLine(cx - 4, cy + 2, cx - 4, cy + 5);
      u8g2.drawLine(cx - 1, cy + 3, cx - 1, cy + 6);
      u8g2.drawLine(cx + 2, cy + 2, cx + 2, cy + 5);
      u8g2.drawLine(cx + 5, cy + 3, cx + 5, cy + 6);
      break;
    case WI_SNOW:
      u8g2.drawDisc(cx - 3, cy - 4, 4);
      u8g2.drawDisc(cx + 2, cy - 4, 4);
      u8g2.drawBox(cx - 7, cy - 4, 14, 4);
      u8g2.drawPixel(cx - 4, cy + 2);
      u8g2.drawPixel(cx - 4, cy + 5);
      u8g2.drawPixel(cx - 1, cy + 3);
      u8g2.drawPixel(cx - 1, cy + 6);
      u8g2.drawPixel(cx + 2, cy + 2);
      u8g2.drawPixel(cx + 2, cy + 5);
      break;
    case WI_THUNDER:
      u8g2.drawDisc(cx - 3, cy - 4, 4);
      u8g2.drawDisc(cx + 2, cy - 4, 4);
      u8g2.drawBox(cx - 7, cy - 4, 14, 4);
      u8g2.drawLine(cx + 1, cy + 1, cx - 2, cy + 4);
      u8g2.drawLine(cx - 2, cy + 4, cx + 2, cy + 4);
      u8g2.drawLine(cx + 2, cy + 4, cx - 1, cy + 8);
      break;
  }
}

void drawWeatherIconSmall(int cx, int cy, WeatherIcon icon) {
  switch (icon) {
    case WI_SUN:
      u8g2.drawDisc(cx, cy, 2); break;
    case WI_PARTLY:
      u8g2.drawDisc(cx - 1, cy, 2);
      u8g2.drawDisc(cx + 2, cy - 1, 1); break;
    case WI_CLOUD:
      u8g2.drawDisc(cx - 1, cy, 2);
      u8g2.drawDisc(cx + 1, cy - 1, 2); break;
    case WI_FOG:
      u8g2.drawDisc(cx, cy - 1, 2);
      u8g2.drawHLine(cx - 2, cy + 2, 5); break;
    case WI_RAIN:
      u8g2.drawDisc(cx, cy - 1, 2);
      u8g2.drawPixel(cx - 1, cy + 2);
      u8g2.drawPixel(cx + 1, cy + 2); break;
    case WI_SNOW:
      u8g2.drawDisc(cx, cy - 1, 2);
      u8g2.drawPixel(cx - 1, cy + 2);
      u8g2.drawPixel(cx + 1, cy + 2); break;
    case WI_THUNDER:
      u8g2.drawDisc(cx, cy - 1, 2);
      u8g2.drawLine(cx, cy + 1, cx - 1, cy + 3); break;
  }
}

// ============================================================
// DISPLAY HELPERS
// ============================================================
void drawCentered(const char* s, int y) {
  int w = u8g2.getStrWidth(s);
  int x = (u8g2.getDisplayWidth() - w) / 2;
  if (x < 0) x = 0;
  u8g2.drawStr(x, y, s);
}

void showMessage(const char* l1, const char* l2 = nullptr) {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_ncenB08_tr);
  if (l1) u8g2.drawStr(0, 12, l1);
  if (l2) u8g2.drawStr(0, 24, l2);
  u8g2.sendBuffer();
}

void updateIpString() {
  IPAddress ip = WiFi.localIP();
  snprintf(ipStr, sizeof(ipStr), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
}

// ============================================================
// ASTRONOMY
// ============================================================
// Фаза місяця: 0.0 = новий, 0.25 = 1-ша чверть, 0.5 = повня, 0.75 = остання чверть
float moonPhaseFraction(time_t t) {
  const float SYNODIC = 29.530588853f;
  const float REF_NEW_MOON = 1704974220.0f; // 2024-01-11 11:57 UTC
  float days = ((float)t - REF_NEW_MOON) / 86400.0f;
  float phase = fmodf(days / SYNODIC, 1.0f);
  if (phase < 0) phase += 1.0f;
  return phase;
}

const char* moonPhaseName(float p) {
  if (p < 0.03f || p > 0.97f) return "New";
  if (p < 0.22f) return "Waxing";
  if (p < 0.28f) return "1stQ";
  if (p < 0.47f) return "Waxing";
  if (p < 0.53f) return "Full";
  if (p < 0.72f) return "Waning";
  if (p < 0.78f) return "LastQ";
  return "Waning";
}

// "HH:MM" → хвилини з півночі, або -1 якщо некоректно
int parseHHMM(const char* s) {
  if (!s || s[0] < '0' || s[0] > '9') return -1;
  int h = (s[0] - '0') * 10 + (s[1] - '0');
  int m = (s[3] - '0') * 10 + (s[4] - '0');
  return h * 60 + m;
}

// ============================================================
// WORLD CLOCK
// ============================================================
struct CityDef {
  const char* name;
  const char* tz;      // POSIX TZ string (для DST)
  int8_t baseOffset;   // стандартний зсув від UTC (годин)
};

static const CityDef CITIES[4] = {
  {"Kyiv",     "EET-2EEST,M3.5.0/3,M10.5.0/4",  2},
  {"London",   "GMT0BST,M3.5.0/1,M10.5.0/2",    0},
  {"New York", "EST5EDT,M3.2.0/2,M11.1.0/2",   -5},
  {"Tokyo",    "JST-9",                          9},
};

// ============================================================
// RENDER: ASTRONOMY
// ============================================================
void renderAstro() {
  if (!weather.valid) { drawCentered("No data", 20); return; }

  u8g2.setFont(u8g2_font_ncenB08_tr);
  char line[24];

  snprintf(line, sizeof(line), "SR %s SS %s", weather.sunrise, weather.sunset);
  u8g2.drawStr(0, 9, line);

  int sr = parseHHMM(weather.sunrise);
  int ss = parseHHMM(weather.sunset);
  if (sr >= 0 && ss >= 0 && ss > sr) {
    int dayMin = ss - sr;
    snprintf(line, sizeof(line), "Day %dh%02dm", dayMin / 60, dayMin % 60);
  } else {
    snprintf(line, sizeof(line), "Day --");
  }
  u8g2.drawStr(0, 19, line);

  if (timeIsValid()) {
    float mp = moonPhaseFraction(time(nullptr));
    int pct = (int)(mp * 100.0f + 0.5f);
    snprintf(line, sizeof(line), "Moon %s %d%%", moonPhaseName(mp), pct);
  } else {
    snprintf(line, sizeof(line), "Moon --");
  }
  u8g2.drawStr(0, 29, line);
}

// ============================================================
// DST CACHE (London / NY / Tokyo)
// ============================================================
void updateDstCache() {
  time_t nowEpoch = time(nullptr);
  if (nowEpoch < 1700000000) return;

  // Оновлюємо раз на 10 хвилин
  if (lastDstUpdateMs != 0 && millis() - lastDstUpdateMs < 600000UL) return;
  lastDstUpdateMs = millis();

  // Зберігаємо поточний TZ (Київ)
  char savedTZ[64];
  const char* curTZ = getenv("TZ");
  if (curTZ && curTZ[0]) strlcpy(savedTZ, curTZ, sizeof(savedTZ));
  else strlcpy(savedTZ, cfg.timezone, sizeof(savedTZ));

  // Визначаємо DST для London (1), NY (2), Tokyo (3)
  for (int i = 1; i < 4; i++) {
    setenv("TZ", CITIES[i].tz, 1);
    tzset();
    struct tm local;
    localtime_r(&nowEpoch, &local);
    cityDst[i] = (local.tm_isdst > 0) ? 1 : 0;
  }

  // Повертаємо TZ Києва
  setenv("TZ", savedTZ, 1);
  tzset();

  Serial.printf("[DST] London=%d NY=%d Tokyo=%d\n",
                cityDst[1], cityDst[2], cityDst[3]);
}

// ============================================================
// RENDER: WORLD CLOCK
// ============================================================
void renderWorld(int partnerIdx) {
  time_t nowEpoch = time(nullptr);
  if (nowEpoch < 1700000000) { drawCentered("No time", 20); return; }

  struct tm utc, local;
  gmtime_r(&nowEpoch, &utc);
  localtime_r(&nowEpoch, &local);

  int idxs[2] = {0, partnerIdx}; // Kyiv завжди зверху

  for (int row = 0; row < 2; row++) {
    int idx = idxs[row];
    int h, m;

    if (idx == 0) {
      // Kyiv — через localtime_r (враховує TZ + DST з cfg.timezone)
      h = local.tm_hour;
      m = local.tm_min;
    } else {
      // Інші міста — фіксований зсув від UTC
      int off = CITIES[idx].baseOffset + cityDst[idx];
      h = (utc.tm_hour + off + 24) % 24;
      m = utc.tm_min;
    }

    int yTime = 13 + row * 15; // базова лінія великих цифр
    int yName = 12 + row * 15; // базова лінія назви (трохи вище, для оптичного вирівнювання)

    // Назва міста ліворуч
    u8g2.setFont(u8g2_font_ncenB08_tr);
    u8g2.drawStr(2, yName, CITIES[idx].name);

    // Час праворуч (вирівняно по правому краю)
    char tbuf[8];
    snprintf(tbuf, sizeof(tbuf), "%02d:%02d", h, m);
    u8g2.setFont(u8g2_font_helvB14_tr);
    int tw = u8g2.getStrWidth(tbuf);
    u8g2.drawStr(126 - tw, yTime, tbuf);
  }
}

// ============================================================
// AIR QUALITY
// ============================================================
bool fetchAirQuality() {
  if (WiFi.status() != WL_CONNECTED) return false;

  WiFiClient client;
  client.setTimeout(8000);
  if (!client.connect(AIR_HOST, 80)) {
    Serial.println(F("[AIR] connect failed"));
    return false;
  }

  char url[220];
  snprintf(url, sizeof(url),
    "/v1/air-quality?latitude=%.4f&longitude=%.4f"
    "&current=european_aqi,pm2_5,pm10&timezone=auto",
    cfg.latitude, cfg.longitude);

  client.print(F("GET "));
  client.print(url);
  client.println(F(" HTTP/1.0"));
  client.print(F("Host: "));
  client.println(AIR_HOST);
  client.println(F("Connection: close"));
  client.println();

  unsigned long waitStart = millis();
  while (!client.available() && millis() - waitStart < 8000) delay(10);
  if (!client.available()) { client.stop(); Serial.println(F("[AIR] no resp")); return false; }

  // Пропуск заголовків + перевірка HTTP-статусу
  char line[96];
  char statusLine[48] = "";
  int lineLen = 0;
  bool headersDone = false;
  bool httpOk = false;
  bool firstLine = true;
  unsigned long hdrStart = millis();

  while (millis() - hdrStart < 8000) {
    if (!client.available()) {
      if (!client.connected()) break;
      delay(5); continue;
    }
    char c = client.read();
    if (c == '\n') {
      line[lineLen] = '\0';
      if (lineLen > 0 && line[lineLen - 1] == '\r') line[--lineLen] = '\0';
      if (firstLine) {
        strlcpy(statusLine, line, sizeof(statusLine));
        httpOk = (strstr(line, " 200") != nullptr);
        firstLine = false;
      }
      if (lineLen == 0) { headersDone = true; break; }
      lineLen = 0;
    } else if (lineLen < (int)sizeof(line) - 1) {
      line[lineLen++] = c;
    }
  }
  if (!headersDone) {
    client.stop();
    Serial.println(F("[AIR] hdr fail"));
    return false;
  }
  if (!httpOk) {
    client.stop();
    Serial.printf("[AIR] HTTP status not 200: %s\n", statusLine);
    return false;
  }

  size_t idx = 0;
  unsigned long bodyStart = millis();
  while (idx < sizeof(airJsonBuf) - 1 && millis() - bodyStart < 8000) {
    if (client.available()) {
      airJsonBuf[idx++] = client.read();
      bodyStart = millis();
    } else if (!client.connected()) {
      break;
    } else {
      delay(5);
    }
  }
  airJsonBuf[idx] = '\0';
  client.stop();
  Serial.printf("[AIR] body %u bytes\n", (unsigned)idx);
  if (idx < 20) return false;

  JsonDocument filter;
  filter["current"]["european_aqi"] = true;
  filter["current"]["pm2_5"]        = true;
  filter["current"]["pm10"]         = true;

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, airJsonBuf,
                                             DeserializationOption::Filter(filter));
  if (err) {
    Serial.printf("[AIR] JSON: %s\n", err.c_str());
    return false;
  }

  air.aqi       = doc["current"]["european_aqi"] | 0;
  air.pm25      = doc["current"]["pm2_5"]        | 0.0f;
  air.pm10      = doc["current"]["pm10"]         | 0.0f;
  air.lastFetch = time(nullptr);
  air.valid     = true;
  return true;
}

void saveAirCache() {
  File f = LittleFS.open(AIR_CACHE, "w");
  if (!f) return;
  JsonDocument doc;
  doc["aqi"]  = air.aqi;
  doc["pm25"] = air.pm25;
  doc["pm10"] = air.pm10;
  doc["ts"]   = (long)air.lastFetch;
  serializeJson(doc, f);
  f.close();
}

bool loadAirCache() {
  File f = LittleFS.open(AIR_CACHE, "r");
  if (!f) return false;
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  if (err) return false;

  air.aqi       = doc["aqi"]  | 0;
  air.pm25      = doc["pm25"] | 0.0f;
  air.pm10      = doc["pm10"] | 0.0f;
  air.lastFetch = doc["ts"]   | (time_t)0;
  air.valid     = true;
  Serial.printf("[AIR] cache loaded aqi=%d\n", air.aqi);
  return true;
}

const char* aqiLevel(int aqi) {
  if (aqi <= 20)  return "Good";
  if (aqi <= 40)  return "Fair";
  if (aqi <= 60)  return "Moderate";
  if (aqi <= 80)  return "Poor";
  if (aqi <= 100) return "VeryPoor";
  return "Extreme";
}

void renderAir() {
  if (!air.valid) { drawCentered("No air data", 20); return; }

  u8g2.setFont(u8g2_font_ncenB08_tr);
  char line[24];
  snprintf(line, sizeof(line), "AQI %d %s", air.aqi, aqiLevel(air.aqi));
  u8g2.drawStr(0, 10, line);

  // Шкала: ширина пропорційна AQI (0..100)
  const int barX = 4, barY = 12, barW = 120, barH = 6;
  u8g2.drawFrame(barX, barY, barW, barH);
  int pct = air.aqi;
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  int fillW = (barW - 2) * pct / 100;
  if (fillW > 0) {
    u8g2.drawBox(barX + 1, barY + 1, fillW, barH - 2);
  }

  // PM2.5 / PM10 — дрібний шрифт
  u8g2.setFont(u8g2_font_5x7_tf);
  snprintf(line, sizeof(line), "PM2.5 %.0f  PM10 %.0f", air.pm25, air.pm10);
  u8g2.drawStr(0, 28, line);
}

// ============================================================
// FETCH ALL DATA (weather + air) — спільна для setup() і loop()
// ============================================================
bool fetchAllData() {
  bool ok = false;

  Serial.println(F("[DATA] fetching weather..."));
  if (fetchWeather()) {
    saveWeatherCache();
    Serial.printf("[WX] OK: %.1fC code=%d\n", weather.tempC, weather.weatherCode);
    ok = true;
  } else {
    Serial.println(F("[WX] failed"));
  }

  Serial.println(F("[DATA] fetching air..."));
  if (fetchAirQuality()) {
    saveAirCache();
    Serial.printf("[AIR] OK: aqi=%d pm25=%.0f pm10=%.0f\n",
                  air.aqi, air.pm25, air.pm10);
    ok = true;
  } else {
    Serial.println(F("[AIR] failed"));
  }

  return ok;
}

// Перерахунок вольт -> відсоток (Li-ion 3.2..4.2 В)
uint8_t voltageToPercent(float v) {
  if (v >= 4.08f) return 100;
  if (v >= 3.93f) return 85;
  if (v >= 3.83f) return 70;
  if (v >= 3.73f) return 55;
  if (v >= 3.63f) return 40;
  if (v >= 3.53f) return 25;
  if (v >= 3.43f) return 15;
  if (v >= 3.33f) return 8;
  if (v >= 3.15f) return 2;
  return 0;
}

void updateBattery(bool force = false) {
  if (!force && lastBatReadMs != 0 && millis() - lastBatReadMs < BAT_READ_MS) return;
  lastBatReadMs = millis();

  uint32_t sum = 0;
  for (int i = 0; i < 16; i++) {
    sum += analogRead(A0);
    delayMicroseconds(500);
  }
  batRaw = sum / 16;
  batSaturated = (batRaw >= 1020);

  // ESP8266 ADC: 0..1024 -> 0..1.0 В на TOUT
  batToutVoltage = batRaw / 1024.0f;
  // Штатний дільник 220k/100k: напруга на A0 = TOUT * 3.2
  batA0Voltage = batToutVoltage * 3.2f;
  // Розрахункова напруга АКБ за обраним множником
  batVoltage = batToutVoltage * BAT_MULTIPLIER;

  batPresent = (batRaw > 10);
  batPercent = batPresent ? voltageToPercent(batVoltage) : 0;

  Serial.printf("[BAT] raw=%u tout=%.3fV a0=%.2fV v=%.2fV pct=%u%%%s\n",
                batRaw, batToutVoltage, batA0Voltage, batVoltage, batPercent,
                batSaturated ? " SAT!" : "");
}

void checkLowBattery() {
  if (!batPresent || batSaturated) return;
  if (alarmRinging) return; // не заважаємо будильнику

  if (batPercent < 15 && batPercent > 0) {
    if (!lowBatAlerted ||
        (millis() - lastLowBatBeepMs >= LOW_BAT_BEEP_MS)) {
      lowBatAlerted = true;
      lastLowBatBeepMs = millis();

      // Два коротких низьких сигнали
      tone(buzzerPin, 1200);
      delay(150);
      noTone(buzzerPin);
      delay(100);
      tone(buzzerPin, 1200);
      delay(150);
      noTone(buzzerPin);

      Serial.println(F("[BAT] LOW BATTERY WARNING"));
    }
  } else if (batPercent >= 18) {
    lowBatAlerted = false; // гістерезис: скидаємо при відновленні
  }
}

// ============================================================
// NIGHT MODE
// ============================================================
void applyNightMode() {
  if (displayOff) return;
  uint8_t target;

  if (!cfg.nightModeEnabled || !timeIsValid()) {
    target = cfg.dayContrast;
  } else {
    time_t nowEpoch = time(nullptr);
    struct tm tmLocal;
    localtime_r(&nowEpoch, &tmLocal);
    int h = tmLocal.tm_hour;

    bool isNight;
    if (cfg.nightStartHour > cfg.nightEndHour) {
      // ніч перетинає північ: 22 → 07
      isNight = (h >= cfg.nightStartHour || h < cfg.nightEndHour);
    } else {
      isNight = (h >= cfg.nightStartHour && h < cfg.nightEndHour);
    }
    target = isNight ? cfg.nightContrast : cfg.dayContrast;
  }

  if (target != currentContrast) {
    u8g2.setContrast(target);
    currentContrast = target;
    Serial.printf("[NIGHT] contrast=%u\n", target);
  }
}

void wakeDisplay() {
  if (!displayOff) return;
  displayOff = false;
  u8g2.setPowerSave(0);
  currentContrast = 0; // примусово перерахувати денний/нічний контраст
  applyNightMode();
  lastRotateMs = millis();
  Serial.println(F("[DISP] wake"));
  lastRenderMs = 0;
}

void sleepDisplay() {
  if (displayOff) return;
  displayOff = true;
  u8g2.setPowerSave(1);
  Serial.println(F("[DISP] sleep"));
}

void handleDoubleClick() {
  if (alarmRinging) {
    stopAlarm();
  }
  if (displayOff) {
    wakeDisplay();
  }
  currentMode = MODE_HOME;
  lastRotateMs = millis();
  Serial.println(F("[UI] double click -> HOME"));
  lastRenderMs = 0;
}

void handleShortPress() {
  if (displayOff) {
    wakeDisplay();
    return;
  }
  if (alarmRinging) {
    stopAlarm();
  } else {
    currentMode = static_cast<DisplayMode>(
      (static_cast<int>(currentMode) + 1) % MODE_COUNT);
    lastRotateMs = millis();
    Serial.printf("[UI] mode=%d\n", (int)currentMode);
  }
  lastRenderMs = 0;
}

void handleLongPress() {
  if (alarmRinging) {
    stopAlarm();
    return;
  }
  if (!displayOff) {
    sleepDisplay();
  }
}

// ============================================================
// AUTO-ROTATE
// ============================================================
void checkAutoRotate() {
  if (displayOff) return;
  if (!cfg.autoRotate || cfg.autoRotateSec == 0) return;
  if (millis() - lastRotateMs < (unsigned long)cfg.autoRotateSec * 1000UL) return;

  lastRotateMs = millis();
  currentMode = static_cast<DisplayMode>(
    (static_cast<int>(currentMode) + 1) % MODE_COUNT);
  Serial.printf("[AUTO] mode=%d\n", (int)currentMode);
  lastRenderMs = 0;
}

// ==================== MELODY PLAYBACK ====================
const MelodyNote* melodyNotes = nullptr;
uint8_t  melodyLen = 0;
uint16_t melodyPos = 0;
unsigned long melodyNoteStartMs = 0;
bool melodyPlaying = false;
bool melodyPreviewActive = false;
unsigned long melodyPreviewStartMs = 0;
const unsigned long MELODY_PREVIEW_MS = 6000UL;

void playCurrentMelodyNote() {
  if (!melodyNotes || melodyPos >= melodyLen) return;
  uint16_t freq = pgm_read_word(&melodyNotes[melodyPos].freq);
  noTone(buzzerPin);
  if (freq > 0) tone(buzzerPin, freq);
}

void startMelodyPlayback(uint8_t idx) {
  if (idx == 0 || idx >= MELODY_COUNT) {
    melodyPlaying = false;
    melodyNotes = nullptr;
    melodyLen = 0;
    return;
  }
  melodyNotes = MELODIES[idx].notes;
  melodyLen = MELODIES[idx].len;
  melodyPos = 0;
  if (melodyNotes && melodyLen > 0) {
    melodyPlaying = true;
    melodyNoteStartMs = millis();
    playCurrentMelodyNote();
  } else {
    melodyPlaying = false;
  }
}

void stopMelodyPlayback() {
  melodyPlaying = false;
  melodyNotes = nullptr;
  melodyLen = 0;
  noTone(buzzerPin);
}

void checkMelodyPlayback() {
  if (!melodyPlaying || !melodyNotes || melodyPos >= melodyLen) return;
  uint16_t dur = pgm_read_word(&melodyNotes[melodyPos].dur);
  unsigned long elapsed = millis() - melodyNoteStartMs;

  if (elapsed >= dur && elapsed < dur + 18) {
    // Друга фаза: тиша перед наступною нотою
    noTone(buzzerPin);
  } else if (elapsed >= dur + 18) {
    melodyPos++;
    if (melodyPos >= melodyLen) melodyPos = 0;
    melodyNoteStartMs = millis();
    playCurrentMelodyNote();
  }
}

// ============================================================
// ALARM
// ============================================================
void startAlarm() {
  if (displayOff) {
    wakeDisplay();
  }
  if (melodyPreviewActive) {
    stopMelodyPlayback();
    melodyPreviewActive = false;
  }
  alarmRinging = true;
  alarmStartMs = millis();
  lastBeepToggleMs = millis();
  beepState = false;
  currentMode = MODE_ALARM;

  if (cfg.alarmMelody == 0) {
    stopMelodyPlayback();
  } else {
    startMelodyPlayback(cfg.alarmMelody);
  }
  Serial.printf("[ALARM] START melody=%u\n", cfg.alarmMelody);
  lastRenderMs = 0;
}

void stopAlarm() {
  noTone(buzzerPin);
  stopMelodyPlayback();
  alarmRinging = false;
  Serial.println(F("[ALARM] STOP"));
  lastRenderMs = 0;
}

void checkAlarm() {
  if (alarmRinging && millis() - alarmStartMs >= ALARM_MAX_MS) {
    stopAlarm();
    return;
  }

  time_t nowEpoch = time(nullptr);
  if (nowEpoch < 1700000000) return;

  struct tm tmLocal;
  localtime_r(&nowEpoch, &tmLocal);
  int curMin = tmLocal.tm_hour * 60 + tmLocal.tm_min;

  // ISO: 0=Mon ... 6=Sun; tm_wday: 0=Sun ... 6=Sat
  int isoDay = (tmLocal.tm_wday + 6) % 7;
  bool dayEnabled = (cfg.alarmDays & (1 << isoDay)) != 0;

  if (!alarmRinging && cfg.alarmEnabled) {
    bool inAlarmMinute = (tmLocal.tm_hour == cfg.alarmHour &&
                          tmLocal.tm_min == cfg.alarmMinute &&
                          dayEnabled);
    if (inAlarmMinute) {
      if (lastAlarmTriggeredMinute != curMin) {
        lastAlarmTriggeredMinute = curMin;
        startAlarm();
      }
    } else {
      lastAlarmTriggeredMinute = -1; // скидаємо, коли вийшли з хвилини будильника
    }
  }

  if (alarmRinging) {
    if (cfg.alarmMelody == 0) {
      if (millis() - lastBeepToggleMs >= 500UL) {
        lastBeepToggleMs = millis();
        beepState = !beepState;
        if (beepState) tone(buzzerPin, 1000);
        else noTone(buzzerPin);
      }
    } else {
      checkMelodyPlayback();
    }
  }
}

// ============================================================
// RENDER: ALARM SCREEN
// ============================================================
void renderAlarm() {
  char buf[24];

  // Заголовок
  u8g2.setFont(u8g2_font_ncenB08_tr);
  u8g2.drawStr(2, 10, "Alarm");

  // Дні тижня: Mon..Sun (активні — літера, неактивні — '-')
  const char* dayLetters = "MTWTFSS";
  for (int i = 0; i < 7; i++) {
    char d[2] = { (cfg.alarmDays & (1 << i)) ? dayLetters[i] : '-', '\0' };
    u8g2.setFont(u8g2_font_5x7_tf);
    u8g2.drawStr(43 + i * 6, 10, d);
  }

  // Статус праворуч
  const char* status;
  if (alarmRinging) {
    status = ((millis() / 500) % 2 == 0) ? "RING!" : "     ";
  } else if (cfg.alarmEnabled) {
    status = "ON";
  } else {
    status = "OFF";
  }
  u8g2.setFont(u8g2_font_ncenB08_tr);
  int sw = u8g2.getStrWidth(status);
  u8g2.drawStr(126 - sw, 10, status);

  // Великий час
  if (cfg.alarmEnabled || alarmRinging) {
    snprintf(buf, sizeof(buf), "%02d:%02d",
             (unsigned)cfg.alarmHour, (unsigned)cfg.alarmMinute);
  } else {
    strlcpy(buf, "--:--", sizeof(buf));
  }
  u8g2.setFont(u8g2_font_helvB14_tr);
  int bw = u8g2.getStrWidth(buf);
  u8g2.drawStr((128 - bw) / 2, 30, buf);
}

// ============================================================
// ALARM ICON (7x8 px bell)
// ============================================================
void drawAlarmIcon(int bx, int by, bool ringing) {
  // Вушко зверху
  u8g2.drawPixel(bx + 3, by);
  // Купол
  u8g2.drawDisc(bx + 3, by + 3, 2);
  // Денце/поля
  u8g2.drawHLine(bx, by + 5, 7);
  // Язичок знизу
  u8g2.drawPixel(bx + 3, by + 7);

  if (ringing) {
    // Хвильки дзвону ліворуч і праворуч
    u8g2.drawPixel(bx - 2, by + 2);
    u8g2.drawPixel(bx - 3, by + 4);
    u8g2.drawPixel(bx + 8, by + 2);
    u8g2.drawPixel(bx + 9, by + 4);
  }
}

// ============================================================
// RENDER
// ============================================================
void renderHome() {
  // ==================== ЛІВА ЧАСТИНА: ЧАС + СЕКУНДИ + ДАТА ====================
  char hm[8];
  if (timeIsValid()) snprintf(hm, sizeof(hm), "%.5s", timeBuf);
  else strlcpy(hm, "--:--", sizeof(hm));

  u8g2.setFont(u8g2_font_helvB14_tr);
  u8g2.drawStr(2, 14, hm);
  int hmW = u8g2.getStrWidth(hm);

  int secX = 44; // координата секунд за замовчуванням
  if (timeIsValid()) {
    char secBuf[4];
    strlcpy(secBuf, timeBuf + 6, sizeof(secBuf)); // "SS"
    u8g2.setFont(u8g2_font_5x7_tf);
    secX = 2 + hmW + 2;
    u8g2.drawStr(secX, 7, secBuf);
  }

  // Дата з роком (DD.MM.YYYY)
  char dm[16];
  if (timeIsValid()) strlcpy(dm, dateBuf, sizeof(dm)); // dateBuf вже "25.12.2026"
  else strlcpy(dm, "--.--.----", sizeof(dm));
  u8g2.setFont(u8g2_font_ncenB08_tr);
  u8g2.drawStr(2, 28, dm);

  // ==================== Battery ====================
  if (batPresent && batPercent < 15) {
    u8g2.setFont(u8g2_font_5x7_tf);
    u8g2.drawStr(62, 27, "LOW!");
  }

  // ==================== ІКОНКА БУДИЛЬНИКА ПІД СЕКУНДАМИ ====================
  if (alarmRinging) {
    // Дзвіночок завжди видно, хвильки блимають
    drawAlarmIcon(secX + 2, 9, ((millis() / 400) % 2 == 0));
  } else if (cfg.alarmEnabled) {
    drawAlarmIcon(secX + 2, 9, false);
  }

  // ==================== ПРАВА ЧАСТИНА: ІКОНКА + ТЕМПЕРАТУРА ====================
  if (weather.valid) {
    drawWeatherIcon(78, 9, codeToIcon(weather.weatherCode));
    if (weatherIsStale()) {
      u8g2.drawLine(68, 0, 88, 18);
      u8g2.drawLine(88, 0, 68, 18);
    }

    int v = (int)lroundf(weather.tempC);
    char numBuf[8];
    snprintf(numBuf, sizeof(numBuf), "%+d", v);

    u8g2.setFont(u8g2_font_helvB14_tr);
    int wNum = u8g2.getStrWidth(numBuf);
    int wC   = u8g2.getStrWidth("C");

    int cX      = 126 - wC;
    int degCx   = cX - 2;
    int degCy   = 2;
    int numEnd  = degCx - 3;
    int numX    = numEnd - wNum;
    if (numX < 88) numX = 88;

    u8g2.drawStr(numX, 14, numBuf);
    u8g2.drawCircle(degCx, degCy, 1);
    u8g2.drawStr(cX, 14, "C");

    const char* desc = weatherIsStale() ? "STALE" : weatherDescShort(weather.weatherCode);
    u8g2.setFont(u8g2_font_ncenB08_tr);
    int dw = u8g2.getStrWidth(desc);
    int dx = 126 - dw;
    if (dx < 66) dx = 66;
    u8g2.drawStr(dx, 28, desc);
  } else {
    u8g2.setFont(u8g2_font_helvB14_tr);
    u8g2.drawStr(102, 14, "--");
    u8g2.setFont(u8g2_font_ncenB08_tr);
    const char* txt = "no data";
    int dw = u8g2.getStrWidth(txt);
    u8g2.drawStr(126 - dw, 28, txt);
  }
}

void renderForecast() {
  u8g2.setFont(u8g2_font_ncenB08_tr);
  if (!weather.valid) { drawCentered("No forecast", 20); return; }

  const char* labels[3] = {"Today", "Tomor", "Day+2"};
  for (int i = 0; i < 3; i++) {
    int y = 10 + i * 10;
    drawWeatherIconSmall(6, y - 3, codeToIcon(weather.dailyCode[i]));
    u8g2.drawStr(14, y, labels[i]);
    int hmax = (int)lroundf(weather.dailyMax[i]);
    int hmin = (int)lroundf(weather.dailyMin[i]);
    char tbuf[16];
    snprintf(tbuf, sizeof(tbuf), "%+d/%+d", hmax, hmin);
    u8g2.drawStr(78, y, tbuf);
  }
}

void renderDetails() {
  u8g2.setFont(u8g2_font_ncenB08_tr);
  if (!weather.valid) { drawCentered("No data", 20); return; }
  char line[24];
  snprintf(line, sizeof(line), "Hum: %d%%", weather.humidity);
  u8g2.drawStr(0, 10, line);
  float windMs = weather.windKph / 3.6f;
  snprintf(line, sizeof(line), "Wind: %.1f m/s", windMs);
  u8g2.drawStr(0, 20, line);
  int mmhg = (int)lroundf(weather.pressureHpa * 0.750062f);
  snprintf(line, sizeof(line), "Press: %d mmHg", mmhg);
  u8g2.drawStr(0, 30, line);
}

void renderNetwork() {
  u8g2.setFont(u8g2_font_5x7_tf); // 4 рядки влазять у 32 px
  char line[24];
  snprintf(line, sizeof(line), "IP:   %s", ipStr);
  u8g2.drawStr(0, 7, line);
  snprintf(line, sizeof(line), "RSSI: %d dBm", WiFi.RSSI());
  u8g2.drawStr(0, 14, line);
  if (batPresent) {
    snprintf(line, sizeof(line), "BAT:  %u%% (%.2fV)", batPercent, batVoltage);
  } else {
    snprintf(line, sizeof(line), "BAT:  USB / N/A");
  }
  u8g2.drawStr(0, 21, line);
  unsigned long upSec = millis() / 1000UL;
  unsigned long h = upSec / 3600UL;
  unsigned long m = (upSec % 3600UL) / 60UL;
  snprintf(line, sizeof(line), "Up:   %luh%02lum", h, m);
  u8g2.drawStr(0, 28, line);
}

void renderDisplay() {
  u8g2.clearBuffer();
  switch (currentMode) {
    case MODE_HOME:     renderHome();     break;
    case MODE_FORECAST: renderForecast(); break;
    case MODE_DETAILS:  renderDetails();  break;
    case MODE_NETWORK:  renderNetwork();  break;
    case MODE_ASTRO:    renderAstro();    break;
    case MODE_WORLD_1:  renderWorld(1);   break; // Kyiv + London
    case MODE_WORLD_2:  renderWorld(2);   break; // Kyiv + New York
    case MODE_WORLD_3:  renderWorld(3);   break; // Kyiv + Tokyo
    case MODE_AIR:      renderAir();      break;
    case MODE_ALARM:    renderAlarm();    break;
  }
  u8g2.sendBuffer();
}

// ============ WEB HANDLERS ============
void handleRoot() {
  // Примусово оновлюємо АКБ перед показом
  updateBattery(true);

  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "text/html; charset=utf-8", "");
  server.sendContent_P(PAGE_HEAD);
  server.sendContent_P(PSTR("<h1>WeatherClock</h1><h2>Status</h2>"));

  char buf[256];
  snprintf(buf, sizeof(buf),
    "<p>IP: %s<br>RSSI: %d dBm<br>Uptime: %lu s<br>Heap: %u B</p>",
    ipStr, WiFi.RSSI(), millis() / 1000UL, ESP.getFreeHeap());
  server.sendContent(buf);

  snprintf(buf, sizeof(buf), "<p>Time: %s %s</p>", dateBuf, timeBuf);
  server.sendContent(buf);

  if (weather.valid) {
    snprintf(buf, sizeof(buf), "<p>Weather: %+.1f&deg;C %s%s</p>",
             weather.tempC, weatherDescShort(weather.weatherCode),
             weatherIsStale() ? " (stale)" : "");
    server.sendContent(buf);
  }

  // --- BATTERY ---
  server.sendContent_P(PSTR("<h2>Battery</h2>"));
  if (batSaturated) {
    snprintf(buf, sizeof(buf),
      "<p style='color:#c00'><b>ADC SATURATED!</b><br>raw=%u (A0 &ge; 3.20 В)<br>"
      "Додайте 100k послідовно між BAT+ і A0 для вимірювання до 4.2 В.</p>",
      batRaw);
  } else {
    snprintf(buf, sizeof(buf),
      "<p><b>%.2f V</b> (%u%%)<br>ADC raw: %u<br>A0 pin: %.2f V</p>",
      batVoltage, batPercent, batRaw, batA0Voltage);
  }
  server.sendContent(buf);

  server.sendContent_P(PSTR(
    "<p><a href=/config>Config</a> | <a href=/api/status>API</a> | "
    "<a href=/resetwifi>Reset WiFi</a> | <a href=/reset>Reboot</a></p>"
    "<script>setTimeout(function(){location.reload();}, 5000);</script>"
    "</body></html>"));
  server.sendContent("");
}

void handleConfig() {
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "text/html; charset=utf-8", "");
  server.sendContent_P(PAGE_HEAD);
  server.sendContent_P(PSTR("<h1>Config</h1><form method=POST action=/save>"));

  server.sendContent_P(PSTR("<label>SSID<input name=ssid value=\""));
  server.sendContent(cfg.ssid);
  server.sendContent_P(PSTR("\" required></label>"));

  server.sendContent_P(PSTR("<label>Password<input name=password type=password value=\""));
  server.sendContent(cfg.password);
  server.sendContent_P(PSTR("\"></label>"));

  char buf[160];
  snprintf(buf, sizeof(buf),
    "<label>Latitude<input name=lat type=number step=0.0001 value=\"%.4f\" required></label>",
    cfg.latitude);
  server.sendContent(buf);

  snprintf(buf, sizeof(buf),
    "<label>Longitude<input name=lon type=number step=0.0001 value=\"%.4f\" required></label>",
    cfg.longitude);
  server.sendContent(buf);

  server.sendContent_P(PSTR("<label>Timezone (POSIX TZ)<input name=tz value=\""));
  server.sendContent(cfg.timezone);
  server.sendContent_P(PSTR("\" required></label>"));

  snprintf(buf, sizeof(buf),
    "<label>NTP sync (sec)<input name=sint type=number value=\"%u\"></label>",
    cfg.syncIntervalSec);
  server.sendContent(buf);

  snprintf(buf, sizeof(buf),
    "<label>Weather (min)<input name=wint type=number value=\"%u\"></label>",
    cfg.weatherIntervalMin);
  server.sendContent(buf);

    server.sendContent_P(PSTR("<h2>Alarm</h2>"));
  server.sendContent_P(PSTR("<label><input type=checkbox name=al value=1"));
  if (cfg.alarmEnabled) server.sendContent_P(PSTR(" checked"));
  server.sendContent_P(PSTR("> Alarm enabled</label>"));

  char ab[160];
  snprintf(ab, sizeof(ab),
    "<label>Hour (0-23)<input name=ah type=number min=0 max=23 value=\"%u\"></label>",
    (unsigned)cfg.alarmHour);
  server.sendContent(ab);

  snprintf(ab, sizeof(ab),
    "<label>Minute (0-59)<input name=am type=number min=0 max=59 value=\"%u\"></label>",
    (unsigned)cfg.alarmMinute);
  server.sendContent(ab);

  server.sendContent_P(PSTR("<label>Alarm days</label>"
                            "<div style='display:flex;flex-wrap:wrap'>"));
  static const char* dayNames[7] = {"Mon","Tue","Wed","Thu","Fri","Sat","Sun"};
  for (int i = 0; i < 7; i++) {
    server.sendContent_P(PSTR(
      "<label style='display:inline-block;width:auto;margin-right:8px'>"
      "<input type=checkbox name=ald"));
    char numBuf[2];
    snprintf(numBuf, sizeof(numBuf), "%d", i);
    server.sendContent(numBuf);
    server.sendContent_P(PSTR(" value=1 style='width:auto'"));
    if (cfg.alarmDays & (1 << i)) server.sendContent_P(PSTR(" checked"));
    server.sendContent_P(PSTR("> "));
    server.sendContent(dayNames[i]);
    server.sendContent_P(PSTR("</label>"));
  }
  server.sendContent_P(PSTR("</div>"));

  static char melSelect[640];
  snprintf(melSelect, sizeof(melSelect),
    "<label>Melody"
    "<select name=amel id=melSel>"
    "<option value=0%s>Beep (1 kHz)</option>"
    "<option value=1%s>Nokia Tune</option>"
    "<option value=2%s>Beethoven 5th</option>"
    "<option value=3%s>Star Wars</option>"
    "<option value=4%s>Super Mario</option>"
    "<option value=5%s>Twinkle Twinkle</option>"
    "</select>"
    "<button type=button onclick=\""
    "var m=document.getElementById('melSel').value;"
    "var b=this;b.textContent='...';"
    "fetch('/testmelody?idx='+m).then(r=>b.textContent='Test melody');"
    "\" style='margin-top:4px'>Test melody</button>"
    "</label>",
    cfg.alarmMelody == 0 ? " selected" : "",
    cfg.alarmMelody == 1 ? " selected" : "",
    cfg.alarmMelody == 2 ? " selected" : "",
    cfg.alarmMelody == 3 ? " selected" : "",
    cfg.alarmMelody == 4 ? " selected" : "",
    cfg.alarmMelody == 5 ? " selected" : "");
  server.sendContent(melSelect);

  server.sendContent_P(PSTR("<h2>Display</h2>"));

  server.sendContent_P(PSTR("<label><input type=checkbox name=nme value=1"));
  if (cfg.nightModeEnabled) server.sendContent_P(PSTR(" checked"));
  server.sendContent_P(PSTR("> Night mode</label>"));

  char b2[160];
  snprintf(b2, sizeof(b2),
    "<label>Night start hour (0-23)<input name=nsh type=number min=0 max=23 value=%u></label>",
    cfg.nightStartHour);
  server.sendContent(b2);

  snprintf(b2, sizeof(b2),
    "<label>Night end hour (0-23)<input name=neh type=number min=0 max=23 value=%u></label>",
    cfg.nightEndHour);
  server.sendContent(b2);

  snprintf(b2, sizeof(b2),
    "<label>Day contrast (0-255)<input name=dc type=number min=0 max=255 value=%u></label>",
    cfg.dayContrast);
  server.sendContent(b2);

  snprintf(b2, sizeof(b2),
    "<label>Night contrast (0-255)<input name=nc type=number min=0 max=255 value=%u></label>",
    cfg.nightContrast);
  server.sendContent(b2);

  server.sendContent_P(PSTR("<label><input type=checkbox name=ar value=1"));
  if (cfg.autoRotate) server.sendContent_P(PSTR(" checked"));
  server.sendContent_P(PSTR("> Auto-rotate</label>"));

  snprintf(b2, sizeof(b2),
    "<label>Auto-rotate period (sec)<input name=ars type=number min=2 max=120 value=%u></label>",
    cfg.autoRotateSec);
  server.sendContent(b2);

  server.sendContent_P(PSTR(
    "<button type=submit>Save</button></form>"
    "<p><a href=/>Back</a> | <a href=/reset>Reboot</a></p></body></html>"));
  server.sendContent("");
}

void handleSave() {
  if (server.hasArg("ssid"))     strlcpy(cfg.ssid,       server.arg("ssid").c_str(),       sizeof(cfg.ssid));
  if (server.hasArg("password")) strlcpy(cfg.password,   server.arg("password").c_str(),   sizeof(cfg.password));
  if (server.hasArg("tz"))       strlcpy(cfg.timezone,   server.arg("tz").c_str(),         sizeof(cfg.timezone));
  if (server.hasArg("lat"))      cfg.latitude           = server.arg("lat").toFloat();
  if (server.hasArg("lon"))      cfg.longitude          = server.arg("lon").toFloat();
  if (server.hasArg("sint"))     cfg.syncIntervalSec    = server.arg("sint").toInt();
  if (server.hasArg("wint"))     cfg.weatherIntervalMin = server.arg("wint").toInt();

    cfg.alarmEnabled = server.hasArg("al");
  if (server.hasArg("ah")) {
    int v = server.arg("ah").toInt();
    if (v < 0) v = 0; if (v > 23) v = 23;
    cfg.alarmHour = (uint8_t)v;
  }
  if (server.hasArg("am")) {
    int v = server.arg("am").toInt();
    if (v < 0) v = 0; if (v > 59) v = 59;
    cfg.alarmMinute = (uint8_t)v;
  }
  if (server.hasArg("amel")) {
    int v = server.arg("amel").toInt();
    if (v < 0) v = 0;
    if (v >= MELODY_COUNT) v = MELODY_COUNT - 1;
    cfg.alarmMelody = (uint8_t)v;
  }
  uint8_t days = 0;
  for (int i = 0; i < 7; i++) {
    char arg[6];
    snprintf(arg, sizeof(arg), "ald%d", i);
    if (server.hasArg(arg)) days |= (1 << i);
  }
  cfg.alarmDays = days;
  lastAlarmTriggeredMinute = -1; // дозволити повторне спрацювання

  // Display / night mode / auto-rotate
  cfg.nightModeEnabled = server.hasArg("nme");
  cfg.autoRotate       = server.hasArg("ar");

  if (server.hasArg("nsh")) {
    int v = server.arg("nsh").toInt();
    if (v < 0) v = 0; if (v > 23) v = 23;
    cfg.nightStartHour = (uint8_t)v;
  }
  if (server.hasArg("neh")) {
    int v = server.arg("neh").toInt();
    if (v < 0) v = 0; if (v > 23) v = 23;
    cfg.nightEndHour = (uint8_t)v;
  }
  if (server.hasArg("dc")) {
    int v = server.arg("dc").toInt();
    if (v < 0) v = 0; if (v > 255) v = 255;
    cfg.dayContrast = (uint8_t)v;
  }
  if (server.hasArg("nc")) {
    int v = server.arg("nc").toInt();
    if (v < 0) v = 0; if (v > 255) v = 255;
    cfg.nightContrast = (uint8_t)v;
  }
  if (server.hasArg("ars")) {
    int v = server.arg("ars").toInt();
    if (v < 2) v = 2; if (v > 120) v = 120;
    cfg.autoRotateSec = (uint16_t)v;
  }

  // Reset rotate timer so first auto-rotate happens after full interval
  lastRotateMs = millis();
  lastDstUpdateMs = 0;

  saveConfig();
  applyTimezone();

  server.sendHeader("Location", "/config");
  server.send(302, "text/plain", "Saved");
}

void handleApiStatus() {
  updateBattery();
  char buf[448];
  snprintf(buf, sizeof(buf),
    "{\"ip\":\"%s\",\"rssi\":%d,\"uptime\":%lu,\"heap\":%u,"
    "\"time\":\"%s %s\","
    "\"temp\":%.1f,\"code\":%d,\"valid\":%s,\"stale\":%s,"
    "\"aqi\":%d,\"pm25\":%.0f,\"pm10\":%.0f,\"airValid\":%s,"
    "\"alarmEnabled\":%s,\"alarmHour\":%u,\"alarmMinute\":%u,\"ringing\":%s,"
    "\"batRaw\":%u,\"batA0\":%.2f,\"batVolt\":%.2f,\"batPct\":%u,"
    "\"batPresent\":%s,\"batSat\":%s}",
    ipStr, WiFi.RSSI(), millis() / 1000UL, ESP.getFreeHeap(),
    dateBuf, timeBuf,
    weather.tempC, weather.weatherCode,
    weather.valid ? "true" : "false",
    weatherIsStale() ? "true" : "false",
    air.aqi, air.pm25, air.pm10,
    air.valid ? "true" : "false",
    cfg.alarmEnabled ? "true" : "false",
    (unsigned)cfg.alarmHour, (unsigned)cfg.alarmMinute,
    alarmRinging ? "true" : "false",
    batRaw, batA0Voltage, batVoltage, batPercent,
    batPresent ? "true" : "false",
    batSaturated ? "true" : "false");
  server.send(200, "application/json", buf);
}

void setupWebServer() {
  server.on("/",           HTTP_GET,  handleRoot);
  server.on("/config",     HTTP_GET,  handleConfig);
  server.on("/save",       HTTP_POST, handleSave);
  server.on("/api/status", HTTP_GET,  handleApiStatus);
  server.on("/testmelody", HTTP_GET, []() {
    if (alarmRinging) {
      server.send(200, "application/json", "{\"ok\":false,\"error\":\"alarm ringing\"}");
      return;
    }
    int idx = server.hasArg("idx") ? server.arg("idx").toInt() : cfg.alarmMelody;
    if (idx < 0 || idx >= MELODY_COUNT) idx = 0;

    if (idx == 0) {
      // Два коротких сигнали (блокуюче, ~800 мс)
      tone(buzzerPin, 1000);
      delay(300);
      noTone(buzzerPin);
      delay(200);
      tone(buzzerPin, 1000);
      delay(300);
      noTone(buzzerPin);
    } else {
      stopMelodyPlayback();
      startMelodyPlayback(idx);
      melodyPreviewActive = true;
      melodyPreviewStartMs = millis();
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/reset", HTTP_GET, []() {
    server.send(200, "text/plain", "Rebooting...");
    delay(300);
    ESP.restart();
  });

  server.on("/resetwifi", HTTP_GET, []() {
    cfg.ssid[0] = '\0';
    cfg.password[0] = '\0';
    saveConfig();
    server.send(200, "text/plain", "WiFi cleared. Rebooting to AP mode...");
    delay(300);
    ESP.restart();
  });

  server.begin();
  Serial.println(F("[WEB] started on :80"));
}

void setupOTA() {
  ArduinoOTA.setHostname("WeatherClock");
  ArduinoOTA.setPassword("weatherclock");
  ArduinoOTA.onStart([]() { Serial.println(F("[OTA] start")); });
  ArduinoOTA.onEnd([]()   { Serial.println(F("\n[OTA] done")); });
  ArduinoOTA.onProgress([](unsigned int p, unsigned int t) {
    Serial.printf("[OTA] %u%%\r", (p * 100) / t);
  });
  ArduinoOTA.onError([](ota_error_t e) {
    Serial.printf("[OTA] error %u\n", e);
  });
  ArduinoOTA.begin();
  Serial.print(F("[OTA] ready at "));
  Serial.println(WiFi.localIP());
}

void startAPMode() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  apMode = true;
  Serial.print(F("[AP] SSID="));
  Serial.print(AP_SSID);
  Serial.print(F(" IP="));
  Serial.println(WiFi.softAPIP());

  server.on("/", HTTP_GET, []() {
    static char html[2048];
    int n = snprintf(html, sizeof(html),
      "<!DOCTYPE html><html><head><meta charset=utf-8>"
      "<title>WeatherClock Setup</title>"
      "<meta name=viewport content='width=device-width,initial-scale=1'>"
      "<style>"
      "body{font-family:sans-serif;margin:20px;max-width:500px}"
      "input,button{padding:8px;margin:4px 0;width:100%%;box-sizing:border-box}"
      "button{background:#2196F3;color:#fff;border:none;cursor:pointer;font-size:16px}"
      "label{display:block;margin-top:8px;font-size:14px}"
      "h2{margin-top:20px;border-bottom:1px solid #ccc;padding-bottom:4px}"
      "</style></head><body>"
      "<h1>WeatherClock Setup</h1>"
      "<form method=POST action=/savewifi>"
      "<h2>WiFi</h2>"
      "<label>SSID<input name=ssid required value=\"%s\"></label>"
      "<label>Password<input name=password type=password value=\"%s\"></label>"
      "<h2>Location</h2>"
      "<label>Latitude<input name=lat type=number step=0.0001 value=\"%.4f\"></label>"
      "<label>Longitude<input name=lon type=number step=0.0001 value=\"%.4f\"></label>"
      "<h2>Timezone</h2>"
      "<label>POSIX TZ<input name=tz value=\"%s\"></label>"
      "<p style='font-size:12px;color:#666'>Ukraine: EET-2EEST,M3.5.0/3,M10.5.0/4</p>"
      "<button type=submit>Save & Connect</button>"
      "</form>"
      "<p style='font-size:13px;color:#666'>After saving, the device will reboot and "
      "connect to WiFi. Then find it by IP in your router.</p>"
      "</body></html>",
      cfg.ssid, cfg.password, cfg.latitude, cfg.longitude, cfg.timezone);

    if (n < 0 || n >= (int)sizeof(html)) {
      server.send(500, "text/plain", "HTML buffer overflow");
      return;
    }
    server.send(200, "text/html; charset=utf-8", html);
  });

  server.on("/savewifi", HTTP_POST, []() {
    if (server.hasArg("ssid"))     strlcpy(cfg.ssid,     server.arg("ssid").c_str(),     sizeof(cfg.ssid));
    if (server.hasArg("password")) strlcpy(cfg.password, server.arg("password").c_str(), sizeof(cfg.password));
    if (server.hasArg("lat"))      cfg.latitude  = server.arg("lat").toFloat();
    if (server.hasArg("lon"))      cfg.longitude = server.arg("lon").toFloat();
    if (server.hasArg("tz"))       strlcpy(cfg.timezone, server.arg("tz").c_str(), sizeof(cfg.timezone));
    saveConfig();
    server.send_P(200, "text/html",
      PSTR("<html><head><meta charset=utf-8></head><body>"
           "<h1>Saved</h1><p>Rebooting and connecting to WiFi...</p>"
           "<p>Find the device by IP (check router) or hostname.</p>"
           "</body></html>"));
    delay(2000);
    ESP.restart();
  });

  server.begin();
  Serial.println(F("[AP] setup server started"));
}

// ============================================================
// SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println();
  Serial.println(F("[BOOT] WeatherClock Stage 4"));

  u8g2.begin();
  displayOff = false;
  showMessage("WeatherClock", "Stage 4");

  if (!LittleFS.begin()) {
    Serial.println(F("[FS] format..."));
    LittleFS.format();
    if (!LittleFS.begin()) Serial.println(F("[FS] failed"));
  }
  Serial.println(F("[FS] mounted"));

  loadConfig();
  if (!LittleFS.exists(CONFIG_PATH)) saveConfig();
  loadWeatherCache();
  loadAirCache();

  pinMode(buttonPin, INPUT_PULLUP);
  pinMode(buzzerPin, OUTPUT);
  digitalWrite(buzzerPin, LOW);
  updateBattery(true); // одразу прочитати АКБ для веб/індикації

  // Якщо SSID порожній — одразу AP-режим
  if (strlen(cfg.ssid) == 0) {
    Serial.println(F("[BOOT] no WiFi config → AP mode"));
    startAPMode();
    showMessage("AP mode", AP_SSID);
    return;
  }

  showMessage("Connecting WiFi...", cfg.ssid);
  WiFi.mode(WIFI_STA);
  WiFi.setSleepMode(WIFI_MODEM_SLEEP);
  WiFi.begin(cfg.ssid, cfg.password);
  unsigned long wifiStart = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - wifiStart < 20000) delay(250);

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println(F("[WiFi] timeout → AP mode"));
    startAPMode();
    showMessage("AP mode", AP_SSID);
    return;
  }

  Serial.print(F("[WiFi] IP: "));
  Serial.println(WiFi.localIP());
  updateIpString();

  startNtp();
  showMessage("Syncing time...", "");
  unsigned long ntpStart = millis();
  while (!timeIsValid() && millis() - ntpStart < 20000) delay(100);
  Serial.println(timeIsValid() ? F("[NTP] synced") : F("[NTP] timeout"));

  updateTimeBuffers();
  Serial.printf("[TIME] %s %s\n", dateBuf, timeBuf);

  // Застосувати контраст одразу після NTP-синхронізації
  currentContrast = cfg.dayContrast;
  u8g2.setContrast(currentContrast);
  updateDstCache();
  applyNightMode();

  // Синхронне завантаження всіх даних — головний екран одразу з готовими даними
  if (WiFi.status() == WL_CONNECTED && timeIsValid()) {
    showMessage("Fetching data...", "Weather + Air");
    lastWeatherAttemptMs = millis();
    fetchAllData();
  }

  setupWebServer();
  setupOTA();
}

// ============================================================
// LOOP
// ============================================================
void loop() {
  // AP mode: тільки веб-сервер
  if (apMode) {
    server.handleClient();
    delay(20);
    return;
  }

  // Normal mode: обидва сервери
  server.handleClient();
  ArduinoOTA.handle();

  if (WiFi.status() == WL_CONNECTED) {
    if (lastNtpSyncMs == 0 ||
        millis() - lastNtpSyncMs >= (unsigned long)cfg.syncIntervalSec * 1000UL) {
      startNtp();
    }

    if (shouldFetchWeather()) {
      lastWeatherAttemptMs = millis();
      fetchAllData();
    }
  }

  updateBattery();
  checkLowBattery();
  applyNightMode();
  updateDstCache();
  checkAlarm();

  // Таймаут перегляду мелодії
  if (melodyPreviewActive) {
    if (millis() - melodyPreviewStartMs >= MELODY_PREVIEW_MS) {
      stopMelodyPlayback();
      melodyPreviewActive = false;
    } else {
      checkMelodyPlayback();
    }
  }

  // Кнопка: антидебаунс + подвійний клік + довге натискання
  bool raw = digitalRead(buttonPin);
  if (raw != lastButtonRaw) lastDebounceMs = millis();
  if (millis() - lastDebounceMs > DEBOUNCE_MS) {
    if (raw != stableButton) {
      stableButton = raw;
      if (stableButton == LOW) {
        buttonDownMs = millis();
        longPressHandled = false;
      } else {
        if (!longPressHandled) {
          if (clickPending && (millis() - clickPendingMs < DOUBLE_CLICK_MS)) {
            clickPending = false;
            handleDoubleClick();
          } else {
            clickPending = true;
            clickPendingMs = millis();
          }
        }
      }
    }
  }
  lastButtonRaw = raw;

  // Довге натискання (поки кнопка тримається)
  if (stableButton == LOW && !longPressHandled) {
    if (millis() - buttonDownMs >= LONG_PRESS_MS) {
      longPressHandled = true;
      clickPending = false;   // скасовуємо можливий попередній короткий клік
      handleLongPress();
    }
  }

  // Відкладений одиночний клік (спрацьовує, коли кнопка не натиснута і вікно минуло)
  if (clickPending && stableButton != LOW &&
      millis() - clickPendingMs >= DOUBLE_CLICK_MS) {
    clickPending = false;
    handleShortPress();
  }

  checkAutoRotate();

  updateTimeBuffers();
  if (!displayOff) {
    unsigned long interval = alarmRinging ? RENDER_INTERVAL_FAST_MS : RENDER_INTERVAL_MS;
    if (millis() - lastRenderMs >= interval) {
      lastRenderMs = millis();
      renderDisplay();
    }
  }
  delay(50);
}