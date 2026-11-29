#include "portal.h"

#include <DNSServer.h>
#include <WebServer.h>
#include <WiFi.h>

#include "diag.h"
#include "net.h"
#include "status.h"

namespace {

WebServer server(80);
DNSServer dns;
bool dnsRunning = false;
Settings g_current;
uint32_t g_restartAt = 0;

// Minute of day <-> "HH:MM" for <input type=time>.
String hhmm(int m) {
  char b[6];
  snprintf(b, sizeof(b), "%02d:%02d", m / 60, m % 60);
  return b;
}

int parseHhmm(const String& v, int fallback) {
  int c = v.indexOf(':');
  if (c < 1) return fallback;
  int h = v.substring(0, c).toInt(), m = v.substring(c + 1).toInt();
  if (h < 0 || h > 23 || m < 0 || m > 59) return fallback;
  return h * 60 + m;
}

String esc(const String& in) {
  String out;
  out.reserve(in.length() + 8);
  for (char c : in) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '"': out += "&quot;"; break;
      default: out += c;
    }
  }
  return out;
}

const char* PAGE_HEAD = R"html(<!DOCTYPE html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>VFD Clock</title><style>
body{font-family:system-ui,sans-serif;max-width:460px;margin:20px auto;padding:0 14px;background:#111;color:#eee}
h1{font-size:1.4em;color:#5fd4c4}h2{font-size:1.05em;margin-top:1.6em;color:#9cc}
label{display:block;margin:.8em 0 .2em}input{width:100%;box-sizing:border-box;padding:8px;font-size:1em;
background:#222;color:#eee;border:1px solid #444;border-radius:4px}small{color:#999}
button{margin-top:1.4em;width:100%;padding:12px;font-size:1.05em;background:#2a8f82;color:#fff;border:0;border-radius:4px}
table{width:100%;font-size:.9em;border-collapse:collapse}td{padding:3px 0;border-bottom:1px solid #222}td:first-child{color:#999}
</style></head><body>)html";

void addRow(String& html, const char* k, const String& v) {
  html += "<tr><td>";
  html += k;
  html += "</td><td>";
  html += esc(v);
  html += "</td></tr>";
}

void handleRoot() {
  SysStatus s = status::snapshot();
  diag::ResetInfo rst = diag::lastReset();
  String h;
  h.reserve(6000);
  h += PAGE_HEAD;
  h += "<h1>VFD Clock settings</h1><form method='POST' action='/save'>";

  h += "<h2>WiFi</h2>";
  if (!s.wifiConnected && s.portalReason[0]) {
    h += "<p style='color:#f96'>" + esc(s.portalReason) + "</p>";
  }
  h += "<label>Network name (SSID)</label><input name='ssid' list='nearby' autocomplete='off' required value=\"" +
       esc(g_current.ssid) + "\"><datalist id='nearby'>";
  for (int i = 0; i < s.nearbyCount; i++) h += "<option value=\"" + esc(s.nearby[i]) + "\">";
  h += "</datalist>";
  if (s.nearbyCount) {
    h += "<small>Nearby (2.4 GHz): ";
    for (int i = 0; i < s.nearbyCount; i++) {
      if (i) h += ", ";
      h += esc(s.nearby[i]);
    }
    h += "</small>";
  }
  h += "<label>Password</label><input name='pass' type='password' placeholder='";
  h += g_current.pass.length() ? "(saved - leave blank to keep)" : "(none saved)";
  h += "'><label style='display:flex;gap:8px;align-items:center'><input type='checkbox' name='open' value='1' "
       "style='width:auto'";
  if (g_current.ssid.length() && g_current.pass.isEmpty()) h += " checked";
  h += ">Open network (no password)</label>";

  // The saved key never goes into the page: only its last 4 characters, as a hint.
  String keyHint = "paste your key";
  if (g_current.apiKey.length() > 4) {
    keyHint = "saved, ends in " + esc(g_current.apiKey.substring(g_current.apiKey.length() - 4)) +
              " (blank keeps it)";
  }
  h += "<h2>Weather</h2><label>OpenWeatherMap API key (One Call 3.0)</label><input name='apiKey' "
       "autocomplete='off' placeholder='" + keyHint + "'>";
  h += "<label>ZIP code</label><input name='zip' placeholder='blank = locate by IP' value=\"" + esc(g_current.zip) +
       "\"><small>US ZIP, or ZIP,CC for other countries (e.g. SW1A,GB).</small>";

  h += "<h2>Brightness</h2>";
  h += "<label>Day (0-255)</label><input name='day' type='number' min='0' max='255' value='" +
       String(g_current.dayBrightness) + "'>";
  h += "<label>Night (0-255)</label><input name='night' type='number' min='0' max='255' value='" +
       String(g_current.nightBrightness) + "'>";
  h += "<label>Sunrise offset (minutes)</label><input name='sunrise' type='number' min='-720' max='720' value='" +
       String(g_current.sunriseOffsetMin) + "'>";
  h += "<label>Sunset offset (minutes)</label><input name='sunset' type='number' min='-720' max='720' value='" +
       String(g_current.sunsetOffsetMin) + "'>";
  h += "<small>Positive delays the change, negative makes it happen earlier.</small>";
  h += "<h2>Clock</h2><label>Style</label><select name='face' style='width:100%;padding:8px;font-size:1em;"
       "background:#222;color:#eee;border:1px solid #444;border-radius:4px'>";
  h += String("<option value='0'") + (g_current.clockFace == 0 ? " selected" : "") + ">Geometric</option>";
  h += String("<option value='1'") + (g_current.clockFace == 1 ? " selected" : "") + ">Flip cards</option></select>";
  h += "<label>Night screen from</label><input name='nightStart' type='time' value='" +
       hhmm(g_current.nightStartMin) + "'>";
  h += "<label>Night screen until</label><input name='nightEnd' type='time' value='" + hhmm(g_current.nightEndMin) +
       "'><small>Between these times only a dim clock shows.</small>";
  h += "<label>Morning briefing</label><select name='morningLen' style='width:100%;padding:8px;font-size:1em;"
       "background:#222;color:#eee;border:1px solid #444;border-radius:4px'>";
  {
    const int lens[] = {0, 30, 60, 90, 120, 180, 240, 360};
    const char* names[] = {"Off", "30 minutes", "1 hour", "1.5 hours", "2 hours", "3 hours", "4 hours",
                           "6 hours"};
    for (int i = 0; i < 8; i++) {
      h += String("<option value='") + lens[i] + "'" + (g_current.morningLenMin == lens[i] ? " selected" : "") +
           ">" + names[i] + "</option>";
    }
  }
  h += "</select><small>How long the morning briefing is the main screen once night ends.</small>";
  h += "<button type='submit'>Save and restart</button></form>";

  h += "<h2>Status</h2><table>";
  addRow(h, "WiFi", s.wifiConnected ? String(s.ip) + " (" + s.rssi + " dBm)" : String("not connected"));
  addRow(h, "Internet", s.internetOk ? "ok" : "no");
  addRow(h, "Clock", s.timeValid ? "synced" : "not synced");
  addRow(h, "Location", s.city[0] ? s.city : "unknown");
  addRow(h, "Weather", s.weather.valid ? String(s.weather.tempF, 1) + " F, " + s.weather.main : String("none"));
  if (s.weatherError[0]) addRow(h, "Weather error", s.weatherError);
  addRow(h, "Uptime", String(millis() / 60000) + " min");
  addRow(h, "Last reset", String(rst.name) + " - " + rst.meaning);
  addRow(h, "Brownouts / crashes", String(diag::brownoutCount()) + " / " + diag::crashCount() + " (of " +
                                       diag::bootCount() + " boots)");
  addRow(h, "Free heap", String(ESP.getFreeHeap()) + " bytes");
  h += "</table></body></html>";
  server.send(200, "text/html", h);
}

void handleSave() {
  Settings n = g_current;
  n.ssid = server.arg("ssid");
  n.ssid.trim();
  String pass = server.arg("pass");
  if (server.hasArg("open")) {
    n.pass = "";
  } else if (pass.length()) {
    n.pass = pass;
  }  // blank = keep the saved password, even if the network name changed
  String key = server.arg("apiKey");
  key.trim();
  if (key.length()) n.apiKey = key;  // blank = keep the saved key
  n.zip = server.arg("zip");
  n.zip.trim();
  n.dayBrightness = config::clampBrightness(server.arg("day").toInt());
  n.nightBrightness = config::clampBrightness(server.arg("night").toInt());
  n.sunriseOffsetMin = config::clampOffsetMinutes(server.arg("sunrise").toInt());
  n.sunsetOffsetMin = config::clampOffsetMinutes(server.arg("sunset").toInt());
  if (server.hasArg("face")) n.clockFace = constrain(server.arg("face").toInt(), 0, 1);
  n.nightStartMin = parseHhmm(server.arg("nightStart"), n.nightStartMin);
  n.nightEndMin = parseHhmm(server.arg("nightEnd"), n.nightEndMin);
  if (server.hasArg("morningLen")) n.morningLenMin = constrain(server.arg("morningLen").toInt(), 0, 720);

  if (n.ssid.isEmpty()) {
    server.send(400, "text/plain", "Network name is required");
    return;
  }

  // A different ZIP (or a key that now makes ZIP lookup possible) means the cached location is stale.
  if (n.zip != g_current.zip || (n.zip.length() && n.apiKey != g_current.apiKey)) config::clearLocation();
  config::save(n);
  Serial.printf("[portal] saved: ssid=\"%s\" pass=%s zip=\"%s\" key=%s day=%d night=%d\n", n.ssid.c_str(), n.pass.length() ? "set" : "none", n.zip.c_str(),
                n.apiKey.length() ? "set" : "none", n.dayBrightness, n.nightBrightness);

  String h = PAGE_HEAD;
  h += "<h1>Saved</h1><p>The clock is restarting and will connect to <b>" + esc(n.ssid) +
       "</b>. Watch the display for progress.</p>";
  if (status::snapshot().apActive) h += "<p>You can now rejoin your normal WiFi.</p>";
  h += "</body></html>";
  server.send(200, "text/html", h);
  g_restartAt = millis() + 1500;  // let the response go out first
}

// Captive portal: any unknown host/path on the hotspot goes to the settings page.
void handleNotFound() {
  if (status::snapshot().apActive && server.hostHeader() != WiFi.softAPIP().toString()) {
    server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true);
    server.send(302, "text/plain", "");
    return;
  }
  handleRoot();
}

}  // namespace

namespace portal {

void begin(const Settings& current) {
  g_current = current;
  server.on("/", HTTP_GET, handleRoot);
  server.on("/config", HTTP_GET, handleRoot);  // old URL
  server.on("/save", HTTP_POST, handleSave);
  server.on("/save-config", HTTP_POST, handleSave);
  server.onNotFound(handleNotFound);
  server.begin();
}

void loop() {
  bool ap = status::snapshot().apActive;
  if (ap && !dnsRunning) {
    dnsRunning = dns.start(53, "*", WiFi.softAPIP());
  } else if (!ap && dnsRunning) {
    dns.stop();
    dnsRunning = false;
  }
  if (dnsRunning) dns.processNextRequest();
  server.handleClient();
}

bool restartRequested() { return g_restartAt && (int32_t)(millis() - g_restartAt) >= 0; }

}  // namespace portal
