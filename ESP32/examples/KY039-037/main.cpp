#include <Arduino.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <ESPAsyncWebServer.h>

// ---------- Hardware ----------
// Alimenta ambos sensores a 3.3 V para que la salida analogica no supere
// lo que tolera el ADC de la ESP32. Usa pines ADC1 (funcionan con Wi-Fi).
const int PIN_PULSE = 35;  // KY-039 (pulso cardiaco), pin S
const int PIN_SOUND = 34;  // KY-037 (sonido), pin AO

// ---------- Ajustes del KY-039 ----------
const bool PULSE_INVERT = false;  // pon true si los picos salen "hacia abajo"
const int  PULSE_MIN_AMP = 20;    // amplitud minima (cuentas ADC) para contar un latido

AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<script src="/p5.min.js" charset="utf-8"></script>
</head><body>
<script>
let bpm = 0, snd = 0;               // ultima lectura de la ESP32
let pos = { lat: null, lon: null, acc: null }; // ultima posicion del movil
let datos = [];                     // recorrido (espejo en memoria de IndexedDB)
let db = null, conectado = false;

// Rangos para colorear las lineas
const BPM_MIN = 50, BPM_MAX = 140;  // lpm
const SND_MAX = 1500;               // amplitud pico a pico (0-4095)

// ---------- IndexedDB ----------
function abrirDB() {
  return new Promise((ok, fail) => {
    const rq = indexedDB.open('mapeo', 1);
    rq.onupgradeneeded = () => rq.result.createObjectStore('m', { autoIncrement: true });
    rq.onsuccess = () => { db = rq.result; ok(); };
    rq.onerror = () => fail(rq.error);
  });
}
function leerTodo() {
  return new Promise(ok => {
    db.transaction('m').objectStore('m').getAll().onsuccess = e => ok(e.target.result);
  });
}
function guardar(d) {
  if (db) db.transaction('m', 'readwrite').objectStore('m').add(d);
}

// ---------- WebSocket con reconexion ----------
function conectar() {
  const s = new WebSocket('ws://' + location.host + '/ws');
  s.onopen = () => { conectado = true; };
  s.onmessage = (e) => {
    [bpm, snd] = e.data.split(',').map(Number);
    if (pos.lat === null) return;   // sin GPS no hay punto en el mapa
    const d = { ms: Date.now(), lat: pos.lat, lon: pos.lon, acc: pos.acc, bpm, snd };
    datos.push(d);
    guardar(d);
  };
  s.onclose = () => { conectado = false; setTimeout(conectar, 1000); };
  s.onerror = () => s.close();
}

// ---------- Exportar GeoJSON ----------
async function exportarGeoJSON() {
  const filas = db ? await leerTodo() : datos;
  const geo = {
    type: 'FeatureCollection',
    features: filas.map(d => ({
      type: 'Feature',
      geometry: { type: 'Point', coordinates: [d.lon, d.lat] },  // GeoJSON: lon primero
      properties: { t: new Date(d.ms).toISOString(), ms: d.ms, acc: d.acc,
                    bpm: d.bpm, snd: d.snd }
    }))
  };
  const blob = new Blob([JSON.stringify(geo)], { type: 'application/geo+json' });
  const a = document.createElement('a');
  a.href = URL.createObjectURL(blob);
  a.download = 'recorrido-' + new Date().toISOString().slice(0, 19).replace(/:/g, '-') + '.geojson';
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 1000);
}

// ---------- p5.js ----------
function setup() {
  createCanvas(320, 320);
  frameRate(10);                    // suficiente y ahorra bateria

  // GPS del movil (en Chrome Android necesita el flag de "origen inseguro")
  navigator.geolocation.watchPosition(
    p => { pos.lat = p.coords.latitude; pos.lon = p.coords.longitude; pos.acc = p.coords.accuracy; },
    err => console.log(err.message),
    { enableHighAccuracy: true }
  );

  // Pedir almacenamiento persistente y mantener la pantalla encendida
  try { navigator.storage?.persist?.(); } catch (e) {}
  try { navigator.wakeLock?.request('screen').catch(() => {}); } catch (e) {}

  createButton('Exportar GeoJSON').mousePressed(exportarGeoJSON);

  // Primero cargar lo guardado, luego abrir el WebSocket
  abrirDB()
    .then(leerTodo)
    .then(filas => { datos = filas; })
    .catch(e => console.log('IndexedDB: ' + e))
    .then(conectar);
}

function draw() {
  background(30);

  noStroke(); fill(255); textSize(14);
  text((bpm ? bpm + ' lpm' : 'sin pulso') + '   sonido ' + snd, 10, 20);
  text(pos.lat !== null ? 'GPS ok (±' + Math.round(pos.acc) + ' m)' : 'sin GPS', 10, 38);
  text(conectado ? 'ESP32 ok' : 'ESP32 desconectada', 10, 56);
  text('muestras: ' + datos.length, 200, 38);
  fill(80, 120, 255); text('línea 1: pulso (azul→rojo = más lpm)', 10, 292);
  fill(0, 220, 0);    text('línea 2: sonido (verde→rojo = más fuerte)', 10, 310);

  if (datos.length === 0) return;

  // Limites del recorrido, escala uniforme y correccion por latitud
  const lats = datos.map(d => d.lat), lons = datos.map(d => d.lon);
  const minLat = min(lats), minLon = min(lons);
  const c = cos(radians(lats[0]));
  const spanX = (max(lons) - minLon) * c, spanY = max(lats) - minLat;
  const k = 190 / max(spanX, spanY, 0.0002);
  const xy = d => ({ x: 40 + (d.lon - minLon) * c * k,
                     y: 270 - (d.lat - minLat) * k });

  // Dos lineas paralelas (desplazamiento perpendicular a cada segmento)
  strokeWeight(3);
  for (let i = 1; i < datos.length; i++) {
    const a = xy(datos[i - 1]), b = xy(datos[i]);
    const dx = b.x - a.x, dy = b.y - a.y, len = Math.hypot(dx, dy) || 1;
    const nx = -dy / len * 2, ny = dx / len * 2;

    if (datos[i].bpm > 0)
      stroke(lerpColor(color('blue'), color('red'), map(datos[i].bpm, BPM_MIN, BPM_MAX, 0, 1, true)));
    else
      stroke(90);                   // gris = sin lectura de pulso
    line(a.x + nx, a.y + ny, b.x + nx, b.y + ny);

    stroke(lerpColor(color('green'), color('red'), map(datos[i].snd, 0, SND_MAX, 0, 1, true)));
    line(a.x - nx, a.y - ny, b.x - nx, b.y - ny);
  }

  // Posicion actual
  const p = xy(datos[datos.length - 1]);
  noStroke(); fill(255); circle(p.x, p.y, 8);
}
</script>
</body>
</html>
)rawliteral";

// ---------- Procesamiento de sensores ----------
unsigned long lastSample = 0, lastSend = 0, lastBeat = 0;
float base = 0, sm = 0, amp = 0, bpm = 0;
bool above = false;
int sndPk = 0;  // amplitud pico a pico maxima de sonido en la ventana actual

// Se llama cada 10 ms (100 Hz)
void muestrear() {
  unsigned long now = millis();

  // --- KY-039: deteccion de latidos ---
  int v = analogRead(PIN_PULSE);
  if (base == 0) base = v;
  base += (v - base) * 0.005f;                      // linea base lenta
  float s = PULSE_INVERT ? (base - v) : (v - base);
  sm += (s - sm) * 0.3f;                            // suavizado
  amp += (fabsf(sm) - amp) * 0.01f;                 // envolvente de amplitud
  float thr = max((float)PULSE_MIN_AMP, amp * 1.2f);

  if (!above && sm > thr) {
    above = true;
    if (now - lastBeat > 300) {                     // periodo refractario (max ~200 lpm)
      unsigned long iv = now - lastBeat;
      if (lastBeat && iv < 2000) {
        float inst = 60000.0f / iv;
        bpm = (bpm == 0) ? inst : bpm * 0.7f + inst * 0.3f;
      }
      lastBeat = now;
    }
  } else if (above && sm < thr * 0.5f) {
    above = false;
  }
  if (now - lastBeat > 3000) bpm = 0;               // sin latidos recientes

  // --- KY-037: rafaga corta (~1 ms) para medir amplitud pico a pico ---
  int mn = 4095, mx = 0;
  for (int i = 0; i < 20; i++) {
    int a = analogRead(PIN_SOUND);
    if (a < mn) mn = a;
    if (a > mx) mx = a;
    delayMicroseconds(50);
  }
  sndPk = max(sndPk, mx - mn);
}

void setup() {
  Serial.begin(115200);
  analogReadResolution(12);

  WiFi.softAP("ESP32-Ruta-3", "12345678");
  server.addHandler(&ws);
  server.on("/", HTTP_GET, [](AsyncWebServerRequest *r) {
    r->send(200, "text/html", PAGE);
  });
  LittleFS.begin(true);
  // Si existe /p5.min.js.gz se sirve comprimido automaticamente
  server.serveStatic("/p5.min.js", LittleFS, "/p5.min.js");
  server.begin();
}

void loop() {
  ws.cleanupClients();
  unsigned long now = millis();

  if (now - lastSample >= 10) {
    lastSample = now;
    muestrear();
  }

  if (now - lastSend >= 2000) {                     // una muestra cada 2 s
    lastSend = now;
    char buf[24];
    snprintf(buf, sizeof(buf), "%d,%d", (int)(bpm + 0.5f), sndPk);
    ws.textAll(buf);
    sndPk = 0;                                      // reinicia la ventana de sonido
  }
}
