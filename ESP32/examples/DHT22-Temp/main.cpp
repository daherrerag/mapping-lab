#include <LittleFS.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include <DHT.h>

DHT dht(4, DHT22);
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<script src="/p5.min.js"></script>
</head><body>
<script>
let t = 0, h = 0, hist = [];

function setup() {
  createCanvas(320, 240);
  const s = new WebSocket('ws://' + location.host + '/ws');
  s.onmessage = (e) => {
    [t, h] = e.data.split(',').map(Number);
    hist.push(t);
    if (hist.length > width) hist.shift();
  };
}

function draw() {
  background(30);
  fill(255); textSize(28);
  text(t.toFixed(1) + ' °C', 10, 40);
  text(h.toFixed(1) + ' %', 10, 80);

  // barra de humedad
  noFill(); stroke(255); rect(10, 100, 300, 16);
  noStroke(); fill(80, 160, 255); rect(10, 100, 3 * h, 16);

  // grfica de temperatura (15 a 40 °C)
  stroke('orange'); noFill();
  beginShape();
  hist.forEach((v, i) => vertex(i, map(v, 15, 40, 235, 130, true)));
  endShape();
}
</script>
</body></html>
)rawliteral";

void setup() {
  Serial.begin(115200);
  dht.begin();
  WiFi.softAP("ESP32-DHT", "12345678");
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
  if (millis() - last >= 2000) {   // DHT22 - mide cada ~2 s
    last = millis();
    float t = dht.readTemperature(), h = dht.readHumidity();
    if (isnan(t) || isnan(h)) return;
    char buf[24];
    snprintf(buf, sizeof(buf), "%.1f,%.1f", t, h);
    ws.textAll(buf);
  }
}
