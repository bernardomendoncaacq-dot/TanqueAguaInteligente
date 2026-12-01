#include <Adafruit_NeoPixel.h> // Control the RGB LED on the ESP32-C6-DevKit
#include <OneWireNg_CurrentPlatform.h>
#include <drivers/DSTherm.h>
#include <utils/Placeholder.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>

#define LED_PIN 8 // GPIO Pin 8
#define NUM_LEDS 1
#define trigpin 4
#define echopin 5
#define warmpin 6
#define RELAY_PIN 7

#define I2C_SDA 23 // SDA no pino 23
#define I2C_SCL 22 // SCL no pino 22

Adafruit_NeoPixel rgbLed(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);
Placeholder<OneWireNg_CurrentPlatform> oneWire;
LiquidCrystal_I2C lcd(0x27, 16, 2); // Endereço 0x27, 16 colunas, 2 linhas

// ******* Utility functions *******
void SetBuiltinLed() {
  static boolean led_state = true;
  if (led_state) rgbLed.setPixelColor(0, rgbLed.Color(0, 0, 255)); // blue LED on
  else rgbLed.setPixelColor(0, rgbLed.Color(0, 0, 0)); // turn off LED
  Serial.println(String("[REPLY] Builtin LED state: ") + (led_state ? "ON" : "OFF"));
  rgbLed.show();
  led_state = !led_state;
}

long measureDistance() {
  long duration, distance;

  digitalWrite(trigpin, LOW);
  delayMicroseconds(2);
  digitalWrite(trigpin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigpin, LOW);

  duration = pulseIn(echopin, HIGH, 30000);
  if (duration == 0) {
    return -1; 
  }

  distance = duration / 58;
  return distance;
}

float measureTemperature() {
  static unsigned long lastRequest = 0;
  static float lastTemp = -127.0;
  DSTherm drv(oneWire);

  // Inicia o primeiro pedido de medição
  if (lastRequest == 0) {
    drv.convertTempAll(DSTherm::MAX_CONV_TIME, false);
    lastRequest = millis();
    return lastTemp;
  }

  // Aguarda 750ms pela conversão sem bloquear o ESP32
  if (millis() - lastRequest >= 750) {
    Placeholder<DSTherm::Scratchpad> scrpd;
    OneWireNg::Id id;
    oneWire->searchReset();

    if (oneWire->search(id) == OneWireNg::EC_MORE) {
      if (drv.readScratchpad(id, scrpd) == OneWireNg::EC_SUCCESS) {
        long tempRaw = scrpd->getTemp2(); // Devolve temperatura em 1/16 ºC
        lastTemp = (float)tempRaw / 16.0;
      } else {
        lastTemp = -127.0;
      }
    } else {
      lastTemp = -127.0;
    }

    // Pede a próxima leitura
    drv.convertTempAll(DSTherm::MAX_CONV_TIME, false);
    lastRequest = millis();
  }

  return lastTemp;
}

void StreamData() {
  long dist = measureDistance();
  
  // Linha 0 do LCD: Distância
  lcd.setCursor(0, 0);
  if (dist != -1) {
    Serial.println("[REPLY] " + String(dist));
    lcd.print("Dist: " + String(dist) + " cm     "); // Espaços extras limpam dígitos antigos
  } else {
    lcd.print("Dist: Fora alc. ");
  }

  // Linha 1 do LCD: Temperatura
  float temp = measureTemperature();
  lcd.setCursor(0, 1);
  if (temp > -100.0) {
    Serial.println("[REPLY] temp = " + String(temp, 2));
    lcd.print("Temp: " + String(temp, 1) + " C     ");
  } else {
    Serial.println("[REPLY] temp = ERRO (aguardar leitura ou verificar resistor 4.7k)");
    lcd.print("Temp: A ler...  ");
  }
}

void StopStream() {
  Serial.println("[REPLY] STREAM STOPPED");
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Stream Parado");
}

void UnknownReply(String req) {
  Serial.println("[REPLY] Unknown request: " + req + ".");
}

void setup() {
  Serial.begin(9600); // Enable "USB CDC on Boot" in Tools Menu
  Serial.setTimeout(100); // Controls the streaming interval (100ms)
  rgbLed.begin();
  pinMode(echopin, INPUT);
  pinMode(trigpin, OUTPUT);
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, HIGH);

  // Inicializa o barramento 1-Wire no pino 6
  new (&oneWire) OneWireNg_CurrentPlatform(warmpin, false);

  // Inicializa o I2C nos pinos 23 (SDA) e 22 (SCL) e arranca o LCD
  Wire.begin(I2C_SDA, I2C_SCL);
  lcd.init();
  lcd.backlight();
  lcd.setCursor(0, 0);
  lcd.print("Sistema Pronto");
}

void loop() {
  static boolean stream = false;
  boolean unknown_req = true;
  String request = Serial.readString();

  if (request.length() > 0) {
    request.trim(); 
    Serial.println("[REQUEST] " + request);
  } else {
    if (stream) {
      request = "STREAMING";
    }
  }

  if (request.equals("TOGGLE_BUILTIN_LED")) {
    SetBuiltinLed();
    unknown_req = false;
  }
  if (request.equals("STREAMING")) {
    stream = true;
    StreamData();
    unknown_req = false;
  }
  if (request.equals("STOP")) {
    stream = false;
    StopStream();
    unknown_req = false;
  }
  if (request.equals("PUMP_ON")) {
  digitalWrite(RELAY_PIN, LOW); // Liga o relé
  Serial.println("[REPLY] Bomba LIGADA");
  unknown_req = false;
}
  if (request.equals("PUMP_OFF")) {
    digitalWrite(RELAY_PIN, HIGH); // Desliga o relé
    Serial.println("[REPLY] Bomba DESLIGADA");
    unknown_req = false;
  }

  if (unknown_req && request.length() > 0) {
    UnknownReply(request);
  }
}