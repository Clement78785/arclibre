// Module Wi-Fi ArcLibre (ESP32).
//
// - Cree le reseau Wi-Fi "ArcLibre" (et rejoint aussi le Wi-Fi de l'atelier si on l'a configure).
// - Heberge l'appli ArcLibre : http://192.168.4.1 (ou http://arclibre.local sur le Wi-Fi de l'atelier).
//   Une page servie en http (pas https) peut ouvrir une liaison WebSocket locale, meme sur iPhone.
// - Relaie la liaison serie de la carte GRBL (UART2, GPIO16/17 par defaut, reglables sur /module avec
//   detection automatique du cablage) sur ws://<module>:81/ (navigateur) et sur TCP:23 (appli Android,
//   qui lie cette connexion au Wi-Fi seul pour garder les donnees mobiles).
// - Securite : si l'appli se deconnecte pendant un mouvement (ecran verrouille, Wi-Fi perdu...),
//   le module met la machine en pause puis la reinitialise, ce qui coupe la torche.
// - Page /module : reseau Wi-Fi, mise a jour de l'appli depuis Internet, mise a jour du programme.

#include <Arduino.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <Update.h>
#include <WebServer.h>
#include <WebSocketsServer.h>
#include <WiFi.h>

#include "module_page.h"

#ifndef FW_VERSION
#define FW_VERSION "dev"
#endif

static const int TCP_PORT = 23;
static const char *AP_SSID = "ArcLibre";
static const char *DEFAULT_AP_PASS = "arclibre";  // 8 caracteres minimum (WPA2) ; modifiable sur /module
static const char *STAGE = "/_new";

// Liaison avec GRBL : broches et vitesse enregistrees (la carte ne les a pas toutes au meme endroit).
static int grblRx = 16;
static int grblTx = 17;
static uint32_t grblBaud = 115200;
static String apPass = DEFAULT_AP_PASS;

WebServer http(80);
WebSocketsServer ws(81);
WiFiServer tcpServer(TCP_PORT);
Preferences prefs;

static int client = -1;           // seule l'appli connectee en dernier pilote la machine (WebSocket)
static WiFiClient tcp;            // ... ou l'appli Android, en TCP (un seul des deux a la fois)
static bool tcpActive = false;    // WiFiClient::operator bool() vaut connected() : drapeau a part
static uint32_t tcpLastRx = 0;
static uint32_t lastGrblRx = 0;   // derniere reception de GRBL
static String grblState;          // dernier etat lu (Idle, Run...)
static bool moving = false;       // d'apres le dernier etat GRBL (<Run|...>, <Jog|...>...)
static uint32_t resetAt = 0;      // reinitialisation de securite programmee
static String statusLine;         // ligne GRBL en cours de lecture (pour l'etat)
static String staSsid;
static File uploadFile;
static bool uploadOk = false;

// ------------------------------------------------------------------ liaison GRBL

// Broches utilisables : pas celles de la memoire flash (6 a 11) ; TX doit pouvoir sortir (pas 34 a 39).
static bool pinOk(int p, bool output) {
  return p >= 0 && p <= 39 && !(p >= 6 && p <= 11) && !(output && p >= 34);
}

static void loadSerialConfig() {
  prefs.begin("serial", true);
  grblRx = prefs.getInt("rx", 16);
  grblTx = prefs.getInt("tx", 17);
  grblBaud = prefs.getUInt("baud", 115200);
  apPass = prefs.getString("appass", DEFAULT_AP_PASS);
  prefs.end();
  if (!pinOk(grblRx, false) || !pinOk(grblTx, true) || grblRx == grblTx) {
    grblRx = 16;
    grblTx = 17;
  }
  if (grblBaud < 1200 || grblBaud > 2000000) grblBaud = 115200;
  if (apPass.length() < 8 || apPass.length() > 63) apPass = DEFAULT_AP_PASS;
}

static void startUart(int rx, int tx, uint32_t baud) {
  Serial2.end();
  Serial2.setRxBufferSize(2048);
  Serial2.begin(baud, SERIAL_8N1, rx, tx);
}

static void safetyStop() {
  if (!moving) return;
  Serial2.write('!');            // pause : la machine ralentit et s'arrete sans perdre de pas
  resetAt = millis() + 1500;     // puis reinitialisation : torche coupee
}

static void trackState(const uint8_t *p, size_t n) {
  for (size_t i = 0; i < n; i++) {
    char c = (char)p[i];
    if (c == '\n' || c == '\r') {
      if (statusLine.startsWith("<")) {
        int e = 1;
        while (e < (int)statusLine.length() && isalpha((unsigned char)statusLine[e])) e++;
        grblState = statusLine.substring(1, e);
        moving = statusLine.startsWith("<Run") || statusLine.startsWith("<Jog") ||
                 statusLine.startsWith("<Hold") || statusLine.startsWith("<Home");
      }
      statusLine = "";
    } else if (statusLine.length() < 12) {
      statusLine += c;
    }
  }
}

static bool controlled() {
  return client >= 0 || tcpActive;
}

// Fin de la liaison TCP (appli fermee, WiFi coupe, remplacement) : securite comme pour le WebSocket.
static void dropTcp() {
  if (!tcpActive) return;
  tcpActive = false;
  tcp.stop();
  safetyStop();
}

static void onWs(uint8_t num, WStype_t type, uint8_t *payload, size_t len) {
  switch (type) {
    case WStype_CONNECTED:
      dropTcp();  // arrete la machine si elle bougeait : la nouvelle appli prend la main
      if (client >= 0 && client != num) {
        // La nouvelle connexion remplace l'ancienne (page rechargee, autre appareil) : la decoupe
        // de l'ancienne ne peut plus continuer, la machine est arretee par securite.
        int old = client;
        client = num;
        ws.disconnect(old);
        safetyStop();
      }
      client = num;
      break;
    case WStype_DISCONNECTED:
      if ((int)num == client) {
        client = -1;
        safetyStop();
      }
      break;
    case WStype_TEXT:
    case WStype_BIN:
      if ((int)num == client) Serial2.write(payload, len);
      break;
    default:
      break;
  }
}

static void pumpSerial() {
  static uint8_t buf[512];
  size_t n = 0;
  while (Serial2.available() && n < sizeof(buf)) buf[n++] = (uint8_t)Serial2.read();
  if (!n) return;
  trackState(buf, n);
  lastGrblRx = millis();
  if (client >= 0) ws.sendBIN((uint8_t)client, buf, n);
  if (tcpActive && tcp.connected()) tcp.write(buf, n);
}

// ------------------------------------------------------------------ liaison TCP (appli Android)

static void acceptTcp() {
  WiFiClient c = tcpServer.available();
  if (!c) return;
  dropTcp();
  if (client >= 0) {
    // La nouvelle appli remplace celle qui etait connectee en WebSocket.
    int old = client;
    client = -1;
    ws.disconnect(old);
    safetyStop();
  }
  tcp = c;
  tcpActive = true;
  tcp.setNoDelay(true);
  tcpLastRx = millis();
}

static void pumpTcp() {
  if (!tcpActive) return;
  if (!tcp.connected()) {  // l'appli a ferme la connexion ou le WiFi a decroche
    dropTcp();
    return;
  }
  static uint8_t buf[512];
  int a = tcp.available();
  if (a > 0) {
    if (a > (int)sizeof buf) a = sizeof buf;
    int r = tcp.read(buf, a);
    if (r > 0) {
      Serial2.write(buf, r);
      tcpLastRx = millis();
    }
  }
  // Pendant un mouvement l'appli interroge GRBL plusieurs fois par seconde : le silence = liaison morte
  // (telephone parti sans prevenir). Meme principe que le heartbeat du WebSocket.
  if (moving && millis() - tcpLastRx > 4000) dropTcp();
}

// Paires (RX, TX) usuelles : essayees une a une, on garde celle ou GRBL repond a '?'.
static const int8_t PAIRS[][2] = {{16, 17}, {3, 1},   {17, 16}, {1, 3},   {18, 19}, {19, 18}, {25, 26}, {26, 25},
                                  {32, 33}, {33, 32}, {21, 22}, {22, 21}, {26, 27}, {27, 26}, {4, 5},   {5, 4},
                                  {13, 14}, {14, 13}, {34, 25}, {35, 25}, {34, 32}, {35, 32}, {36, 25}, {39, 25}};

static bool probePins(int rx, int tx) {
  startUart(rx, tx, grblBaud);
  delay(15);
  while (Serial2.available()) Serial2.read();
  Serial2.write('?');
  uint32_t t0 = millis();
  String got;
  while (millis() - t0 < 140) {
    while (Serial2.available() && got.length() < 80) got += (char)Serial2.read();
    int a = got.indexOf('<');
    if (a >= 0 && got.indexOf('>', a) > a) return true;
    delay(2);
  }
  return false;
}

// ------------------------------------------------------------------ fichiers de l'appli

static String mimeOf(const String &p) {
  if (p.endsWith(".html")) return "text/html; charset=utf-8";
  if (p.endsWith(".js")) return "text/javascript; charset=utf-8";
  if (p.endsWith(".css")) return "text/css; charset=utf-8";
  if (p.endsWith(".webmanifest")) return "application/manifest+json";
  if (p.endsWith(".json")) return "application/json";
  if (p.endsWith(".png")) return "image/png";
  if (p.endsWith(".jpg")) return "image/jpeg";
  if (p.endsWith(".svg")) return "image/svg+xml";
  if (p.endsWith(".woff2")) return "font/woff2";
  return "application/octet-stream";
}

static bool safePath(const String &p) {
  if (!p.length() || p.length() > 64 || p.indexOf("..") >= 0 || p.startsWith(STAGE)) return false;
  for (size_t i = 0; i < p.length(); i++) {
    char c = p[i];
    if (!(isalnum((unsigned char)c) || c == '/' || c == '.' || c == '-' || c == '_')) return false;
  }
  return true;
}

static void serveFile() {
  String path = http.uri();
  if (path.endsWith("/")) path += "index.html";
  if (!safePath(path)) {
    http.send(404, "text/plain", "Introuvable");
    return;
  }
  String type = mimeOf(path);
  http.sendHeader("Cache-Control", "no-cache");
  // Fichier envoye tel quel par l'appli (mise a jour) ou version compressee de l'image d'origine.
  const String cands[2] = {path, path + ".gz"};
  for (const String &cand : cands) {
    if (!LittleFS.exists(cand)) continue;
    File f = LittleFS.open(cand, "r");
    http.streamFile(f, type);  // ajoute Content-Encoding: gzip pour un fichier .gz
    f.close();
    return;
  }
  if (path == "/index.html") {
    http.sendHeader("Location", "/module");
    http.send(302, "text/plain", "");
    return;
  }
  http.send(404, "text/plain", "Introuvable");
}

// Reception d'un fichier de l'appli : stocke a part dans /_new jusqu'a la validation (commit).
static void uploadData() {
  HTTPUpload &up = http.upload();
  if (up.status == UPLOAD_FILE_START) {
    String p = "/" + http.arg("path");
    uploadOk = safePath(p);
    if (uploadOk) uploadFile = LittleFS.open(String(STAGE) + p, "w", true);
    uploadOk = uploadOk && uploadFile;
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (uploadOk && uploadFile.write(up.buf, up.currentSize) != up.currentSize) uploadOk = false;
  } else if (up.status == UPLOAD_FILE_END || up.status == UPLOAD_FILE_ABORTED) {
    if (uploadFile) uploadFile.close();
    if (up.status == UPLOAD_FILE_ABORTED) uploadOk = false;
  }
}

static void removeTree(const String &dir) {
  File d = LittleFS.open(dir);
  if (!d) return;
  if (!d.isDirectory()) {
    d.close();
    LittleFS.remove(dir);
    return;
  }
  std::vector<String> kids;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    kids.push_back(dir + "/" + String(f.name()).substring(String(f.name()).lastIndexOf('/') + 1));
    f.close();
  }
  d.close();
  for (auto &k : kids) removeTree(k);
  LittleFS.rmdir(dir);
}

// Deplace /_new/<chemin> vers /<chemin> (en effacant l'ancienne version compressee).
static int commitTree(const String &dir) {
  File d = LittleFS.open(dir);
  if (!d || !d.isDirectory()) return 0;
  std::vector<std::pair<String, bool>> kids;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    String name = String(f.name()).substring(String(f.name()).lastIndexOf('/') + 1);
    kids.push_back({dir + "/" + name, f.isDirectory()});
    f.close();
  }
  d.close();
  int n = 0;
  for (auto &k : kids) {
    if (k.second) {
      n += commitTree(k.first);
      continue;
    }
    String dest = k.first.substring(strlen(STAGE));
    LittleFS.remove(dest);
    LittleFS.remove(dest + ".gz");
    int slash = dest.lastIndexOf('/');
    if (slash > 0) LittleFS.mkdir(dest.substring(0, slash));
    if (LittleFS.rename(k.first, dest)) n++;
  }
  return n;
}

// ------------------------------------------------------------------ reseau

static void startWifi() {
  prefs.begin("wifi", true);
  staSsid = prefs.getString("ssid", "");
  String staPass = prefs.getString("pass", "");
  prefs.end();
  WiFi.persistent(false);
  WiFi.mode(staSsid.length() ? WIFI_AP_STA : WIFI_AP);
  WiFi.softAP(AP_SSID, apPass.c_str());
  WiFi.setSleep(false);  // reactivite de la liaison
  if (staSsid.length()) {
    WiFi.setAutoReconnect(true);
    WiFi.begin(staSsid.c_str(), staPass.c_str());
  }
}

static String jsonEscape(const String &s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') o += '\\';
    if ((unsigned char)c >= 0x20) o += c;
  }
  return o;
}

static void sendInfo() {
  String j = "{\"fw\":\"" FW_VERSION "\",\"ap\":\"" + String(AP_SSID) + "\",\"apIp\":\"" + WiFi.softAPIP().toString() +
             "\",\"sta\":\"" + jsonEscape(staSsid) + "\",\"staOk\":" + (WiFi.status() == WL_CONNECTED ? "true" : "false") +
             ",\"staIp\":\"" + (WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : String("")) +
             "\",\"fsUsed\":" + String(LittleFS.usedBytes()) + ",\"fsTotal\":" + String(LittleFS.totalBytes()) +
             ",\"client\":" + (controlled() ? "true" : "false") + ",\"rx\":" + String(grblRx) + ",\"tx\":" + String(grblTx) +
             ",\"baud\":" + String(grblBaud) + ",\"tcp\":" + String(TCP_PORT) + ",\"grbl\":\"" + jsonEscape(grblState) +
             "\",\"grblAge\":" + (lastGrblRx ? String(millis() - lastGrblRx) : String(-1)) + "}";
  http.sendHeader("Cache-Control", "no-store");
  http.send(200, "application/json", j);
}

void setup() {
  loadSerialConfig();
  startUart(grblRx, grblTx, grblBaud);
  // Console de debogage seulement si GPIO1/GPIO3 (UART0) ne servent pas a parler a GRBL.
  if (grblRx != 3 && grblTx != 1 && grblRx != 1 && grblTx != 3) Serial.begin(115200);
  if (!LittleFS.begin(true)) Serial.println("LittleFS indisponible");
  removeTree(STAGE);  // mise a jour interrompue
  startWifi();
  MDNS.begin("arclibre");
  MDNS.addService("http", "tcp", 80);
  MDNS.addService("arclibre", "tcp", TCP_PORT);

  http.on("/module", HTTP_GET, [] {
    http.sendHeader("Cache-Control", "no-store");
    http.send_P(200, "text/html; charset=utf-8", MODULE_PAGE);
  });
  http.on("/api/info", HTTP_GET, sendInfo);
  http.on("/api/wifi", HTTP_POST, [] {
    prefs.begin("wifi", false);
    prefs.putString("ssid", http.arg("ssid"));
    prefs.putString("pass", http.arg("pass"));
    prefs.end();
    http.send(200, "application/json", "{\"ok\":true}");
    delay(300);
    ESP.restart();
  });
  http.on("/api/serial", HTTP_POST, [] {
    // Broches et vitesse de la liaison avec GRBL, ou mot de passe du reseau du module.
    if (http.hasArg("appass")) {
      String pw = http.arg("appass");
      if (pw.length() < 8 || pw.length() > 63) {
        http.send(400, "application/json", "{\"ok\":false,\"error\":\"8 a 63 caracteres\"}");
        return;
      }
      prefs.begin("serial", false);
      prefs.putString("appass", pw);
      prefs.end();
    } else {
      int rx = http.arg("rx").toInt(), tx = http.arg("tx").toInt();
      uint32_t b = http.arg("baud").toInt();
      if (!pinOk(rx, false) || !pinOk(tx, true) || rx == tx || b < 1200 || b > 2000000) {
        http.send(400, "application/json", "{\"ok\":false,\"error\":\"broches ou vitesse invalides\"}");
        return;
      }
      prefs.begin("serial", false);
      prefs.putInt("rx", rx);
      prefs.putInt("tx", tx);
      prefs.putUInt("baud", b);
      prefs.end();
    }
    http.send(200, "application/json", "{\"ok\":true}");
    delay(300);
    ESP.restart();
  });
  http.on("/api/serial/detect", HTTP_POST, [] {
    if (controlled() && moving) {  // jamais pendant une decoupe
      http.send(409, "application/json", "{\"ok\":false,\"error\":\"machine en mouvement\"}");
      return;
    }
    Serial.end();
    int fr = -1, ft = -1;
    for (auto &pr : PAIRS) {
      if (!pinOk(pr[0], false) || !pinOk(pr[1], true)) continue;
      if (probePins(pr[0], pr[1])) {
        fr = pr[0];
        ft = pr[1];
        break;
      }
    }
    if (fr >= 0) {
      grblRx = fr;
      grblTx = ft;
      prefs.begin("serial", false);
      prefs.putInt("rx", fr);
      prefs.putInt("tx", ft);
      prefs.end();
    }
    startUart(grblRx, grblTx, grblBaud);
    http.send(200, "application/json",
              fr >= 0 ? "{\"ok\":true,\"rx\":" + String(fr) + ",\"tx\":" + String(ft) + "}" : String("{\"ok\":false}"));
  });
  http.on("/api/stage/clear", HTTP_POST, [] {
    removeTree(STAGE);
    http.send(200, "application/json", "{\"ok\":true}");
  });
  http.on(
      "/api/stage", HTTP_POST,
      [] { http.send(uploadOk ? 200 : 500, "application/json", uploadOk ? "{\"ok\":true}" : "{\"ok\":false}"); },
      uploadData);
  http.on("/api/stage/commit", HTTP_POST, [] {
    int n = commitTree(STAGE);
    removeTree(STAGE);
    http.send(200, "application/json", "{\"ok\":true,\"files\":" + String(n) + "}");
  });
  http.on(
      "/api/firmware", HTTP_POST,
      [] {
        bool ok = Update.isFinished() && !Update.hasError();
        http.send(ok ? 200 : 500, "application/json", ok ? "{\"ok\":true}" : "{\"ok\":false}");
        delay(500);
        if (ok) ESP.restart();
      },
      [] {
        HTTPUpload &up = http.upload();
        if (up.status == UPLOAD_FILE_START) {
          if (controlled() && moving) return;  // jamais pendant une decoupe
          Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH);
        } else if (up.status == UPLOAD_FILE_WRITE) {
          if (Update.isRunning()) Update.write(up.buf, up.currentSize);
        } else if (up.status == UPLOAD_FILE_END) {
          if (Update.isRunning()) Update.end(true);
        } else if (up.status == UPLOAD_FILE_ABORTED) {
          Update.abort();
        }
      });
  http.onNotFound(serveFile);
  http.begin();

  tcpServer.begin();
  tcpServer.setNoDelay(true);
  ws.begin();
  ws.onEvent(onWs);
  // Detection d'une appli disparue sans prevenir (iPhone verrouille...) : ping toutes les 2 s.
  ws.enableHeartbeat(2000, 3000, 2);
}

void loop() {
  http.handleClient();
  ws.loop();
  acceptTcp();
  pumpTcp();
  pumpSerial();
  if (resetAt && (int32_t)(millis() - resetAt) >= 0) {
    resetAt = 0;
    Serial2.write((uint8_t)0x18);  // reinitialisation GRBL : arret, torche coupee
  }
}
