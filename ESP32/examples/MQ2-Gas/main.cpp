#include <LittleFS.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>

const int PIN_MQ = 34;
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<script src="/p5.min.js" charset="utf-8"></script>
</head><body>
<script>
let socket, valor = 0;
const historial = [];
let registro = JSON.parse(localStorage.getItem('registro') || '[]');

function setup() {
  createCanvas(320, 200);

  socket = new WebSocket('ws://' + location.host + '/ws');
  socket.onmessage = (e) => {
    valor = Number(e.data);
    historial.push(valor);
    if (historial.length > width) historial.shift();
    registro.push({ t: Date.now(), v: valor });
  };

  //guardar en memoria del navegador cada 5seg
  setInterval(() => localStorage.setItem('registro', JSON.stringify(registro)), 5000);

  createButton('Exportar JSON').mousePressed(() => {
    const blob = new Blob([JSON.stringify(registro)], { type: 'application/json' });
    const a = document.createElement('a');
    a.href = URL.createObjectURL(blob);
    a.download = 'mq.json';
    a.click();
  });

  createButton('Borrar').mousePressed(() => {
    registro = [];
    localStorage.removeItem('registro');
  });
}

function draw() {
  background(30);

  //nivel actual entre (0-4095)
  fill(lerpColor(color('green'), color('red'), valor / 4095));
  rect(0, height - 20, map(valor, 0, 4095, 0, width), 20);

  // grafica del historial
  stroke(0, 255, 0);
  noFill();
  beginShape();
  historial.forEach((v, i) => vertex(i, map(v, 0, 4095, height - 25, 25)));
  endShape();

  // Vlaor actual y cantidad de muestras guardadas
  noStroke();
  fill(255);
  textSize(20);
  text(valor, 10, 22);
  textSize(12);
  text('guardadas: ' + registro.length, width - 110, 20);
}
</script>
</body>
</html>
)rawliteral";

void setup() {
  Serial.begin(115200);
  WiFi.softAP("ESP32-MQ", "12345678");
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
  if (millis() - last >= 200) {// lecturas por segundo 5
    last = millis();
    ws.textAll(String(analogRead(PIN_MQ)));
  }
}
