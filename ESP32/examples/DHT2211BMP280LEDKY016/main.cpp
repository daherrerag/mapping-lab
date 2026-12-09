#include <Arduino.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <Wire.h>
#include <ESPAsyncWebServer.h>
#include <DHT.h>               // "DHT sensor library" (Adafruit) + Adafruit Unified Sensor
#include <Adafruit_BMP280.h>   // Adafruit BMP280 Library

const int PIN_DHT22 = 4;
const int PIN_DHT11 = 27;
const int PIN_SDA   = 21;
const int PIN_SCL   = 22;

DHT dht22(PIN_DHT22, DHT22);
DHT dht11(PIN_DHT11, DHT11);
Adafruit_BMP280 bmp(&Wire);
bool bmpOk = false;

AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

// ---------- KY-016 LED RGB (catodo comun: "-" a GND) ----------
const int PIN_R = 25, PIN_G = 26, PIN_B = 33;

// Ciclo de colores (R,G,B de 0 a 255)
const uint8_t CICLO[][3] = {
  {255, 0, 0}, {255, 120, 0}, {255, 255, 0}, {0, 255, 0},
  {0, 255, 255}, {0, 0, 255}, {160, 0, 255}, {255, 0, 160}
};
const int N_CICLO = sizeof(CICLO) / sizeof(CICLO[0]);

// PWM compatible con Arduino-ESP32 2.x y 3.x
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  void pwmInit(int pin, int ch) { ledcAttach(pin, 5000, 8); }
  void pwmSet(int pin, int ch, int v) { ledcWrite(pin, v); }
#else
  void pwmInit(int pin, int ch) { ledcSetup(ch, 5000, 8); ledcAttachPin(pin, ch); }
  void pwmSet(int pin, int ch, int v) { ledcWrite(ch, v); }
#endif

void ponerColor(int i) {
  i %= N_CICLO;
  pwmSet(PIN_R, 0, CICLO[i][0]);
  pwmSet(PIN_G, 1, CICLO[i][1]);
  pwmSet(PIN_B, 2, CICLO[i][2]);
}

// El navegador manda "c,N": N = indice del color en el ciclo
void onWsEvent(AsyncWebSocket *s, AsyncWebSocketClient *c, AwsEventType type,
               void *arg, uint8_t *data, size_t len) {
  if (type == WS_EVT_DATA && len > 2 && data[0] == 'c' && data[1] == ',') {
    char buf[8] = {0};
    memcpy(buf, data + 2, min(len - 2, (size_t)7));
    ponerColor(atoi(buf));
  }
}

const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<script src="/p5.min.js" charset="utf-8"></script>
</head><body>
<script>
// Orden de los campos que envia la ESP32 (una medicion por sensor y magnitud)
const CAMPOS = ['d22T', 'd22H',      // DHT22: temperatura, humedad
                'd11T', 'd11H',      // DHT11: temperatura, humedad
                'bmpT', 'bmpP'];     // BMP280: temperatura, presion

// Nombres de las propiedades en el GeoJSON, separadas por sensor
const EXPORT = {
  d22T: 'dht22_temp_c',  d22H: 'dht22_hum_pct',
  d11T: 'dht11_temp_c',  d11H: 'dht11_hum_pct',
  bmpT: 'bmp280_temp_c', bmpP: 'bmp280_pres_hpa'
};
// Campos de versiones anteriores: solo se exportan si la muestra los tiene
const LEGADO = {
  mq2: 'mq2_gas_adc', bmeH: 'bme280_hum_pct',
  bnoHead: 'bno055_heading_deg', bnoRoll: 'bno055_roll_deg', bnoPitch: 'bno055_pitch_deg',
  calS: 'bno055_cal_sys', calG: 'bno055_cal_gyro', calA: 'bno055_cal_accel', calM: 'bno055_cal_mag'
};

let ult = {};                       // ultima lectura de la ESP32
let pos = { lat: null, lon: null, acc: null };    // ultima posicion del movil
let datos = [];                     // recorrido (espejo en memoria de IndexedDB)
let db = null, conectado = false;
let pLo = 0, pSpan = 1;             // rango automatico de presion (se recalcula en draw)
let selVista;

// Cambio de color del KY-016 cada PASO_M metros recorridos
const PASO_M = 5;
const ACC_MAX = 10;                 // se ignoran lecturas de GPS con peor precision (m)
let hito = null, idxColor = 0, sock = null;

function distM(a, b) {              // distancia Haversine en metros
  const R = 6371000, r = Math.PI / 180;
  const dLa = (b.lat - a.lat) * r, dLo = (b.lon - a.lon) * r;
  const h = Math.sin(dLa / 2) ** 2 +
            Math.cos(a.lat * r) * Math.cos(b.lat * r) * Math.sin(dLo / 2) ** 2;
  return 2 * R * Math.asin(Math.sqrt(h));
}

function revisarHito() {
  if (pos.lat === null || pos.acc > ACC_MAX) return;
  if (!hito) { hito = { lat: pos.lat, lon: pos.lon }; return; }
  if (distM(hito, pos) >= PASO_M) {
    idxColor++;
    hito = { lat: pos.lat, lon: pos.lon };
    if (sock && sock.readyState === 1) sock.send('c,' + idxColor);
  }
}

// Rangos para colorear las lineas
const TMP_MIN = 15, TMP_MAX = 35;   // °C
const HUM_MIN = 20, HUM_MAX = 90;   // %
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
// Muestras guardadas con versiones anteriores -> nombres actuales por sensor
function migrar(d) {
  if ('bmpP' in d && 'd22T' in d) return d;                       // version actual
  if ('d22T' in d)                                                // DHT22 + DHT11 + BME280 + BNO055
    return Object.assign({}, d, { bmpT: d.bmeT, bmpP: d.bmeP });
  const v2 = 'dhtT' in d;                                         // DHT22 + BMP280 + MQ2
  return { ms: d.ms, lat: d.lat, lon: d.lon, acc: d.acc,
           d22T: v2 ? d.dhtT : d.tmp, d22H: v2 ? d.dhtH : d.hum,
           bmpT: v2 ? d.bmpT : NaN,   bmpP: v2 ? d.bmpP : d.pre,
           mq2: v2 ? d.mq2 : d.gas };
}

// ---------- WebSocket con reconexion ----------
function conectar() {
  const s = new WebSocket('ws://' + location.host + '/ws');
  sock = s;
  s.onopen = () => { conectado = true; s.send('c,' + idxColor); };
  s.onmessage = (e) => {
    const v = e.data.split(',').map(Number);          // "nan" -> NaN
    ult = {};
    CAMPOS.forEach((k, i) => { ult[k] = v[i]; });
    if (pos.lat === null) return;   // sin GPS no hay punto en el mapa
    const d = Object.assign({ ms: Date.now(), lat: pos.lat, lon: pos.lon, acc: pos.acc }, ult);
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
    features: filas.map(d => {
      const props = { t: new Date(d.ms).toISOString(), ms: d.ms, acc: d.acc };
      for (const [k, nombre] of Object.entries(EXPORT)) props[nombre] = d[k];
      for (const [k, nombre] of Object.entries(LEGADO)) if (d[k] !== undefined) props[nombre] = d[k];
      return {
        type: 'Feature',
        geometry: { type: 'Point', coordinates: [d.lon, d.lat] },  // GeoJSON: lon primero
        properties: props
      };
    })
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
const f1 = v => isFinite(v) ? v.toFixed(1) : '--';
const f0 = v => isFinite(v) ? Math.round(v) : '--';

// Vistas del mapa: cada una dibuja una linea paralela por sensor
// lo/hi: valores extremos de la escala de color, usados para la barra de la leyenda
const VISTAS = {
  'Temperatura': [
    { k: 'd22T', n: 'DHT22 temperatura',  col: colTemp, lo: () => TMP_MIN, hi: () => TMP_MAX },
    { k: 'd11T', n: 'DHT11 temperatura',  col: colTemp, lo: () => TMP_MIN, hi: () => TMP_MAX },
    { k: 'bmpT', n: 'BMP280 temperatura', col: colTemp, lo: () => TMP_MIN, hi: () => TMP_MAX } ],
  'Humedad': [
    { k: 'd22H', n: 'DHT22 humedad', col: colHum, lo: () => HUM_MIN, hi: () => HUM_MAX },
    { k: 'd11H', n: 'DHT11 humedad', col: colHum, lo: () => HUM_MIN, hi: () => HUM_MAX } ],
  'Presión': [
    { k: 'bmpP', n: 'BMP280 presión', col: colPre, lo: () => pLo, hi: () => pLo + pSpan } ]
};

// ---------- p5.js ----------
function setup() {
  createCanvas(320, 370);
  frameRate(10);                    // suficiente y ahorra bateria

  // GPS del movil (en Chrome Android necesita el flag de "origen inseguro")
  navigator.geolocation.watchPosition(
    p => {
      pos.lat = p.coords.latitude; pos.lon = p.coords.longitude; pos.acc = p.coords.accuracy;
      revisarHito();
    },
    err => console.log(err.message),
    { enableHighAccuracy: true }
  );

  // Pedir almacenamiento persistente y mantener la pantalla encendida
  try { navigator.storage?.persist?.(); } catch (e) {}
  try { navigator.wakeLock?.request('screen').catch(() => {}); } catch (e) {}

  createButton('Exportar GeoJSON').mousePressed(exportarGeoJSON);
  createSpan('  Ver: ');
  selVista = createSelect();
  Object.keys(VISTAS).forEach(n => selVista.option(n));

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
  noStroke(); fill(255); textSize(13);
  text('DHT22   ' + f1(ult.d22T) + ' °C   ' + f1(ult.d22H) + ' %', 10, 18);
  text('DHT11   ' + f0(ult.d11T) + ' °C   ' + f0(ult.d11H) + ' %', 10, 35);
  text('BMP280  ' + f1(ult.bmpT) + ' °C   ' + f1(ult.bmpP) + ' hPa', 10, 52);
  text(pos.lat !== null ? 'GPS ok (±' + Math.round(pos.acc) + ' m)' : 'sin GPS', 10, 69);
  text(conectado ? 'ESP32 ok' : 'ESP32 desconectada', 10, 86);
  text('muestras: ' + datos.length, 200, 69);
  text('color: ' + (idxColor % 8 + 1) + ' (' + idxColor + ')', 200, 86);

  // Leyenda de la vista elegida: una barra de color por linea, en el mismo orden que se dibujan
  const lineas = VISTAS[selVista ? selVista.value() : 'Temperatura'];
  textSize(12);
  fill(200); text('Líneas (en orden):', 10, 312);
  lineas.forEach((l, j) => {
    const y = 327 + j * 15;
    strokeWeight(4);
    for (let x = 0; x < 40; x++) {
      stroke(l.col(lerp(l.lo(), l.hi(), x / 39)));
      line(10 + x, y - 4, 11 + x, y - 4);
    }
    noStroke(); fill(255); text(l.n, 56, y);
  });
  noStroke();

  if (datos.length === 0) return;

  // Rango automatico de presion
  const ps = datos.map(d => d.bmpP).filter(isFinite);
  if (ps.length) { pLo = min(ps); pSpan = max(max(ps) - pLo, 1); }

  // Limites del recorrido, escala uniforme y correccion por latitud
  const lats = datos.map(d => d.lat), lons = datos.map(d => d.lon);
  const minLat = min(lats), minLon = min(lons);
  const c = cos(radians(lats[0]));
  const spanX = (max(lons) - minLon) * c, spanY = max(lats) - minLat;
  const k = 150 / max(spanX, spanY, 0.0002);
  const xy = d => ({ x: 40 + (d.lon - minLon) * c * k,
                     y: 290 - (d.lat - minLat) * k });

  // Lineas paralelas (desplazamiento perpendicular a cada segmento)
  strokeWeight(2);
  for (let i = 1; i < datos.length; i++) {
    const a = xy(datos[i - 1]), b = xy(datos[i]), d = datos[i];
    const dx = b.x - a.x, dy = b.y - a.y, len = Math.hypot(dx, dy) || 1;
    const nx = -dy / len, ny = dx / len;
    lineas.forEach((l, j) => {
      const off = (j - (lineas.length - 1) / 2) * 3.5;
      stroke(l.col(d[l.k]));
      line(a.x + nx * off, a.y + ny * off, b.x + nx * off, b.y + ny * off);
    });
  }

  // Posicion actual
  const p = xy(datos[datos.length - 1]);
  noStroke(); fill(255); circle(p.x, p.y, 8);
}
</script>
</body>
</html>
)rawliteral";

// ---------- Utilidades ----------
// Imprime un float con 'dec' decimales, o "nan" si no es valido
void fmt(char *dst, size_t n, float v, int dec) {
  if (isnan(v)) snprintf(dst, n, "nan");
  else snprintf(dst, n, "%.*f", dec, v);
}

bool presente(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

unsigned long lastSend = 0;

void setup() {
  Serial.begin(115200);

  pwmInit(PIN_R, 0); pwmInit(PIN_G, 1); pwmInit(PIN_B, 2);
  ponerColor(0);

  dht22.begin();
  dht11.begin();

  Wire.begin(PIN_SDA, PIN_SCL);

  // BMP280: 0x76 o 0x77 segun el modulo (si el chip fuera un BME280, tambien se acepta: 0x60)
  for (uint8_t a : {0x76, 0x77}) {
    if (presente(a) && (bmp.begin(a) || bmp.begin(a, 0x60))) { bmpOk = true; break; }
  }
  if (bmpOk) {
    bmp.setSampling(Adafruit_BMP280::MODE_NORMAL,
                    Adafruit_BMP280::SAMPLING_X2,    // temperatura
                    Adafruit_BMP280::SAMPLING_X16,   // presion
                    Adafruit_BMP280::FILTER_X4,
                    Adafruit_BMP280::STANDBY_MS_500);
  } else {
    Serial.println("BMP280 no encontrado: revisa cableado y direccion I2C");
  }

  WiFi.softAP("ESP32-Ruta-1", "12345678");
  ws.onEvent(onWsEvent);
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

  if (now - lastSend >= 2000) {                     // una muestra cada 2 s (el DHT22 no admite mas rapido)
    lastSend = now;

    // DHT22 y DHT11 (NaN si falla la lectura)
    float d22T = dht22.readTemperature(), d22H = dht22.readHumidity();
    float d11T = dht11.readTemperature(), d11H = dht11.readHumidity();

    // BMP280
    float bmpT = bmpOk ? bmp.readTemperature() : NAN;
    float bmpP = bmpOk ? bmp.readPressure() / 100.0f : NAN;   // Pa -> hPa

    // Formato: d22T,d22H,d11T,d11H,bmpT,bmpP
    char a[12], b[12], c[12], d[12], e[12], f[12], buf[80];
    fmt(a, sizeof(a), d22T, 1);
    fmt(b, sizeof(b), d22H, 1);
    fmt(c, sizeof(c), d11T, 0);                     // el DHT11 solo da enteros
    fmt(d, sizeof(d), d11H, 0);
    fmt(e, sizeof(e), bmpT, 1);
    fmt(f, sizeof(f), bmpP, 1);
    snprintf(buf, sizeof(buf), "%s,%s,%s,%s,%s,%s", a, b, c, d, e, f);
    ws.textAll(buf);
  }
}
