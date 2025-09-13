#include <Arduino.h>
#include <U8g2lib.h>
#include <SPI.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <time.h>
#include <Preferences.h>  // For NVS storage
#include <WebServer.h>    // For config portal

// SPI pin definitions for WeAct ESP32-C3 Core Board
#define MOSI 6   // GPIO6 (VSPI MOSI)
#define SCK  4   // GPIO4 (VSPI SCK)
#define CS   7   // GPIO7
#define RESET 20 // GPIO20

// OpenWeatherMap API details
const char* weatherServer = "api.openweathermap.org";
String apiKey; // Loaded from preferences
String weatherUrl; // Set dynamically after location setup

// IP Geolocation API (ipapi.co) - Fallback if no ZIP
const char* ipApiServer = "ipapi.co";
const String ipApiUrl = "/json/";

// NTP server
const char* ntpServer = "pool.ntp.org";

// Config portal
WebServer server(80);
bool inConfigMode = false;
Preferences prefs;

// Global variables for weather caching
String cachedWeatherData = "";
String cachedCityName = "";
unsigned long lastWeatherUpdate = 0;
const unsigned long weatherUpdateInterval = 120000; // 2 minutes in ms

// Global variable for colon state
bool colonOn = true;

// Global variables for city name scrolling
int cityX = 191; // Starting x-position for city name
unsigned long phaseStartTime = 0;
int scrollPhase = 0; // 0: static, 1: scrolling
int cityWidth = 0; // Will store width of city name
const unsigned long staticDelay = 5000; // Hold static for 5 seconds
const unsigned long scrollLeftDuration = 15000; // Scroll left for 8 seconds (slower)
const unsigned long scrollRightDuration = 5000; // Scroll right for 5 seconds
const unsigned long scrollDelay = scrollLeftDuration + scrollRightDuration; // Total scroll time
const unsigned long cycleTime = staticDelay + scrollDelay; // Total cycle 18 seconds

// Weather icons from UI editor (unchanged)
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

// Initialize U8g2 for GP1287AI VFD with 180-degree rotation
U8G2_GP1287AI_256X50_F_4W_HW_SPI u8g2(U8G2_R2, CS, U8X8_PIN_NONE, RESET);

// Function to generate AP HTML with pre-filled values
String getApHtmlPage() {
  prefs.begin("config", true); // Read-only
  String savedSsid = prefs.getString("ssid", "");
  String savedPass = prefs.getString("pass", "");
  String savedZip = prefs.getString("zip", "");
  String savedApiKey = prefs.getString("apiKey", "");
  prefs.end();

  String html = R"rawliteral(
<!DOCTYPE html>
<html>
<head><title>VFD Clock Setup</title></head>
<body>
<h1>Configure WiFi and Location</h1>
<p>Enter your home WiFi details and optional settings.</p>
<form action="/save" method="POST">
  SSID: <input type="text" name="ssid" value=")rawliteral" + savedSsid + R"rawliteral(" required><br><br>
  Password: <input type="password" name="pass" value=")rawliteral" + savedPass + R"rawliteral(" required><br><br>
  ZIP Code (optional): <input type="text" name="zip" value=")rawliteral" + savedZip + R"rawliteral(" placeholder="e.g., 12345"><br><br>
  OpenWeatherMap API Key (optional): <input type="text" name="apiKey" value=")rawliteral" + savedApiKey + R"rawliteral(" placeholder="e.g., 32-char key"><br><br>
  <input type="submit" value="Save and Reboot">
</form>
<p>After saving, the device will reboot and connect to your WiFi.</p>
</body>
</html>
)rawliteral";
  return html;
}

// Function to generate WiFi config HTML with pre-filled values
String getWifiHtmlPage() {
  prefs.begin("config", true); // Read-only
  String savedZip = prefs.getString("zip", "");
  String savedApiKey = prefs.getString("apiKey", "");
  prefs.end();

  String html = R"rawliteral(
<!DOCTYPE html>
<html>
<head><title>VFD Clock Settings</title></head>
<body>
<h1>Update Location and API Key</h1>
<p>Update the ZIP code and/or OpenWeatherMap API key.</p>
<form action="/save-config" method="POST">
  ZIP Code (optional): <input type="text" name="zip" value=")rawliteral" + savedZip + R"rawliteral(" placeholder="e.g., 12345"><br><br>
  OpenWeatherMap API Key (optional): <input type="text" name="apiKey" value=")rawliteral" + savedApiKey + R"rawliteral(" placeholder="e.g., 32-char key"><br><br>
  <input type="submit" value="Save and Reboot">
</form>
<p>After saving, the device will reboot to apply changes.</p>
</body>
</html>
)rawliteral";
  return html;
}

// Function declarations
void setupConfigPortal();
void fetchLocationFromZip(String zip);
void fetchLocationFromIP();
void displayConfigScreen();
void displayIpAddress(String ip);
String getIpLocation();
String getWeatherData(float lat, float lon);
void displayWeatherAndTime(String jsonData, String cityName);
void initTime(long offset);

void setup() {
  // Initialize serial for debugging
  Serial.begin(115200);
  delay(1000);
  Serial.println("Starting VFD weather and time display...");

  // Initialize NVS for initial loads
  prefs.begin("config", false);
  apiKey = prefs.getString("apiKey", ""); // Load or empty

  // Initialize VFD display
  u8g2.begin();
  u8g2.setFontMode(1);
  u8g2.setBitmapMode(1); // Transparent as per UI editor

  // Load saved WiFi credentials
  String savedSsid = prefs.getString("ssid", "");
  String savedPass = prefs.getString("pass", "");
  prefs.end(); // Close after loading initial config

  // Try to connect to saved WiFi if credentials exist
  if (savedSsid.length() > 0 && savedPass.length() > 0) {
    Serial.print("Trying to connect to saved WiFi: ");
    Serial.println(savedSsid);
    WiFi.begin(savedSsid.c_str(), savedPass.c_str());
    unsigned long startAttemptTime = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - startAttemptTime < 15000) { // 15s timeout
      delay(500);
      Serial.print(".");
    }
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nConnected to WiFi!");
    Serial.print("IP address: ");
    String ip = WiFi.localIP().toString();
    Serial.println(ip);

    // Display IP address for 2 seconds
    displayIpAddress(ip);

    // Setup config routes for WiFi mode
    server.on("/config", []() {
      server.send(200, "text/html", getWifiHtmlPage());
    });
    server.on("/save-config", HTTP_POST, []() {
      String zip = server.arg("zip");
      String newApiKey = server.arg("apiKey");
      Serial.println("Saving config: ZIP=" + zip + ", APIKey=" + (newApiKey.length() > 0 ? "****" : "empty"));
      prefs.begin("config", false);
      prefs.putString("zip", zip);
      if (zip.length() > 0) {
        prefs.remove("lat");
        prefs.remove("lon");
        prefs.remove("city");
      }
      prefs.putString("apiKey", newApiKey);
      delay(100); // Ensure NVS write
      prefs.end();
      server.send(200, "text/html", "<h1>Settings Saved! Rebooting in 3 seconds...</h1><p>Refresh after reboot.</p>");
      delay(3000);
      ESP.restart();
    });
    server.begin();
    Serial.println("Config server started at http://" + ip + "/config");

    delay(2000); // Allow network to settle before HTTP requests

    // Fetch or use cached location
    prefs.begin("config", true); // Read-only
    String savedZip = prefs.getString("zip", "");
    float savedLat = prefs.getFloat("lat", 0.0);
    prefs.end();

    if (savedLat == 0.0) {  // No cached lat, fetch now
      if (savedZip.length() > 0) {
        Serial.println("Fetching location from ZIP: " + savedZip);
        fetchLocationFromZip(savedZip);
      } else {
        Serial.println("No ZIP, fetching from IP");
        fetchLocationFromIP();
      }
    } else {
      Serial.println("Using cached location");
    }

    // Load cached lat/lon/city
    prefs.begin("config", true); // Read-only
    float lat = prefs.getFloat("lat", 42.0345);  // Ames fallback
    float lon = prefs.getFloat("lon", -93.6200);
    cachedCityName = prefs.getString("city", "Ames");
    prefs.end();

    // Initialize scrolling phase
    phaseStartTime = millis();

    // Set weather URL
    weatherUrl = "/data/3.0/onecall?lat=" + String(lat) + "&lon=" + String(lon) + "&exclude=minutely,hourly,alerts&appid=" + apiKey + "&units=metric";
    Serial.println("Weather URL: " + weatherUrl);

    // Fetch initial weather and timezone
    cachedWeatherData = getWeatherData(lat, lon);
    JsonDocument doc;  // Updated to JsonDocument
    DeserializationError error = deserializeJson(doc, cachedWeatherData);
    if (!error) {
      long timezoneOffset = doc["timezone_offset"].as<long>();
      initTime(timezoneOffset);
    } else {
      Serial.println("Initial weather JSON error: " + String(error.c_str()));
      initTime(-18000); // Fallback: UTC-5
    }
    lastWeatherUpdate = millis();
  } else {
    Serial.println("\nWiFi connection failed or no credentials...");
    inConfigMode = true;
    setupConfigPortal();
  }
}

void displayIpAddress(String ip) {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_profont12_tr);
  String displayText = "IP: " + ip;
  int textWidth = u8g2.getStrWidth(displayText.c_str());
  int textX = (256 - textWidth) / 2; // Center on 256px display
  u8g2.drawStr(textX, 30, displayText.c_str());
  u8g2.sendBuffer();
  delay(2000); // Display for 2 seconds
}

void loop() {
  if (inConfigMode) {
    server.handleClient();
    displayConfigScreen();  // Simple display message in config mode
    delay(100);
  } else {
    server.handleClient(); // Handle /config requests
    // Update weather data every 2 minutes (location is cached, no refetch)
    if (millis() - lastWeatherUpdate >= weatherUpdateInterval) {
      prefs.begin("config", true);
      float lat = prefs.getFloat("lat", 42.0345);
      float lon = prefs.getFloat("lon", -93.6200);
      cachedCityName = prefs.getString("city", "Ames");
      prefs.end();
      cachedWeatherData = getWeatherData(lat, lon);
      lastWeatherUpdate = millis();
    }

    // Update display every 100ms for smoother timing
    displayWeatherAndTime(cachedWeatherData, cachedCityName);
    delay(100);
  }
}

void setupConfigPortal() {
  // Start AP
  WiFi.softAP("VFD-Clock-Setup");
  Serial.print("AP IP address: ");
  Serial.println(WiFi.softAPIP());

  // Setup web server routes
  server.on("/", []() {
    server.send(200, "text/html", getApHtmlPage());
  });

  server.on("/save", HTTP_POST, []() {
    String ssid = server.arg("ssid");
    String pass = server.arg("pass");
    String zip = server.arg("zip");
    String newApiKey = server.arg("apiKey");
    Serial.println("Saving config: SSID=" + ssid + ", ZIP=" + zip + ", APIKey=" + (newApiKey.length() > 0 ? "****" : "empty"));
    prefs.begin("config", false);
    prefs.putString("ssid", ssid);
    prefs.putString("pass", pass);
    prefs.putString("zip", zip);
    prefs.putString("apiKey", newApiKey);
    delay(100); // Ensure NVS write
    prefs.end();

    server.send(200, "text/html", "<h1>Configuration Saved! Rebooting in 3 seconds...</h1><p>Connect to your WiFi and refresh if needed.</p>");
    delay(3000);
    ESP.restart();
  });

  server.begin();
  Serial.println("Config portal started. Connect to 'VFD-Clock-Setup' and go to https://192.168.4.1");
}

void fetchLocationFromZip(String zip) {
  HTTPClient http;
  String geoUrl = "http://" + String(weatherServer) + "/geo/1.0/zip?zip=" + zip + ",US&appid=" + apiKey;
  http.begin(geoUrl);
  int httpCode = http.GET();
  if (httpCode == HTTP_CODE_OK) {
    String geoData = http.getString();
    JsonDocument geoDoc;  // Updated to JsonDocument
    DeserializationError geoError = deserializeJson(geoDoc, geoData);
    if (!geoError) {
      float lat = geoDoc["lat"].as<float>();
      float lon = geoDoc["lon"].as<float>();
      String city = geoDoc["name"].as<String>();
      prefs.begin("config", false);
      prefs.putFloat("lat", lat);
      prefs.putFloat("lon", lon);
      prefs.putString("city", city);
      delay(100); // Ensure NVS write
      prefs.end();
      cachedCityName = city;
      Serial.println("ZIP location: " + city + " (" + String(lat) + ", " + String(lon) + ")");
      http.end();
      return;
    }
  }
  Serial.println("ZIP fetch failed, falling back to IP");
  http.end();
  fetchLocationFromIP();
}

void fetchLocationFromIP() {
  String ipData = getIpLocation();
  JsonDocument ipDoc;  // Updated to JsonDocument
  DeserializationError ipError = deserializeJson(ipDoc, ipData);
  if (!ipError) {
    float lat = ipDoc["latitude"].as<float>();
    float lon = ipDoc["longitude"].as<float>();
    String city = ipDoc["city"].as<String>();
    prefs.begin("config", false);
    prefs.putFloat("lat", lat);
    prefs.putFloat("lon", lon);
    prefs.putString("city", city);
    delay(100); // Ensure NVS write
    prefs.end();
    cachedCityName = city;
    Serial.println("IP location: " + city + " (" + String(lat) + ", " + String(lon) + ")");
  } else {
    Serial.println("IP fetch failed, using Ames fallback");
    prefs.begin("config", false);
    prefs.putFloat("lat", 42.0345);
    prefs.putFloat("lon", -93.6200);
    prefs.putString("city", "Ames");
    delay(100); // Ensure NVS write
    prefs.end();
    cachedCityName = "Ames";
  }
}

void displayConfigScreen() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_profont17_tr);
  u8g2.drawStr(1, 15, "Config Mode");
  u8g2.setFont(u8g2_font_profont12_tr);
  int urlWidth = u8g2.getStrWidth("https://192.168.4.1");
  int urlX = (256 - urlWidth) / 2; // Center on 256px display
  u8g2.drawStr(urlX, 35, "https://192.168.4.1");
  u8g2.sendBuffer();
}

String getIpLocation() {
  HTTPClient http;
  String payload = "";
  String fullUrl = "https://" + String(ipApiServer) + ipApiUrl;
  http.begin(fullUrl);
  int httpCode = http.GET();
  if (httpCode == HTTP_CODE_OK) {
    payload = http.getString();
  } else {
    Serial.println("IP API failed: " + String(httpCode));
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
  while (retryCount < maxRetries) {
    http.begin(fullUrl);
    int httpCode = http.GET();
    if (httpCode == HTTP_CODE_OK) {
      payload = http.getString();
      break;
    } else {
      payload = "Error";
      retryCount++;
      if (retryCount < maxRetries) {
        delay(2000);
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
  JsonDocument doc;  // Updated to JsonDocument
  DeserializationError error = deserializeJson(doc, jsonData);
  if (error) {
    u8g2.setFont(u8g2_font_profont17_tr);
    u8g2.drawStr(1, 30, String("JSON Error: " + String(error.c_str())).c_str());
    u8g2.sendBuffer();
    Serial.println("JSON parse error: " + String(error.c_str()));
    return;
  }

  // Extract weather data
  float tempC = doc["current"]["temp"];
  float tempHighC = doc["daily"][0]["temp"]["max"];
  float tempLowC = doc["daily"][0]["temp"]["min"];
  float humidity = doc["current"]["humidity"];
  float windSpeedMs = doc["current"]["wind_speed"];
  const char* weatherMain = doc["current"]["weather"][0]["main"];
  String dailySummary = doc["daily"][0]["summary"].as<String>();

  // Combine city name and daily summary
  String displayText = cityName + ", " + dailySummary;

  // Convert to Fahrenheit and mph
  float tempF = tempC * 9.0 / 5.0 + 32;
  float tempHighF = tempHighC * 9.0 / 5.0 + 32;
  float tempLowF = tempLowC * 9.0 / 5.0 + 32;
  float windSpeedMph = windSpeedMs * 2.237;

  // Format strings
  char tempStr[8];
  if (tempF >= 0 && tempF < 100) {
    snprintf(tempStr, sizeof(tempStr), "%.1f", tempF);
  } else {
    snprintf(tempStr, sizeof(tempStr), "%.0f", tempF);
  }
  char tempHighStr[8];
  snprintf(tempHighStr, sizeof(tempHighStr), "%.0f", tempHighF);
  char tempLowStr[8];
  snprintf(tempLowStr, sizeof(tempLowStr), "%.0f", tempLowF);
  char humidityStr[8];
  snprintf(humidityStr, sizeof(humidityStr), "%.0f%%", humidity);
  char windSpeedStr[8];
  snprintf(windSpeedStr, sizeof(windSpeedStr), "%.0fmph", windSpeedMph);

  // Get time
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) {
    u8g2.setFont(u8g2_font_profont17_tr);
    u8g2.drawStr(1, 30, "Time Error");
    u8g2.sendBuffer();
    return;
  }
  char hoursStr[3];
  strftime(hoursStr, sizeof(hoursStr), "%I", &timeinfo);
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

  // Colon sync
  time_t now;
  time(&now);
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  long milliseconds = tv.tv_usec / 1000;
  colonOn = (milliseconds < 500);

  u8g2.setFont(u8g2_font_profont29_tr);
  int hoursWidth = u8g2.getStrWidth(hoursStr);
  int colonWidth = u8g2.getStrWidth(":");
  int minutesWidth = u8g2.getStrWidth(minutesStr);
  int secondsWidth = u8g2.getStrWidth(secondsStr);

  // Weather icon
  const unsigned char* weatherIcon;
  int iconWidth = 17, iconHeight = 16;
  if (strcmp(weatherMain, "Clear") == 0) {
    weatherIcon = image_weather_sun_bits;
    iconWidth = 15; iconHeight = 16;
  } else if (strcmp(weatherMain, "Clouds") == 0) {
    weatherIcon = image_weather_cloud_sunny_bits;
  } else if (strcmp(weatherMain, "Rain") == 0 || strcmp(weatherMain, "Drizzle") == 0) {
    weatherIcon = image_weather_cloud_rain_bits;
  } else if (strcmp(weatherMain, "Thunderstorm") == 0) {
    weatherIcon = image_weather_cloud_lightning_bolt_bits;
  } else if (strcmp(weatherMain, "Snow") == 0) {
    weatherIcon = image_weather_frost_bits;
    iconWidth = 15; iconHeight = 16;
  } else {
    weatherIcon = image_weather_sun_bits;
    iconWidth = 15; iconHeight = 16;
  }

  // Draw everything except city name
  u8g2.setFontMode(1);
  u8g2.setBitmapMode(1);

  int x = 59;
  u8g2.setFont(u8g2_font_profont29_tr);
  u8g2.drawStr(x, 22, hoursStr);
  x += hoursWidth + 2;
  if (colonOn) u8g2.drawStr(x, 22, ":");
  x += colonWidth + 2;
  u8g2.drawStr(x, 22, minutesStr);
  x += minutesWidth + 2;
  if (colonOn) u8g2.drawStr(x, 22, ":");
  x += colonWidth + 2;
  u8g2.drawStr(x, 22, secondsStr);

  u8g2.setFont(u8g2_font_profont17_tr);
  if (tempF >= 0 && tempF < 100) {
    char intPart[4];
    char decimalPoint[2] = ".";
    char fractionDigit[2];
    int dotIndex = String(tempStr).indexOf('.');
    strncpy(intPart, tempStr, dotIndex);
    intPart[dotIndex] = '\0';
    fractionDigit[0] = tempStr[dotIndex + 1];
    fractionDigit[1] = '\0';
    int kerning_adjustment = 1;
    int tempX = 86;
    u8g2.drawUTF8(tempX, 43, intPart);
    tempX += u8g2.getStrWidth(intPart) - kerning_adjustment;
    u8g2.drawUTF8(tempX, 43, decimalPoint);
    tempX += u8g2.getStrWidth(decimalPoint) - kerning_adjustment;
    u8g2.drawUTF8(tempX, 43, fractionDigit);
    tempX += u8g2.getStrWidth(fractionDigit) + 3;
    u8g2.drawCircle(tempX, 33, 2);
    u8g2.drawUTF8(tempX + 4, 43, "F");
  } else {
    u8g2.drawUTF8(86, 43, tempStr);
    int tempX = 86 + u8g2.getStrWidth(tempStr);
    u8g2.drawCircle(tempX, 33, 2);
    u8g2.drawUTF8(tempX + 4, 43, "F");
  }

  u8g2.drawXBM(169, 30, iconWidth, iconHeight, weatherIcon);
  u8g2.drawXBM(74, 30, 16, 16, image_Temperature_bits);
  u8g2.drawBox(56, 26, 21, 21);
  u8g2.setDrawColor(2);
  u8g2.setFont(u8g2_font_profont17_tr);
  u8g2.drawStr(58, 42, ampmStr);
  u8g2.setDrawColor(1);
  u8g2.drawLine(58, 26, 184, 26);

  u8g2.drawXBM(134, 29, 5, 7, image_arrow_up_bits);
  u8g2.setFont(u8g2_font_profont11_tr);
  u8g2.drawUTF8(141, 36, tempHighStr);
  int highTempX = 141 + u8g2.getStrWidth(tempHighStr) + 3;
  u8g2.drawCircle(highTempX, 29, 1);
  u8g2.drawUTF8(highTempX + 4, 36, "F");

  u8g2.drawXBM(134, 40, 5, 7, image_arrow_down_bits);
  u8g2.drawUTF8(141, 47, tempLowStr);
  int lowTempX = 141 + u8g2.getStrWidth(tempLowStr) + 3;
  u8g2.drawCircle(lowTempX, 40, 1);
  u8g2.drawUTF8(lowTempX + 4, 47, "F");

  u8g2.drawFrame(3, 3, 50, 44);
  u8g2.drawBox(3, 3, 50, 13);
  u8g2.setDrawColor(2);
  u8g2.setFont(u8g2_font_profont29_tr);
  u8g2.drawStr(12, 40, dayStr);
  u8g2.setFont(u8g2_font_profont12_tr);
  u8g2.drawStr(10, 14, monthDayStr);
  u8g2.setDrawColor(1);
  u8g2.drawXBM(197, 15, 11, 16, image_weather_humidity_white_bits);
  u8g2.setFont(u8g2_font_profont15_tr);

  // Scroll city name with daily summary if too long, with masking
  cityWidth = u8g2.getStrWidth(displayText.c_str());
  if (cityWidth > 65) { // Available width from x=191 to x=256
    unsigned long elapsed = millis() - phaseStartTime;
    if (elapsed > cycleTime) {
      phaseStartTime = millis();
      scrollPhase = 0;
      cityX = 191;
    } else if (elapsed < staticDelay) {
      // Static phase: hold at start (end may be cut off)
      scrollPhase = 0;
      cityX = 191;
    } else {
      // Scroll phase: split into left scroll and right scroll-in
      scrollPhase = 1;
      float scrollProgress = (elapsed - staticDelay) / (float)scrollDelay; // 0 to 1
      if (elapsed < staticDelay + scrollLeftDuration) {
        // Scroll left (8s): from 191 to 191 - cityWidth
        float leftProgress = (elapsed - staticDelay) / (float)scrollLeftDuration; // 0 to 1
        cityX = 191 - (cityWidth * leftProgress);
        if (cityX < 191 - cityWidth) {
          cityX = 191 - cityWidth; // Clamp at fully offscreen
        }
      } else {
        // Scroll in from right (5s): from 256 to 191
        float rightProgress = (elapsed - staticDelay - scrollLeftDuration) / (float)scrollRightDuration; // 0 to 1
        cityX = 256 - ((256 - 191) * rightProgress);
        if (cityX < 191) {
          cityX = 191; // Clamp at starting position
        }
      }
    }
  } else {
    // Short name: static, no scrolling
    cityX = 191;
  }

  // Mask city name to prevent overlap (clip to x=191 to x=256)
  u8g2.setClipWindow(191, 0, 256, 50);
  u8g2.drawStr(cityX, 12, displayText.c_str());
  u8g2.setClipWindow(0, 0, u8g2.getDisplayWidth(), u8g2.getDisplayHeight()); // Disable clipping

  u8g2.drawStr(216, 28, humidityStr);
  u8g2.drawStr(216, 45, windSpeedStr);
  u8g2.drawXBM(195, 32, 15, 16, image_weather_wind_bits);

  u8g2.sendBuffer();
}