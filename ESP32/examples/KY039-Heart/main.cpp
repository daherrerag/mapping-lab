#include <LittleFS.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>

const int PIN_HB = 34;
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<script src="/p5.min.js"></script>
</head><body>
<script>
let socket, buf = [], bpm = 0, last = 0, prev = 0;

function setup() {
  createCanvas(400, 200);
  socket = new WebSocket('ws://' + location.host + '/ws');
  socket.onmessage = (e) => {
    const v = +e.data;
    buf.push(v);
    if (buf.length > width) buf.shift();
    // latido = cruce ascendente por la mitad del rango visible
    const mid = (min(buf) + max(buf)) / 2;
    if (prev < mid && v >= mid && millis() - last > 300) {
      const b = 60000 / (millis() - last);
      if (last > 0 && b > 40 && b < 200) bpm = b;
      last = millis();
    }
    prev = v;
  };
}

function draw() {
  background(30);
  if (buf.length < 2) return;
  const lo = min(buf), hi = max(buf);
  stroke('red'); noFill();
  beginShape();
  buf.forEach((v, i) => vertex(i, map(v, lo, hi, height - 10, 10)));
  endShape();
  noStroke(); fill(255); textSize(20);
  text(floor(bpm) + ' BPM', 10, 25);
}
</script>
</body></html>
)rawliteral";

void setup() {
  WiFi.softAP("ESP32-Heart", "12345678");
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
  if (millis() - last >= 20) {          // 50 muestras por segundo
    last = millis();
    ws.textAll(String(analogRead(PIN_HB)));
  }
}
