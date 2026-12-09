/*
  Manda por USB (puerto serie) el estado de un joystick analógico con pulsador.
  El navegador lo lee con Web Serial desde el botón del sketch del mapa.

  Cableado (ESP32 clásica; cambia los pines abajo si usas otros)
    Joystick  VRx -> GPIO34   VRy -> GPIO35      (ADC1, solo entrada)
              SW  -> GPIO32   (a GND al pulsar; se usa INPUT_PULLUP)
              +5V -> 3V3      GND -> GND           (alimenta el módulo a 3V3)
  Los ejes deben ir en pines ADC1 (GPIO32–39 en la ESP32 clásica). En una S2/S3 son GPIO1–10.

  Protocolo (115200 baudios, texto, una línea por muestra):
      J,<x>,<y>,<btn>\n      x, y: enteros -127..127 (y positivo = abajo)   btn: 0 / 1
  Se envía al cambiar algo y, además, un latido cada 250 ms.

  Importante: cierra el monitor serie (pio device monitor / IDE) antes de conectar desde el navegador:
  el puerto solo lo puede abrir un programa a la vez.
*/
#include <Arduino.h>

// ---------------------------------------------------------------- configuración
const int PIN_X  = 34;
const int PIN_Y  = 35;
const int PIN_SW = 32;

const bool     INVERTIR_X   = true;
const bool     INVERTIR_Y   = false;
const float    ZONA_MUERTA  = 0.10f;   // fracción del recorrido ignorada alrededor del centro
const float    SUAVIZADO    = 0.35f;   // 0..1 (1 = sin suavizado)
const uint32_t PERIODO_MS   = 10;      // 100 Hz
const uint32_t LATIDO_MS    = 250;     // reenvío aunque no cambie nada
const uint32_t REBOTE_MS    = 8;       // antirrebote del pulsador
const int      MUESTRAS_ADC = 8;       // promedio por lectura (el ADC de la ESP32 es ruidoso)
const uint32_t BAUDIOS      = 115200;

// ---------------------------------------------------------------- estado
int   centroX = 2048, centroY = 2048;
float fx = 0, fy = 0;                 // ejes suavizados (-1..1)

int leerADC(int pin) {
  long suma = 0;
  for (int i = 0; i < MUESTRAS_ADC; i++) suma += analogRead(pin);
  return suma / MUESTRAS_ADC;
}

// Mide el centro en reposo (no toques el stick al conectar)
void calibrar() {
  long sx = 0, sy = 0;
  const int n = 64;
  for (int i = 0; i < n; i++) { sx += leerADC(PIN_X); sy += leerADC(PIN_Y); delay(4); }
  centroX = sx / n;
  centroY = sy / n;
}

// ADC (0..4095) -> -1..1, con zona muerta y cada mitad escalada a su propio recorrido
float normalizar(int v, int centro) {
  const float arriba = max(4095 - centro, 1);
  const float abajo  = max(centro, 1);
  float n = (v >= centro) ? (v - centro) / arriba : (v - centro) / abajo;
  float a = fabsf(n);
  if (a < ZONA_MUERTA) return 0;
  a = (a - ZONA_MUERTA) / (1.0f - ZONA_MUERTA);
  return constrain(n < 0 ? -a : a, -1.0f, 1.0f);
}

// pulsador con antirrebote (true = pulsado)
bool leerPulsador() {
  static bool ultimo = false, estable = false;
  static uint32_t tCambio = 0;
  bool lectura = (digitalRead(PIN_SW) == LOW);
  if (lectura != ultimo) { ultimo = lectura; tCambio = millis(); }
  if (millis() - tCambio >= REBOTE_MS) estable = ultimo;
  return estable;
}

// ---------------------------------------------------------------- Arduino
void setup() {
  Serial.begin(BAUDIOS);
  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);       // rango completo ~0–3,3 V
  pinMode(PIN_SW, INPUT_PULLUP);

  delay(300);                           // deja estabilizar el stick y el ADC
  calibrar();
}

void loop() {
  static uint32_t ultimo = 0, ultimoEnvio = 0;
  static bool    pulsadoEnviado = false;
  static int     xEnviado = 0, yEnviado = 0;

  if (millis() - ultimo < PERIODO_MS) return;
  ultimo = millis();

  bool pulsado = leerPulsador();

  fx += SUAVIZADO * (normalizar(leerADC(PIN_X), centroX) - fx);
  fy += SUAVIZADO * (normalizar(leerADC(PIN_Y), centroY) - fy);

  int x = (int)lroundf(fx * 127.0f) * (INVERTIR_X ? -1 : 1);
  int y = (int)lroundf(fy * 127.0f) * (INVERTIR_Y ? -1 : 1);

  bool cambio = (pulsado != pulsadoEnviado) || x != xEnviado || y != yEnviado;
  if (cambio || millis() - ultimoEnvio >= LATIDO_MS) {
    Serial.printf("J,%d,%d,%d\n", x, y, pulsado ? 1 : 0);
    pulsadoEnviado = pulsado; xEnviado = x; yEnviado = y;
    ultimoEnvio = millis();
  }
}
