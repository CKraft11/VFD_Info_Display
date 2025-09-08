#include <Arduino.h>
#include <U8g2lib.h>
#include <SPI.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <time.h>

// SPI pin definitions for WeAct ESP32-C3 Core Board
#define MOSI 6   // GPIO6 (VSPI MOSI)
#define SCK  4   // GPIO4 (VSPI SCK)
#define CS   7   // GPIO7
#define RESET 20 // GPIO20

// Wi-Fi credentials
const char* ssid = "YOUR_WIFI_SSID"; // Your Wi-Fi SSID
const char* password = "YOUR_WIFI_PASSWORD"; // Your Wi-Fi password

// OpenWeatherMap API details
const char* weatherServer = "api.openweathermap.org";
const String apiKey = "YOUR_OPENWEATHERMAP_API_KEY"; // One Call API 3.0 key
String weatherUrl; // Set dynamically after IP geolocation

// IP Geolocation API (ip-api.com)
const char* ipApiServer = "ip-api.com";
const String ipApiUrl = "/json/";

// NTP server
const char* ntpServer = "pool.ntp.org";

// Global variables for weather caching
String cachedWeatherData = "";
String cachedCityName = "";
unsigned long lastWeatherUpdate = 0;
const unsigned long weatherUpdateInterval = 120000; // 2 minutes in ms

// Global variable for colon state
bool colonOn = true;

// Weather icons from UI editor
static const unsigned char image_arrow_down_bits[] = {0x04,0x04,0x04,0x04,0x15,0x0e,0x04};
static const unsigned char image_arrow_up_bits[] = {0x04,0x0e,0x15,0x04,0x04,0x04,0x04};
static const unsigned char image_Temperature_bits[] = {0x00,0x00,0x00,0x00,0x80,0x00,0x40,0x01,0x40,0x01,0x40,0x01,0x40,0x01,0x40,0x01,0x40,0x01,0x20,0x02,0xe0,0x03,0xe0,0x03,0xc0,0x01,0x00,0x00,0x00,0x00,0x00,0x00};
static const unsigned char image_weather_cloud_lightning_bolt_bits[] = {0x00,0x00,0x00,0xe0,0x03,0x00,0x10,0x04,0x00,0x08,0x08,0x00,0x0c,0x10,0x00,0x02,0x70,0x00,0x01,0x81,0x00,0x81,0x00,0x01,0xc2,0x00,0x01,0x64,0xfc,0x00,0xf0,0x01,0x00,0x80,0x01,0x00,0xc0,0x00,0x00,0x40,0x00,0x00,0x20,0x00,0x00,0x00,0x00,0x00};
static const unsigned char image_weather_cloud_rain_bits[] = {0x00,0x00,0x00,0xe0,0x03,0x00,0x10,0x04,0x00,0x08,0x08,0x00,0x0c,0x10,0x00,0x02,0x70,0x00,0x01,0x80,0x00,0x01,0x00,0x01,0x02,0x00,0x01,0xfc,0xff,0x00,0x80,0x08,0x00,0x44,0x44,0x00,0x22,0x21,0x00,0x89,0x14,0x00,0x44,0x02,0x00,0x00,0x01,0x00};
static const unsigned char image_weather_cloud_sunny_bits[] = {0x00,0x04,0x00,0x40,0x40,0x00,0x00,0x0e,0x00,0x80,0x31,0x00,0x90,0x20,0x01,0x40,0x40,0x00,0x40,0x40,0x00,0xe0,0x41,0x00,0x10,0x22,0x01,0x08,0x34,0x00,0x0c,0x0c,0x00,0x06,0x78,0x00,0x01,0xc0,0x00,0x01,0x80,0x00,0x01,0x80,0x00,0xfe,0x7f,0x00};
static const unsigned char image_weather_frost_bits[] = {0x80,0x00,0xc8,0x09,0x8c,0x18,0xce,0x39,0x90,0x04,0xa0,0x02,0xca,0x29,0x7f,0x7f,0xca,0x29,0xa0,0x02,0x90,0x04,0xce,0x39,0x8c,0x18,0xc8,0x09,0x80,0x00,0x00,0x00};
static const unsigned char image_weather_humidity_white_bits[] = {0x20,0x00,0x20,0x00,0x30,0x00,0x50,0x00,0x48,0x00,0x88,0x00,0x04,0x01,0x04,0x01,0x82,0x02,0x02,0x03,0x01,0x05,0x01,0x04,0x02,0x02,0x02,0x02,0x0c,0x01,0xf0,0x00};
static const unsigned char image_weather_sun_bits[] = {0x80,0x00,0x84,0x10,0x08,0x08,0xc0,0x01,0x31,0x46,0x12,0x24,0x08,0x08,0x08,0x08,0x08,0x08,0x12,0x24,0x31,0x46,0xc0,0x01,0x08,0x08,0x84,0x10,0x80,0x00,0x00,0x00};
static const unsigned char image_weather_wind_bits[] = {0x00,0x00,0x00,0x00,0x00,0x0c,0xc0,0x11,0x20,0x22,0x20,0x22,0x00,0x22,0x00,0x11,0xff,0x4c,0x00,0x00,0xb5,0x41,0x00,0x06,0x00,0x08,0x00,0x08,0x80,0x04,0x00,0x03};

// Initialize U8g2 for GP1287AI VFD
U8G2_GP1287AI_256X50_F_4W_HW_SPI u8g2(U8G2_R0, CS, U8X8_PIN_NONE, RESET);

// Function declarations
String getIpLocation();
String getWeatherData(float lat, float lon);
void displayWeatherAndTime(String jsonData, String cityName);
void initTime(long offset);

void setup() {
  // Initialize serial for debugging
  Serial.begin(115200);
  delay(1000);
  Serial.println("Starting VFD weather and time display...");

  // Initialize VFD display
  u8g2.begin();
  u8g2.setFontMode(1);
  u8g2.setBitmapMode(1); // Transparent as per UI editor

  // Connect to Wi-Fi
  Serial.print("Connecting to Wi-Fi...");
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("Connected!");

  // Fetch location from IP for lat/lon
  String ipData = getIpLocation();
  DynamicJsonDocument ipDoc(512);
  DeserializationError ipError = deserializeJson(ipDoc, ipData);
  if (!ipError) {
    float lat = ipDoc["lat"].as<float>();
    float lon = ipDoc["lon"].as<float>();
    cachedCityName = ipDoc["city"].as<String>();
    
    // Set weather URL dynamically for One Call API 3.0
    weatherUrl = "/data/3.0/onecall?lat=" + String(lat) + "&lon=" + String(lon) + "&exclude=minutely,hourly,alerts&appid=" + apiKey + "&units=metric";
    Serial.println("Weather URL: " + weatherUrl); // Debug
    
    // Fetch initial weather data and timezone
    cachedWeatherData = getWeatherData(lat, lon);
    DynamicJsonDocument doc(4096);
    DeserializationError error = deserializeJson(doc, cachedWeatherData);
    if (!error) {
      long timezoneOffset = doc["timezone_offset"].as<long>();
      initTime(timezoneOffset);
    } else {
      Serial.println("Initial weather JSON error: " + String(error.c_str()));
      initTime(-18000); // Fallback: UTC-5 (Ames, US, no DST)
    }
  } else {
    Serial.println("IP geolocation failed: " + String(ipError.c_str()));
    weatherUrl = "/data/3.0/onecall?lat=42.0345&lon=-93.6200&exclude=minutely,hourly,alerts&appid=" + apiKey + "&units=metric"; // Fallback: Ames, US
    Serial.println("Fallback Weather URL: " + weatherUrl); // Debug
    cachedCityName = "Ames";
    cachedWeatherData = getWeatherData(42.0345, -93.6200);
    DynamicJsonDocument doc(4096);
    DeserializationError error = deserializeJson(doc, cachedWeatherData);
    if (!error) {
      long timezoneOffset = doc["timezone_offset"].as<long>();
      initTime(timezoneOffset);
    } else {
      initTime(-18000); // Fallback: UTC-5
    }
  }
  lastWeatherUpdate = millis();
}

void loop() {
  // Update weather data every 2 minutes
  if (millis() - lastWeatherUpdate >= weatherUpdateInterval) {
    String ipData = getIpLocation();
    DynamicJsonDocument ipDoc(512);
    DeserializationError ipError = deserializeJson(ipDoc, ipData);
    float lat = 42.0345, lon = -93.6200; // Fallback: Ames, US
    if (!ipError) {
      lat = ipDoc["lat"].as<float>();
      lon = ipDoc["lon"].as<float>();
      cachedCityName = ipDoc["city"].as<String>();
      weatherUrl = "/data/3.0/onecall?lat=" + String(lat) + "&lon=" + String(lon) + "&exclude=minutely,hourly,alerts&appid=" + apiKey + "&units=metric";
      Serial.println("Weather URL: " + weatherUrl); // Debug
    }
    cachedWeatherData = getWeatherData(lat, lon);
    lastWeatherUpdate = millis();
  }

  // Update display every 100ms for smoother timing
  displayWeatherAndTime(cachedWeatherData, cachedCityName);
  delay(100);
}

String getIpLocation() {
  HTTPClient http;
  String payload = "";

  String fullUrl = "http://" + String(ipApiServer) + ipApiUrl;
  Serial.println("IP API URL: " + fullUrl); // Debug
  http.begin(fullUrl);

  int httpCode = http.GET();
  if (httpCode == HTTP_CODE_OK) {
    payload = http.getString();
    Serial.println("IP API response: " + payload); // Debug
  } else {
    Serial.println("IP API request failed with code: " + String(httpCode));
    payload = "Error";
  }

  http.end();
  return payload;
}

String getWeatherData(float lat, float lon) {
  HTTPClient http;
  String payload = "";
  int maxRetries = 3;
  int retryCount = 0;

  String fullUrl = "http://" + String(weatherServer) + weatherUrl;
  Serial.println("Attempting Weather API request: " + fullUrl); // Debug

  while (retryCount < maxRetries) {
    http.begin(fullUrl);
    int httpCode = http.GET();
    Serial.println("Weather API HTTP code: " + String(httpCode)); // Debug
    if (httpCode == HTTP_CODE_OK) {
      payload = http.getString();
      Serial.println("Weather API response: " + payload); // Debug
      break;
    } else {
      Serial.println("Weather API request failed with code: " + String(httpCode));
      payload = "Error";
      retryCount++;
      if (retryCount < maxRetries) {
        Serial.println("Retrying... Attempt " + String(retryCount + 1));
        delay(2000); // Wait 2 seconds before retry
      }
    }
    http.end();
  }

  return payload;
}

void initTime(long offset) {
  configTime(offset, 0, ntpServer);
  Serial.print("Syncing time with offset: ");
  Serial.println(offset);
  while (!time(nullptr)) {
    delay(1000);
    Serial.print(".");
  }
  Serial.println("Time synced!");
}

void displayWeatherAndTime(String jsonData, String cityName) {
  u8g2.clearBuffer();

  if (jsonData == "Error") {
    u8g2.setFont(u8g2_font_profont17_tr);
    u8g2.drawStr(1, 30, "API Error");
    u8g2.sendBuffer();
    return;
  }

  // Parse JSON
  DynamicJsonDocument doc(4096);
  DeserializationError error = deserializeJson(doc, jsonData);
  if (error) {
    u8g2.setFont(u8g2_font_profont17_tr);
    u8g2.drawStr(1, 30, String("JSON Error: " + String(error.c_str())).c_str());
    u8g2.sendBuffer();
    Serial.println("JSON parse error: " + String(error.c_str()));
    return;
  }

  // Extract weather data from One Call API 3.0
  float tempC = doc["current"]["temp"];
  float tempHighC = doc["daily"][0]["temp"]["max"];
  float tempLowC = doc["daily"][0]["temp"]["min"];
  float humidity = doc["current"]["humidity"];
  float windSpeedMs = doc["current"]["wind_speed"];
  const char* weatherMain = doc["current"]["weather"][0]["main"];

  // Convert to Fahrenheit and mph
  float tempF = tempC * 9.0 / 5.0 + 32;
  float tempHighF = tempHighC * 9.0 / 5.0 + 32;
  float tempLowF = tempLowC * 9.0 / 5.0 + 32;
  float windSpeedMph = windSpeedMs * 2.237;

  // Format strings: current temp with conditional decimal, others without
  char tempStr[8];
  if (tempF >= 0 && tempF < 100) {
    snprintf(tempStr, sizeof(tempStr), "%.1f", tempF); // e.g., 75.6
  } else {
    snprintf(tempStr, sizeof(tempStr), "%.0f", tempF); // e.g., 100, -5
  }
  char tempHighStr[8];
  snprintf(tempHighStr, sizeof(tempHighStr), "%.0f", tempHighF);
  char tempLowStr[8];
  snprintf(tempLowStr, sizeof(tempLowStr), "%.0f", tempLowF);
  char humidityStr[8];
  snprintf(humidityStr, sizeof(humidityStr), "%.0f%%", humidity);
  char windSpeedStr[8];
  snprintf(windSpeedStr, sizeof(windSpeedStr), "%.0f mph", windSpeedMph);

  // Debug temperature strings and positions
  Serial.println("tempF: " + String(tempF) + ", tempStr: " + String(tempStr));
  Serial.println("tempHighStr: " + String(tempHighStr));
  Serial.println("tempLowStr: " + String(tempLowStr));
  u8g2.setFont(u8g2_font_profont17_tr);
  Serial.println("Current temp width: " + String(u8g2.getStrWidth(tempStr)));
  u8g2.setFont(u8g2_font_profont11_tr);
  Serial.println("High temp width: " + String(u8g2.getStrWidth(tempHighStr)));
  Serial.println("High temp circle x: " + String(141 + u8g2.getStrWidth(tempHighStr) + 3));
  Serial.println("High temp circle y: 29");
  Serial.println("High temp F x: " + String(141 + u8g2.getStrWidth(tempHighStr) + 7));
  Serial.println("Low temp width: " + String(u8g2.getStrWidth(tempLowStr)));
  Serial.println("Low temp circle x: " + String(141 + u8g2.getStrWidth(tempLowStr) + 3));
  Serial.println("Low temp circle y: 40");
  Serial.println("Low temp F x: " + String(141 + u8g2.getStrWidth(tempLowStr) + 7));

  // Get time in 12-hour format
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) {
    u8g2.setFont(u8g2_font_profont17_tr);
    u8g2.drawStr(1, 30, "Time Error");
    u8g2.sendBuffer();
    return;
  }
  char hoursStr[3];
  strftime(hoursStr, sizeof(hoursStr), "%I", &timeinfo); // Hours without leading zero
  char minutesStr[3];
  strftime(minutesStr, sizeof(minutesStr), "%M", &timeinfo);
  char secondsStr[3];
  strftime(secondsStr, sizeof(secondsStr), "%S", &timeinfo);
  char ampmStr[3];
  strftime(ampmStr, sizeof(ampmStr), "%p", &timeinfo);
  char monthDayStr[7];
  strftime(monthDayStr, sizeof(monthDayStr), "%m %a", &timeinfo);
  char dayStr[3];
  strftime(dayStr, sizeof(dayStr), "%d", &timeinfo);

  // Get milliseconds for colon sync
  time_t now;
  time(&now);
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  long milliseconds = tv.tv_usec / 1000;
  colonOn = (milliseconds < 500); // On for 0-499ms, off for 500-999ms

  // Debug time and colon state
  Serial.println("Time: " + String(hoursStr) + ":" + String(minutesStr) + ":" + String(secondsStr) + "." + String(milliseconds) + " " + String(ampmStr));
  Serial.println("Colon state: " + String(colonOn ? "ON" : "OFF"));
  u8g2.setFont(u8g2_font_profont29_tr);
  int hoursWidth = u8g2.getStrWidth(hoursStr);
  int colonWidth = u8g2.getStrWidth(":");
  int minutesWidth = u8g2.getStrWidth(minutesStr);
  int secondsWidth = u8g2.getStrWidth(secondsStr);
  Serial.println("Hours width: " + String(hoursWidth));
  Serial.println("Colon width: " + String(colonWidth));
  Serial.println("Minutes width: " + String(minutesWidth));
  Serial.println("Seconds width: " + String(secondsWidth));

  // Select weather icon
  const unsigned char* weatherIcon;
  int iconWidth = 17, iconHeight = 16;
  if (strcmp(weatherMain, "Clear") == 0) {
    weatherIcon = image_weather_sun_bits;
    iconWidth = 15; iconHeight = 16;
    Serial.println("Selected sun icon");
  } else if (strcmp(weatherMain, "Clouds") == 0) {
    weatherIcon = image_weather_cloud_sunny_bits;
    Serial.println("Selected cloud sunny icon");
  } else if (strcmp(weatherMain, "Rain") == 0 || strcmp(weatherMain, "Drizzle") == 0) {
    weatherIcon = image_weather_cloud_rain_bits;
    Serial.println("Selected rain icon");
  } else if (strcmp(weatherMain, "Thunderstorm") == 0) {
    weatherIcon = image_weather_cloud_lightning_bolt_bits;
    Serial.println("Selected lightning icon");
  } else if (strcmp(weatherMain, "Snow") == 0) {
    weatherIcon = image_weather_frost_bits;
    iconWidth = 15; iconHeight = 16;
    Serial.println("Selected frost icon");
  } else {
    weatherIcon = image_weather_sun_bits;
    iconWidth = 15; iconHeight = 16;
    Serial.println("Selected fallback sun icon");
  }

  // Layout from updated UI editor
  u8g2.setFontMode(1);
  u8g2.setBitmapMode(1);

  // Draw time with synchronized blinking colons
  u8g2.setFont(u8g2_font_profont29_tr);
  int x = 59; // Base x-coordinate for time
  u8g2.drawStr(x, 22, hoursStr); // Hours
  x += hoursWidth + 2;
  if (colonOn) {
    u8g2.drawStr(x, 22, ":"); // First colon
  }
  x += colonWidth + 2;
  u8g2.drawStr(x, 22, minutesStr); // Minutes
  x += minutesWidth + 2;
  if (colonOn) {
    u8g2.drawStr(x, 22, ":"); // Second colon
  }
  x += colonWidth + 2;
  u8g2.drawStr(x, 22, secondsStr); // Seconds

  // Draw current temperature with reduced kerning around decimal
  u8g2.setFont(u8g2_font_profont17_tr);
  if (tempF >= 0 && tempF < 100) {
    // Split tempStr into integer, decimal point, and fractional digit
    char intPart[4];
    char decimalPoint[2] = ".";
    char fractionDigit[2];
    int dotIndex = String(tempStr).indexOf('.');
    strncpy(intPart, tempStr, dotIndex);
    intPart[dotIndex] = '\0';
    fractionDigit[0] = tempStr[dotIndex + 1]; // e.g., "6"
    fractionDigit[1] = '\0';
    // Draw parts with reduced kerning
    int kerning_adjustment = 1; // Pixels to reduce around decimal
    int tempX = 86;
    u8g2.drawUTF8(tempX, 43, intPart); // Integer part (e.g., "75")
    tempX += u8g2.getStrWidth(intPart) - kerning_adjustment;
    u8g2.drawUTF8(tempX, 43, decimalPoint); // Decimal point (e.g., ".")
    tempX += u8g2.getStrWidth(decimalPoint) - kerning_adjustment;
    u8g2.drawUTF8(tempX, 43, fractionDigit); // Fractional digit (e.g., "6")
    tempX += u8g2.getStrWidth(fractionDigit)+3;
    u8g2.drawCircle(tempX, 33, 2); // Degree circle
    u8g2.drawUTF8(tempX + 4, 43, "F"); // F
    // Debug kerning positions
    Serial.println("Current temp int part: " + String(intPart) + ", x: 86");
    Serial.println("Current temp decimal point x: " + String(86 + u8g2.getStrWidth(intPart) - kerning_adjustment));
    Serial.println("Current temp fraction digit: " + String(fractionDigit) + ", x: " + String(86 + u8g2.getStrWidth(intPart) + u8g2.getStrWidth(decimalPoint) - 2 * kerning_adjustment));
    Serial.println("Current temp degree circle x: " + String(86 + u8g2.getStrWidth(intPart) + u8g2.getStrWidth(decimalPoint) + u8g2.getStrWidth(fractionDigit) - 2 * kerning_adjustment));
    Serial.println("Current temp F x: " + String(86 + u8g2.getStrWidth(intPart) + u8g2.getStrWidth(decimalPoint) + u8g2.getStrWidth(fractionDigit) - 2 * kerning_adjustment + 4));
  } else {
    u8g2.drawUTF8(86, 43, tempStr); // e.g., "100", "-5"
    int tempX = 86 + u8g2.getStrWidth(tempStr);
    u8g2.drawCircle(tempX, 33, 2); // Degree circle
    u8g2.drawUTF8(tempX + 4, 43, "F"); // F
  }

  // Draw other elements
  u8g2.drawXBM(169, 30, iconWidth, iconHeight, weatherIcon); // Single weather icon
  u8g2.drawXBM(74, 30, 16, 16, image_Temperature_bits); // Temp icon
  u8g2.drawBox(56, 26, 21, 21); // Box around time
  u8g2.setDrawColor(2);
  u8g2.setFont(u8g2_font_profont17_tr);
  u8g2.drawStr(58, 42, ampmStr); // AM/PM
  u8g2.setDrawColor(1);
  u8g2.drawLine(58, 26, 184, 26); // Separator line

  // Draw high temperature (number, degree circle, F)
  u8g2.drawXBM(134, 29, 5, 7, image_arrow_up_bits); // High temp arrow
  u8g2.setFont(u8g2_font_profont11_tr);
  u8g2.drawUTF8(141, 36, tempHighStr); // Number
  int highTempX = 141 + u8g2.getStrWidth(tempHighStr) + 3;
  u8g2.drawCircle(highTempX, 29, 1); // Degree circle
  u8g2.drawUTF8(highTempX + 4, 36, "F"); // F

  // Draw low temperature (number, degree circle, F)
  u8g2.drawXBM(134, 40, 5, 7, image_arrow_down_bits); // Low temp arrow
  u8g2.drawUTF8(141, 47, tempLowStr); // Number
  int lowTempX = 141 + u8g2.getStrWidth(tempLowStr) + 3;
  u8g2.drawCircle(lowTempX, 40, 1); // Degree circle
  u8g2.drawUTF8(lowTempX + 4, 47, "F"); // F

  u8g2.drawFrame(3, 3, 50, 44); // Frame around date
  u8g2.drawBox(3, 3, 50, 13); // Box for month/day
  u8g2.setDrawColor(2);
  u8g2.setFont(u8g2_font_profont29_tr);
  u8g2.drawStr(12, 40, dayStr); // Day of month
  u8g2.setFont(u8g2_font_profont12_tr);
  u8g2.drawStr(10, 14, monthDayStr); // Month and day of week
  u8g2.setDrawColor(1);
  u8g2.drawXBM(197, 15, 11, 16, image_weather_humidity_white_bits); // Humidity icon
  u8g2.setFont(u8g2_font_profont15_tr);
  u8g2.drawStr(191, 12, cityName.c_str()); // Location
  u8g2.drawStr(216, 28, humidityStr); // Humidity with %
  u8g2.drawStr(216, 45, windSpeedStr); // Wind speed with mph
  u8g2.drawXBM(195, 32, 15, 16, image_weather_wind_bits); // Wind icon

  u8g2.sendBuffer();
}