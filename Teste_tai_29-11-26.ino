#include <Adafruit_NeoPixel.h> // Control the RGB LED on the ESP32-C6-DevKit

#define LED_PIN 8 // GPIO Pin 8
#define NUM_LEDS 1
#define trigpin 4
#define echopin 5
#define warmpin 6

Adafruit_NeoPixel rgbLed(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);

// ******* Your Utility functions (Add as needed) *******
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

  // Send pulse
  digitalWrite(trigpin, LOW);
  delayMicroseconds(2);
  digitalWrite(trigpin, HIGH);
  delayMicroseconds(10);
  digitalWrite(trigpin, LOW);

  // Wait for echo with a 30ms timeout (~5 meters max) to avoid blocking and 0 errors
  duration = pulseIn(echopin, HIGH, 30000);

  // If timeout occurred (duration == 0), return -1 or ignore
  if (duration == 0) {
    return -1; 
  }

  // Compute distance in cm
  distance = duration / 58;
  return distance;
}

void StreamData() {
  long dist = measureDistance();
  // Só envia se a leitura for válida (diferente de -1)
  if (dist != -1) {
    Serial.println("[REPLY] " + String(dist));
  }
  Serial.println("[REPLY] temp = " + warmpin);
}

void StopStream() {
  Serial.println("[REPLY] STREAM STOPPED");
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
  pinMode(warmpin,INPUT);
}

void loop() {
  static boolean stream = false;
  boolean unknown_req = true;
  String request = Serial.readString();

  if (request.length() > 0) {
    // Remove '\r' e '\n' caso o Monitor Série envie ambos
    request.trim(); 
    Serial.println("[REQUEST] " + request);
  } else {
    if (stream) {
      request = "STREAMING"; // streaming data at Serial "Timeout" speed (100ms)
    }
  }

  // Translate String Requests into Actions:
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

  // Unknown Request:
  if (unknown_req && request.length() > 0) {
    UnknownReply(request);
  }
}

