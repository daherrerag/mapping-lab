#include <LittleFS.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>

const int PIN_T = 34;
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<script src="/p5.min.js" charset="utf-8"></script>
</head><body>
<script>
let t = 0, hist = [];

function setup() {
  createCanvas(300, 200);
  const socket = new WebSocket('ws://' + location.host + '/ws');
  socket.onmessage = (e) => {
    t = parseFloat(e.data);
    hist.push(t);
    if (hist.length > 100) hist.shift();
  };
}

function draw() {
  background(30);
  fill(255); noStroke(); textSize(36);
  text(t.toFixed(1) + ' °C', 20, 50);
  noFill(); stroke('red');
  beginShape();
  hist.forEach((v, i) => vertex(i * 3, map(v, 10, 40, 190, 80, true)));
  endShape();
}
</script>
</body>
</html>
)rawliteral";

float readTemp() {
  float v = analogRead(PIN_T);
  if (v < 1) return 0;
  float r = 10000.0 * (4095.0 / v - 1.0);   // resistencia del termistor
  float l = log(r);
  float k = 1.0 / (1.009249522e-03 + 2.378405444e-04 * l + 2.019202697e-07 * l * l * l);
  return k - 273.15;                        // Steinhart-Hart -> °C
}

void setup() {
  Serial.begin(115200);
  WiFi.softAP("ESP32-Temp", "12345678");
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
  if (millis() - last >= 500) {
    last = millis();
    char buf[16];
    snprintf(buf, sizeof(buf), "%.1f", readTemp());
    ws.textAll(buf);
  }
}
