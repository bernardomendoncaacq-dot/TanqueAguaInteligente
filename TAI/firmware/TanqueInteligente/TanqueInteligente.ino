/*
  ===========================================================================
   TAI — TANQUE DE ÁGUA INTELIGENTE — Firmware ESP32-C6
   Projeto I · LEEC/FCTUC · Bernardo Mendonça e Gonçalo Costa
  ===========================================================================
   A bomba está DENTRO do tanque e serve só para ESVAZIAR (não enche).
   O tanque enche por outra via (torneira, chuva...) e a bomba tira a água.

   - Mede o nível (ultrassom) e a temperatura (DS18B20); calcula altura e litros
   - Mostra no LCD 16x2 e envia por MQTT a cada 2 s para o dashboard
   - Modos de funcionamento:
       AUTO    liga a bomba aos 90 % e desliga aos 20 %
       MANUAL  ligar/desligar a bomba diretamente
       FAIXA   o utilizador escolhe os níveis de ligar e de desligar
       ALVO    o utilizador escolhe UM nível; a bomba esvazia até lá sozinha
               (e volta a ligar se a água subir 3 % acima do alvo)
   - Proteções LOCAIS (funcionam mesmo sem Wi-Fi):
       * nível mínimo (5 %)          -> corta/bloqueia a bomba (evita trabalhar a seco)
       * sensor de nível avariado    -> corta a bomba
       * bomba sem efeito (60 s sem baixar o nível) -> corta e passa a MANUAL
       * tempo máximo ligada         -> corta e passa a MANUAL
   - Last Will (LWT): o dashboard sabe se o ESP32 está online ou offline

   AS DEFINIÇÕES (Wi-Fi, prefixo, medidas do tanque, offset da temperatura)
   ESTÃO NO SEPARADOR "Configuracao.h".

   Placa: "ESP32C6 Dev Module" (pacote esp32 da Espressif)
          Tools > USB CDC On Boot: Enabled
   Bibliotecas (Gestor de Bibliotecas do Arduino IDE):
     - PubSubClient (Nick O'Leary)
     - OneWireNg (Piotr Stolarz)
     - LiquidCrystal I2C (Frank de Brabander)
     - Adafruit NeoPixel (Adafruit)

   Comandos pelo Serial Monitor (9600 baud):
     TOGGLE_BUILTIN_LED, STREAMING, STOP, PUMP_ON, PUMP_OFF  (iguais à versão de testes)
     MODE_AUTO, MODE_MANUAL, FAIXA 90 20, ALVO 50, STATUS
     TARA_VAZIO, TARA_CHEIO, TARA_REPOR   (calibração do ultrassom, ver abaixo)

   TARA (calibração do ultrassom sem mexer no código):
     - no dashboard: "Calibrar sensor"
     - na placa: manter o botão BOOT carregado 3 s  -> tara do tanque VAZIO
     - no Serial: TARA_VAZIO / TARA_CHEIO / TARA_REPOR
     O ESP32 junta 20 medições (~2 s), usa a mediana e guarda-a na memória
     (fica guardada mesmo depois de desligar). Os valores do Configuracao.h
     só são usados até à primeira tara, ou depois de TARA_REPOR.

   Tópicos MQTT (PREFIXO = o vosso prefixo):
     PREFIXO/telemetria   ESP32 -> web   JSON com as leituras (a cada 2 s)
     PREFIXO/estado       ESP32 -> web   JSON com bomba/modo/limites (retido)
     PREFIXO/status       ESP32 -> web   "online" / "offline" (retido, LWT)
     PREFIXO/bomba/cmd    web -> ESP32   "ON" / "OFF"   (passa a MANUAL)
     PREFIXO/modo/cmd     web -> ESP32   "AUTO" | "MANUAL" | "FAIXA:90:20" | "ALVO:50"
     PREFIXO/calib/cmd    web -> ESP32   "VAZIO" | "CHEIO" | "REPOR"  (tara do ultrassom)
  ===========================================================================
*/

// ===========================================================================
//  1. CONFIGURAÇÃO TÉCNICA (as definições pessoais estão em Configuracao.h)
// ===========================================================================
#include "Configuracao.h"

// --- Pinos (montagem do Gonçalo, ESP32-C6-DevKit) ---
const int PINO_TRIG    = 4;    // Ultrassom: TRIG
const int PINO_ECHO    = 5;    // Ultrassom: ECHO
const int PINO_DS18B20 = 6;    // DS18B20: DATA (resistência de 4.7k para 3V3)
const int PINO_RELE    = 7;    // Relé da bomba
const int PINO_LED_RGB = 8;    // LED RGB da placa
const int PINO_SDA     = 23;   // LCD I2C: SDA
const int PINO_SCL     = 22;   // LCD I2C: SCL
const uint8_t LCD_ENDERECO = 0x27;

// --- Geometria do tanque ---
// Valores de partida. Depois da primeira TARA passam a valer os que estão na memória.
const float DIST_TANQUE_CHEIO_CM = FOLGA_SENSOR_CM;                      // sensor -> água a 100 %
const float DIST_TANQUE_VAZIO_CM = FOLGA_SENSOR_CM + TANQUE_ALTURA_CM;   // sensor -> fundo (0 %)
const float VOLUME_TOTAL_L = TANQUE_VOLUME_L;                            // água a 100 %

// --- Tara (calibração do ultrassom) ---
const int   PINO_BOTAO_TARA   = 9;       // botão BOOT da placa (carregado = LOW)
const bool  USAR_BOTAO_TARA   = true;    // false para desativar a tara pelo botão
const unsigned long TARA_BOTAO_MS = 3000; // tempo a carregar no botão
const int   TARA_AMOSTRAS     = 20;      // medições juntas numa tara (~2 s)
const unsigned long TARA_TEMPO_MAX_MS = 6000;
const float DIST_MINIMA_CM    = 2.0;     // zona morta do HC-SR04
const float ALTURA_MINIMA_CM  = 3.0;     // vazio tem de ficar pelo menos 3 cm abaixo do cheio

// --- Controlo da bomba (a bomba ESVAZIA o tanque) ---
const float NIVEL_LIGAR     = 90.0;   // %  AUTO: liga a bomba a este nível ou acima
const float NIVEL_DESLIGAR  = 20.0;   // %  AUTO: desliga a bomba a este nível ou abaixo
const float NIVEL_MINIMO    = 5.0;    // %  proteção contra funcionar a seco (todos os modos)
const float NIVEL_ALERTA_MAX = 95.0;  // %  alarme "risco de transbordar"
const float HISTERESE_ALVO  = 3.0;    // %  modo ALVO: volta a ligar se subir acima de alvo + 3 %
const float FAIXA_DIF_MIN   = 5.0;    // %  diferença mínima entre ligar e desligar (modo FAIXA)
const unsigned long BOMBA_TEMPO_MAX_MS = 15UL * 60UL * 1000UL;   // 15 min seguidos -> desliga
const unsigned long JANELA_SEM_EFEITO_MS = 60UL * 1000UL;        // a cada 60 s ligada, o nível tem de baixar
const float BAIXA_MINIMA_PCT = 1.0;                              // ... pelo menos 1 %

// --- Tempos ---
const unsigned long INTERVALO_LEITURA_MS = 2000;   // controlo, LCD e telemetria
const unsigned long INTERVALO_PING_MS    = 100;    // uma medição de ultrassom
const unsigned long INTERVALO_STREAM_MS  = 100;    // comando STREAMING do Serial
const unsigned long INTERVALO_MQTT_RETRY = 5000;
const unsigned long INTERVALO_WIFI_RETRY = 15000;
const int           FALHAS_NIVEL_MAX     = 3;      // 3 ciclos sem leitura (~6 s) -> avaria

// ===========================================================================
//  2. BIBLIOTECAS E VARIÁVEIS GLOBAIS
// ===========================================================================
#include <WiFi.h>
#include <PubSubClient.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <Adafruit_NeoPixel.h>
#include <OneWireNg_CurrentPlatform.h>
#include <drivers/DSTherm.h>
#include <utils/Placeholder.h>
#include <Preferences.h>                                   // memória não volátil (NVS) para a tara

#if MQTT_USAR_TLS
  #include <WiFiClientSecure.h>
  WiFiClientSecure redeTCP;
#else
  WiFiClient redeTCP;
#endif
PubSubClient mqtt(redeTCP);

LiquidCrystal_I2C lcd(LCD_ENDERECO, 16, 2);
Adafruit_NeoPixel rgbLed(1, PINO_LED_RGB, NEO_GRB + NEO_KHZ800);
Placeholder<OneWireNg_CurrentPlatform> oneWire;

String T_TELEMETRIA, T_ESTADO, T_STATUS, T_BOMBA_CMD, T_MODO_CMD, T_CALIB_CMD;

// Estado da bomba e modos
enum Modo { MODO_AUTO, MODO_MANUAL, MODO_FAIXA, MODO_ALVO };
const char* MODO_TXT[]     = { "AUTO", "MANUAL", "FAIXA", "ALVO" };
const char* MODO_LCD_TXT[] = { "AUTO", "MAN",    "FAIX",  "ALVO" };
Modo modo = MODO_AUTO;
bool bombaLigada = false;
String motivoBomba = "Arranque do sistema";
String avisoConfig = "";           // erro de configuração (ex.: faixa inválida), mostrado no dashboard
unsigned long bombaLigadaDesde = 0;
bool estadoMudou = true;           // publica o estado assim que houver ligação

// Níveis ativos (dependem do modo): liga a >= limLigar, desliga a <= limDesligar
float faixaLigar = NIVEL_LIGAR, faixaDesligar = NIVEL_DESLIGAR;   // modo FAIXA
float alvoNivel = 50.0;                                           // modo ALVO
float limLigar = NIVEL_LIGAR, limDesligar = NIVEL_DESLIGAR;

// Leituras (NAN = sem leitura válida)
const int N_PINGS = 5;
float bufPing[N_PINGS] = {NAN, NAN, NAN, NAN, NAN};
int   idxPing = 0;
float nivelPct    = NAN;
float distCm      = NAN;
float alturaCm    = NAN;
float litros      = NAN;
float temperatura = NAN;
int   falhasNivel = 0;

// Calibração do ultrassom (tara)
Preferences memoria;
float distVazio = DIST_TANQUE_VAZIO_CM;    // sensor -> fundo (0 %)
float distCheio = DIST_TANQUE_CHEIO_CM;    // sensor -> água a 100 %
char  taraPedida = 0;                      // 'V' = vazio, 'C' = cheio, 0 = nenhuma
float amostrasTara[TARA_AMOSTRAS];
int   nTara = 0;
unsigned long taraInicio = 0, taraFim = 0;
bool  taraOk = false;
String textoTara = "";                     // última mensagem da tara (dashboard, Serial e LCD)
unsigned long botaoDesde = 0;
bool  botaoUsado = false;

// Janela para detetar "bomba sem efeito" e estimar velocidade de esvaziamento
unsigned long janelaT0 = 0;
float janelaNivel0 = NAN;
float taxaPctMin = NAN;            // % por minuto (medido com a bomba ligada)

// Falha da bomba que exige intervenção humana
enum { BOMBA_OK, BOMBA_SEM_EFEITO, BOMBA_TEMPO };
int falhaBomba = BOMBA_OK;

// Alarmes (texto para o dashboard e versão curta para o LCD)
enum { SEM_ALARME, AL_SENSOR_NIVEL, AL_NIVEL_MAX, AL_NIVEL_BAIXO, AL_SENSOR_TEMP, AL_BOMBA_SEM_EFEITO, AL_BOMBA_TEMPO };
const char* ALARME_TXT[] = { "", "Sensor de nível sem leitura", "Risco de transbordar",
                             "Tanque quase vazio", "Sensor de temperatura sem leitura",
                             "Bomba ligada mas o nível não baixa", "Bomba parou: tempo máximo ligada" };
const char* ALARME_LCD[] = { "", "!Sensor nivel", "!Transborda", "!Nivel baixo", "!Sensor temp",
                             "!Bomba s/ efeito", "!Bomba tempo" };
int alarme = SEM_ALARME;

// Serial
String bufSerial;
unsigned long ultimoCharSerial = 0;
bool stream = false;

unsigned long ultimaLeitura = 0, ultimoPing = 0, ultimoStream = 0;
unsigned long ultimaTentativaMQTT = 0, ultimaTentativaWiFi = 0;

// ===========================================================================
//  3. BOMBA, MODOS E PROTEÇÕES
// ===========================================================================
void escreverRele(bool ligar) {
  bool nivelAlto = RELE_ATIVO_EM_LOW ? !ligar : ligar;
  digitalWrite(PINO_RELE, nivelAlto ? HIGH : LOW);
}

// Única função que mexe no relé
void definirBomba(bool ligar, const String& motivo) {
  if (ligar && !bombaLigada) {
    bombaLigadaDesde = millis();
    janelaT0 = bombaLigadaDesde;
    janelaNivel0 = nivelPct;
    taxaPctMin = NAN;
  }
  if (ligar != bombaLigada || motivo != motivoBomba) {
    Serial.printf("[INFO] Bomba %s - %s\n", ligar ? "LIGADA" : "DESLIGADA", motivo.c_str());
    estadoMudou = true;
  }
  bombaLigada = ligar;
  motivoBomba = motivo;
  escreverRele(ligar);
}

bool sensorNivelAvariado() {
  return falhasNivel >= FALHAS_NIVEL_MAX;
}

bool tanqueQuaseVazio() {
  return !isnan(nivelPct) && nivelPct <= NIVEL_MINIMO;
}

// Atualiza os níveis de ligar/desligar conforme o modo
void atualizarLimites() {
  switch (modo) {
    case MODO_FAIXA: limLigar = faixaLigar;                  limDesligar = faixaDesligar; break;
    case MODO_ALVO:  limLigar = alvoNivel + HISTERESE_ALVO;  limDesligar = alvoNivel;     break;
    default:         limLigar = NIVEL_LIGAR;                 limDesligar = NIVEL_DESLIGAR; break;
  }
}

bool modoAutomatico() {
  return modo != MODO_MANUAL;
}

// Verifica se é seguro ligar a bomba agora; se não for, explica porquê
bool podeLigarBomba(String& porque) {
  if (sensorNivelAvariado()) {
    porque = "Bloqueada: sensor de nível sem leitura";
    return false;
  }
  if (tanqueQuaseVazio()) {
    porque = "Bloqueada: tanque quase vazio (proteção contra trabalhar a seco)";
    return false;
  }
  return true;
}

// Mede a velocidade de esvaziamento e deteta uma bomba que não baixa o nível
void vigiarBomba() {
  if (!bombaLigada || isnan(nivelPct) || isnan(janelaNivel0)) return;
  unsigned long dt = millis() - janelaT0;
  if (dt < JANELA_SEM_EFEITO_MS) {
    if (dt >= 20000UL) {                                       // estimativa já aos 20 s
      float v = (janelaNivel0 - nivelPct) / (dt / 60000.0);
      if (v > 0) taxaPctMin = v;
    }
    return;
  }
  float desceu = janelaNivel0 - nivelPct;
  taxaPctMin = desceu > 0 ? desceu / (dt / 60000.0) : NAN;
  if (desceu < BAIXA_MINIMA_PCT) {
    // Ligada há 60 s e o nível não baixou: sem água, entupida ou entrada maior que a saída
    modo = MODO_MANUAL;
    falhaBomba = BOMBA_SEM_EFEITO;
    atualizarLimites();
    definirBomba(false, "Proteção: a bomba não baixa o nível, verifica-a");
  } else {
    janelaT0 = millis();
    janelaNivel0 = nivelPct;
  }
}

// Corre a cada 2 s. As proteções valem sempre, com ou sem Wi-Fi.
void controlarBomba() {
  // 1) Proteções
  if (sensorNivelAvariado()) {
    if (bombaLigada) definirBomba(false, "Proteção: sensor de nível sem leitura");
    return;
  }
  if (tanqueQuaseVazio()) {
    if (bombaLigada) definirBomba(false, "Proteção: nível mínimo, evita trabalhar a seco");
    return;
  }
  if (bombaLigada && millis() - bombaLigadaDesde >= BOMBA_TEMPO_MAX_MS) {
    modo = MODO_MANUAL;                                    // obriga a verificar antes de voltar a ligar
    falhaBomba = BOMBA_TEMPO;
    atualizarLimites();
    definirBomba(false, "Proteção: tempo máximo ligada atingido");
    return;
  }
  vigiarBomba();
  if (!bombaLigada && falhaBomba != BOMBA_OK && modo == MODO_MANUAL) return;

  // 2) Modos automáticos (AUTO / FAIXA / ALVO) com histerese
  if (modoAutomatico() && !isnan(nivelPct)) {
    if (!bombaLigada && nivelPct >= limLigar) {
      if (modo == MODO_ALVO)       definirBomba(true, "ALVO: acima do nível alvo, a esvaziar");
      else if (modo == MODO_FAIXA) definirBomba(true, "FAIXA: nível alto, a esvaziar");
      else                         definirBomba(true, "AUTO: nível alto, a esvaziar");
    } else if (bombaLigada && nivelPct <= limDesligar) {
      if (modo == MODO_ALVO)       definirBomba(false, "ALVO: nível alvo atingido");
      else if (modo == MODO_FAIXA) definirBomba(false, "FAIXA: nível de desligar atingido");
      else                         definirBomba(false, "AUTO: nível baixo atingido");
    }
  }
}

// Comandos manuais (do dashboard ou do Serial): passam sempre para MANUAL
void comandoBomba(bool ligar, const char* origem) {
  modo = MODO_MANUAL;
  atualizarLimites();
  avisoConfig = "";
  if (ligar) {
    falhaBomba = BOMBA_OK;                                 // o utilizador assume o controlo
    String porque;
    if (podeLigarBomba(porque)) definirBomba(true, String("MANUAL: ligada ") + origem);
    else                        definirBomba(false, porque);
  } else {
    definirBomba(false, String("MANUAL: desligada ") + origem);
  }
  estadoMudou = true;                                      // responde sempre, mesmo sem mudança
}

// Esclarece o motivo depois de mudar de modo sem a bomba mudar de estado
void motivoAposModo() {
  if (!motivoBomba.startsWith("Proteção") && !motivoBomba.startsWith("Bloqueada")) {
    String txt = String(MODO_TXT[modo]) + (bombaLigada ? ": a esvaziar até ao nível de desligar"
                                                       : ": à espera de nível alto");
    if (modo == MODO_MANUAL) txt = bombaLigada ? "MANUAL: ligada" : "MANUAL: desligada";
    definirBomba(bombaLigada, txt);
  }
}

// Mudar de modo (não liga/desliga a bomba à força, exceto as regras do próprio modo)
void comandoModo(Modo novo) {
  modo = novo;
  avisoConfig = "";
  falhaBomba = BOMBA_OK;
  atualizarLimites();
  controlarBomba();                                        // decide já, não espera 2 s
  motivoAposModo();
  estadoMudou = true;
}

bool comandoFaixa(float ligar, float desligar) {
  if (isnan(ligar) || isnan(desligar) || ligar > 100 || desligar < NIVEL_MINIMO ||
      ligar - desligar < FAIXA_DIF_MIN) {
    avisoConfig = String("Faixa inválida: o nível de desligar tem de ser >= ") + String(NIVEL_MINIMO, 0) +
                  " % e pelo menos " + String(FAIXA_DIF_MIN, 0) + " % abaixo do de ligar";
    estadoMudou = true;
    return false;
  }
  faixaLigar = ligar;
  faixaDesligar = desligar;
  comandoModo(MODO_FAIXA);
  return true;
}

bool comandoAlvo(float alvo) {
  if (isnan(alvo) || alvo < NIVEL_MINIMO || alvo > 100 - HISTERESE_ALVO) {
    avisoConfig = String("Alvo inválido: escolhe entre ") + String(NIVEL_MINIMO, 0) + " % e " +
                  String(100 - HISTERESE_ALVO, 0) + " %";
    estadoMudou = true;
    return false;
  }
  alvoNivel = alvo;
  comandoModo(MODO_ALVO);
  return true;
}

// Aceita "AUTO", "MANUAL", "FAIXA:90:20" e "ALVO:50"
void comandoModoTexto(const String& msg) {
  float a = NAN, b = NAN;
  if (msg == "AUTO")        comandoModo(MODO_AUTO);
  else if (msg == "MANUAL") comandoModo(MODO_MANUAL);
  else if (msg.startsWith("FAIXA")) {
    if (sscanf(msg.c_str(), "FAIXA%*[: ]%f%*[: ]%f", &a, &b) == 2) comandoFaixa(a, b);
    else { avisoConfig = "Faixa inválida"; estadoMudou = true; }
  } else if (msg.startsWith("ALVO")) {
    if (sscanf(msg.c_str(), "ALVO%*[: ]%f", &a) == 1) comandoAlvo(a);
    else { avisoConfig = "Alvo inválido"; estadoMudou = true; }
  }
}

int calcularAlarme() {
  if (sensorNivelAvariado())                                      return AL_SENSOR_NIVEL;
  if (falhaBomba == BOMBA_SEM_EFEITO)                             return AL_BOMBA_SEM_EFEITO;
  if (falhaBomba == BOMBA_TEMPO)                                  return AL_BOMBA_TEMPO;
  if (!isnan(nivelPct) && nivelPct >= NIVEL_ALERTA_MAX)           return AL_NIVEL_MAX;
  if (tanqueQuaseVazio())                                         return AL_NIVEL_BAIXO;
  if (isnan(temperatura))                                         return AL_SENSOR_TEMP;
  return SEM_ALARME;
}

// ===========================================================================
//  4. SENSORES
// ===========================================================================
// A altura da água é a medida primária: distância do sensor ao fundo menos a distância medida.
// O nível (%) é a altura da água a dividir pela altura útil do tanque (NÃO depende do volume).
void calcularDerivados();
void juntarAmostraTara(float d);
float alturaUtil() { return distVazio - distCheio; }        // cm de água entre 0 % e 100 %

float distanciaParaAltura(float dist) {
  return constrain(distVazio - dist, 0.0, alturaUtil());
}

// Atualiza altura (cm), nível (%) e litros a partir de uma distância válida
void atualizarNivel(float dist) {
  distCm   = dist;
  alturaCm = distanciaParaAltura(dist);
  nivelPct = alturaCm / alturaUtil() * 100.0;
  calcularDerivados();
}

// Litros a partir do nível (a caixa afunila, por isso é só uma aproximação)
void calcularDerivados() {
  if (isnan(nivelPct)) { alturaCm = NAN; litros = NAN; return; }
  litros = nivelPct / 100.0 * VOLUME_TOTAL_L;
}

#if SIMULAR_SENSORES
// ---- Simulação: entra água (torneira) e a bomba esvazia o tanque ----
float simNivel = 60.0, simTemp = 21.0;

void pingUltrassom() {}
void iniciarSensores() {}

void lerSensores() {
  simNivel += bombaLigada ? -2.0 : 1.2;
  simNivel  = constrain(simNivel, 0.0, 100.0);
  simTemp  += random(-10, 11) / 100.0;
  simTemp   = constrain(simTemp, 18.0, 26.0);
  atualizarNivel(distVazio - simNivel / 100.0 * alturaUtil());
  for (int i = 0; i < TARA_AMOSTRAS && taraPedida; i++) juntarAmostraTara(distCm);
  temperatura = simTemp + TEMP_OFFSET_C;
  falhasNivel = 0;
}

#else
// ---- Ultrassom: uma medição a cada 100 ms, mediana das últimas 5 ----
float medirDistanciaCm() {
  digitalWrite(PINO_TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(PINO_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(PINO_TRIG, LOW);
  unsigned long duracao = pulseIn(PINO_ECHO, HIGH, 30000UL);  // timeout 30 ms (~5 m)
  if (duracao == 0) return NAN;
  float d = duracao / 58.0;                                  // igual à versão de testes
  return (d > DIST_MINIMA_CM && d < 450.0) ? d : NAN;
}

void pingUltrassom() {
  bufPing[idxPing] = medirDistanciaCm();
  juntarAmostraTara(bufPing[idxPing]);
  idxPing = (idxPing + 1) % N_PINGS;
}

// Mediana das medições válidas: ignora ecos falsos e ondulação da água
float distanciaMediana() {
  float v[N_PINGS];
  int n = 0;
  for (int i = 0; i < N_PINGS; i++) if (!isnan(bufPing[i])) v[n++] = bufPing[i];
  if (n < 3) return NAN;
  for (int i = 1; i < n; i++) {                            // insertion sort
    float x = v[i];
    int j = i - 1;
    while (j >= 0 && v[j] > x) { v[j + 1] = v[j]; j--; }
    v[j + 1] = x;
  }
  return v[n / 2];
}

// ---- DS18B20 com OneWireNg (como na versão de testes) ----
void pedirTemperatura() {
  DSTherm drv(oneWire);
  drv.convertTempAll(0, false);    // 0 = só envia o pedido; a leitura é feita 2 s depois
}

float lerTemperaturaPedida() {
  DSTherm drv(oneWire);
  Placeholder<DSTherm::Scratchpad> scrpd;
  OneWireNg::Id id;
  float t = NAN;
  oneWire->searchReset();
  if (oneWire->search(id) == OneWireNg::EC_MORE &&
      drv.readScratchpad(id, scrpd) == OneWireNg::EC_SUCCESS) {
    long tempRaw = scrpd->getTemp2();                      // em 1/16 ºC
    t = tempRaw / 16.0;
  }
  if (t == 85.0 || t < -55.0 || t > 125.0) t = NAN;        // 85 ºC = valor de arranque do sensor
  if (!isnan(t)) t += TEMP_OFFSET_C;                       // calibração (ver Configuracao.h)
  return t;
}

void iniciarSensores() {
  pinMode(PINO_TRIG, OUTPUT);
  pinMode(PINO_ECHO, INPUT);
  digitalWrite(PINO_TRIG, LOW);
  new (&oneWire) OneWireNg_CurrentPlatform(PINO_DS18B20, false);
  pedirTemperatura();
}

void lerSensores() {
  float d = distanciaMediana();
  if (isnan(d)) {
    falhasNivel++;
  } else {
    falhasNivel = 0;
    atualizarNivel(d);
  }
  if (sensorNivelAvariado()) { distCm = NAN; nivelPct = NAN; calcularDerivados(); }

  temperatura = lerTemperaturaPedida();
  pedirTemperatura();                                      // fica pronta muito antes da próxima leitura
}
#endif

// ===========================================================================
//  4b. TARA DO ULTRASSOM (calibração guardada na memória)
// ===========================================================================
bool calibracaoValida(float vazio, float cheio) {
  return !isnan(vazio) && !isnan(cheio) && cheio > DIST_MINIMA_CM && vazio < 450.0 &&
         vazio - cheio >= ALTURA_MINIMA_CM;
}

void carregarCalibracao() {
  memoria.begin("tai", false);                             // cria o espaço "tai" na 1.ª vez
  float v = memoria.getFloat("vazio", NAN);
  float c = memoria.getFloat("cheio", NAN);
  memoria.end();
  if (calibracaoValida(isnan(v) ? distVazio : v, isnan(c) ? distCheio : c)) {
    if (!isnan(v)) distVazio = v;
    if (!isnan(c)) distCheio = c;
  }
  Serial.printf("[INFO] Calibracao: vazio %.1f cm, cheio %.1f cm (%s)\n", distVazio, distCheio,
                (isnan(v) && isnan(c)) ? "valores do Configuracao.h" : "guardada na memoria");
}

void guardarCalibracao() {
  memoria.begin("tai", false);
  memoria.putFloat("vazio", distVazio);
  memoria.putFloat("cheio", distCheio);
  memoria.end();
}

void avisarTara(const String& txt, bool ok) {
  textoTara = txt;
  taraOk = ok;
  taraFim = millis();
  estadoMudou = true;
  Serial.println("[REPLY] " + txt);
}

// Começa a juntar medições. 'V' = o tanque está vazio agora; 'C' = está cheio.
void iniciarTara(char qual, const char* origem) {
  if (taraPedida) return;                                  // já há uma a decorrer
  taraPedida = qual;
  nTara = 0;
  taraInicio = millis();
  textoTara = String("A medir o ") + (qual == 'V' ? "vazio" : "cheio") + "...";
  taraOk = false;
  estadoMudou = true;
  Serial.printf("[INFO] Tara do %s pedida %s: a juntar %d medicoes\n", qual == 'V' ? "vazio" : "cheio", origem, TARA_AMOSTRAS);
}

void concluirTara() {
  char qual = taraPedida;
  taraPedida = 0;
  if (nTara < TARA_AMOSTRAS / 2) {
    avisarTara("Tara falhou: o sensor não deu leituras suficientes. Verifica o ultrassom.", false);
    return;
  }
  for (int i = 1; i < nTara; i++) {                        // mediana: ignora ecos falsos
    float x = amostrasTara[i];
    int j = i - 1;
    while (j >= 0 && amostrasTara[j] > x) { amostrasTara[j + 1] = amostrasTara[j]; j--; }
    amostrasTara[j + 1] = x;
  }
  float m = amostrasTara[nTara / 2];
  float v = qual == 'V' ? m : distVazio;
  float c = qual == 'C' ? m : distCheio;
  if (!calibracaoValida(v, c)) {
    avisarTara(String("Tara recusada: mediu ") + String(m, 1) + " cm, mas o vazio tem de ficar pelo menos " +
               String(ALTURA_MINIMA_CM, 0) + " cm mais longe do sensor do que o cheio.", false);
    return;
  }
  distVazio = v;
  distCheio = c;
  guardarCalibracao();
  if (!isnan(distCm)) atualizarNivel(distCm);              // o nível muda logo
  avisarTara(String(qual == 'V' ? "Vazio" : "Cheio") + " calibrado: " + String(m, 1) + " cm", true);
}

void juntarAmostraTara(float d) {
  if (!taraPedida || isnan(d)) return;
  amostrasTara[nTara++] = d;
  if (nTara >= TARA_AMOSTRAS) concluirTara();
}

void reporCalibracao() {
  taraPedida = 0;
  distVazio = DIST_TANQUE_VAZIO_CM;
  distCheio = DIST_TANQUE_CHEIO_CM;
  memoria.begin("tai", false);
  memoria.clear();
  memoria.end();
  if (!isnan(distCm)) atualizarNivel(distCm);
  avisarTara("Calibração reposta: valores do Configuracao.h", true);
}

void comandoTara(const String& msg, const char* origem) {
  if (msg == "VAZIO")      iniciarTara('V', origem);
  else if (msg == "CHEIO") iniciarTara('C', origem);
  else if (msg == "REPOR") reporCalibracao();
}

// Chamada no loop: fim por tempo e botão BOOT (3 s = tara do vazio)
void vigiarTara() {
  if (taraPedida && millis() - taraInicio >= TARA_TEMPO_MAX_MS) concluirTara();
  if (!USAR_BOTAO_TARA) return;
  if (digitalRead(PINO_BOTAO_TARA) == LOW) {
    if (botaoDesde == 0) botaoDesde = millis();
    if (!botaoUsado && millis() - botaoDesde >= TARA_BOTAO_MS) {
      botaoUsado = true;                                   // só uma tara por cada vez que se carrega
      iniciarTara('V', "no botao BOOT");
    }
  } else {
    botaoDesde = 0;
    botaoUsado = false;
  }
}

// ===========================================================================
//  5. LCD 16x2
// ===========================================================================
void lcdLinha(int linha, const char* texto) {
  char b[17];
  snprintf(b, sizeof(b), "%-16s", texto);                  // preenche com espaços (apaga restos)
  lcd.setCursor(0, linha);
  lcd.print(b);
}

//  Linha 0: " 55% 10.5L 21.3C"   (nível, litros, temperatura)
//  Linha 1: "Bomba ON  AUTO *"   (* = MQTT ligado, w = só Wi-Fi, x = sem Wi-Fi)
//           Modos: AUTO, MAN, FAIX, ALVO. Com alarme, alterna com "!Sensor nivel", ...
void atualizarLCD() {
  static bool alterna = false;
  alterna = !alterna;
  char l0[24], l1[24], niv[12], vol[12], tmp[12];

  if (isnan(nivelPct)) { snprintf(niv, sizeof(niv), " --%%"); snprintf(vol, sizeof(vol), "--.-L"); }
  else                 { snprintf(niv, sizeof(niv), "%3.0f%%", nivelPct); snprintf(vol, sizeof(vol), "%4.1fL", litros); }
  if (isnan(temperatura)) snprintf(tmp, sizeof(tmp), "--.-C");
  else                    snprintf(tmp, sizeof(tmp), "%4.1fC", temperatura);
  snprintf(l0, sizeof(l0), "%s %s %s", niv, vol, tmp);

  char rede = mqtt.connected() ? '*' : (WiFi.status() == WL_CONNECTED ? 'w' : 'x');
  if (taraPedida) snprintf(l1, sizeof(l1), "Tara %s...", taraPedida == 'V' ? "vazio" : "cheio");
  else if (taraFim && millis() - taraFim < 4000) snprintf(l1, sizeof(l1), "%s", taraOk ? "Tara guardada" : "Tara falhou");
  else if (alarme != SEM_ALARME && alterna) snprintf(l1, sizeof(l1), "%s", ALARME_LCD[alarme]);
  else snprintf(l1, sizeof(l1), "Bomba %-3s %-4s %c", bombaLigada ? "ON" : "OFF", MODO_LCD_TXT[modo], rede);

  lcdLinha(0, l0);
  lcdLinha(1, l1);
}

// ===========================================================================
//  6. MQTT
// ===========================================================================
String numJSON(float v, int casas) {
  return isnan(v) ? String("null") : String(v, casas);
}

void publicarEstado() {
  String json = String("{\"bomba\":") + (bombaLigada ? "true" : "false") +
                ",\"modo\":\"" + MODO_TXT[modo] + "\"" +
                ",\"motivo\":\"" + motivoBomba + "\"" +
                ",\"aviso\":\"" + avisoConfig + "\"" +
                ",\"ligar\":" + String(limLigar, 0) +
                ",\"desligar\":" + String(limDesligar, 0) +
                ",\"alvo\":" + (modo == MODO_ALVO ? String(alvoNivel, 0) : String("null")) +
                ",\"minimo\":" + String(NIVEL_MINIMO, 0) +
                ",\"alerta\":" + String(NIVEL_ALERTA_MAX, 0) +
                ",\"tempoMaxMin\":" + String(BOMBA_TEMPO_MAX_MS / 60000UL) +
                ",\"volTotal\":" + String(VOLUME_TOTAL_L, 2) +
                ",\"altTotal\":" + String(alturaUtil(), 1) +
                ",\"distVazio\":" + String(distVazio, 1) +
                ",\"distCheio\":" + String(distCheio, 1) +
                ",\"tara\":\"" + textoTara + "\"" +
                ",\"aMedir\":" + (taraPedida ? "true" : "false") + "}";
  mqtt.publish(T_ESTADO.c_str(), json.c_str(), true);    // retido: o dashboard recebe-o logo ao ligar
}

// Tempo estimado até a bomba atingir o nível de desligar (s); null se não souber
String etaJSON() {
  if (!bombaLigada || isnan(nivelPct) || isnan(taxaPctMin) || taxaPctMin <= 0.05) return "null";
  float falta = nivelPct - limDesligar;
  if (falta <= 0) return "0";
  return String((long)lround(falta / taxaPctMin * 60.0));
}

void publicarTelemetria() {
  String json = String("{\"nivel\":") + numJSON(nivelPct, 1) +
                ",\"dist\":" + numJSON(distCm, 1) +
                ",\"altura\":" + numJSON(alturaCm, 1) +
                ",\"litros\":" + numJSON(litros, 2) +
                ",\"temp\":" + numJSON(temperatura, 1) +
                ",\"bomba\":" + (bombaLigada ? "true" : "false") +
                ",\"modo\":\"" + MODO_TXT[modo] + "\"" +
                ",\"taxa\":" + numJSON(taxaPctMin, 1) +
                ",\"eta\":" + etaJSON() +
                ",\"alarme\":\"" + ALARME_TXT[alarme] + "\"" +
                ",\"rssi\":" + String(WiFi.RSSI()) +
                ",\"uptime\":" + String(millis() / 1000UL) + "}";
  mqtt.publish(T_TELEMETRIA.c_str(), json.c_str());
}

// Chamada automaticamente quando chega um comando do dashboard
void aoReceberMensagem(char* topico, byte* payload, unsigned int tamanho) {
  String msg;
  for (unsigned int i = 0; i < tamanho; i++) msg += (char)payload[i];
  msg.trim();
  msg.toUpperCase();
  Serial.printf("[INFO] MQTT %s <- %s\n", topico, msg.c_str());

  if (T_BOMBA_CMD == topico) {
    if (msg == "ON")  comandoBomba(true, "no dashboard");
    if (msg == "OFF") comandoBomba(false, "no dashboard");
  } else if (T_MODO_CMD == topico) {
    comandoModoTexto(msg);
  } else if (T_CALIB_CMD == topico) {
    comandoTara(msg, "no dashboard");
  }
}

void ligarMQTT() {
  String clienteId = String("esp32c6-") + PREFIXO + "-" + String((uint32_t)ESP.getEfuseMac(), HEX);
  const char* user = strlen(MQTT_USER) ? MQTT_USER : nullptr;
  const char* pass = strlen(MQTT_PASS) ? MQTT_PASS : nullptr;

  Serial.printf("[INFO] MQTT a ligar a %s:%u ... ", MQTT_HOST, MQTT_PORT);
  // Last Will: se o ESP32 desaparecer, o broker publica "offline" por ele
  if (mqtt.connect(clienteId.c_str(), user, pass, T_STATUS.c_str(), 1, true, "offline")) {
    Serial.println("ligado!");
    mqtt.publish(T_STATUS.c_str(), "online", true);
    mqtt.subscribe(T_BOMBA_CMD.c_str(), 1);
    mqtt.subscribe(T_MODO_CMD.c_str(), 1);
    mqtt.subscribe(T_CALIB_CMD.c_str(), 1);
    estadoMudou = true;
  } else {
    Serial.printf("falhou (rc=%d). Nova tentativa em %lu s\n", mqtt.state(), INTERVALO_MQTT_RETRY / 1000UL);
  }
}

// ===========================================================================
//  7. COMANDOS PELO SERIAL (compatíveis com a versão de testes)
// ===========================================================================
void alternarLED() {
  static bool ledLigado = true;
  if (ledLigado) rgbLed.setPixelColor(0, rgbLed.Color(0, 0, 255));
  else           rgbLed.setPixelColor(0, rgbLed.Color(0, 0, 0));
  rgbLed.show();
  Serial.println(String("[REPLY] Builtin LED state: ") + (ledLigado ? "ON" : "OFF"));
  ledLigado = !ledLigado;
}

void imprimirStatus() {
  Serial.printf("[REPLY] nivel=%s%% (%s cm, %s L) dist=%s cm temp=%s C bomba=%s modo=%s liga>=%.0f%% desliga<=%.0f%% wifi=%s mqtt=%s alarme=%s\n",
                numJSON(nivelPct, 1).c_str(), numJSON(alturaCm, 1).c_str(), numJSON(litros, 2).c_str(),
                numJSON(distCm, 1).c_str(), numJSON(temperatura, 1).c_str(),
                bombaLigada ? "ON" : "OFF", MODO_TXT[modo], limLigar, limDesligar,
                WiFi.status() == WL_CONNECTED ? "OK" : "NAO", mqtt.connected() ? "OK" : "NAO",
                alarme ? ALARME_LCD[alarme] + 1 : "nenhum");
  Serial.printf("[REPLY] calibracao: vazio=%.1f cm cheio=%.1f cm altura util=%.1f cm\n", distVazio, distCheio, alturaUtil());
}

void processarPedido(String req) {
  req.trim();
  if (req.length() == 0) return;
  Serial.println("[REQUEST] " + req);

  if (req == "TOGGLE_BUILTIN_LED") {
    alternarLED();
  } else if (req == "STREAMING") {
    stream = true;
  } else if (req == "STOP") {
    stream = false;
    Serial.println("[REPLY] STREAM STOPPED");
  } else if (req == "PUMP_ON") {
    comandoBomba(true, "pelo Serial");
    if (bombaLigada) Serial.println("[REPLY] Bomba LIGADA");
    else             Serial.println("[REPLY] Bomba NAO ligou: " + motivoBomba);
  } else if (req == "PUMP_OFF") {
    comandoBomba(false, "pelo Serial");
    Serial.println("[REPLY] Bomba DESLIGADA");
  } else if (req == "MODE_AUTO") {
    comandoModo(MODO_AUTO);
    Serial.println("[REPLY] Modo AUTO");
  } else if (req == "MODE_MANUAL") {
    comandoModo(MODO_MANUAL);
    Serial.println("[REPLY] Modo MANUAL");
  } else if (req.startsWith("FAIXA") || req.startsWith("ALVO")) {
    String r = req; r.toUpperCase();
    comandoModoTexto(r);                                   // ex.: "FAIXA 90 20" ou "ALVO 50"
    Serial.println(avisoConfig.length() ? "[REPLY] " + avisoConfig : "[REPLY] Modo " + String(MODO_TXT[modo]));
  } else if (req == "TARA_VAZIO" || req == "TARA") {
    iniciarTara('V', "pelo Serial");
  } else if (req == "TARA_CHEIO") {
    iniciarTara('C', "pelo Serial");
  } else if (req == "TARA_REPOR") {
    reporCalibracao();
  } else if (req == "STATUS") {
    imprimirStatus();
  } else {
    Serial.println("[REPLY] Unknown request: " + req + ".");
  }
}

// Lê o Serial sem bloquear. Aceita pedidos com Enter ou sem Enter
// (como o Serial.readString() com timeout de 100 ms da versão de testes).
void lerSerial() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      processarPedido(bufSerial);
      bufSerial = "";
    } else if (bufSerial.length() < 64) {
      bufSerial += c;
      ultimoCharSerial = millis();
    }
  }
  if (bufSerial.length() > 0 && millis() - ultimoCharSerial >= 100) {
    processarPedido(bufSerial);
    bufSerial = "";
  }
}

// STREAMING: mesmo formato da versão de testes
void enviarStream() {
  if (!isnan(distCm)) Serial.println("[REPLY] " + String((long)lround(distCm)));
  if (!isnan(temperatura)) Serial.println("[REPLY] temp = " + String(temperatura, 2));
  else Serial.println("[REPLY] temp = ERRO (aguardar leitura ou verificar resistor 4.7k)");
}

// ===========================================================================
//  8. SETUP E LOOP
// ===========================================================================
void setup() {
  Serial.begin(9600);                                      // ativar "USB CDC On Boot" no menu Tools
  pinMode(PINO_RELE, OUTPUT);
  escreverRele(false);                                     // bomba desligada no arranque

  rgbLed.begin();
  rgbLed.clear();
  rgbLed.show();

  Wire.begin(PINO_SDA, PINO_SCL);
  lcd.init();
  lcd.backlight();
  lcdLinha(0, "TAI - Sistema");
  lcdLinha(1, "A ligar Wi-Fi...");

  if (USAR_BOTAO_TARA) pinMode(PINO_BOTAO_TARA, INPUT_PULLUP);
  carregarCalibracao();
  iniciarSensores();
#if SIMULAR_SENSORES
  Serial.println("[INFO] Modo SIMULACAO (SIMULAR_SENSORES = 1)");
#endif

  String p = PREFIXO;
  T_TELEMETRIA = p + "/telemetria";
  T_ESTADO     = p + "/estado";
  T_STATUS     = p + "/status";
  T_BOMBA_CMD  = p + "/bomba/cmd";
  T_MODO_CMD   = p + "/modo/cmd";
  T_CALIB_CMD  = p + "/calib/cmd";

  // Wi-Fi: espera no máximo 10 s; se falhar, o loop continua a tentar
  // e a bomba continua protegida localmente.
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.printf("[INFO] Wi-Fi a ligar a \"%s\"", WIFI_SSID);
  unsigned long inicio = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - inicio < 10000) {
    delay(500);
    Serial.print(".");
  }
  if (WiFi.status() == WL_CONNECTED) Serial.printf("\n[INFO] Wi-Fi ligado! IP: %s\n", WiFi.localIP().toString().c_str());
  else                               Serial.println("\n[INFO] Wi-Fi ainda sem ligacao, continuo a tentar em segundo plano");
  ultimaTentativaWiFi = millis();

#if MQTT_USAR_TLS
  redeTCP.setInsecure();   // encripta sem verificar o certificado (suficiente para o projeto)
#endif
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(aoReceberMensagem);
  mqtt.setBufferSize(1024);
  mqtt.setKeepAlive(15);

  lcdLinha(0, "Sistema Pronto");
}

void loop() {
  unsigned long agora = millis();

  // --- Comandos pelo Serial ---
  lerSerial();

  // --- Rede (nunca bloqueia as proteções da bomba durante muito tempo) ---
  if (WiFi.status() == WL_CONNECTED) {
    if (!mqtt.connected() && (ultimaTentativaMQTT == 0 || agora - ultimaTentativaMQTT >= INTERVALO_MQTT_RETRY)) {
      ultimaTentativaMQTT = agora;
      ligarMQTT();
    }
    mqtt.loop();
  } else if (agora - ultimaTentativaWiFi >= INTERVALO_WIFI_RETRY) {
    ultimaTentativaWiFi = agora;
    Serial.println("[INFO] Wi-Fi sem ligacao, a tentar de novo...");
    WiFi.disconnect();                                     // cancela a tentativa anterior (evita "sta is connecting")
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  }

  // --- Ultrassom: uma medição a cada 100 ms ---
  if (agora - ultimoPing >= INTERVALO_PING_MS) {
    ultimoPing = agora;
    pingUltrassom();
  }

  // --- Tara (fim por tempo e botão BOOT) ---
  vigiarTara();

  // --- Leituras, controlo, LCD e telemetria a cada 2 s ---
  if (agora - ultimaLeitura >= INTERVALO_LEITURA_MS) {
    ultimaLeitura = agora;
    lerSensores();
    controlarBomba();
    alarme = calcularAlarme();
    atualizarLCD();
    if (!stream) {
      Serial.printf("[INFO] Nivel %s%% (%s L) (dist %s cm) | Temp %s C | Bomba %s [%s]%s%s\n",
                    numJSON(nivelPct, 1).c_str(), numJSON(litros, 2).c_str(), numJSON(distCm, 1).c_str(),
                    numJSON(temperatura, 1).c_str(), bombaLigada ? "ON" : "OFF", MODO_TXT[modo],
                    alarme ? " | ALARME: " : "", ALARME_LCD[alarme]);
    }
    if (mqtt.connected()) publicarTelemetria();
  }

  // --- STREAMING pedido pelo Serial ---
  if (stream && agora - ultimoStream >= INTERVALO_STREAM_MS) {
    ultimoStream = agora;
    enviarStream();
  }

  // --- Publica o estado da bomba sempre que muda (ou quando volta a ligação) ---
  if (estadoMudou && mqtt.connected()) {
    publicarEstado();
    estadoMudou = false;
  }
}
