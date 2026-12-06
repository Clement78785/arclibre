// ArcLibre WiFi bridge - pont WiFi <-> liaison serie GRBL pour ESP32.
//
// Ce que fait ce programme :
//   * cree son propre reseau WiFi (point d'acces "ArcLibre-XXXX", adresse 192.168.4.1) et,
//     si on le configure, rejoint aussi le WiFi de la maison / le partage de connexion du telephone ;
//   * ouvre un serveur TCP (port 23) et un serveur WebSocket (port 81) : tout ce qui arrive est
//     transmis tel quel a la carte GRBL, et tout ce que la carte repond est renvoye au client.
//     Les commandes temps reel de GRBL ( ? ! ~ et 0x18 ) passent donc sans modification ;
//   * un seul client a la fois : une nouvelle connexion remplace l'ancienne ;
//   * SECURITE : si la liaison WiFi est perdue pendant que la machine travaille, le pont envoie
//     un arret immediat (soft reset 0x18) a GRBL, qui coupe la torche / le laser et les mouvements.
//     Sans cela GRBL finirait ses mouvements en memoire puis laisserait la torche allumee a l'arret ;
//   * page de reglage sur http://192.168.4.1/ : WiFi, broches serie, detection automatique du
//     cablage, mise a jour du programme sans cable.

#include <Arduino.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <Update.h>
#include <WebServer.h>
#include <WebSocketsServer.h>
#include <WiFi.h>

#define FW_VERSION "1.0.0"
#define TCP_PORT 23
#define WS_PORT 81
#define DEFAULT_AP_PASS "arclibre-cnc"
// Cote machine silencieux plus de ce delai pendant un travail => liaison consideree perdue.
#define CLIENT_SILENCE_MS 4000

// ----------------------------------------------------------------------------- reglages

struct Config {
  String apSsid;
  String apPass;
  String staSsid;
  String staPass;
  int rxPin;
  int txPin;
  uint32_t baud;
  bool failsafe;
};

static Config cfg;
static Preferences prefs;

static String macSuffix() {
  uint8_t m[6];
  WiFi.macAddress(m);
  char b[8];
  snprintf(b, sizeof b, "%02X%02X", m[4], m[5]);
  return String(b);
}

// Broches utilisables : pas celles de la memoire flash (6 a 11) ; TX doit pouvoir sortir (pas 34 a 39).
static bool pinOk(int p, bool output) {
  if (p < 0 || p > 39) return false;
  if (p >= 6 && p <= 11) return false;
  if (output && p >= 34) return false;
  return true;
}

static void loadConfig() {
  prefs.begin("arclibre", true);
  cfg.apSsid = prefs.getString("apssid", "ArcLibre-" + macSuffix());
  cfg.apPass = prefs.getString("appass", DEFAULT_AP_PASS);
  cfg.staSsid = prefs.getString("stassid", "");
  cfg.staPass = prefs.getString("stapass", "");
  cfg.rxPin = prefs.getInt("rx", 16);
  cfg.txPin = prefs.getInt("tx", 17);
  cfg.baud = prefs.getUInt("baud", 115200);
  cfg.failsafe = prefs.getBool("failsafe", true);
  prefs.end();
  if (cfg.apPass.length() < 8) cfg.apPass = DEFAULT_AP_PASS;
  if (!pinOk(cfg.rxPin, false)) cfg.rxPin = 16;
  if (!pinOk(cfg.txPin, true)) cfg.txPin = 17;
  if (cfg.baud < 1200 || cfg.baud > 2000000) cfg.baud = 115200;
}

static void saveConfig() {
  prefs.begin("arclibre", false);
  prefs.putString("apssid", cfg.apSsid);
  prefs.putString("appass", cfg.apPass);
  prefs.putString("stassid", cfg.staSsid);
  prefs.putString("stapass", cfg.staPass);
  prefs.putInt("rx", cfg.rxPin);
  prefs.putInt("tx", cfg.txPin);
  prefs.putUInt("baud", cfg.baud);
  prefs.putBool("failsafe", cfg.failsafe);
  prefs.end();
}

// ----------------------------------------------------------------------------- liaison GRBL

static HardwareSerial &grbl = Serial1;

static void startUart(int rx, int tx, uint32_t baud) {
  grbl.end();
  grbl.setRxBufferSize(1024);
  grbl.begin(baud, SERIAL_8N1, rx, tx);
}

// Etat de GRBL lu dans les rapports "<Run|MPos:...>" qui passent par le pont.
static char grblState[12] = "";
static char parseBuf[12];
static uint8_t parseLen = 0;
static bool parsing = false;

static void trackState(const uint8_t *d, size_t n) {
  for (size_t i = 0; i < n; i++) {
    char c = (char)d[i];
    if (c == '<') {
      parsing = true;
      parseLen = 0;
    } else if (parsing) {
      if (isalpha((unsigned char)c) && parseLen < sizeof(parseBuf) - 1) {
        parseBuf[parseLen++] = c;
      } else {
        parseBuf[parseLen] = 0;
        if (parseLen) strlcpy(grblState, parseBuf, sizeof grblState);
        parsing = false;
      }
    }
  }
}

// Etats ou rien ne bouge et rien n'est allume : inutile d'arreter quoi que ce soit.
static bool grblSettled() {
  return !grblState[0] || !strcmp(grblState, "Idle") || !strcmp(grblState, "Alarm") ||
         !strcmp(grblState, "Sleep") || !strcmp(grblState, "Check");
}

// ----------------------------------------------------------------------------- clients

static WiFiServer tcpServer(TCP_PORT);
static WebSocketsServer ws(WS_PORT);
static WiFiClient tcp;
static bool tcpActive = false;  // WiFiClient::operator bool() vaut connected() : drapeau a part
static int wsClient = -1;
static uint32_t lastFromClient = 0;
static uint32_t stoppedCount = 0;

static bool anyClient() {
  return tcpActive || wsClient >= 0;
}

// Appele quand un client disparait (cable WiFi coupe, appli fermee, remplacement par un autre).
static void clientGone() {
  if (cfg.failsafe && !grblSettled()) {
    grbl.write((uint8_t)0x18);  // soft reset : coupe torche/laser et mouvements
    grbl.flush();
    grblState[0] = 0;
    stoppedCount++;
  }
}

static void dropTcp() {
  if (tcpActive) {
    tcpActive = false;
    tcp.stop();
    clientGone();
  }
}

static void dropWs() {
  if (wsClient >= 0) {
    int n = wsClient;
    wsClient = -1;
    ws.disconnect(n);
    clientGone();
  }
}

static void wsEvent(uint8_t num, WStype_t type, uint8_t *payload, size_t length) {
  switch (type) {
    case WStype_CONNECTED:
      dropTcp();
      if (wsClient >= 0 && wsClient != num) dropWs();
      wsClient = num;
      lastFromClient = millis();
      break;
    case WStype_DISCONNECTED:
      if (wsClient == (int)num) {
        wsClient = -1;
        clientGone();
      }
      break;
    case WStype_TEXT:
    case WStype_BIN:
      if (wsClient == (int)num && length) {
        grbl.write(payload, length);
        lastFromClient = millis();
      }
      break;
    default:
      break;
  }
}

static void acceptTcp() {
  WiFiClient c = tcpServer.available();
  if (!c) return;
  dropTcp();
  dropWs();
  tcp = c;
  tcpActive = true;
  tcp.setNoDelay(true);
  lastFromClient = millis();
}

static void pump() {
  static uint8_t buf[512];
  // GRBL -> client
  size_t n = grbl.available();
  if (n) {
    if (n > sizeof buf) n = sizeof buf;
    n = grbl.readBytes(buf, n);
    trackState(buf, n);
    if (tcpActive && tcp.connected()) tcp.write(buf, n);
    if (wsClient >= 0) ws.sendBIN((uint8_t)wsClient, buf, n);
  }
  // client TCP -> GRBL
  if (tcpActive && tcp.connected()) {
    int a = tcp.available();
    if (a > 0) {
      if (a > (int)sizeof buf) a = sizeof buf;
      int r = tcp.read(buf, a);
      if (r > 0) {
        grbl.write(buf, r);
        lastFromClient = millis();
      }
    }
  } else if (tcpActive) {
    // Le client s'est deconnecte (FIN ou reset recu).
    tcpActive = false;
    tcp.stop();
    clientGone();
  }
  // Pendant un travail, l'appli interroge GRBL plusieurs fois par seconde : le silence = liaison morte.
  if (anyClient() && !grblSettled() && millis() - lastFromClient > CLIENT_SILENCE_MS) {
    dropTcp();
    dropWs();
  }
}

// ----------------------------------------------------------------------------- WiFi

static uint32_t staStarted = 0, staNextTry = 0;
static bool staWanted = false;

static void startWifi() {
  WiFi.persistent(false);
  WiFi.mode(cfg.staSsid.length() ? WIFI_AP_STA : WIFI_AP);
  WiFi.softAP(cfg.apSsid.c_str(), cfg.apPass.c_str());
  WiFi.setSleep(false);  // latence minimale : essentiel pour un pilotage fluide
  WiFi.setHostname("arclibre");
  staWanted = cfg.staSsid.length() > 0;
  if (staWanted) {
    WiFi.setAutoReconnect(false);
    WiFi.begin(cfg.staSsid.c_str(), cfg.staPass.c_str());
    staStarted = millis();
  }
  if (MDNS.begin("arclibre")) {
    MDNS.addService("arclibre", "tcp", TCP_PORT);
    MDNS.addService("http", "tcp", 80);
  }
}

// Un WiFi domestique absent ne doit pas gener le point d'acces : on abandonne vite (la recherche
// continuelle du routeur perturbe le point d'acces) et on retente de temps en temps, au repos seulement.
static void wifiKeeper() {
  if (!staWanted) return;
  uint32_t now = millis();
  if (WiFi.status() == WL_CONNECTED) return;
  if (staStarted && now - staStarted > 20000) {
    WiFi.disconnect(false, false);
    staStarted = 0;
    staNextTry = now + 120000;
  } else if (!staStarted && now > staNextTry && !anyClient() && WiFi.softAPgetStationNum() == 0) {
    WiFi.begin(cfg.staSsid.c_str(), cfg.staPass.c_str());
    staStarted = now;
  }
}

// ----------------------------------------------------------------------------- page de reglage

static WebServer http(80);

static String esc(const String &s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else o += c;
  }
  return o;
}

static String statusJson() {
  String j = "{\"fw\":\"" FW_VERSION "\",\"name\":\"" + esc(cfg.apSsid) + "\",\"ap\":\"" +
             WiFi.softAPIP().toString() + "\",\"sta\":\"" +
             (WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : String("")) +
             "\",\"state\":\"" + String(grblState) + "\",\"client\":" + (anyClient() ? "true" : "false") +
             ",\"tcp\":" + TCP_PORT + ",\"ws\":" + WS_PORT + ",\"rx\":" + cfg.rxPin + ",\"tx\":" + cfg.txPin +
             ",\"baud\":" + cfg.baud + ",\"stops\":" + stoppedCount + "}";
  return j;
}

static const char PAGE_HEAD[] PROGMEM =
    "<!doctype html><html lang=fr><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>ArcLibre WiFi</title><style>body{font:16px system-ui;max-width:34em;margin:1em auto;padding:0 1em;"
    "background:#1b2128;color:#e8edf2}h1{font-size:1.3em}h2{font-size:1.05em;margin-top:1.4em}"
    "label{display:block;margin:.6em 0 .2em}input,button{font:inherit;padding:.5em;border-radius:6px;border:1px solid #56606b;"
    "background:#252d36;color:inherit;width:100%;box-sizing:border-box}button{background:#2f7fe0;border:0;margin-top:.8em}"
    ".row{display:flex;gap:.6em}.row>*{flex:1}.note{color:#9aa6b2;font-size:.9em}.ok{color:#6fd08c}"
    "table{width:100%;border-collapse:collapse}td{padding:.25em 0;border-bottom:1px solid #333c46}</style>";

static void handleRoot() {
  String s(FPSTR(PAGE_HEAD));
  s += "<h1>ArcLibre WiFi <small class=note>v" FW_VERSION "</small></h1>";
  s += "<table><tr><td>Réseau de la carte</td><td>" + esc(cfg.apSsid) + " (" + WiFi.softAPIP().toString() + ")</td></tr>";
  s += "<tr><td>WiFi rejoint</td><td>";
  s += cfg.staSsid.length() ? (WiFi.status() == WL_CONNECTED ? "<span class=ok>" + esc(cfg.staSsid) + " : " + WiFi.localIP().toString() + "</span>"
                                                               : esc(cfg.staSsid) + " : non connecté")
                            : String("aucun");
  s += "</td></tr><tr><td>GRBL</td><td>";
  s += grblState[0] ? String("<span class=ok>répond : ") + grblState + "</span>" : String("aucune réponse pour l’instant");
  s += "</td></tr><tr><td>Broches série</td><td>RX " + String(cfg.rxPin) + ", TX " + String(cfg.txPin) + ", " + String(cfg.baud) +
       " bauds</td></tr><tr><td>Client connecté</td><td>" + String(anyClient() ? "oui" : "non") +
       "</td></tr><tr><td>Arrêts de sécurité</td><td>" + String(stoppedCount) + "</td></tr></table>";

  s += "<h2>Connexion de l’appli</h2><p class=note>Dans ArcLibre : Machine, WiFi, adresse <b>" + WiFi.softAPIP().toString() +
       "</b> (port " + String(TCP_PORT) + "). Avec un WiFi rejoint, vous pouvez aussi utiliser son adresse affichée ci-dessus ; "
       "le téléphone garde alors Internet.</p>";

  s += "<form method=post action=/save><h2>WiFi</h2>"
       "<label>Nom du réseau de la carte</label><input name=apssid value='" + esc(cfg.apSsid) + "' maxlength=31>"
       "<label>Mot de passe de la carte (8 caractères minimum)</label><input name=appass placeholder='inchangé' maxlength=63>"
       "<label>WiFi à rejoindre (maison, ou partage de connexion du téléphone)</label><input name=stassid value='" + esc(cfg.staSsid) + "' maxlength=32>"
       "<label>Mot de passe de ce WiFi</label><input name=stapass placeholder='inchangé' maxlength=63>"
       "<h2>Liaison avec GRBL</h2><div class=row><div><label>Broche RX</label><input name=rx type=number min=0 max=39 value=" + String(cfg.rxPin) +
       "></div><div><label>Broche TX</label><input name=tx type=number min=0 max=33 value=" + String(cfg.txPin) +
       "></div><div><label>Bauds</label><input name=baud type=number value=" + String(cfg.baud) + "></div></div>"
       "<label><input type=checkbox name=failsafe value=1 style='width:auto' " + String(cfg.failsafe ? "checked" : "") +
       "> Arrêt de sécurité si la liaison WiFi est perdue pendant un travail</label>"
       "<button>Enregistrer et redémarrer</button></form>";

  s += "<form method=post action=/detect><h2>Trouver le câblage</h2><p class=note>Essaie les broches usuelles et garde celles "
       "où la carte GRBL répond. La carte machine doit être allumée.</p><button>Détecter</button></form>";
  s += "<form method=post action=/update enctype=multipart/form-data><h2>Mettre à jour le programme</h2>"
       "<input type=file name=fw accept='.bin'><button>Envoyer</button></form>";
  s += "<h2>Aide</h2><p class=note>Réinitialisation complète : <a style=color:#6fb0ff href=/reset onclick=\"return confirm('Effacer tous les réglages ?')\">effacer les réglages</a>.</p></html>";
  http.send(200, "text/html; charset=utf-8", s);
}

static void restartSoon() {
  delay(400);
  ESP.restart();
}

static void handleSave() {
  auto keepOr = [](const String &v, const String &old) { return v.length() ? v : old; };
  String apssid = http.arg("apssid");
  apssid.trim();
  if (apssid.length()) cfg.apSsid = apssid;
  String appass = http.arg("appass");
  if (appass.length() >= 8) cfg.apPass = appass;
  cfg.staSsid = http.arg("stassid");
  cfg.staSsid.trim();
  if (!cfg.staSsid.length()) cfg.staPass = "";
  else cfg.staPass = keepOr(http.arg("stapass"), cfg.staPass);
  int rx = http.arg("rx").toInt(), tx = http.arg("tx").toInt();
  if (pinOk(rx, false) && pinOk(tx, true) && rx != tx) {
    cfg.rxPin = rx;
    cfg.txPin = tx;
  }
  uint32_t b = http.arg("baud").toInt();
  if (b >= 1200 && b <= 2000000) cfg.baud = b;
  cfg.failsafe = http.hasArg("failsafe");
  saveConfig();
  http.send(200, "text/html; charset=utf-8",
            String(FPSTR(PAGE_HEAD)) + "<h1>Enregistré</h1><p>La carte redémarre. Reconnectez-vous au réseau WiFi puis rouvrez la page.</p></html>");
  restartSoon();
}

// Paires (RX, TX) usuelles pour une liaison serie avec la carte GRBL.
static const int8_t PAIRS[][2] = {{16, 17}, {3, 1},  {17, 16}, {1, 3},   {18, 19}, {19, 18}, {25, 26}, {26, 25}, {32, 33},
                                  {33, 32}, {21, 22}, {22, 21}, {26, 27}, {27, 26}, {4, 5},   {5, 4},   {13, 14}, {14, 13},
                                  {34, 25}, {35, 25}, {34, 32}, {35, 32}, {36, 25}, {39, 25}};

static bool probe(int rx, int tx, uint32_t baud) {
  startUart(rx, tx, baud);
  delay(15);
  while (grbl.available()) grbl.read();
  grbl.write((uint8_t)'?');
  uint32_t t0 = millis();
  String got;
  while (millis() - t0 < 140) {
    while (grbl.available() && got.length() < 80) got += (char)grbl.read();
    if (got.indexOf('<') >= 0 && got.indexOf('>') > got.indexOf('<')) return true;
    delay(2);
  }
  return false;
}

static void handleDetect() {
  dropTcp();
  dropWs();
  String found;
  for (auto &p : PAIRS) {
    if (!pinOk(p[0], false) || !pinOk(p[1], true)) continue;
    if (probe(p[0], p[1], cfg.baud)) {
      cfg.rxPin = p[0];
      cfg.txPin = p[1];
      saveConfig();
      found = "RX " + String(p[0]) + ", TX " + String(p[1]);
      break;
    }
  }
  startUart(cfg.rxPin, cfg.txPin, cfg.baud);
  String s(FPSTR(PAGE_HEAD));
  s += found.length() ? "<h1 class=ok>Trouvé : " + found + "</h1><p>Réglage enregistré. La liaison est active.</p>"
                      : "<h1>Aucune réponse</h1><p>Vérifiez que la carte machine est allumée, que le câblage relie l’ESP32 à la liaison série de "
                        "GRBL (RX, TX et masse commune), puis réessayez. Sinon, saisissez les broches à la main.</p>";
  s += "<p><a style=color:#6fb0ff href=/>Retour</a></p></html>";
  http.send(200, "text/html; charset=utf-8", s);
}

static void handleUploadDone() {
  bool ok = !Update.hasError();
  http.send(200, "text/html; charset=utf-8",
            String(FPSTR(PAGE_HEAD)) + (ok ? "<h1>Programme mis à jour</h1><p>Redémarrage…</p></html>" : "<h1>Échec de la mise à jour</h1></html>"));
  if (ok) restartSoon();
}

static void handleUpload() {
  HTTPUpload &u = http.upload();
  if (u.status == UPLOAD_FILE_START) {
    Update.begin(UPDATE_SIZE_UNKNOWN);
  } else if (u.status == UPLOAD_FILE_WRITE) {
    Update.write(u.buf, u.currentSize);
  } else if (u.status == UPLOAD_FILE_END) {
    Update.end(true);
  }
}

static void startHttp() {
  http.on("/", HTTP_GET, handleRoot);
  http.on("/status", HTTP_GET, []() {
    http.sendHeader("Access-Control-Allow-Origin", "*");
    http.send(200, "application/json", statusJson());
  });
  http.on("/save", HTTP_POST, handleSave);
  http.on("/detect", HTTP_POST, handleDetect);
  http.on("/update", HTTP_POST, handleUploadDone, handleUpload);
  http.on("/reset", HTTP_GET, []() {
    prefs.begin("arclibre", false);
    prefs.clear();
    prefs.end();
    http.send(200, "text/html; charset=utf-8", String(FPSTR(PAGE_HEAD)) + "<h1>Réglages effacés</h1><p>Redémarrage…</p></html>");
    restartSoon();
  });
  http.onNotFound([]() { http.send(404, "text/plain", "Introuvable"); });
  http.begin();
}

// ----------------------------------------------------------------------------- programme

void setup() {
  loadConfig();
  startUart(cfg.rxPin, cfg.txPin, cfg.baud);
  startWifi();
  startHttp();
  tcpServer.begin();
  tcpServer.setNoDelay(true);
  ws.begin();
  ws.onEvent(wsEvent);
}

void loop() {
  http.handleClient();
  ws.loop();
  acceptTcp();
  pump();
  wifiKeeper();
  delay(1);
}
