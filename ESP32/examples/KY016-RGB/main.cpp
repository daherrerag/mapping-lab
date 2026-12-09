#include <LittleFS.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>

const int PINS[3] = {25, 26, 27};   // R, G, B del KY-016
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,user-scalable=no">
<style>body{margin:0;overflow:hidden;touch-action:none}</style>
<script src="/p5.min.js"></script>
</head><body>
<script>
let socket, last = '';

function setup() {
  createCanvas(windowWidth, windowHeight);
  colorMode(HSB, 360, 100, 100);
  socket = new WebSocket('ws://' + location.host + '/ws');
}

function draw() {
  // Fondo: x = tono, y = brillo (arriba más brillante)
  noStroke();
  for (let x = 0; x < width; x += 4) {
    fill(x / width * 360, 100, 100);
    rect(x, 0, 4, height);
  }
  fill(0, 0, 0, 0.0);

  if (mouseIsPressed) {            // también funciona con el dedo
    const h = constrain(mouseX / width, 0, 1) * 360;
    const b = 100 - constrain(mouseY / height, 0, 1) * 100;
    const c = color(h, 100, b);
    const msg = [red(c), green(c), blue(c)].map(Math.round).join(',');
    if (msg !== last && socket.readyState === 1) {
      socket.send(msg);
      last = msg;
    }
    fill(0, 0, 100);
    stroke(0);
    circle(mouseX, mouseY, 40);
  }
}

function touchMoved() { return false; }   // evita el scroll en el móvil
</script>
</body></html>
)rawliteral";

void setColor(int r, int g, int b) {
  int v[3] = {r, g, b};
  for (int i = 0; i < 3; i++) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWrite(PINS[i], v[i]);
#else
    ledcWrite(i, v[i]);
#endif
  }
}

void onWsEvent(AsyncWebSocket *s, AsyncWebSocketClient *c, AwsEventType type,
               void *arg, uint8_t *data, size_t len) {
  if (type == WS_EVT_DATA) {
    char buf[16];
    size_t n = len < 15 ? len : 15;
    memcpy(buf, data, n);
    buf[n] = 0;
    int r, g, b;
    if (sscanf(buf, "%d,%d,%d", &r, &g, &b) == 3) setColor(r, g, b);
  }
}

void setup() {
  Serial.begin(115200);
  for (int i = 0; i < 3; i++) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttach(PINS[i], 5000, 8);
#else
    ledcSetup(i, 5000, 8);
    ledcAttachPin(PINS[i], i);
#endif
  }

  WiFi.softAP("ESP32-RGB", "12345678");
  ws.onEvent(onWsEvent);
  server.addHandler(&ws);
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *r) {
    r->send(200, "text/html", PAGE);
  });
  LittleFS.begin(true);
  server.serveStatic("/p5.min.js", LittleFS, "/p5.min.js");
  server.begin();
}

void loop() {
  ws.cleanupClients();
}
