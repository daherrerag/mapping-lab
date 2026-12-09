#include <LittleFS.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>

const int PINS[3] = {25, 26, 27}; // R, G, B
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<script src="/p5.min.js"></script>
</head><body style="margin:0;touch-action:none">
<script>
let socket, c = [0, 0, 0], n = 0, o = {};

function send() {
  if (socket.readyState === 1) socket.send(c.join(','));
}

function setup() {
  createCanvas(windowWidth, windowHeight);
  socket = new WebSocket('ws://' + location.host + '/ws');

  window.addEventListener('deviceorientation', (e) => {
    n++; o = e;
    if (e.beta === null || e.gamma === null) return;
    // sin brujula alpha es null
    //beta para el rojo
    const r = e.alpha !== null ? e.alpha / 360 * 255 : abs(e.beta) / 180 * 255;
    c = [r,
         (e.beta + 180) / 360 * 255,
         (e.gamma + 90) / 180 * 255].map(v => constrain(round(v), 0, 255));
    send();
  });
}

function mousePressed() {  // iOS pide permiso clic toque
  if (window.DeviceOrientationEvent && DeviceOrientationEvent.requestPermission)
    DeviceOrientationEvent.requestPermission();
}

function mouseDragged() {  // alternativa: arrastrar el dedo
  c = [round(mouseX / width * 255), round(mouseY / height * 255), 128];
  send();
  return false;
}

function draw() {
  background(c[0], c[1], c[2]);
  fill(255); stroke(0); textAlign(CENTER, CENTER); textSize(18);
  text('secure: ' + isSecureContext + '  ws: ' + socket.readyState +
       '\neventos: ' + n +
       '\nalpha: ' + o.alpha + '\nbeta: ' + o.beta + '\ngamma: ' + o.gamma +
       '\nRGB: ' + c.join(', '),
       width / 2, height / 2);
}
</script>
</body></html>
)rawliteral";

void setColor(int i, int v) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(PINS[i], v);
#else
  ledcWrite(i, v);
#endif
}

void onWsEvent(AsyncWebSocket *s, AsyncWebSocketClient *cl, AwsEventType type,
               void *arg, uint8_t *data, size_t len) {
  if (type != WS_EVT_DATA) return;
  char buf[24];
  len = min(len, sizeof(buf) - 1);
  memcpy(buf, data, len);
  buf[len] = 0;
  int r, g, b;
  if (sscanf(buf, "%d,%d,%d", &r, &g, &b) == 3) {
    setColor(0, constrain(r, 0, 255));
    setColor(1, constrain(g, 0, 255));
    setColor(2, constrain(b, 0, 255));
  }
}

void setup() {
  for (int i = 0; i < 3; i++) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttach(PINS[i], 5000, 8);
#else
    ledcSetup(i, 5000, 8);
    ledcAttachPin(PINS[i], i);
#endif
  }
  WiFi.softAP("ESP32-KY009", "12345678");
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
