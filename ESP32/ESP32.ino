// ========================================================================================================================
//  LIBRERÍAS
// ========================================================================================================================

#define ENABLE_SERVICE_AUTH
#define ENABLE_FIRESTORE

#include <WiFi.h>
#include <time.h>
#include <FirebaseClient.h>
#include <WiFiClientSecure.h>
#include <HardwareSerial.h>
#include <Adafruit_Fingerprint.h>
#include <TFT_eSPI.h>
#include <SPI.h>

// ========================================================================================================================
//  WIFI Y NTP
// ========================================================================================================================

const char* ssid     = "xxxxx";
const char* password = "xxxx";

const char* ntpServer      = "pool.ntp.org";
const long  gmtOffset      = -18000;
const int   daylightOffset = 0;

// ========================================================================================================================
//  CREDENCIALES FIREBASE
// ========================================================================================================================

#define FIREBASE_CLIENT_EMAIL "xxxxxxxxxxxxxxxxxxxx.iam.gserviceaccount.com"
#define FIREBASE_PRIVATE_KEY  "-----BEGIN PRIVATE KEY-----\n xxxxxxxxxxxxxxxx ---END PRIVATE KEY-----\n"
#define FIREBASE_PROJECT_ID   "sistema-rfid-c1fcd"

// ========================================================================================================================
//  OBJETOS FIREBASE
// ========================================================================================================================

WiFiClientSecure ssl_client;
WiFiClientSecure ssl_client_cmd;

using AsyncClient = AsyncClientClass;
AsyncClient aClient(ssl_client);
AsyncClient aClientCmd(ssl_client_cmd);

FirebaseApp app;
ServiceAuth sa_auth(FIREBASE_CLIENT_EMAIL, FIREBASE_PROJECT_ID, FIREBASE_PRIVATE_KEY, 3000);
Firestore::Documents Docs;

// ========================================================================================================================
//  OBJETOS PARA LA PANTALLA
// ========================================================================================================================

TFT_eSPI tft = TFT_eSPI();
TFT_eSprite spReloj = TFT_eSprite(&tft);
  
//=======================================================================================================================
// Definicion de pines del ESP32
//=======================================================================================================================

// buzzer
#define BUZZER_PIN 21 

// Polaridad del modulo: true = suena cuando el pin esta en LOW; false = suena cuando esta en HIGH
const bool BUZZER_ACTIVO_EN_BAJO = true;
#define BUZZER_ON  (BUZZER_ACTIVO_EN_BAJO ? LOW  : HIGH)
#define BUZZER_OFF (BUZZER_ACTIVO_EN_BAJO ? HIGH : LOW)

// SENSOR AS608
HardwareSerial sensorHuella(2);
Adafruit_Fingerprint finger = Adafruit_Fingerprint(&sensorHuella);
const int PIN_RX_HUELLA = 16;// RX del ESP32 = GPIO17
const int PIN_TX_HUELLA = 17;// TX del ESP32 = GPIO16


// ========================================================================================================================
//  CONSTANTES
// ========================================================================================================================

const unsigned long INTERVALO_NTP = 10000;
const unsigned long INTERVALO_REVISION_COMANDO = 3000; // revisa cada 3 segundos


// ========================================================================================================================
//      VARIABLES GLOBALES
// ========================================================================================================================

unsigned long ultimaSincNTP = 0;
unsigned long ultimaRevisionComando = 0;
bool accesoYaEscrito = false;
struct tm timeinfoDelEvento;

const unsigned long TIMEOUT_FLUJO_ACCESO = 15000;  // maximo esperando a Firebase
unsigned long tiempoInicioFlujo    = 0;
unsigned long ultimoUsoCliente     = 0;            // ultimo intento que uso aClient
unsigned long ultimoIntentoWifi    = 0;
bool flujoAbortado = false;     // evita que respuestas tardias reactiven un intento cancelado
bool accesoEnviado = false;     // true cuando el acceso ya se mando a Firestore

// ========================================================================================================================
//      VARIABLES DE CONTROL DE ACCESO
// ========================================================================================================================

int    fingerprintIdPendiente   = 0;
String nombreIdEncontrado       = "";   // ID del doc en 
String nombreCompletoEncontrado = "";   // nombre legible
String tipoAccesoPendiente = "entrada"; 
Document<Values::Value> docEstadoGlobal;
bool estadoLeidoListo      = false;
bool accesoPatchResuelto = false;
bool estadoAccesoPatchResuelto = false;

// ========================================================================================================================
// VARIABLES PARA LA JORNADA LABORAL
// ========================================================================================================================

String jornadaIdPendiente = "";      // ID del documento de la jornada
String fechaJornadaPendiente = "";   // Fecha de la jornada (YYYY-MM-DD)
String estadoJornada = "";           // Estado actual de la jornada

bool jornadaExiste = false;          // Indica si la jornada ya existe en Firestore
bool jornadaPatchResuelto = false;
bool jornadaCreadaResuelta = false;

int cantidadEntradas = 0;
int cantidadSalidas = 0;

// ========================================================================================================================
//    VARIABLES DE ENROLAMIENTO
// ========================================================================================================================
String nombrePendienteEnrolar = "";
String documentoPendienteEnrolar = "";

//varibales para guardar el id asingando por el modulo
int fingerprintIdEnrolamiento = 0;
bool enrolamientoEnProceso = false;

//variables para borrar los id del sensor
int  idHuellaEliminar = 0;
bool eliminacionEnProceso = false;

// varaiables para evitar el pediudo de mas id en el sensor
String ultimoComandoProcesado = "";   // marca de tiempo del ultimo comando ejecutado
unsigned long tFinComando = 0;        // para el temporizador de seguridad

// ========================================================================================================================
//  PANTALLA TFT — COLORES Y LAYOUT
// ========================================================================================================================

#define RGB565(r, g, b) ((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

#define COLOR_FONDO       TFT_WHITE
#define COLOR_TITULO      RGB565(30, 30, 30)
#define COLOR_ACENTO      RGB565(56, 189, 248)
#define COLOR_BARRA       RGB565(46, 160, 67)
#define COLOR_EXITO       RGB565(46, 160, 67)
#define COLOR_ERROR       RGB565(220, 38, 38)
#define COLOR_TEXTO       RGB565(75, 85, 99)
#define COLOR_TEXTO_TENUE RGB565(140, 150, 160)

const int ANCHO_PANTALLA = 320;
const int ALTO_PANTALLA  = 480;
const int ALTO_BARRA_TITULO = 60;
const int Y_RELOJ      = 90;
const int ALTO_RELOJ   = 70;
const int Y_CONTENIDO  = 160;

enum PantallaActual {
  PANTALLA_NINGUNA,
  PANTALLA_PRINCIPAL,
  PANTALLA_HUELLA_DETECTADA,
  PANTALLA_ACCESO_PERMITIDO,
  PANTALLA_ACCESO_DENEGADO,
  PANTALLA_ENROLAMIENTO,
  PANTALLA_WIFI_CONECTANDO,
  PANTALLA_WIFI_CONECTADO,
  PANTALLA_FIREBASE_CONECTANDO,
  PANTALLA_ERROR_CONEXION,
  PANTALLA_SISTEMA_LISTO
};

PantallaActual pantallaActualMostrada = PANTALLA_NINGUNA;

const unsigned long TIEMPO_MOSTRAR_RESULTADO = 3000;
bool mostrandoResultado = false;
unsigned long tiempoInicioResultado = 0;

int segundoMostradoEnReloj = -1;


// ========================================================================================================================
//    ESTADOS DE FLUJO DE ACCESO
// ========================================================================================================================

enum EstadoFlujo {

  ESPERANDO_INPUT,            // Esperando una nueva huella

  BUSCANDO_USUARIO,           // Consulta el usuario en Firestore

  LEYENDO_ESTADO,             // Lee si el usuario está dentro o fuera

  ACTUALIZANDO_ESTADO,        // Actualiza estadoAcceso

  ESPERANDO_PATCH,            // Espera la respuesta del patch

  LEYENDO_JORNADA,            // Consulta la jornada del día

  ESPERANDO_LECTURA_JORNADA, 

  PROCESAR_JORNADA,           // Decide si crear o actualizar la jornada

  CREANDO_JORNADA,            // Crea la jornada del día

  ACTUALIZANDO_JORNADA,       // Actualiza una jornada existente

  LISTO_PARA_ESCRIBIR,        // Registra el acceso en Firestore

  REVISANDO_COMANDOS,         // Revisa comandos pendientes

  ENROLANDO_HUELLA,           // Espera el ID durante el enrolamiento

  ELIMINANDO_HUELLA           // Borra una huella del sensor

};

EstadoFlujo estadoActual = ESPERANDO_INPUT;


// ========================================================================================================================
//  FUNCIONES PARA BUZZER
// ========================================================================================================================


// Cada melodia es una lista de pares {frecuencia en Hz, duracion en ms}. Frecuencia 0 = silencio.
const int MELODIA_PERMITIDO[]  = {2200, 100,   0, 80,   2200, 100};   // dos beeps rapidos
const int MELODIA_DENEGADO[]   = {400, 1000};                          // un beep largo y grave
const int MELODIA_SOLICITAR[]  = {1000, 100,   0, 100,   1000, 100};  // aviso de enrolamiento

#define NUM_NOTAS(m) (sizeof(m) / sizeof(m[0]) / 2)

const int* melodiaActual = nullptr;
int melodiaNotas = 0;
int melodiaIndice = 0;
unsigned long melodiaInicioNota = 0;
bool melodiaActiva = false;

void buzzerInit() {
  ledcAttach(BUZZER_PIN, 2000, 8);
  ledcWrite(BUZZER_PIN, 255);   // silencio
}

void buzzerSonarNota(int frecuenciaHz) {
  if (frecuenciaHz <= 0) {
    ledcWrite(BUZZER_PIN, 255);
    return;
  }
  ledcChangeFrequency(BUZZER_PIN, frecuenciaHz, 8);
  ledcWrite(BUZZER_PIN, 128);   // 50 % de ciclo: volumen maximo en un buzzer pasivo
}

void reproducirMelodia(const int* melodia, int notas) {
  melodiaActual = melodia;
  melodiaNotas = notas;
  melodiaIndice = 0;
  melodiaInicioNota = millis();
  melodiaActiva = true;
  buzzerSonarNota(melodia[0]);
}

// Avanza la melodia; se llama en cada vuelta del loop()
void actualizarBuzzer() {
  if (!melodiaActiva) return;
  if (millis() - melodiaInicioNota < (unsigned long)melodiaActual[melodiaIndice * 2 + 1]) return;

  melodiaIndice++;
  if (melodiaIndice >= melodiaNotas) {
    melodiaActiva = false;
    ledcWrite(BUZZER_PIN, 255);
    return;
  }
  melodiaInicioNota = millis();
  buzzerSonarNota(melodiaActual[melodiaIndice * 2]);
}

// Espera a que termine la melodia (solo para el enrolamiento, que tiene sus propios bucles)
void esperarFinBuzzer() {
  while (melodiaActiva) {
    actualizarBuzzer();
    delay(1);
  }
}

void beepPermitido() {
  reproducirMelodia(MELODIA_PERMITIDO, NUM_NOTAS(MELODIA_PERMITIDO));
}

void beepDenegado() {
  reproducirMelodia(MELODIA_DENEGADO, NUM_NOTAS(MELODIA_DENEGADO));
}

void beepSolicitarHuella() {
  reproducirMelodia(MELODIA_SOLICITAR, NUM_NOTAS(MELODIA_SOLICITAR));
  esperarFinBuzzer();
}

// ========================================================================================================================
//  PANTALLA TFT — FUNCIONES DE DIBUJO
// ========================================================================================================================

void dibujarMarcoBase(const char* tituloBarra) {
  tft.fillScreen(COLOR_FONDO);
  tft.fillRect(0, 0, ANCHO_PANTALLA, ALTO_BARRA_TITULO, COLOR_BARRA);
  tft.setTextColor(TFT_WHITE, COLOR_BARRA);
  tft.setTextDatum(MC_DATUM);
  tft.setFreeFont(&FreeSansBold12pt7b);
  tft.drawString(tituloBarra, ANCHO_PANTALLA / 2, ALTO_BARRA_TITULO / 2);
  tft.drawFastHLine(0, ALTO_BARRA_TITULO, ANCHO_PANTALLA, COLOR_TEXTO_TENUE);
}

void inicializarSpriteReloj() {
  spReloj.setColorDepth(8);
  spReloj.createSprite(ANCHO_PANTALLA, ALTO_RELOJ);
}

void actualizarReloj(const String& fechaTexto, const String& horaTexto) {
  spReloj.fillSprite(COLOR_FONDO);
  spReloj.setTextDatum(MC_DATUM);
  spReloj.setTextColor(COLOR_TEXTO, COLOR_FONDO);
  spReloj.setFreeFont(&FreeSans9pt7b);
  spReloj.drawString(fechaTexto, ANCHO_PANTALLA / 2, 20);
  spReloj.setFreeFont(&FreeSansBold18pt7b);
  spReloj.setTextColor(COLOR_TITULO, COLOR_FONDO);
  spReloj.drawString(horaTexto, ANCHO_PANTALLA / 2, 48);
  spReloj.pushSprite(0, Y_RELOJ);
}

void limpiarAreaContenido() {
  tft.fillRect(0, Y_CONTENIDO, ANCHO_PANTALLA, ALTO_PANTALLA - Y_CONTENIDO, COLOR_FONDO);
}

// Dibuja un texto centrado; si no cabe en el ancho de la pantalla lo parte en dos lineas
void dibujarLineaCentrada(const String& texto, int y, const GFXfont* fuente, uint16_t color) {
  tft.setFreeFont(fuente);
  tft.setTextColor(color, COLOR_FONDO);
  tft.setTextDatum(MC_DATUM);

  const int ANCHO_MAX = ANCHO_PANTALLA - 20;   // margen de 10 px a cada lado

  if (tft.textWidth(texto) <= ANCHO_MAX) {
    tft.drawString(texto, ANCHO_PANTALLA / 2, y);
    return;
  }

  // Busca el espacio mas cercano a la mitad del texto
  int mitad = texto.length() / 2;
  int corte = -1;
  for (int d = 0; d < (int)texto.length(); d++) {
    if (mitad - d >= 0 && texto[mitad - d] == ' ') { corte = mitad - d; break; }
    if (mitad + d < (int)texto.length() && texto[mitad + d] == ' ') { corte = mitad + d; break; }
  }

  // Si no hay espacios (una sola palabra larga) se dibuja tal cual
  if (corte < 0) {
    tft.drawString(texto, ANCHO_PANTALLA / 2, y);
    return;
  }

  String linea1 = texto.substring(0, corte);
  String linea2 = texto.substring(corte + 1);
  int alto = tft.fontHeight();

  tft.drawString(linea1, ANCHO_PANTALLA / 2, y - alto / 2);
  tft.drawString(linea2, ANCHO_PANTALLA / 2, y + alto / 2);
}

void dibujarIconoResultado(bool exito) {
  int cx = ANCHO_PANTALLA / 2;
  int cy = Y_CONTENIDO + 60;
  uint16_t color = exito ? COLOR_EXITO : COLOR_ERROR;

  tft.fillCircle(cx, cy, 36, color);
  tft.fillCircle(cx, cy, 30, COLOR_FONDO);

  tft.setTextColor(color, COLOR_FONDO);
  tft.setTextDatum(MC_DATUM);
  tft.setFreeFont(&FreeSansBold18pt7b);
  tft.drawString(exito ? "OK" : "X", cx, cy + 2);
}

void mostrarPantallaPrincipal() {
  pantallaActualMostrada = PANTALLA_PRINCIPAL;
  mostrandoResultado = false;
  segundoMostradoEnReloj = -1;

  dibujarMarcoBase("CONTROL DE ACCESO");
  inicializarSpriteReloj();

  limpiarAreaContenido();
  dibujarLineaCentrada("ACERQUE SU HUELLA", Y_CONTENIDO + 90, &FreeSansBold12pt7b, COLOR_TEXTO);

  int cx = ANCHO_PANTALLA / 2;
  int cy = Y_CONTENIDO + 180;
  for (int r = 10; r <= 40; r += 8) {
    tft.drawCircle(cx, cy, r, COLOR_ACENTO);
  }
}

void mostrarHuellaDetectada(const String& mensaje) {
  pantallaActualMostrada = PANTALLA_HUELLA_DETECTADA;
  dibujarMarcoBase("CONTROL DE ACCESO");
  limpiarAreaContenido();
  dibujarLineaCentrada("HUELLA DETECTADA", Y_CONTENIDO + 90, &FreeSansBold12pt7b, COLOR_ACENTO);
  dibujarLineaCentrada(mensaje, Y_CONTENIDO + 140, &FreeSans12pt7b, COLOR_TITULO);
}

void mostrarAccesoPermitido(const String& nombre, const String& horaTexto) {
  pantallaActualMostrada = PANTALLA_ACCESO_PERMITIDO;
  dibujarMarcoBase("CONTROL DE ACCESO");
  limpiarAreaContenido();
  dibujarIconoResultado(true);
  dibujarLineaCentrada("ACCESO PERMITIDO", Y_CONTENIDO + 120, &FreeSansBold12pt7b, COLOR_EXITO);
  dibujarLineaCentrada("BIENVENIDO", Y_CONTENIDO + 160, &FreeSans9pt7b, COLOR_TEXTO);
  dibujarLineaCentrada(nombre, Y_CONTENIDO + 200, &FreeSansBold12pt7b, COLOR_TITULO);
  dibujarLineaCentrada(horaTexto, Y_CONTENIDO + 240, &FreeSans9pt7b, COLOR_TEXTO_TENUE);

  mostrandoResultado = true;
  tiempoInicioResultado = millis();
}

void mostrarAccesoDenegado() {
  pantallaActualMostrada = PANTALLA_ACCESO_DENEGADO;
  dibujarMarcoBase("CONTROL DE ACCESO");
  limpiarAreaContenido();
  dibujarIconoResultado(false);
  dibujarLineaCentrada("ACCESO DENEGADO", Y_CONTENIDO + 120, &FreeSansBold12pt7b, COLOR_ERROR);
  dibujarLineaCentrada("USUARIO NO REGISTRADO", Y_CONTENIDO + 165, &FreeSans9pt7b, COLOR_TEXTO);
  dibujarLineaCentrada("INTENTE NUEVAMENTE", Y_CONTENIDO + 200, &FreeSans9pt7b, COLOR_TEXTO_TENUE);

  mostrandoResultado = true;
  tiempoInicioResultado = millis();
}

void mostrarEnrolamiento(int etapa, int idHuella) {
  pantallaActualMostrada = PANTALLA_ENROLAMIENTO;
  dibujarMarcoBase("REGISTRO DE USUARIO");
  limpiarAreaContenido();

  String mensaje;
  switch (etapa) {
    case 0: mensaje = "ACERQUE SU HUELLA"; break;
    case 1: mensaje = "RETIRE EL DEDO"; break;
    case 2: mensaje = "COLOQUE NUEVAMENTE EL DEDO"; break;
    default: mensaje = "PROCESANDO..."; break;
  }

  dibujarLineaCentrada(mensaje, Y_CONTENIDO + 100, &FreeSansBold12pt7b, TFT_BLACK);
  dibujarLineaCentrada("ID: " + String(idHuella), Y_CONTENIDO + 160, &FreeSans12pt7b, TFT_BLACK);
}

void mostrarConectandoWifi() {
  pantallaActualMostrada = PANTALLA_WIFI_CONECTANDO;
  dibujarMarcoBase("CONTROL DE ACCESO");
  limpiarAreaContenido();
  dibujarLineaCentrada("CONECTANDO A WIFI...", Y_CONTENIDO + 120, &FreeSansBold12pt7b, COLOR_TEXTO);
}

void mostrarWifiConectado() {
  pantallaActualMostrada = PANTALLA_WIFI_CONECTADO;
  dibujarMarcoBase("CONTROL DE ACCESO");
  limpiarAreaContenido();
  dibujarLineaCentrada("WIFI CONECTADO", Y_CONTENIDO + 120, &FreeSansBold12pt7b, COLOR_EXITO);
}

void mostrarConectandoFirebase() {
  pantallaActualMostrada = PANTALLA_FIREBASE_CONECTANDO;
  dibujarMarcoBase("CONTROL DE ACCESO");
  limpiarAreaContenido();
  dibujarLineaCentrada("CONECTANDO A FIREBASE...", Y_CONTENIDO + 120, &FreeSansBold12pt7b, COLOR_TEXTO);
}

void mostrarErrorConexion() {
  pantallaActualMostrada = PANTALLA_ERROR_CONEXION;
  dibujarMarcoBase("CONTROL DE ACCESO");
  limpiarAreaContenido();
  dibujarLineaCentrada("ERROR DE CONEXION", Y_CONTENIDO + 120, &FreeSansBold12pt7b, COLOR_ERROR);
}

void mostrarSistemaListo() {
  pantallaActualMostrada = PANTALLA_SISTEMA_LISTO;
  dibujarMarcoBase("CONTROL DE ACCESO");
  limpiarAreaContenido();
  dibujarLineaCentrada("SISTEMA LISTO", Y_CONTENIDO + 120, &FreeSansBold12pt7b, COLOR_EXITO);
}


// ========================================================================================================================
//  MODO PRUEBAS: imprime una linea por intento para llenar la tabla del protocolo
//  (poner en false para la entrega final)
// ========================================================================================================================

const bool MODO_PRUEBAS = false;

unsigned long tInicioIntento = 0;   // momento en que el sensor detecta el dedo
unsigned long tTotalIntento  = 0;   // tiempo hasta mostrar el resultado en pantalla
int  numeroIntento  = 0;
int  idIntento      = 0;
bool esperandoRetiroDedo = false;   // evita lecturas repetidas con el dedo puesto

void imprimirIntento(const String& resultado, int id, unsigned long tiempoMs, const String& registro) {
  if (!MODO_PRUEBAS) return;
  Serial.println("[PRUEBA] " + String(numeroIntento) + " | " + resultado + " | ID " + String(id) +
                 " | " + String(tiempoMs) + " ms | registro " + registro);
}


// ========================================================================================================================
// FUNCIONES PARA LECTURA DEL AS608
// ========================================================================================================================

int leerHuella() {

  uint8_t p;

  // Espera a que el dedo se retire antes de aceptar otra lectura
  if (esperandoRetiroDedo) {
    if (finger.getImage() == FINGERPRINT_NOFINGER) esperandoRetiroDedo = false;
    return -1;
  }

  p = finger.getImage();
  if (p != FINGERPRINT_OK) return -1;

  // Dedo detectado: aqui empieza el intento
  tInicioIntento = millis();
  numeroIntento++;
  esperandoRetiroDedo = true;

  p = finger.image2Tz();
  if (p != FINGERPRINT_OK) {
    imprimirIntento("error_lectura", 0, millis() - tInicioIntento, "no aplica");
    return -1;
  }

  p = finger.fingerFastSearch();

  if (p == FINGERPRINT_OK) return finger.fingerID;
  if (p == FINGERPRINT_NOTFOUND) return -2;

  imprimirIntento("error_lectura", 0, millis() - tInicioIntento, "no aplica");
  return -1;
}

int buscarIdLibre() {

  Serial.println("Buscando un ID libre en el AS608...");

  if (finger.getParameters() != FINGERPRINT_OK) {
    Serial.println("No se pudieron obtener los parametros del sensor.");
    return -1;
  }

  Serial.print("Capacidad del sensor: ");
  Serial.println(finger.capacity);

  for (int id = 1; id <= finger.capacity; id++) {

    uint8_t p = finger.loadModel(id);

    Serial.print("ID ");
    Serial.print(id);
    Serial.print(" -> codigo AS608: ");
    Serial.println(p);

    // En este sensor, un slot vacio responde FINGERPRINT_NOTFOUND (0x09)
    // o FINGERPRINT_DBRANGEFAIL (0x0C) segun el firmware del AS608.
    // Ambos significan "no hay plantilla valida en esta posicion" = libre.
    if (p == FINGERPRINT_NOTFOUND || p == FINGERPRINT_DBRANGEFAIL) {

      Serial.print("ID libre encontrado: ");
      Serial.println(id);

      return id;
    }

    if (p == FINGERPRINT_OK) {
      Serial.println("ID ocupado.");
      continue;
    }

    Serial.println("Respuesta inesperada del sensor.");
    return -1;
  }

  Serial.println("No hay IDs libres en el sensor.");
  return -1;
}


bool enrolarHuella(int id) {

  uint8_t p;
  unsigned long inicio;

  // ------------------------------------------------
  // PRIMERA LECTURA
  // ------------------------------------------------

  Serial.println();
  Serial.println("=================================");
  Serial.println("ENROLAMIENTO DE HUELLA");
  Serial.println("=================================");

  Serial.print("ID asignado: ");
  Serial.println(id);

  Serial.println("Coloca el dedo sobre el sensor...");

  beepSolicitarHuella();

  inicio = millis();

  while (true) {

    app.loop();

    p = finger.getImage();

    if (p == FINGERPRINT_OK) {
      break;
    }

    if (millis() - inicio > 15000) {
      Serial.println("Tiempo agotado esperando la huella.");
      return false;
    }

    delay(50);
  }

  Serial.println("Huella detectada.");

  p = finger.image2Tz(1);

  if (p != FINGERPRINT_OK) {
    Serial.println("Error procesando la primera lectura.");
    return false;
  }

  Serial.println("Primera lectura correcta.");
  
  // Evita registrar el mismo dedo dos veces
  p = finger.fingerFastSearch();
  if (p == FINGERPRINT_OK) {
    Serial.println("Esta huella ya esta registrada con el ID " + String(finger.fingerID));
    return false;
  }

  // ------------------------------------------------
  // RETIRAR DEDO
  // ------------------------------------------------

  Serial.println("Retira el dedo...");

  mostrarEnrolamiento(1, id);

  inicio = millis();

  while (true) {

    app.loop();

    p = finger.getImage();

    if (p == FINGERPRINT_NOFINGER) {
      break;
    }

    if (millis() - inicio > 10000) {
      Serial.println("No se retiro el dedo.");
      return false;
    }

    delay(50);
  }

  delay(500);

  // ------------------------------------------------
  // SEGUNDA LECTURA
  // ------------------------------------------------

  Serial.println("Coloca nuevamente el mismo dedo...");

  mostrarEnrolamiento(2, id);

  beepSolicitarHuella();

  inicio = millis();

  while (true) {

    app.loop();

    p = finger.getImage();

    if (p == FINGERPRINT_OK) {
      break;
    }

    if (millis() - inicio > 15000) {
      Serial.println("Tiempo agotado esperando la segunda lectura.");
      return false;
    }

    delay(50);
  }

  Serial.println("Segunda lectura detectada.");

  p = finger.image2Tz(2);

  if (p != FINGERPRINT_OK) {
    Serial.println("Error procesando la segunda lectura.");
    return false;
  }

  Serial.println("Segunda lectura correcta.");

  // ------------------------------------------------
  // CREAR MODELO
  // ------------------------------------------------

  Serial.println("Creando modelo de huella...");

  p = finger.createModel();

  if (p != FINGERPRINT_OK) {
    Serial.println("Las dos lecturas no coinciden.");
    return false;
  }

  Serial.println("Modelo de huella creado.");

  // ------------------------------------------------
  // GUARDAR MODELO
  // ------------------------------------------------

  Serial.print("Guardando huella en ID ");
  Serial.println(id);

  p = finger.storeModel(id);

  if (p != FINGERPRINT_OK) {
    Serial.println("No se pudo guardar la huella.");
    return false;
  }

  Serial.println();
  Serial.println("=================================");
  Serial.println("HUELLA REGISTRADA CORRECTAMENTE");
  Serial.print("ID: ");
  Serial.println(id);
  Serial.println("=================================");

  beepPermitido();

  return true;
}


// ========================================================================================================================
//  FUNCIONES DE FECHA Y HORA
// ========================================================================================================================

bool obtenerTiempo(struct tm& timeinfo) {
  if (millis() - ultimaSincNTP >= INTERVALO_NTP) {
    configTime(gmtOffset, daylightOffset, ntpServer);
    ultimaSincNTP = millis();
  }
  if (!getLocalTime(&timeinfo)) {
    Serial.println("Error NTP");
    return false;
  }
  return true;
}

String timestampStr(const struct tm& t) {
  char buf[20];
  snprintf(buf, sizeof(buf), "%02d/%02d/%04d %02d:%02d:%02d",
           t.tm_mday, t.tm_mon + 1, t.tm_year + 1900,
           t.tm_hour, t.tm_min, t.tm_sec);
  return String(buf);
}

String construirIdDocumento(const String& nombreId, const struct tm& t) {
  char fechaHora[20];
  snprintf(fechaHora, sizeof(fechaHora), "%04d-%02d-%02d_%02d%02d%02d",
           t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
           t.tm_hour, t.tm_min, t.tm_sec);
  return nombreId + "_" + String(fechaHora);
}

String obtenerTimestampUTC() {
  time_t epochUTC = time(nullptr);
  struct tm utc;
  gmtime_r(&epochUTC, &utc);
  char tsBuf[25];
  snprintf(tsBuf, sizeof(tsBuf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
           utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday,
           utc.tm_hour, utc.tm_min, utc.tm_sec);
  return String(tsBuf);
}

// Devuelve la fecha en formato YYYY-MM-DD
String obtenerFechaJornada(const struct tm& t) {

  char fecha[11];

  snprintf(fecha,
           sizeof(fecha),
           "%04d-%02d-%02d",
           t.tm_year + 1900,
           t.tm_mon + 1,
           t.tm_mday);

  return String(fecha);

}

// Construye el ID del documento de la jornada (ejemplo: 15_2026-07-02)
String construirIdJornada(int fingerprintId, const struct tm& t) {

  return String(fingerprintId) + "_" + obtenerFechaJornada(t);

}


// ========================================================================================================================
//  FUNCIONES AUXILIARES — FIRESTORE
// ========================================================================================================================

// Extrae el valor de un campo stringValue del JSON de Firestore
String extraerStringValue(const String& json, const String& campo) {
  int pos = json.indexOf("\"" + campo + "\"");
  if (pos == -1) return "";
  int posStrVal = json.indexOf("\"stringValue\"", pos);
  if (posStrVal == -1) return "";
  int inicio = json.indexOf("\"", posStrVal + 14) + 1;
  int fin    = json.indexOf("\"", inicio);
  return json.substring(inicio, fin);
}

// Devuelve el texto de un campo timestampValue (ej. "2026-10-27T15:20:11.123456Z")
String extraerTimestampTexto(const String& json, const String& campo) {
  int pos = json.indexOf("\"" + campo + "\"");
  if (pos == -1) return "";
  int posTs = json.indexOf("\"timestampValue\"", pos);
  if (posTs == -1) return "";
  int inicio = json.indexOf("\"", posTs + 16) + 1;
  int fin    = json.indexOf("\"", inicio);
  return json.substring(inicio, fin);
}


// Extrae un campo integerValue del JSON de Firestore
long extraerIntegerValue(const String& json, const String& campo) {

  int pos = json.indexOf("\"" + campo + "\"");
  if (pos == -1) return 0;

  int posValor = json.indexOf("\"integerValue\"", pos);
  if (posValor == -1) return 0;

  int inicio = json.indexOf("\"", posValor + 15) + 1;
  int fin = json.indexOf("\"", inicio);

  return json.substring(inicio, fin).toInt();

}

// Extrae un campo doubleValue del JSON de Firestore
float extraerDoubleValue(const String& json, const String& campo) {

  int pos = json.indexOf("\"" + campo + "\"");
  if (pos == -1) return 0;

  int posValor = json.indexOf("\"doubleValue\"", pos);

  if (posValor == -1)
    posValor = json.indexOf("\"integerValue\"", pos);

  if (posValor == -1)
    return 0;

  int inicio = json.indexOf(":", posValor) + 1;

  while (json[inicio] == ' ' || json[inicio] == '"')
    inicio++;

  int fin = inicio;

  while (fin < json.length()) {

    char c = json[fin];

    if (!(isdigit(c) || c == '.' || c == '-'))
      break;

    fin++;

  }

  return json.substring(inicio, fin).toFloat();

}


/// ========================================================================================================================
//  FUNCIONES DE ACCESO
// ========================================================================================================================

// Resumen del estado de la conexion, para saber por que fallo
String diagnosticoConexion() {
  return "WiFi " + String(WiFi.status() == WL_CONNECTED ? "OK" : "CAIDO") +
         " | Firebase " + String(app.ready() ? "listo" : "NO listo") +
         " | Heap libre " + String(ESP.getFreeHeap());
}

// Cancela el intento en curso y deja el sistema listo para la siguiente huella
void cancelarIntentoPorConexion(bool avisarAlUsuario) {
  flujoAbortado = true;
  ssl_client.stop();
  estadoActual = ESPERANDO_INPUT;

  if (avisarAlUsuario) {
    mostrarErrorConexion();
    mostrandoResultado = true;               // vuelve sola a la pantalla principal
    tiempoInicioResultado = millis();
  }
}

void escribirAcceso(int fingerprintId, const String& nombre,
  const String& tipo, const struct tm& timeinfo) {

  accesoPatchResuelto = false;

  // Si es desconocido, el resultado es "denegado"
  String resultado = (nombre == "Desconocido") ? "denegado" : "permitido";
  
  if (resultado == "permitido") {
    mostrarAccesoPermitido(nombre, timestampStr(timeinfo).substring(11));
  } else {
    mostrarAccesoDenegado();
  }

  tTotalIntento = millis() - tInicioIntento;   // el resultado ya esta en pantalla
  idIntento = fingerprintId;

  if (resultado == "permitido") beepPermitido();
  else beepDenegado();

  Document<Values::Value> doc;
  doc.add("fingerprintId", Values::Value(Values::IntegerValue(fingerprintId)));
  doc.add("nombre",        Values::Value(Values::StringValue(nombre)));
  doc.add("resultado",     Values::Value(Values::StringValue(resultado))); // ← dinámico
  doc.add("tipo",          Values::Value(Values::StringValue(tipo)));
  doc.add("timestamp",     Values::Value(Values::TimestampValue(obtenerTimestampUTC())));

  String idDoc = construirIdDocumento(nombre, timeinfo);

  accesoEnviado = true;
  
  Docs.createDocument(aClient,
    Firestore::Parent(FIREBASE_PROJECT_ID),
    "accesos/" + idDoc,
    DocumentMask(),
    doc,
    resultadoFirestore);
}

// ========================================================================================================================
//  FUNCIONES DE JORNADAS
// ========================================================================================================================

void procesarJornada() { // Decide si crear una nueva jornada o actualizar la existente

  if (!jornadaExiste) {

    estadoActual = CREANDO_JORNADA;

    return;
  }

  estadoActual = ACTUALIZANDO_JORNADA;

}

void crearJornada() {

  jornadaCreadaResuelta = false;

  Document<Values::Value> doc;

  doc.add("fingerprintId",
          Values::Value(Values::IntegerValue(fingerprintIdPendiente)));

  doc.add("nombre",
          Values::Value(Values::StringValue(nombreCompletoEncontrado)));

  doc.add("fecha",
          Values::Value(Values::StringValue(fechaJornadaPendiente)));

  doc.add("estado",
          Values::Value(Values::StringValue("en_curso")));

  // Primera entrada del día
  doc.add("horaEntrada",
          Values::Value(Values::TimestampValue(obtenerTimestampUTC())));

  // Todavía no existe una salida real
  // Se registra únicamente cuando ocurra la primera salida.

  doc.add("cantidadEntradas",
          Values::Value(Values::IntegerValue(1)));

  doc.add("cantidadSalidas",
          Values::Value(Values::IntegerValue(0)));

  doc.add("ultimaActualizacion",
          Values::Value(Values::TimestampValue(obtenerTimestampUTC())));

  Docs.createDocument(
      aClient,
      Firestore::Parent(FIREBASE_PROJECT_ID),
      "jornadas/" + jornadaIdPendiente,
      DocumentMask(),
      doc,
      resultadoCrearJornada
  );
}

void actualizarJornada() {

  jornadaPatchResuelto = false;

  Document<Values::Value> doc;

  doc.add("ultimaActualizacion",
          Values::Value(Values::TimestampValue(obtenerTimestampUTC())));

  // =================================================================================
  // ENTRADA
  // =================================================================================

  if (tipoAccesoPendiente == "entrada") {

    cantidadEntradas++;

    doc.add("ultimoIngreso",
            Values::Value(Values::TimestampValue(obtenerTimestampUTC())));

    doc.add("estado",
            Values::Value(Values::StringValue("en_curso")));

    doc.add("cantidadEntradas",
            Values::Value(Values::IntegerValue(cantidadEntradas)));


    Docs.patch(
      aClient,
      Firestore::Parent(FIREBASE_PROJECT_ID),
      "jornadas/" + jornadaIdPendiente,

      PatchDocumentOptions(
        DocumentMask(
          "ultimaActualizacion,"
          "ultimoIngreso,"
          "estado,"
          "cantidadEntradas"
        ),
        DocumentMask(),
        Precondition()
      ),

      doc,
      resultadoActualizarJornada
    );
  }

  // =================================================================================
  // SALIDA
  // =================================================================================

  else {

    cantidadSalidas++;

    doc.add("horaSalida",
            Values::Value(Values::TimestampValue(obtenerTimestampUTC())));

    doc.add("estado",
            Values::Value(Values::StringValue("fuera")));

    doc.add("cantidadSalidas",
            Values::Value(Values::IntegerValue(cantidadSalidas)));

    Docs.patch(
      aClient,
      Firestore::Parent(FIREBASE_PROJECT_ID),
      "jornadas/" + jornadaIdPendiente,

      PatchDocumentOptions(
        DocumentMask(
          "ultimaActualizacion,"
          "horaSalida,"
          "estado,"
          "cantidadSalidas"
        ),
        DocumentMask(),
        Precondition()
      ),

      doc,
      resultadoActualizarJornada
    );
  }
}


// ========================================================================================================================
//  CALLBACKS FIREBASE
// ========================================================================================================================

// AUTH
void resultadoAuth(AsyncResult &aResult) {
  if (aResult.isError()) {
    Serial.println("ERROR AUTH: " + String(aResult.error().message().c_str()));
    mostrarErrorConexion();
  }
  if (aResult.available())
    Serial.println("Auth OK");
}

// USUARIO
// recibe usuarios/NombreId → extrae nombre completo → listo para escribir
void resultadoUsuario(AsyncResult &aResult) {
  if (flujoAbortado) return;

  if (aResult.isError()) {
    nombreCompletoEncontrado = "Desconocido";
    Serial.println("ID: " + String(fingerprintIdPendiente) + " | Nombre: Desconocido");
    estadoActual = LEYENDO_ESTADO; // aun así registramos el acceso
    return;
  }
  if (aResult.available()) {
    String json = String(aResult.c_str());
    nombreCompletoEncontrado = extraerStringValue(json, "nombre");
    if (nombreCompletoEncontrado == "") nombreCompletoEncontrado = "Desconocido";
    Serial.println("ID: " + String(fingerprintIdPendiente) + " | Nombre: " + nombreCompletoEncontrado);
    estadoActual = LEYENDO_ESTADO; // siguiente paso
  }
}

// recibe huellasIndex/N → extrae nombreId → dispara búsqueda en usuarios/
void resultadoIndice(AsyncResult &aResult) {
  if (aResult.isError()) {
    Serial.println("Huella no registrada: " + String(aResult.error().message().c_str()));
    nombreCompletoEncontrado = "Desconocido";
    estadoActual = LISTO_PARA_ESCRIBIR;
    return;
  }
  if (aResult.available()) {
    String json = String(aResult.c_str());
    Serial.println("[DEBUG indice] " + json);

    nombreIdEncontrado = extraerStringValue(json, "nombreId");

    if (nombreIdEncontrado == "") {
      Serial.println("Campo 'nombreId' no encontrado en huellasIndex.");
      nombreCompletoEncontrado = "Desconocido";
      estadoActual = LISTO_PARA_ESCRIBIR;
    } else {
      Serial.println("nombreId encontrado: " + nombreIdEncontrado);
      estadoActual = BUSCANDO_USUARIO; // el loop disparará el siguiente get
    }
  }
}

//============================================================
//ESTADO DE ACCESO
//============================================================
void resultadoLeerEstado(AsyncResult &aResult) {
  
  if (flujoAbortado) return;
  
  if (aResult.isError()) {
    tipoAccesoPendiente = "entrada";
    docEstadoGlobal = Document<Values::Value>();
    docEstadoGlobal.add("tipo", Values::Value(Values::StringValue(tipoAccesoPendiente)));
    estadoActual = ACTUALIZANDO_ESTADO;
    return;
  }
  if (aResult.available()) {
    String json = String(aResult.c_str());
    String tipoActual = extraerStringValue(json, "tipo");

    tipoAccesoPendiente = (tipoActual == "entrada") ? "salida" : "entrada";
    
    docEstadoGlobal = Document<Values::Value>();
    docEstadoGlobal.add("tipo", Values::Value(Values::StringValue(tipoAccesoPendiente)));
    estadoActual = ACTUALIZANDO_ESTADO;
  }
}

void resultadoActualizarEstado(AsyncResult &aResult) {

  if (flujoAbortado) return;
  if (estadoAccesoPatchResuelto) return;

  if (aResult.isError()) {
    Serial.println("Error actualizando estado: " + String(aResult.error().message().c_str()));
    estadoAccesoPatchResuelto = true;
    estadoActual = LISTO_PARA_ESCRIBIR;
    return;
  }
  if (aResult.available()) {
    Serial.println("Estado actualizado correctamente.");
    estadoAccesoPatchResuelto = true;
    estadoActual = LISTO_PARA_ESCRIBIR;
  }
}

//============================================================
//JORNADA
//============================================================

// Lee la jornada del trabajador correspondiente al día actual
void resultadoLeerJornada(AsyncResult &aResult) {
  
  if (flujoAbortado) return;

  if (aResult.isError()) {

    jornadaExiste = false;
    estadoJornada = "";

    cantidadEntradas = 0;
    cantidadSalidas = 0;

    estadoActual = PROCESAR_JORNADA;

    return;
  }

  if (aResult.available()) {

    String json = String(aResult.c_str());

    jornadaExiste = true;

    estadoJornada = extraerStringValue(json, "estado");
    cantidadEntradas = (int)extraerIntegerValue(json, "cantidadEntradas");
    cantidadSalidas = (int)extraerIntegerValue(json, "cantidadSalidas");

    estadoActual = PROCESAR_JORNADA;
  }
}

void resultadoCrearJornada(AsyncResult &aResult) {

  if (flujoAbortado) return;

  if (jornadaCreadaResuelta) return; // ignora cualquier evento duplicado tardío

  if (aResult.isError()) {
    Serial.println("Error creando jornada: " + String(aResult.error().message().c_str()));
    jornadaCreadaResuelta = true;
    estadoActual = ESPERANDO_INPUT;
    return;
  }
  if (aResult.available()) {
    Serial.println("✓ Jornada creada correctamente.");
    jornadaCreadaResuelta = true;
    estadoActual = LISTO_PARA_ESCRIBIR;
  }
}

// Prepara toda la información necesaria para trabajar con la jornada
void prepararDatosJornada() {

  fechaJornadaPendiente =
    obtenerFechaJornada(timeinfoDelEvento);

  jornadaIdPendiente =
    construirIdJornada(
      fingerprintIdPendiente,
      timeinfoDelEvento
    );
}

// Escribe o actualiza el documento de jornada en Firestore
void resultadoActualizarJornada(AsyncResult &aResult) {

  if (flujoAbortado) return;

  if (jornadaPatchResuelto)
    return;

  if (aResult.isError()) {
    Serial.println("Error actualizando jornada: " + String(aResult.error().message().c_str()));
    jornadaPatchResuelto = true;
    estadoActual = ESPERANDO_INPUT;
    return;
  }

  if (aResult.available()) {
    Serial.println("Jornada actualizada correctamente.");
    jornadaPatchResuelto = true;
    estadoActual = ESPERANDO_INPUT;
  }

}

//============================================================
//ACCESOS
//============================================================
void resultadoFirestore(AsyncResult &aResult) {
  if (accesoPatchResuelto) return;

  if (aResult.isError()) {
    Serial.println("Error escribiendo acceso: " + aResult.error().message());
    imprimirIntento("reconocida", idIntento, tTotalIntento, "error");
    accesoPatchResuelto = true;
    return;
  }
  if (aResult.available()) {
    Serial.println("✓ Acceso registrado en Firestore.");
    imprimirIntento("reconocida", idIntento, tTotalIntento, "ok");
    accesoPatchResuelto = true;
  }
}


//============================================================
//COMANDOS
//============================================================
// Callback que procesa la respuesta al leer "comandos/dispositivo1"
void resultadoRevisarComando(AsyncResult &aResult) {
  if (aResult.isError()) return;

  if (aResult.available()) {
    String json = String(aResult.c_str());

    String accion = extraerStringValue(json, "accion");
    String estado = extraerStringValue(json, "estado");

    if (estado != "pendiente") return;   // solo se atienden comandos pendientes

    // Cada comando trae la marca de tiempo con que lo creo la app: si ya se ejecuto, se ignora
    String marca = extraerTimestampTexto(json, "timestamp");
    if (marca != "" && marca == ultimoComandoProcesado) return;

    // No se acepta un comando nuevo mientras se atiende otro
    if (enrolamientoEnProceso || eliminacionEnProceso || estadoActual != ESPERANDO_INPUT) return;

    if (accion == "enrolar_nuevo") {

      nombrePendienteEnrolar    = extraerStringValue(json, "nombreNuevo");
      documentoPendienteEnrolar = extraerStringValue(json, "documentoNuevo");

      Serial.println();
      Serial.println("=================================");
      Serial.println("COMANDO DE ENROLAMIENTO RECIBIDO");
      Serial.println("=================================");
      Serial.println("Nombre: " + nombrePendienteEnrolar);
      Serial.println("Documento: " + documentoPendienteEnrolar);

      fingerprintIdEnrolamiento = buscarIdLibre();

      // Se marca como procesado aunque falle, para no repetir la busqueda cada 3 s
      ultimoComandoProcesado = marca;

      if (fingerprintIdEnrolamiento <= 0) {
        Serial.println("ERROR: no hay un ID disponible.");
        return;
      }

      Serial.println("ID asignado automaticamente: " + String(fingerprintIdEnrolamiento));

      mostrarEnrolamiento(0, fingerprintIdEnrolamiento);   // si ya integraste la pantalla

      enrolamientoEnProceso = true;
      estadoActual = ENROLANDO_HUELLA;
    }
    else if (accion == "eliminar_huella") {

      idHuellaEliminar = (int)extraerIntegerValue(json, "fingerprintId");
      ultimoComandoProcesado = marca;

      if (idHuellaEliminar > 0) {
        eliminacionEnProceso = true;
        estadoActual = ELIMINANDO_HUELLA;
      }
    }
  }
}

// Callback de confirmación al escribir el resultado del enrolamiento
void resultadoConfirmarEnrolamiento(AsyncResult &aResult) {
  if (aResult.isError()) {
    Serial.println("Error confirmando enrolamiento: " + String(aResult.error().message().c_str()));
    enrolamientoEnProceso = false;
    return;
  }
  if (aResult.available()) {
    Serial.println("Enrolamiento confirmado en Firestore.");
    enrolamientoEnProceso = false;
  }
}

//Callback de confirmación de eliminacion de huella
void resultadoConfirmarEliminacion(AsyncResult &aResult) {
  if (aResult.isError()) {
    Serial.println("Error confirmando eliminacion: " + String(aResult.error().message().c_str()));
    eliminacionEnProceso = false;
    return;
  }
  if (aResult.available()) {
    eliminacionEnProceso = false;
  }
}


// ========================================================================================================================
//  SETUP
// ========================================================================================================================

void setup() {
  Serial.begin(115200);
  tft.init();
  tft.invertDisplay(true);
  tft.setRotation(0); // ajusta al valor que ya confirmaste que funciona bien
  
  // Inicializar comunicación con AS608
  sensorHuella.begin(57600, SERIAL_8N1, PIN_RX_HUELLA, PIN_TX_HUELLA);
  delay(500);
  finger.begin(57600);
  Serial.println("Comprobando AS608...");
  if (finger.verifyPassword()) {
    Serial.println("AS608 detectado correctamente.");
  } else {
    Serial.println("ERROR: no se pudo detectar el AS608.");
  }


  Serial.println("=== Sistema de Control de Acceso ===");
  
  buzzerInit();
  
  mostrarConectandoWifi();
  
  WiFi.begin(ssid, password);
  Serial.print("Conectando WiFi");
  while (WiFi.status() != WL_CONNECTED) { delay(500); Serial.print("."); }
  Serial.println("\nIP: " + WiFi.localIP().toString());

  mostrarWifiConectado();
  delay(800);

  configTime(gmtOffset, daylightOffset, ntpServer);
  struct tm timeinfo;
  Serial.print("Esperando NTP");
  while (!getLocalTime(&timeinfo)) { delay(500); Serial.print("."); }
  Serial.println("\nHora: " + timestampStr(timeinfo));

  ssl_client.setInsecure();
  ssl_client_cmd.setInsecure();
  app.setTime(mktime(&timeinfo));

  mostrarConectandoFirebase();
  
  initializeApp(aClient, app, getAuth(sa_auth), 120000, resultadoAuth);
  app.getApp<Firestore::Documents>(Docs);

  mostrarSistemaListo();
  delay(1000);
  mostrarPantallaPrincipal();


  Serial.println("Firebase listo.");
  Serial.println("Ingresa un fingerprintId y presiona Enter:");

  Serial.println("Heap inicial: " + String(ESP.getFreeHeap()));
  
}

// ========================================================================================================================
//  LOOP
// ========================================================================================================================

void loop() {
  app.loop();

  // Reconexion del WiFi si se cayo
  if (WiFi.status() != WL_CONNECTED && millis() - ultimoIntentoWifi > 10000) {
    ultimoIntentoWifi = millis();
    Serial.println("WiFi caido, reconectando...");
    WiFi.reconnect();
  }

  // Tiempo limite: si Firebase no responde, se cancela el intento
  bool enFlujoDeAcceso = (estadoActual != ESPERANDO_INPUT &&
                          estadoActual != ENROLANDO_HUELLA &&
                          estadoActual != ELIMINANDO_HUELLA);

  if (enFlujoDeAcceso && millis() - tiempoInicioFlujo > TIMEOUT_FLUJO_ACCESO) {
    Serial.println("Sin respuesta de Firebase (estado " + String((int)estadoActual) + ") | " + diagnosticoConexion());
    cancelarIntentoPorConexion(!accesoEnviado);
  }

  actualizarBuzzer();

  struct tm timeinfo;
  if (!obtenerTiempo(timeinfo)) { delay(1000); return; }

  // Refresca el reloj de la pantalla principal una vez por segundo (via sprite, sin parpadeo)
  if (pantallaActualMostrada == PANTALLA_PRINCIPAL && timeinfo.tm_sec != segundoMostradoEnReloj) {
    segundoMostradoEnReloj = timeinfo.tm_sec;

    const char* dias[] = {"Domingo","Lunes","Martes","Miercoles","Jueves","Viernes","Sabado"};
    const char* meses[] = {"enero","febrero","marzo","abril","mayo","junio","julio","agosto","septiembre","octubre","noviembre","diciembre"};

    String fechaTexto = String(dias[timeinfo.tm_wday]) + " " + String(timeinfo.tm_mday) +
                         " de " + String(meses[timeinfo.tm_mon]);
    char horaBuf[9];
    snprintf(horaBuf, sizeof(horaBuf), "%02d:%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);

    actualizarReloj(fechaTexto, String(horaBuf));
  }

  // Si se esta mostrando un resultado, espera el tiempo configurado y vuelve sola al inicio
  if (mostrandoResultado && millis() - tiempoInicioResultado >= TIEMPO_MOSTRAR_RESULTADO) {
    mostrarPantallaPrincipal();
  }

  // Revisión periódica de comandos pendientes (solo si estamos en estado idle)
  if (estadoActual == ESPERANDO_INPUT && millis() - ultimaRevisionComando >= INTERVALO_REVISION_COMANDO) {
    ultimaRevisionComando = millis();
    Docs.get(aClientCmd,
            Firestore::Parent(FIREBASE_PROJECT_ID),
            "comandos/dispositivo1",
            GetDocumentOptions(),
            resultadoRevisarComando);
  }

  // Si Firestore nunca confirma un comando, se liberan las banderas pasados 20 s
  if ((enrolamientoEnProceso || eliminacionEnProceso) && estadoActual == ESPERANDO_INPUT &&
      millis() - tFinComando > 20000) {
    enrolamientoEnProceso = false;
    eliminacionEnProceso = false;
  }

  switch (estadoActual) {

    // ── idle: esperar número del Serial ──────────────────────
    case ESPERANDO_INPUT: {
      
      if (mostrandoResultado) break;

      int id = leerHuella();

      // No hay dedo o todavía no hay una lectura válida
      if (id == -1) {
        break;
      }

      // Huella detectada pero no registrada
      if (id == -2) {

        beepDenegado();
        mostrarAccesoDenegado();   // si ya integraste la pantalla
        imprimirIntento("no_reconocida", 0, millis() - tInicioIntento, "no aplica");

        break;
      }

      // ID valido encontrado
      if (id > 0) {

        // No se lanza ninguna peticion si no hay conexion o Firebase esta renovando credenciales
        if (WiFi.status() != WL_CONNECTED || !app.ready()) {
          Serial.println("Sin conexion: " + diagnosticoConexion());
          cancelarIntentoPorConexion(true);
          break;
        }

        // Si el cliente lleva mas de 2 minutos sin usarse, se fuerza una conexion nueva
        if (millis() - ultimoUsoCliente > 120000) ssl_client.stop();
        ultimoUsoCliente  = millis();
        tiempoInicioFlujo = millis();
        flujoAbortado     = false;
        accesoEnviado     = false;

        mostrarHuellaDetectada("Verificando...");
        // ... el resto de tu codigo sigue igual

        Serial.println("Hora: " + timestampStr(timeinfo));

        mostrarHuellaDetectada("Verificando...");

        fingerprintIdPendiente = id;
        timeinfoDelEvento = timeinfo;

        nombreCompletoEncontrado = "";
        tipoAccesoPendiente = "entrada";

        // Buscar usuario en Firestore
        Docs.get(
          aClient,
          Firestore::Parent(FIREBASE_PROJECT_ID),
          "usuarios/" + String(id),
          GetDocumentOptions(),
          resultadoUsuario
        );

        estadoActual = BUSCANDO_USUARIO;
        
      }

      break;
    }
    
      
      // ── esperando nombre del usuario ─────────────────────────
      case BUSCANDO_USUARIO:
      // resultadoUsuario cambia el estado cuando termina
      break;

      // ── leer estado actual (entrada/salida) ──────────────────
      case LEYENDO_ESTADO:
      Docs.get(aClient,
              Firestore::Parent(FIREBASE_PROJECT_ID),
              "estadoAcceso/" + String(fingerprintIdPendiente),
              GetDocumentOptions(),
              resultadoLeerEstado);

      estadoActual = BUSCANDO_USUARIO; // reutilizamos para "esperando respuesta"
      break;

      case ACTUALIZANDO_ESTADO: {
        Document<Values::Value> docEstado;
        docEstado.add("tipo", Values::Value(Values::StringValue(tipoAccesoPendiente)));

        estadoAccesoPatchResuelto = false;

        Docs.patch(aClient,
                  Firestore::Parent(FIREBASE_PROJECT_ID),
                  "estadoAcceso/" + String(fingerprintIdPendiente),
                  PatchDocumentOptions(
                    DocumentMask("tipo"),
                    DocumentMask(),
                    Precondition()
                  ),
                  docEstado,
                  resultadoActualizarEstado);

        estadoActual = ESPERANDO_PATCH; // ← espera la respuesta del patch
        break;
      }

      case ESPERANDO_PATCH:
        // resultadoActualizarEstado cambia el estado cuando termina
      break;

    

      // ── escribir el acceso final ──────────────────────────────
      case LISTO_PARA_ESCRIBIR:

        if (!accesoYaEscrito) {

          accesoYaEscrito = true;

          escribirAcceso(fingerprintIdPendiente,
                        nombreCompletoEncontrado,
                        tipoAccesoPendiente,
                        timeinfoDelEvento);

          prepararDatosJornada();               // Prepara los datos necesarios para la jornada

          estadoActual = LEYENDO_JORNADA;       // Continúa con la gestión de la jornada

        }

        accesoYaEscrito = false;

      break;

      case LEYENDO_JORNADA:

        Docs.get(aClient,
                Firestore::Parent(FIREBASE_PROJECT_ID),
                "jornadas/" + jornadaIdPendiente,
                GetDocumentOptions(),
                resultadoLeerJornada);

        estadoActual = ESPERANDO_INPUT;      // Temporalmente volvemos al estado inicial

      break;

      case ESPERANDO_LECTURA_JORNADA:
        // resultadoLeerJornada cambia el estado cuando termina
      break;

      case PROCESAR_JORNADA:

        if (jornadaExiste) {

          Serial.println(">>> Actualizar jornada");

          estadoActual = ACTUALIZANDO_JORNADA;

        }
        else {

          Serial.println(">>> Crear jornada");

          estadoActual = CREANDO_JORNADA;

        }

      break;

      case CREANDO_JORNADA:

          if (app.ready()) {

          Serial.println("Creando jornada...");

          crearJornada();

          estadoActual = ESPERANDO_PATCH;

        }

      break;
      case ACTUALIZANDO_JORNADA:

        actualizarJornada();
        estadoActual = ESPERANDO_PATCH;

      break;

      case ENROLANDO_HUELLA: {

        Serial.println();
        Serial.println("Iniciando enrolamiento...");

        bool exito = enrolarHuella(fingerprintIdEnrolamiento);

          if (exito) {
          mostrarAccesoPermitido("Huella ID " + String(fingerprintIdEnrolamiento), "Registrada");
          } else {
          mostrarAccesoDenegado();
          }
        
          PatchDocumentOptions patchOptions(
            DocumentMask("estado,fingerprintId"),
            DocumentMask(),
            Precondition()
          );

        if (exito) {

          Serial.println("Actualizando Firebase...");

          Document<Values::Value> doc;

          doc.add(
            "fingerprintId",
            Values::Value(
              Values::IntegerValue(fingerprintIdEnrolamiento)
            )
          );

          doc.add(
            "estado",
            Values::Value(
              Values::StringValue("completado")
            )
          );



          Docs.patch(
              aClientCmd,
              Firestore::Parent(FIREBASE_PROJECT_ID),
              "comandos/dispositivo1",
              patchOptions,
              doc,
              resultadoConfirmarEnrolamiento
          );

        } else {

          Serial.println("El enrolamiento fallo.");

          Document<Values::Value> doc;

          doc.add(
            "estado",
            Values::Value(
              Values::StringValue("error")
            )
          );

          
          Docs.patch(
            aClientCmd,
            Firestore::Parent(FIREBASE_PROJECT_ID),
            "comandos/dispositivo1",
             patchOptions,
            doc,
            resultadoConfirmarEnrolamiento
          );
        }

        // La bandera NO se baja aqui: se baja cuando Firestore confirma (callback)
        tFinComando = millis();
        estadoActual = ESPERANDO_INPUT;

        break;
      }

      case ELIMINANDO_HUELLA: {

        finger.deleteModel(idHuellaEliminar);

        // Verifica: un espacio vacio responde NOTFOUND o DBRANGEFAIL en tu sensor
        uint8_t v = finger.loadModel(idHuellaEliminar);
        bool exito = (v == FINGERPRINT_NOTFOUND || v == FINGERPRINT_DBRANGEFAIL);

        if (exito) Serial.println("Huella " + String(idHuellaEliminar) + " eliminada del sensor.");
        else       Serial.println("Error: la huella " + String(idHuellaEliminar) + " sigue en el sensor.");

        Document<Values::Value> doc;
        doc.add("estado", Values::Value(Values::StringValue(exito ? "eliminado" : "error")));

        Docs.patch(
          aClientCmd,
          Firestore::Parent(FIREBASE_PROJECT_ID),
          "comandos/dispositivo1",
          PatchDocumentOptions(DocumentMask("estado"), DocumentMask(), Precondition()),
          doc,
          resultadoConfirmarEliminacion
        );

        tFinComando = millis();
        estadoActual = ESPERANDO_INPUT;
        break;
      }
  }
}