#include <LittleFS.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>
#include <DHT.h>

const int PIN_MQ = 34;
DHT dht(4, DHT22);
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<script src="/p5.min.js" charset="utf-8"></script>
</head><body>
<script>
let temp = 0, hum = 0, mq = 0;// ltima lectura de la ESP32
let pos = { lat: null, lon: null }; // ultima posición del movil
let datos = []; //recorrido, una muestra cada 2 s

function setup() {
  createCanvas(320, 320);

  //cada mensaje de la ESP32 (cada 2 s) = una muestra nueva
  const socket = new WebSocket('ws://' + location.host + '/ws');
  socket.onmessage = (e) => {
    [temp, hum, mq] = e.data.split(',').map(Number);
    if (pos.lat === null) return;    // sin GPS no hay punto en el mapa
    datos.push({ ms: Date.now(), lat: pos.lat, lon: pos.lon,
                 temp: temp, hum: hum, mq: mq });
  };

  // GPS del mvil (en Chrome Android necesita el flag de "origen inseguro")
  navigator.geolocation.watchPosition(
    p => { pos.lat = p.coords.latitude; pos.lon = p.coords.longitude; },
    err => console.log(err.message),
    { enableHighAccuracy: true }
  );

  createButton('Exportar JSON').mousePressed(() => {
    const blob = new Blob([JSON.stringify(datos)], { type: 'application/json' });
    const a = document.createElement('a');
    a.href = URL.createObjectURL(blob);
    a.download = 'recorrido.json';
    a.click();
  });
}

function draw() {
  background(30);

  // Texto con valores actuales
  noStroke(); fill(255); textSize(14);
  text(temp.toFixed(1) + ' °C   ' + hum.toFixed(0) + ' %   MQ ' + mq, 10, 20);
  text(pos.lat ? 'GPS ok' : 'sin GPS', 10, 38);
  text('muestras: ' + datos.length, 220, 38);
  fill(255, 140, 0); text('línea 1: temperatura', 10, 56);
  fill(0, 255, 0);   text('línea 2: MQ', 180, 56);

  if (datos.length === 0) return;

  //limites del recorrido para escalarlo al canvas
  const lats = datos.map(d => d.lat), lons = datos.map(d => d.lon);
  const minLat = min(lats), minLon = min(lons);
  const span = max(max(lats) - minLat, max(lons) - minLon, 0.0002);

  const xy = (d) => ({
    x: 40 + (d.lon - minLon) / span * 240,
    y: 300 - (d.lat - minLat) / span * 220
  });

  // Dos lineas paralelas, cada una coloreada por un sensor
  strokeWeight(3);
  for (let i = 1; i < datos.length; i++) {
    const a = xy(datos[i - 1]), b = xy(datos[i]);

    stroke(lerpColor(color('blue'), color('red'), map(datos[i].temp, 15, 40, 0, 1, true)));
    line(a.x - 2, a.y - 2, b.x - 2, b.y - 2);

    stroke(lerpColor(color('green'), color('red'), map(datos[i].mq, 0, 4095, 0, 1)));
    line(a.x + 2, a.y + 2, b.x + 2, b.y + 2);
  }

  //posicion actual
  const p = xy(datos[datos.length - 1]);
  noStroke(); fill(255); circle(p.x, p.y, 8);
}
</script>
</body>
</html>
)rawliteral";

void setup() {
  Serial.begin(115200);
  dht.begin();
  WiFi.softAP("ESP32-Ruta-3", "12345678");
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
  if (millis() - last >= 2000) { //muestra cada 2 s
    last = millis();
    float t = dht.readTemperature(), h = dht.readHumidity();
    if (isnan(t) || isnan(h)) return;
    char buf[32];
    snprintf(buf, sizeof(buf), "%.1f,%.1f,%d", t, h, analogRead(PIN_MQ));
    ws.textAll(buf);
  }
}
