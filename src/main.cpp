#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <ESP8266mDNS.h>
#include <EEPROM.h>
#include <time.h>
const char* ntpServer = "pool.ntp.org";
const long  gmtOffset_sec = 3600;     
const int   daylightOffset_sec = 3600;

const char* ssid = "ElCable2";
const char* password = "emprendecable2016";

// ------------------ Parámetros de humedad ------------------
int humedadPorcentaje = 50;
bool bombaActiva = false;
bool modoAutomatico = true;
unsigned long lastUpdate = 0;
unsigned long tiempoRiegoInicio = 0;
const unsigned long duracionMaxRiego = 20000;

// Histéresis (umbral)
int umbralBajo = 30;
int umbralAlto = 50;

// Pin de la bomba
const int pinBomba = D1;  // D1 para ESP8266

// Pin del sensor de humedad.
const int pinSensorHumedad = A0;  // Pin analógico único del ESP8266

// Parámetros de calibración del sensor 
const int VALOR_AIRE_SECO = 753;    
const int VALOR_AGUA_PURA = 317;    

ESP8266WebServer server(80);

// ================================================================
//                    CONFIGURACIÓN EEPROM
// ================================================================
// Tamaño de EEPROM 
#define EEPROM_SIZE 1024

// Direcciones en EEPROM
#define EEPROM_MAGIC_NUMBER 0x55AA  
#define EEPROM_MAGIC_ADDR 0
#define EEPROM_HUMEDAD_ADDR 2
#define EEPROM_UMBRAL_BAJO_ADDR 3
#define EEPROM_UMBRAL_ALTO_ADDR 4
#define EEPROM_MODO_AUTO_ADDR 5
#define EEPROM_TOTAL_RIEGOS_ADDR 6  
#define EEPROM_NUM_REGISTROS_ADDR 8  
#define EEPROM_REGISTROS_START_ADDR 10 

struct RegistroEEPROM {
  uint32_t timestamp; 
  uint16_t duracion;   
  uint8_t tipo;        
  
};

#define REGISTRO_SIZE 7

// Máximo número de registros que caben en EEPROM
#define MAX_REGISTROS_EEPROM ((EEPROM_SIZE - EEPROM_REGISTROS_START_ADDR) / REGISTRO_SIZE)

// ================================================================
//                  BASE DE DATOS COMPLETA
// ================================================================
struct RegistroRiego {
  String fecha;
  int duracion;
  String tipo;
  uint32_t timestamp;  
};

const int MAX_REGISTROS_RAM = 50;
RegistroRiego historial[MAX_REGISTROS_RAM];
int registrosGuardados = 0;
uint16_t totalRiegos = 0;  // Contador total de riegos 

// Variables para el sensor
unsigned long ultimaLecturaSensor = 0;
const unsigned long intervaloLecturaSensor = 1000;  // Leer cada 1 segundo
int lecturasSensor[5];  // Buffer más pequeño para promedio móvil
int indiceLectura = 0;
bool bufferLleno = false;

// ---- Obtener timestamp relativo ----
String timestampToString(uint32_t timestamp) {
  if (timestamp < 1000000) return "---"; 

  time_t t = (time_t)timestamp;
  struct tm * ti = localtime(&t);
  char buffer[10];

 
  sprintf(buffer, "%02d:%02d", ti->tm_hour, ti->tm_min);
  return String(buffer);
}

// ================================================================
//                    FUNCIONES EEPROM COMPLETAS
// ================================================================

// Guardar todos los datos en EEPROM
void guardarEnEEPROM() {
  uint16_t magic = EEPROM_MAGIC_NUMBER;
  
  EEPROM.put(EEPROM_MAGIC_ADDR, magic);
  EEPROM.write(EEPROM_HUMEDAD_ADDR, humedadPorcentaje);
  EEPROM.write(EEPROM_UMBRAL_BAJO_ADDR, umbralBajo);
  EEPROM.write(EEPROM_UMBRAL_ALTO_ADDR, umbralAlto);
  EEPROM.write(EEPROM_MODO_AUTO_ADDR, modoAutomatico ? 1 : 0);
  EEPROM.put(EEPROM_TOTAL_RIEGOS_ADDR, totalRiegos);
  EEPROM.write(EEPROM_NUM_REGISTROS_ADDR, registrosGuardados);
  
  EEPROM.commit();
  
  Serial.print("[EEPROM] Datos guardados. Registros: ");
  Serial.println(registrosGuardados);
}

// Función para registrar riegos (RAM + EEPROM)
void registrarNuevoRiego(uint32_t ts, uint16_t dur, bool esManual) {
  
  for (int i = MAX_REGISTROS_RAM - 1; i > 0; i--) {
    historial[i] = historial[i - 1];
  }

  // 2. Insertar el nuevo en la posición 0 de la RAM
  historial[0].timestamp = ts;
  historial[0].duracion = dur;
  historial[0].tipo = esManual ? "Manual" : "Automático";
  historial[0].fecha = timestampToString(ts);

  if (registrosGuardados < MAX_REGISTROS_RAM) registrosGuardados++;
  totalRiegos++;

  // 3. ACTUALIZAR EEPROM: Guardamos todos los registros actuales de la RAM a la EEPROM
  for (int i = 0; i < registrosGuardados; i++) {
    int addr = EEPROM_REGISTROS_START_ADDR + (i * REGISTRO_SIZE);
    RegistroEEPROM reg;
    reg.timestamp = historial[i].timestamp;
    reg.duracion = (uint16_t)historial[i].duracion;
    reg.tipo = (historial[i].tipo == "Manual") ? 1 : 0;
    EEPROM.put(addr, reg);
  }
  guardarEnEEPROM(); 
  
  Serial.println("[EEPROM] Riego guardado permanentemente.");
}

// Guardar un registro individual en EEPROM
void guardarRegistroEEPROM(int index, uint32_t timestamp, uint16_t duracion, bool manual) {
  int addr = EEPROM_REGISTROS_START_ADDR + (index * REGISTRO_SIZE);
  
  RegistroEEPROM reg;
  reg.timestamp = timestamp;
  reg.duracion = duracion;
  reg.tipo = manual ? 1 : 0;
  
  EEPROM.put(addr, reg);
}

bool leerDeEEPROM() {
  uint16_t magic;
  EEPROM.get(EEPROM_MAGIC_ADDR, magic);
  
  if (magic == EEPROM_MAGIC_NUMBER) {
    humedadPorcentaje = EEPROM.read(EEPROM_HUMEDAD_ADDR);
    umbralBajo = EEPROM.read(EEPROM_UMBRAL_BAJO_ADDR);
    umbralAlto = EEPROM.read(EEPROM_UMBRAL_ALTO_ADDR);
    modoAutomatico = EEPROM.read(EEPROM_MODO_AUTO_ADDR) == 1;
    EEPROM.get(EEPROM_TOTAL_RIEGOS_ADDR, totalRiegos);
    registrosGuardados = EEPROM.read(EEPROM_NUM_REGISTROS_ADDR);
    
    if (registrosGuardados > MAX_REGISTROS_RAM) registrosGuardados = MAX_REGISTROS_RAM;
    
    // CARGA REAL DEL HISTORIAL DESDE EEPROM A RAM
    for (int i = 0; i < registrosGuardados; i++) {
      int addr = EEPROM_REGISTROS_START_ADDR + (i * REGISTRO_SIZE);
      RegistroEEPROM reg;
      EEPROM.get(addr, reg);
      
      historial[i].timestamp = reg.timestamp;
      historial[i].duracion = reg.duracion;
      historial[i].tipo = (reg.tipo == 1) ? "Manual" : "Automático";
      historial[i].fecha = timestampToString(reg.timestamp);
    }
    
    Serial.println("[EEPROM] Datos y Historial cargados correctamente");
    return true;
  }
  return false;
}

// Inicializar EEPROM con valores por defecto
void inicializarEEPROM() {
  Serial.println("[EEPROM] Inicializando con valores por defecto...");
  
  uint16_t magic = EEPROM_MAGIC_NUMBER;
  EEPROM.put(EEPROM_MAGIC_ADDR, magic);
  EEPROM.write(EEPROM_HUMEDAD_ADDR, 50);
  EEPROM.write(EEPROM_UMBRAL_BAJO_ADDR, 30);
  EEPROM.write(EEPROM_UMBRAL_ALTO_ADDR, 50);
  EEPROM.write(EEPROM_MODO_AUTO_ADDR, 1);
  
  totalRiegos = 0;
  EEPROM.put(EEPROM_TOTAL_RIEGOS_ADDR, totalRiegos);
  EEPROM.write(EEPROM_NUM_REGISTROS_ADDR, 0);
  
  // Limpiar área de registros
  for (int i = EEPROM_REGISTROS_START_ADDR; i < EEPROM_SIZE; i++) {
    EEPROM.write(i, 0);
  }
  
  EEPROM.commit();
  
  // Inicializar RAM
  humedadPorcentaje = 50;
  umbralBajo = 30;
  umbralAlto = 50;
  modoAutomatico = true;
  registrosGuardados = 0;
  
  Serial.println("[EEPROM] Valores por defecto inicializados");
}

// Guardar configuración de umbrales
void guardarUmbrales(int bajo, int alto) {
  umbralBajo = bajo;
  umbralAlto = alto;
  guardarEnEEPROM();
}

// Resetear EEPROM a valores por defecto
void resetearEEPROM() {
  Serial.println("[EEPROM] Restableciendo valores por defecto...");
  inicializarEEPROM();
}

// ================================================================
//                 FUNCIONES PARA SENSOR DE HUMEDAD
// ================================================================

// Función para leer el sensor de humedad con estabilización
int leerSensorHumedad() {
  // Para el ESP8266, leer directamente del pin A0
  // El ADC del ESP8266 es de 10 bits (0-1023) pero el rango de voltaje es 0-1V
  
  // Tomar múltiples lecturas rápidas y promediar
  int suma = 0;
  int lecturas = 10;
  
  for (int i = 0; i < lecturas; i++) {
    suma += analogRead(pinSensorHumedad);
    delay(2);
  }
  
  int valorPromedio = suma / lecturas;
  
  // Añadir al buffer para promedio móvil
  lecturasSensor[indiceLectura] = valorPromedio;
  indiceLectura++;
  
  if (indiceLectura >= 5) {
    indiceLectura = 0;
    bufferLleno = true;
  }
  
  // Calcular promedio móvil
  int sumaBuffer = 0;
  int contador = 0;
  
  if (bufferLleno) {
    contador = 5;
    for (int i = 0; i < 5; i++) {
      sumaBuffer += lecturasSensor[i];
    }
  } else {
    contador = indiceLectura;
    for (int i = 0; i < indiceLectura; i++) {
      sumaBuffer += lecturasSensor[i];
    }
  }
  
  return (contador > 0) ? (sumaBuffer / contador) : valorPromedio;
}

// Convertir valor del sensor a porcentaje de humedad
int convertirAPorcentaje(int valorSensor) {
  // IMPORTANTE: Los sensores capacitivos V2.0.0 generalmente dan:
  // - Valores ALTOS en suelo SECO (poca humedad)
  // - Valores BAJOS en suelo HÚMEDO (mucha humedad)
  
  // Para ESP8266 con rango 0-1V en A0:
  // - Aire seco: ~850-1023
  // - Agua: ~400-500
  // - Suelo húmedo: ~500-700
  // - Suelo seco: ~700-850
  
  // Primero, invertir el valor (valores más altos = menos humedad)
  int valorInvertido = 1023 - valorSensor;
  
  // Mapear a porcentaje usando los valores calibrados (invertidos)
  int porcentaje = map(valorInvertido, 
                       1023 - VALOR_AIRE_SECO, 
                       1023 - VALOR_AGUA_PURA, 
                       0, 100);
  
  // Limitar valores entre 0 y 100
  if (porcentaje < 0) porcentaje = 0;
  if (porcentaje > 100) porcentaje = 100;
  
  return porcentaje;
}

// Función para calibrar el sensor - DESCOMENTAR EN SETUP PARA USAR
void calibrarSensor() {
  Serial.println("\n=== CALIBRACIÓN DEL SENSOR ===");
  Serial.println("NOTA: El pin A0 del ESP8266 solo acepta 0-1V máximo!");
  Serial.println("NO conectar directamente a 3.3V o 5V - puede dañar el ESP!");
  Serial.println("\n1. Deja el sensor al aire (seco)");
  Serial.println("2. Espera 5 segundos...");
  delay(5000);
  
  int lecturas = 20;
  int sumaSeco = 0;
  for (int i = 0; i < lecturas; i++) {
    sumaSeco += analogRead(pinSensorHumedad);
    delay(100);
    Serial.print(".");
  }
  int valorSeco = sumaSeco / lecturas;
  Serial.println("\nValor promedio en aire seco: " + String(valorSeco));
  Serial.println("(Valores típicos: 800-950)");
  
  Serial.println("\n3. Sumerge SÓLO LA PUNTA del sensor en agua (no la electrónica!)");
  Serial.println("4. Espera 5 segundos...");
  delay(5000);
  
  int sumaHumedo = 0;
  for (int i = 0; i < lecturas; i++) {
    sumaHumedo += analogRead(pinSensorHumedad);
    delay(100);
    Serial.print(".");
  }
  int valorHumedo = sumaHumedo / lecturas;
  Serial.println("\nValor promedio en agua: " + String(valorHumedo));
  Serial.println("(Valores típicos: 400-550)");
  
  Serial.println("\n=== VALORES DE CALIBRACIÓN ===");
  Serial.println("const int VALOR_AIRE_SECO = " + String(valorSeco) + ";");
  Serial.println("const int VALOR_AGUA_PURA = " + String(valorHumedo) + ";");
  Serial.println("===============================\n");
  
  // Calcular humedad actual para referencia
  int humedadCalc = convertirAPorcentaje((valorSeco + valorHumedo) / 2);
  Serial.println("Humedad calculada a mitad de rango: " + String(humedadCalc) + "%");
}

// Actualizar la lectura de humedad desde el sensor
void actualizarHumedadDesdeSensor() {
  int valorSensor = leerSensorHumedad();
  int humedadAnterior = humedadPorcentaje;
  humedadPorcentaje = convertirAPorcentaje(valorSensor);
  
  // Depuración detallada
  static unsigned long ultimoDebug = 0;
  if (millis() - ultimoDebug > 2000) {  // Cada 2 segundos
    ultimoDebug = millis();
    Serial.print("[SENSOR] ADC: ");
    Serial.print(valorSensor);
    Serial.print(" -> Humedad: ");
    Serial.print(humedadPorcentaje);
    Serial.print("% (Anterior: ");
    Serial.print(humedadAnterior);
    Serial.println("%)");
  }
  
  // Verificar si el valor está congelado
  static int valorAnterior = valorSensor;
  static int contadorCongelado = 0;
  
  if (valorSensor == valorAnterior) {
    contadorCongelado++;
    if (contadorCongelado > 10) {  // Si está igual por 20 segundos
      Serial.println("[SENSOR] ADVERTENCIA: Valor congelado en " + String(valorSensor));
      // Intentar resetear el buffer
      for (int i = 0; i < 5; i++) {
        lecturasSensor[i] = analogRead(pinSensorHumedad);
        delay(10);
      }
      contadorCongelado = 0;
    }
  } else {
    contadorCongelado = 0;
    valorAnterior = valorSensor;
  }
}

// ---- Guarda riego en RAM y EEPROM ----
void guardarRiego(int duracion, bool manual, uint32_t fechaReal) {
  RegistroRiego nuevo;
  nuevo.timestamp = fechaReal;
  nuevo.duracion = duracion;

  // 1. Desplazar registros en la RAM
  for (int i = MAX_REGISTROS_RAM - 1; i > 0; i--) {
    historial[i] = historial[i - 1];
  }
  historial[0] = nuevo;

  if (registrosGuardados < MAX_REGISTROS_RAM) {
    registrosGuardados++;
  }
  
  totalRiegos++;
  
  // 2. Guardado en EEPROM usando los números directos de tu código
  // Dirección 100: Número de registros
  EEPROM.write(100, registrosGuardados);
  // Dirección 104: Total de riegos
  EEPROM.put(104, totalRiegos);
  
  // 3. Guardar el historial (en tu código empieza en la dirección 110)
  for (int i = 0; i < MAX_REGISTROS_RAM; i++) {
    int direccion = 110 + (i * sizeof(RegistroRiego));
    EEPROM.put(direccion, historial[i]);
  }
  
  EEPROM.commit();

  Serial.print("[EEPROM] Riego guardado. Total: ");
  Serial.print(totalRiegos);
  Serial.print(", Registros: ");
  Serial.println(registrosGuardados);
}

// ---- Endpoint JSON para historial ----
void handleHistorial() {
  String json = "[";
  for (int i = 0; i < registrosGuardados; i++) {
    json += "{";
    json += "\"fecha\":\"" + timestampToString(historial[i].timestamp) + "\",";
    json += "\"duracion\":" + String(historial[i].duracion) + ",";
    json += "\"tipo\":\"Riego\""; // Quitamos .manual porque tu struct no lo tiene
    json += "}";
    if (i < registrosGuardados - 1) json += ",";
  }
  json += "]";
  server.send(200, "application/json", json);
}

// ------------------- HTML (igual que antes) -------------------
String paginaHTML() {
  String html = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0, maximum-scale=1.0, user-scalable=no">
<title>🌿 Riego IoT Argar</title>
<style>
  * { box-sizing: border-box; }
  body { background:#f3f7fa; font-family:'Segoe UI',sans-serif; text-align:center; color:#333; margin:0; padding:15px; overflow-x: hidden; }
  h1 { color:#2196f3; margin-bottom:10px; font-weight: 800; font-size: 24px; }
  
  .tabs { display:flex; justify-content:center; gap: 5px; margin-top:15px; }
  .tab { flex: 1; padding:12px 5px; cursor:pointer; background:#e2e8f0; border-radius:12px; transition:0.3s; font-weight:bold; color:#4a5568; font-size: 13px; max-width: 120px; }
  .tab.active { background:#2196f3; color:white; box-shadow: 0 4px 12px rgba(33, 150, 243, 0.3); }
  
  .tab-content { display:none; margin-top:20px; animation: fadeIn 0.4s ease; width: 100%; }
  .tab-content.active { display:block; }
  
  @keyframes fadeIn { from { opacity: 0; transform: translateY(10px); } to { opacity: 1; transform: translateY(0); } }

  .card { background:white; border-radius:25px; padding:20px; box-shadow:0 10px 25px rgba(0,0,0,0.05); margin:0 auto 15px auto; max-width:480px; width:100%; border: 2px solid transparent; }
  
  /* SLIDERS */
  .config-group { background:#f8fafc; padding:15px; border-radius:20px; margin-bottom:20px; border: 1px solid #e2e8f0; }
  .slider-wrapper { margin-bottom: 25px; text-align: left; }
  .slider-header { display: flex; justify-content: space-between; align-items: center; margin-bottom: 10px; }
  .slider-header label { font-weight: 700; color: #2d3748; font-size: 13px; }
  .slider-value { background: #ebf8ff; color: #2196f3; padding: 4px 10px; border-radius: 8px; font-weight: 800; font-size: 14px; border: 1px solid #bee3f8; }
  
  input[type="range"] { -webkit-appearance: none; width: 100%; height: 8px; border-radius: 5px; background: #edf2f7; outline: none; }
  input[type="range"]::-webkit-slider-thumb { -webkit-appearance: none; width: 22px; height: 22px; border-radius: 50%; background: #2196f3; border: 3px solid white; box-shadow: 0 2px 5px rgba(0,0,0,0.2); }

  button { border:none; color:white; padding:14px 20px; font-size:15px; border-radius:15px; cursor:pointer; margin:8px 0; transition:0.3s; width:100%; font-weight:bold; }
  .btn-save { background: linear-gradient(135deg, #4caf50 0%, #388e3c 100%); }
  .btn-primary { background: #2196f3; }
  .btn-secondary { background: #718096; }
  .btn-danger { background: #f44336; }
  
  .table-container { width:100%; overflow:hidden; border-radius:15px; border: 1px solid #edf2f7; background: white; }
  table { width:100%; border-collapse:collapse; table-layout: fixed; }
  th { background:#f7fafc; color:#718096; padding:12px 5px; font-size: 11px; text-transform: uppercase; }
  td { padding:12px 5px; border-bottom: 1px solid #f7fafc; font-size: 14px; }
  tbody tr:nth-child(odd) { background-color: #ffffff; }
  tbody tr:nth-child(even) { background-color: #f9fafb; }

  .bar-container { width:100%; background:#e2e8f0; border-radius:15px; margin:15px auto; height:30px; overflow:hidden; }
  .bar { height:100%; width:0%; background:#4caf50; transition: width 0.8s ease; }
  .status { padding:8px 15px; border-radius:20px; display:inline-block; margin:3px; font-weight:bold; font-size:12px; }

  .danger-zone { margin-top: 25px; padding-top: 20px; border-top: 2px dashed #fed7d7; }
  @media (max-width: 400px) { .tab { font-size: 11px; } }
</style>
</head>
<body>

<h1>🌿 Riego IoT Argar</h1>

<div class="tabs">
  <div class="tab active" onclick="openTab('principal', this)">ESTADO</div>
  <div class="tab" onclick="openTab('configuracion', this)">AJUSTES</div>
  <div class="tab" onclick="openTab('historial', this)">HISTORIAL</div>
</div>

<div id="principal" class="tab-content active">
  <div id="mainCard" class="card">
    <h2 id="msgEstado" style="margin:0; font-size: 18px;">Conectando...</h2>
    <div class="bar-container"><div id="bar" class="bar"></div></div>
    <p style="font-size:28px; margin:10px 0;"><strong id="humedad">0%</strong></p>
    <div style="margin-bottom:15px;">
      <span id="statusBomba" class="status" style="background:#cbd5e0;">BOMBA OFF</span>
      <span id="statusModo" class="status" style="background:#2196f3; color:white;">MODO AUTO</span>
    </div>
    <button onclick="toggleBomba()" id="botonBomba" class="btn-primary">💧 REGAR AHORA</button>
    <button onclick="toggleModo()" class="btn-secondary">⚙️ CAMBIAR MODO</button>
  </div>
</div>

<div id="configuracion" class="tab-content">
  <div class="card">
    <h2 style="margin:0 0 15px 0; font-size: 18px;">⚙️ Ajustes en Tiempo Real</h2>
    <div class="config-group">
      <div class="slider-wrapper">
        <div class="slider-header"><label>Encender (Bajo):</label><span id="valBajo" class="slider-value">--%</span></div>
        <input type="range" id="nuevoUmbralBajo" min="0" max="100" oninput="document.getElementById('valBajo').innerText = this.value + '%'">
      </div>
      <div class="slider-wrapper">
        <div class="slider-header"><label>Apagar (Alto):</label><span id="valAlto" class="slider-value">--%</span></div>
        <input type="range" id="nuevoUmbralAlto" min="0" max="100" oninput="document.getElementById('valAlto').innerText = this.value + '%'">
      </div>
    </div>
    <button class="btn-save" onclick="guardarUmbrales()">💾 GUARDAR NUEVOS LÍMITES</button>
    <div class="danger-zone">
      <button class="btn-danger" onclick="resetearConfiguracion()" style="font-size:11px; width:48%; margin-right:2%;">Reset Fábrica</button>
      <button class="btn-secondary" onclick="reiniciarSistema()" style="font-size:11px; width:48%;">Reiniciar Chip</button>
    </div>
  </div>
</div>

<div id="historial" class="tab-content">
  <div class="card">
    <h2 style="margin:0 0 15px 0; font-size: 18px;">📅 Últimos Riegos</h2>
    <div class="table-container">
      <table>
        <thead><tr><th>HORA</th><th>DURACIÓN</th></tr></thead>
        <tbody id="tablaHistorial"></tbody>
      </table>
    </div>
    <button onclick="limpiarHistorial()" class="btn-danger" style="margin-top:15px;">🗑️ BORRAR LOGS</button>
  </div>
</div>

<script>
let userTouchingSlider = false; // Para que el auto-refresco no te mueva el slider mientras lo tocas

function openTab(tabId, elem){
  document.querySelectorAll('.tab-content').forEach(tc=>tc.classList.remove('active'));
  document.querySelectorAll('.tab').forEach(t=>t.classList.remove('active'));
  document.getElementById(tabId).classList.add('active');
  elem.classList.add('active');
  if(tabId === 'historial') actualizarHistorial();
}

function actualizarHistorial() {
  fetch("/historial").then(r => r.json()).then(data => {
    let html = "";
    if (!data || data.length === 0) {
      html = "<tr><td colspan='2' style='padding:20px; color:#a0aec0;'>No hay registros</td></tr>";
    } else {
      data.forEach(r => {
        html += `<tr><td>${r.fecha}</td><td style="font-weight:bold; color:#38a169;">${r.duracion}s</td></tr>`;
      });
    }
    document.getElementById("tablaHistorial").innerHTML = html;
  });
}

function actualizarDatos(){
  fetch("/datos").then(r=>r.json()).then(data=>{
    // Actualizar Estado Principal
    document.getElementById("bar").style.width = data.humedad + "%";
    document.getElementById("humedad").textContent = data.humedad + "%";
    const card = document.getElementById("mainCard");
    const msg = document.getElementById("msgEstado");
    
    if(data.bomba) {
      card.style.borderColor = "#90cdf4"; msg.innerHTML = "💧 REGANDO...";
    } else if(data.humedad < data.umbralBajo) {
      card.style.borderColor = "#feb2b2"; msg.innerHTML = "🌵 NECESITA AGUA";
    } else {
      card.style.borderColor = "#9ae6b4"; msg.innerHTML = "✅ TODO CORRECTO";
    }

    let b = document.getElementById("botonBomba");
    if(data.bomba){
      b.textContent = "⏹ DETENER"; b.style.background = "#f44336";
      document.getElementById("statusBomba").style.background = "#4caf50"; document.getElementById("statusBomba").style.color = "white";
    } else {
      b.textContent = "💧 REGAR AHORA"; b.style.background = "#2196f3";
      document.getElementById("statusBomba").style.background = "#cbd5e0"; document.getElementById("statusBomba").style.color = "#4a5568";
    }
    document.getElementById("statusModo").textContent = data.modo ? "MODO AUTO" : "MODO MANUAL";
    b.disabled = (data.modo && !data.bombaManual);

    // Sincronizar Sliders solo si el usuario NO los está moviendo ahora mismo
    if(!userTouchingSlider) {
      document.getElementById("nuevoUmbralBajo").value = data.umbralBajo;
      document.getElementById("valBajo").innerText = data.umbralBajo + "%";
      document.getElementById("nuevoUmbralAlto").value = data.umbralAlto;
      document.getElementById("valAlto").innerText = data.umbralAlto + "%";
    }
  });
}

// Detectar cuando el usuario toca los sliders para pausar la sincronización
const sliders = [document.getElementById("nuevoUmbralBajo"), document.getElementById("nuevoUmbralAlto")];
sliders.forEach(s => {
  s.addEventListener('mousedown', () => userTouchingSlider = true);
  s.addEventListener('mouseup', () => userTouchingSlider = false);
  s.addEventListener('touchstart', () => userTouchingSlider = true);
  s.addEventListener('touchend', () => userTouchingSlider = false);
});

function toggleBomba(){ fetch("/toggleBomba").then(actualizarDatos); }
function toggleModo(){ fetch("/toggleModo").then(actualizarDatos); }
function guardarUmbrales(){
  const b = document.getElementById("nuevoUmbralBajo").value;
  const a = document.getElementById("nuevoUmbralAlto").value;
  fetch(`/guardarUmbrales?bajo=${b}&alto=${a}`).then(r=>r.text()).then(t=>{alert(t); actualizarDatos();});
}
function resetearConfiguracion(){ if(confirm("¿Borrar todo?")) fetch("/resetearEEPROM").then(()=>location.reload()); }
function reiniciarSistema(){ if(confirm("¿Reiniciar?")) fetch("/reiniciar").then(()=>setTimeout(()=>location.reload(),1000)); }
function limpiarHistorial(){ if(confirm("¿Vaciar?")) fetch("/limpiarHistorial").then(actualizarHistorial); }

// INTERVALOS DE AUTO-ACTUALIZACIÓN
setInterval(actualizarDatos, 3000);      // Datos y Sliders cada 3 segundos
setInterval(actualizarHistorial, 10000);  // Historial cada 10 segundos

document.addEventListener("DOMContentLoaded", () => {
  actualizarDatos();
  actualizarHistorial();
});
</script>
</body>
</html>
  )rawliteral";
  return html;
}

// Variables para control adicional
bool bombaManual = false;

// ------------------- JSON ACTUALIZADO -------------------
void handleDatos() {
  // Depuración en el monitor serie para confirmar que el ESP8266 sabe qué hora es
  time_t ahora = time(NULL);
  Serial.print("Petición de datos recibida. Hora actual: ");
  Serial.println(timestampToString(ahora));

  String json = "{";
  json += "\"humedad\":" + String(humedadPorcentaje) + ",";
  json += "\"bomba\":" + String(bombaActiva ? "true" : "false") + ",";
  json += "\"bombaManual\":" + String(bombaManual ? "true" : "false") + ",";
  json += "\"modo\":" + String(modoAutomatico ? "true" : "false") + ",";
  json += "\"umbralBajo\":" + String(umbralBajo) + ",";
  json += "\"umbralAlto\":" + String(umbralAlto) + ",";
  json += "\"totalRiegos\":" + String(totalRiegos) + ",";
  json += "\"registrosGuardados\":" + String(registrosGuardados) + ",";
  
  // 1. Enviamos la HORA REAL del último riego para la pantalla e-Paper
  if (registrosGuardados > 0) {
    // historial[0] es siempre el último riego realizado
    json += "\"fechaUltimo\":\"" + timestampToString(historial[0].timestamp) + "\",";
    json += "\"duracionUltimo\":" + String(historial[0].duracion) + ",";
  } else {
    json += "\"fechaUltimo\":\"--:--\",";
    json += "\"duracionUltimo\":0,";
  }

  // 2. Estado actual del riego (Si está regando ahora mismo)
  if(bombaActiva) {
    json += "\"estadoRiego\":\"Regando (" + String((millis()-tiempoRiegoInicio)/1000) + "s)\",";
  } else {
    json += "\"estadoRiego\":\"Esperando\",";
  }

  json += "\"tiempoActivo\":" + String(millis()/1000);
  json += "}";
  
  server.send(200, "application/json", json);
}


// ------------------- NUEVOS ENDPOINTS EEPROM -------------------
void handleGuardarUmbrales() {
  if (server.hasArg("bajo") && server.hasArg("alto")) {
    int nuevoBajo = server.arg("bajo").toInt();
    int nuevoAlto = server.arg("alto").toInt();
    
    if (nuevoBajo >= 0 && nuevoBajo <= 100 && 
        nuevoAlto >= 0 && nuevoAlto <= 100 &&
        nuevoBajo < nuevoAlto) {
      
      guardarUmbrales(nuevoBajo, nuevoAlto);
      server.send(200, "text/plain", "Umbrales guardados en EEPROM: " + 
                 String(umbralBajo) + "% - " + String(umbralAlto) + "%");
    } else {
      server.send(400, "text/plain", "Error: Umbrales inválidos. Deben estar entre 0-100 y bajo < alto");
    }
  } else {
    server.send(400, "text/plain", "Error: Faltan parámetros");
  }
}

void handleGuardarConfiguracion() {
  guardarEnEEPROM();
  server.send(200, "text/plain", "Configuración guardada en EEPROM correctamente");
}

void handleResetearEEPROM() {
  resetearEEPROM();
  server.send(200, "text/plain", "EEPROM restablecida a valores por defecto. Historial eliminado.");
}

void handleLimpiarHistorial() {
  // Solo limpiamos el contador de registros, los datos antiguos se sobrescribirán
  registrosGuardados = 0;
  EEPROM.write(EEPROM_NUM_REGISTROS_ADDR, 0);
  EEPROM.commit();
  
  server.send(200, "text/plain", "Historial limpiado. Los registros se han eliminado de EEPROM.");
}

// ------------------- ENDPOINTS EXISTENTES -------------------
void handleToggleBomba() {
  bombaActiva = !bombaActiva;
  if (bombaActiva) {
    tiempoRiegoInicio = millis();
    // bombaManual = true; // Si usas esta variable asegúrate de tenerla declarada
  } else {
    // Calculamos duración
    int duracion = (millis() - tiempoRiegoInicio) / 1000;
    
    // CAPTURAMOS LA HORA Y GUARDAMOS EN EEPROM
    uint32_t ahora = (uint32_t)time(NULL); 
    registrarNuevoRiego(ahora, duracion, true); // <--- USAMOS LA NUEVA FUNCIÓN
  }
  server.send(200, "text/plain", bombaActiva ? "ON" : "OFF");
}

void handleToggleModo() {
  modoAutomatico = !modoAutomatico;

  // Si la bomba estaba encendida y cambiamos a manual, la apagamos y guardamos el registro
  if (bombaActiva && !modoAutomatico) {
    bombaActiva = false;
    digitalWrite(pinBomba, LOW); // Aseguramos el apagado físico
    
    int duracion = (millis() - tiempoRiegoInicio) / 1000;
    uint32_t ahora = (uint32_t)time(NULL);

    // USAMOS LA NUEVA FUNCIÓN QUE ESCRIBE EN EEPROM
    registrarNuevoRiego(ahora, duracion, false); 
  }

  // IMPORTANTE: Guardamos el nuevo estado del modo (AUTO o MANUAL) en la EEPROM
  // para que al reiniciar el ESP8266 recuerde en qué modo estaba.
  guardarEnEEPROM(); 

  server.send(200, "text/plain", modoAutomatico ? "AUTO" : "MANUAL");
}

void handleReiniciar() {
  // Reiniciar variables (sin reiniciar el ESP)
  bombaActiva = false;
  tiempoRiegoInicio = 0;
  bombaManual = false;
  digitalWrite(pinBomba, HIGH);
  
  // La humedad y modo se mantienen desde EEPROM
  
  server.send(200, "text/plain", "Sistema reiniciado (EEPROM no afectada)");
}

// ------------------- VERIFICACIÓN WIFI -------------------
void checkWiFi() {
  static unsigned long lastCheck = 0;
  if (millis() - lastCheck > 30000) { // Cada 30 segundos
    lastCheck = millis();
    if (WiFi.status() != WL_CONNECTED) {
      Serial.println("WiFi desconectado, reconectando...");
      WiFi.disconnect();
      WiFi.begin(ssid, password);
      
      // Intentamos sincronizar la hora tras reconectar
      configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);
    }
  }
}


// ------------------- CONFIG -------------------
void setup() {
    Serial.begin(115200);
    EEPROM.begin(EEPROM_SIZE); // Obligatorio
    
    if (!leerDeEEPROM()) {
        inicializarEEPROM();
    }
    // ... resto del setup 
  
  if (WiFi.status() == WL_CONNECTED) {
    configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);
    
    Serial.print("Esperando hora de internet");
    int espera = 0;
    // Mientras la hora sea menor al año 2000 (timestamp 946684800)
    while (time(NULL) < 946684800 && espera < 20) {
      delay(500);
      Serial.print(".");
      espera++;
    }
    Serial.println("\n¡Hora sincronizada!");
  }
  
  // 1. Inicializar EEPROM
  EEPROM.begin(EEPROM_SIZE);
  Serial.println("[EEPROM] Inicializada (" + String(EEPROM_SIZE) + " bytes)");
  
  // Leer configuración desde EEPROM o inicializar
  if (!leerDeEEPROM()) {
    inicializarEEPROM();
  }
  
  // 2. Configurar Hardware
  pinMode(pinBomba, OUTPUT);
  digitalWrite(pinBomba, HIGH); // Apagada por defecto (Relay activo bajo)
  
  // Inicializar buffer de lecturas
  for (int i = 0; i < registrosGuardados; i++) {
}

  // 3. Conectar WiFi y Sincronizar Hora (NTP)
  Serial.println();
  Serial.print("Conectando a WiFi: "); Serial.println(ssid);
  WiFi.begin(ssid, password);
  
  int intentos = 0;
  while (WiFi.status() != WL_CONNECTED && intentos < 20) {
    delay(500);
    Serial.print(".");
    intentos++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n[WiFi] Conectado!");
    Serial.print("[WiFi] IP: "); Serial.println(WiFi.localIP());

    // Configuración del servidor de tiempo
    configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);
    
    Serial.print("[NTP] Sincronizando hora");
    int timeoutHora = 0;
    // Esperamos hasta que la hora sea válida (Unix timestamp > 1,000,000)
    while (time(NULL) < 1000000 && timeoutHora < 15) { 
      delay(500);
      Serial.print(".");
      timeoutHora++;
    }
    
    if (time(NULL) > 1000000) {
      Serial.println("\n[NTP] Hora sincronizada correctamente.");
    } else {
      Serial.println("\n[NTP] Error: No se pudo obtener la hora de internet.");
    }
  } else {
    Serial.println("\n[WiFi] Error: No se pudo conectar.");
  }

  // 4. Configurar mDNS
  if (MDNS.begin("riego")) {
    Serial.println("[mDNS] Iniciado: http://riego.local");
  }
  
  // 5. Configurar RUTAS DEL SERVIDOR
  server.on("/", []() { 
    server.send(200, "text/html", paginaHTML()); 
  });

  server.on("/datos", handleDatos); 
  server.on("/historial", handleHistorial);
  server.on("/toggleBomba", handleToggleBomba);
  server.on("/toggleModo", handleToggleModo);
  server.on("/reiniciar", handleReiniciar);
  server.on("/limpiarHistorial", handleLimpiarHistorial);
  server.on("/guardarUmbrales", handleGuardarUmbrales);
  server.on("/guardarConfiguracion", handleGuardarConfiguracion);
  server.on("/resetearEEPROM", handleResetearEEPROM);
  
  // 6. INICIAR SERVIDOR
  server.begin();
  Serial.println("[HTTP] Servidor iniciado");
  
  // 7. Info de calibracion y estado
  Serial.println("==================================");
  Serial.println("Calibracion: SECO=" + String(VALOR_AIRE_SECO) + " AGUA=" + String(VALOR_AGUA_PURA));
  Serial.println("Umbrales: " + String(umbralBajo) + "% - " + String(umbralAlto) + "%");
  Serial.println("==================================");
  
  // Lectura inicial del sensor
  int valorInicial = analogRead(pinSensorHumedad);
  Serial.println("Lectura inicial del sensor: " + String(valorInicial));
}

// ------------------- LOOP -------------------
void loop() {
  server.handleClient();
  checkWiFi();
  
  if (millis() - lastUpdate > 200) {
    lastUpdate = millis();
    
    // 1. Actualizar lectura del sensor de humedad
    if (millis() - ultimaLecturaSensor > intervaloLecturaSensor) {
      ultimaLecturaSensor = millis();
      actualizarHumedadDesdeSensor();
    }
    
    // 2. Control por tiempo máximo de riego
    if (bombaActiva && (millis() - tiempoRiegoInicio) > duracionMaxRiego) {
      bombaActiva = false;
      int duracion = duracionMaxRiego / 1000;
      
      // --- CAMBIO AQUÍ: Capturamos la hora real antes de guardar ---
      time_t ahora = time(NULL); 
      guardarRiego(duracion, bombaManual, (uint32_t)ahora); 
      
      bombaManual = false;
      Serial.println("[CONTROL] Riego detenido por tiempo máximo");
    }
    
    // 3. Control en modo automático
    if (modoAutomatico) {
      if (!bombaActiva && humedadPorcentaje < umbralBajo) {
        bombaActiva = true;
        tiempoRiegoInicio = millis();
        bombaManual = false;
        Serial.println("[AUTO] Bomba activada - Humedad baja: " + String(humedadPorcentaje) + "%");
      }
      if (bombaActiva && humedadPorcentaje >= umbralAlto && !bombaManual) {
        bombaActiva = false;
        int duracion = (millis() - tiempoRiegoInicio) / 1000;
        
        // --- CAMBIO AQUÍ: Capturamos la hora real antes de guardar ---
        time_t ahora = time(NULL);
        guardarRiego(duracion, false, (uint32_t)ahora);
        
        Serial.println("[AUTO] Bomba desactivada - Humedad alcanzada: " + String(humedadPorcentaje) + "%");
      }
    }
    
    // 4. Control físico de la bomba
    digitalWrite(pinBomba, bombaActiva ? LOW : HIGH); // LOW = bomba encendida
    
    // 5. Guardar humedad actual en EEPROM periódicamente
    static unsigned long lastEEPROMSave = 0;
    if (millis() - lastEEPROMSave > 30000) { // 30 segundos
      lastEEPROMSave = millis();
      static int ultimaHumedadGuardada = humedadPorcentaje;
      if (abs(humedadPorcentaje - ultimaHumedadGuardada) >= 5) {
        ultimaHumedadGuardada = humedadPorcentaje;
        guardarEnEEPROM();
      }
    }
    
    // 6. Depuración periódica (opcionalmente puedes imprimir la hora aquí para ver si funciona)
    static unsigned long lastDebug = 0;
    if (millis() - lastDebug > 5000) {
      lastDebug = millis();
      Serial.print("[INFO] Humedad: ");
      Serial.print(humedadPorcentaje);
      Serial.print("% | Bomba: ");
      Serial.print(bombaActiva ? "ON" : "OFF");
      if (bombaManual) Serial.print(" (MANUAL)");
      Serial.print(" | Modo: ");
      Serial.print(modoAutomatico ? "AUTO" : "MANUAL");
      
      // Verificación de hora en el monitor serie
      time_t ahora = time(NULL);
      struct tm * ti = localtime(&ahora);
      Serial.printf(" | Hora actual: %02d:%02d\n", ti->tm_hour, ti->tm_min);
    }
  }
}