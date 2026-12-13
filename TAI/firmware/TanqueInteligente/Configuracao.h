// ===========================================================================
//  Configuracao.h — AS TUAS DEFINIÇÕES (Wi-Fi, prefixo, tanque, calibração)
// ===========================================================================
//  Este ficheiro fica na mesma pasta do TanqueInteligente.ino e aparece como
//  um separador no Arduino IDE. Quando houver uma versão nova do .ino, basta
//  substituir o .ino: as tuas definições ficam aqui e não se perdem.
//
//  NÃO ponham a password real do Wi-Fi/broker num repositório público.
// ===========================================================================
#pragma once

// 0 = sensores reais (montagem final)
// 1 = valores simulados (testar o dashboard só com a placa)
#define SIMULAR_SENSORES 0

// --- Wi-Fi (só redes de 2,4 GHz) ---
const char* WIFI_SSID = "TAI";
const char* WIFI_PASS = "projetoTAI";

// --- MQTT ---
// Testes: broker público da HiveMQ (sem conta, porta 1883, MQTT_USAR_TLS 0).
// Versão final: HiveMQ Cloud grátis (utilizador/password, porta 8883, MQTT_USAR_TLS 1).
#define MQTT_USAR_TLS 0
const char*    MQTT_HOST = "broker.hivemq.com";
const uint16_t MQTT_PORT = 1883;
const char*    MQTT_USER = "";   // vazio no broker público
const char*    MQTT_PASS = "";

// Prefixo dos tópicos. No broker público QUALQUER pessoa pode publicar nos
// vossos tópicos, por isso usem um nome só vosso e difícil de adivinhar.
// TEM de ser igual ao que está nas definições do dashboard (⚙ Definições).
const char* PREFIXO = "tai-fctuc-4821";

// --- Tanque: caixa Leroy Merlin 14 L (38 x 26,5 x 19 cm EXTERIORES) ---
// Os 38 x 26,5 x 19 cm são medidas exteriores; por dentro a caixa é mais pequena e
// afunila para baixo. Por isso usamos a capacidade real (14 L) e a altura ÚTIL.
// ALTURA ÚTIL = altura interior, do fundo até ao nível de água que corresponde a 14 L
// (MEDIR com régua dentro da caixa; 18 cm é um valor provisório).
const float TANQUE_VOLUME_L  = 9.6;    // água no nível máximo (100 %), medida por vocês; a caixa diz 14 L até ao rebordo
// Calibrado com o sensor (13/12): vazio -> dist = 16,6 cm; cheio -> dist = 2,1 cm.
// ALTURA = 16,6 - 2,1 = 14,5 cm. Se subirem o sensor X cm, somem X à FOLGA (a altura fica igual).
const float TANQUE_ALTURA_CM = 14.5;

// Distância entre o ultrassom e a água quando o tanque está CHEIO (100%), em cm.
// Se o sensor está a 5 cm acima do rebordo, ponham 5. (MEDIR! Valor provisório.)
// O sensor não mede abaixo da sua zona morta: HC-SR04 ≈ 2-3 cm; JSN-SR04T ≈ 20 cm
// (este último NÃO serve para um tanque de 19 cm de altura).
const float FOLGA_SENSOR_CM = 2.1;    // medido com o tanque cheio (atenção: quase na zona morta)

// --- Calibração da temperatura ---
// Valor SOMADO à leitura do DS18B20. Se o sensor lê 2 °C a mais que um termómetro
// de referência, ponham -2.0.
const float TEMP_OFFSET_C = 0.0;

// --- Relé ---
// A montagem atual liga a bomba com HIGH. Se funcionar ao contrário, ponham true.
const bool RELE_ATIVO_EM_LOW = false;
