#include <Arduino.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <Wire.h>
#include <ESPAsyncWebServer.h>
#include <DHT.h>               // "DHT sensor library" (Adafruit) + Adafruit Unified Sensor
#include <Adafruit_BMP280.h>   // Adafruit BMP280 Library

const int PIN_GAS = 34; // MQ2 - 5V
const int PIN_DHT = 4; // DHT22 3.3V
const int PIN_SDA = 21; //BMP280 3.3V
const int PIN_SCL = 22; //BMP280 3.3V

const unsigned long MQ2_WARMUP_MS = 60000;  // el MQ2 necesita calentarse; durante este tiempo el gas se envia como "nan"
                                            // (para lecturas fiables conviene dejarlo 3-5 min o mas)

DHT dht(PIN_DHT, DHT22);
Adafruit_BMP280 bmp(&Wire);
bool bmpOk = false;

AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<script src="/p5.min.js" charset="utf-8"></script>
</head><body>
<script>
// Ultima lectura de cada sensor (cada uno con su propia medicion)
let dhtT = NaN, dhtH = NaN;         // DHT22: temperatura y humedad
let bmpT = NaN, bmpP = NaN;         // BMP280: temperatura y presion
let mq2 = NaN;                      // MQ2: gas (cuentas ADC)
let pos = { lat: null, lon: null, acc: null };    // ultima posicion del movil
let datos = [];                     // recorrido (espejo en memoria de IndexedDB)
let db = null, conectado = false;
let pLo = 0, pSpan = 1;             // rango automatico de presion (se recalcula en draw)

// Rangos para colorear las lineas
const TMP_MIN = 15, TMP_MAX = 35;   // °C (DHT22 y BMP280)
const HUM_MIN = 20, HUM_MAX = 90;   // %
const GAS_MIN = 0,  GAS_MAX = 3000; // cuentas ADC del MQ2 (0-4095), ajustalo tras probar en aire limpio
// La presion se colorea con el minimo y maximo del propio recorrido (asi se nota el cambio de altura)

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
// Muestras guardadas con la version anterior (tmp, hum, pre, gas) -> nombres nuevos por sensor
function migrar(d) {
  if ('dhtT' in d) return d;
  return { ms: d.ms, lat: d.lat, lon: d.lon, acc: d.acc,
           dhtT: d.tmp, dhtH: d.hum, bmpT: NaN, bmpP: d.pre, mq2: d.gas };
}

// ---------- WebSocket con reconexion ----------
function conectar() {
  const s = new WebSocket('ws://' + location.host + '/ws');
  s.onopen = () => { conectado = true; };
  s.onmessage = (e) => {
    [dhtT, dhtH, bmpT, bmpP, mq2] = e.data.split(',').map(Number);   // "nan" -> NaN
    if (pos.lat === null) return;   // sin GPS no hay punto en el mapa
    const d = { ms: Date.now(), lat: pos.lat, lon: pos.lon, acc: pos.acc, dhtT, dhtH, bmpT, bmpP, mq2 };
    datos.push(d);
    guardar(d);
  };
  s.onclose = () => { conectado = false; setTimeout(conectar, 1000); };
  s.onerror = () => s.close();
}

// ---------- Exportar GeoJSON ----------
async function exportarGeoJSON() {
  const filas = (db ? await leerTodo() : datos).map(migrar);
  const geo = {
    type: 'FeatureCollection',
    features: filas.map(d => ({
      type: 'Feature',
      geometry: { type: 'Point', coordinates: [d.lon, d.lat] },  // GeoJSON: lon primero
      properties: {
        t: new Date(d.ms).toISOString(), ms: d.ms, acc: d.acc,
        dht22_temp_c: d.dhtT,  dht22_hum_pct: d.dhtH,       // DHT22
        bmp280_temp_c: d.bmpT, bmp280_pres_hpa: d.bmpP,     // BMP280
        mq2_gas_adc: d.mq2                                  // MQ2
      }
    }))
  };
  const blob = new Blob([JSON.stringify(geo)], { type: 'application/geo+json' });
  const a = document.createElement('a');
  a.href = URL.createObjectURL(blob);
  a.download = 'recorrido-' + new Date().toISOString().slice(0, 19).replace(/:/g, '-') + '.geojson';
  a.click();
  setTimeout(() => URL.revokeObjectURL(a.href), 1000);
}

// ---------- Colores (gris = sin lectura) ----------
const GRIS = () => color(90);
function colTemp(v) { return isFinite(v) ? lerpColor(color('blue'), color('red'), map(v, TMP_MIN, TMP_MAX, 0, 1, true)) : GRIS(); }
function colHum(v)  { return isFinite(v) ? lerpColor(color(255, 220, 0), color(0, 80, 255), map(v, HUM_MIN, HUM_MAX, 0, 1, true)) : GRIS(); }
function colPre(v)  { return isFinite(v) ? lerpColor(color(180, 120, 255), color(255, 140, 0), map(v, pLo, pLo + pSpan, 0, 1, true)) : GRIS(); }
function colGas(v)  { return isFinite(v) ? lerpColor(color('green'), color('red'), map(v, GAS_MIN, GAS_MAX, 0, 1, true)) : GRIS(); }
const f1 = v => isFinite(v) ? v.toFixed(1) : '--';

// ---------- p5.js ----------
function setup() {
  createCanvas(320, 390);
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
    .then(filas => { datos = filas.map(migrar); })
    .catch(e => console.log('IndexedDB: ' + e))
    .then(conectar);
}

function draw() {
  background(30);

  // Lecturas actuales, agrupadas por sensor
  noStroke(); fill(255); textSize(14);
  text('DHT22   ' + f1(dhtT) + ' °C   ' + f1(dhtH) + ' %', 10, 20);
  text('BMP280  ' + f1(bmpT) + ' °C   ' + f1(bmpP) + ' hPa', 10, 38);
  text('MQ2     gas ' + (isFinite(mq2) ? Math.round(mq2) : '--'), 10, 56);
  text(pos.lat !== null ? 'GPS ok (±' + Math.round(pos.acc) + ' m)' : 'sin GPS', 10, 74);
  text(conectado ? 'ESP32 ok' : 'ESP32 desconectada', 10, 92);
  text('muestras: ' + datos.length, 200, 74);

  textSize(12);
  fill(80, 120, 255);  text('DHT22 · temperatura (azul→rojo)', 10, 318);
  fill(255, 220, 0);   text('DHT22 · humedad (amarillo→azul)', 10, 333);
  fill(80, 120, 255);  text('BMP280 · temperatura (azul→rojo)', 10, 348);
  fill(200, 140, 255); text('BMP280 · presión (violeta→naranja)', 10, 363);
  fill(0, 220, 0);     text('MQ2 · gas (verde→rojo)', 10, 378);

  if (datos.length === 0) return;

  // Rango automatico de presion
  const ps = datos.map(d => d.bmpP).filter(isFinite);
  if (ps.length) { pLo = min(ps); pSpan = max(max(ps) - pLo, 1); }

  // Limites del recorrido, escala uniforme y correccion por latitud
  const lats = datos.map(d => d.lat), lons = datos.map(d => d.lon);
  const minLat = min(lats), minLon = min(lons);
  const c = cos(radians(lats[0]));
  const spanX = (max(lons) - minLon) * c, spanY = max(lats) - minLat;
  const k = 160 / max(spanX, spanY, 0.0002);
  const xy = d => ({ x: 40 + (d.lon - minLon) * c * k,
                     y: 295 - (d.lat - minLat) * k });

  // Cinco lineas paralelas, agrupadas por sensor:
  // DHT22 (2 lineas) | BMP280 (2 lineas) | MQ2 (1 linea)
  const OFF = [-6, -4, -1, 1, 4];   // desplazamiento perpendicular en px
  strokeWeight(1.8);
  for (let i = 1; i < datos.length; i++) {
    const a = xy(datos[i - 1]), b = xy(datos[i]), d = datos[i];
    const dx = b.x - a.x, dy = b.y - a.y, len = Math.hypot(dx, dy) || 1;
    const nx = -dy / len, ny = dx / len;
    const cols = [colTemp(d.dhtT), colHum(d.dhtH), colTemp(d.bmpT), colPre(d.bmpP), colGas(d.mq2)];
    for (let j = 0; j < 5; j++) {
      stroke(cols[j]);
      line(a.x + nx * OFF[j], a.y + ny * OFF[j], b.x + nx * OFF[j], b.y + ny * OFF[j]);
    }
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
unsigned long lastSample = 0, lastSend = 0;
unsigned long gasSum = 0;
int gasN = 0;

// Se llama cada 10 ms: acumula lecturas del MQ2 para promediarlas
void muestrear() {
  gasSum += analogRead(PIN_GAS);
  gasN++;
}

// Imprime un float con 'dec' decimales, o "nan" si no es valido
void fmt(char *dst, size_t n, float v, int dec) {
  if (isnan(v)) snprintf(dst, n, "nan");
  else snprintf(dst, n, "%.*f", dec, v);
}

void setup() {
  Serial.begin(115200);
  analogReadResolution(12);

  dht.begin();
  Wire.begin(PIN_SDA, PIN_SCL);
  bmpOk = bmp.begin(0x76) || bmp.begin(0x77);   // la direccion depende del modulo
  if (bmpOk) {
    bmp.setSampling(Adafruit_BMP280::MODE_NORMAL,
                    Adafruit_BMP280::SAMPLING_X2,    // temperatura
                    Adafruit_BMP280::SAMPLING_X16,   // presion
                    Adafruit_BMP280::FILTER_X4,
                    Adafruit_BMP280::STANDBY_MS_500);
  } else {
    Serial.println("BMP280 no encontrado: revisa cableado y direccion I2C");
  }

  WiFi.softAP("ESP32-Ruta-2", "12345678");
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

  if (now - lastSend >= 2000) {                     // una muestra cada 2 s (el DHT22 no admite mas rapido)
    lastSend = now;

    // DHT22 (NaN si falla la lectura)
    float dhtT = dht.readTemperature();
    float dhtH = dht.readHumidity();
    // BMP280
    float bmpT = bmpOk ? bmp.readTemperature() : NAN;
    float bmpP = bmpOk ? bmp.readPressure() / 100.0f : NAN;   // Pa -> hPa
    // MQ2
    float mq2 = (gasN > 0 && now >= MQ2_WARMUP_MS) ? (float)gasSum / gasN : NAN;
    gasSum = 0; gasN = 0;                           // reinicia la ventana del MQ2

    // Formato: dht_temp,dht_hum,bmp_temp,bmp_pres,mq2
    char a[12], b[12], c[12], d[12], e[12], buf[72];
    fmt(a, sizeof(a), dhtT, 1);
    fmt(b, sizeof(b), dhtH, 1);
    fmt(c, sizeof(c), bmpT, 1);
    fmt(d, sizeof(d), bmpP, 1);
    fmt(e, sizeof(e), mq2, 0);
    snprintf(buf, sizeof(buf), "%s,%s,%s,%s,%s", a, b, c, d, e);
    ws.textAll(buf);
  }
}
