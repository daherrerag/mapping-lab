#include <LittleFS.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include <DHT.h>

#define DHT_PIN 4
DHT dht(DHT_PIN, DHT11);          // debe ser DHT11, no DHT22
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<script src="/p5.min.js"></script>
</head><body>
<script>
let temp = 0, hum = 0;

function setup() {
  createCanvas(300, 300);
  textAlign(CENTER);
  const s = new WebSocket('ws://' + location.host + '/ws');
  s.onmessage = (e) => {
    console.log('recibido:', e.data);
    [temp, hum] = e.data.split(',').map(Number);
  };
}

function draw() {
  background(30);

  // Termómetro (0-50 °C)
  const h = constrain(map(temp, 0, 50, 0, 180), 0, 180);
  noFill(); stroke(255); rect(60, 40, 30, 180);
  noStroke(); fill('red'); rect(60, 220 - h, 30, h);
  circle(75, 235, 40);

  // Barra de humedad (0-100 %)
  noFill(); stroke(255); rect(150, 120, 120, 30);
  noStroke(); fill('dodgerblue');
  rect(150, 120, constrain(map(hum, 0, 100, 0, 120), 0, 120), 30);

  fill(255); textSize(20);
  text(temp + ' °C', 75, 280);
  text(hum + ' %', 210, 180);
}
</script>
</body></html>
)rawliteral";

void setup() {
  Serial.begin(115200);
  dht.begin();
  WiFi.softAP("ESP32-DHT11", "12345678");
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
  if (millis() - last < 2000) return;   // DHT11: máx. ~1 lectura/seg
  last = millis();

  float t = dht.readTemperature();
  float h = dht.readHumidity();
  Serial.printf("lectura cruda -> t=%.1f h=%.1f\n", t, h);

  // Descarta lecturas fallidas o fuera del rango real del DHT11
  if (isnan(t) || isnan(h) || t < 0 || t > 50 || h < 20 || h > 90) {
    Serial.println("lectura descartada");
    return;
  }

  char buf[24];
  snprintf(buf, sizeof(buf), "%.0f,%.0f", t, h);
  ws.textAll(buf);
  Serial.printf("enviado: %s\n", buf);
}
