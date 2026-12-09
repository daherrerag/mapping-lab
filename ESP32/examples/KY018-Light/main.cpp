#include <LittleFS.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>

const int PIN_LDR = 34;
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<script src="/p5.min.js"></script>
</head><body style="margin:0">
<script>
let v = 0, hist = [];

function setup() {
  createCanvas(windowWidth, 300);
  new WebSocket('ws://' + location.host + '/ws').onmessage = e => v = +e.data;
}

function draw() {
  background(30);
  hist.push(v);
  if (hist.length > width) hist.shift();

  // brillo de fondo segun la luz
  fill(255, 220, 0, map(v, 0, 4095, 0, 120));
  noStroke(); rect(0, 0, width, height);

  // grafica
  stroke(0, 255, 120); noFill();
  beginShape();
  hist.forEach((h, i) => vertex(i, map(h, 0, 4095, height, 0)));
  endShape();

  fill(255); noStroke(); textSize(24);
  text(v + '  (' + round(v / 40.95) + '%)', 10, 30);
}
</script>
</body></html>
)rawliteral";

void onWsEvent(AsyncWebSocket *s, AsyncWebSocketClient *c, AwsEventType type,
               void *arg, uint8_t *data, size_t len) {
  if (type == WS_EVT_CONNECT) Serial.println("WS conectado");
}

void setup() {
  Serial.begin(115200);              // <- lo que faltaba
  Serial.println("Iniciando...");
  WiFi.softAP("ESP32-LDR", "12345678");
  ws.onEvent(onWsEvent);
  server.addHandler(&ws);
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *r) {
    r->send(200, "text/html", PAGE);
  });
  LittleFS.begin(true);
  server.serveStatic("/p5.min.js", LittleFS, "/p5.min.js");
  server.begin();
}

unsigned long last = 0;

void loop() {
  ws.cleanupClients();
  if (millis() - last >= 50) {
    last = millis();
    int val = analogRead(PIN_LDR);
    Serial.println(val);
    ws.textAll(String(val));
  }
}
