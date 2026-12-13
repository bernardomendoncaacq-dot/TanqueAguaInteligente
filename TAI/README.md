# TAI — Tanque de Água Inteligente (ESP32-C6 + MQTT + Dashboard web)

Projeto I · LEEC/FCTUC · Bernardo Mendonça e Gonçalo Costa

Monitorização em tempo real do nível (%, litros e cm) e da temperatura da água, e controlo remoto da bomba. A bomba está **dentro do tanque e só esvazia** (não enche) a partir de qualquer browser (PC ou telemóvel). O firmware junta a parte física da versão `Teste_tai_04-12-26.ino` (sensores, relé, LCD, comandos pelo Serial) com a ligação Wi-Fi/MQTT ao dashboard.

```
TAI/
├── firmware/TanqueInteligente/TanqueInteligente.ino   ← código do ESP32-C6 (Arduino IDE)
├── firmware/TanqueInteligente/Configuracao.h          ← Wi-Fi, prefixo, medidas do tanque, offset da temperatura
├── dashboard/index.html                               ← site com gráficos e controlo
└── README.md                                          ← este guia
```

## Como funciona

```
 ┌────────────┐   MQTT (TCP 1883 / TLS 8883)   ┌──────────────┐   MQTT sobre WebSocket (wss 8884)   ┌─────────────┐
 │  ESP32-C6  │ ─────────────────────────────▶ │    Broker    │ ──────────────────────────────────▶ │  Dashboard  │
 │ sensores   │ ◀───────────────────────────── │   (HiveMQ)   │ ◀────────────────────────────────── │  (browser)  │
 │ relé · LCD │        comandos da bomba       └──────────────┘          comandos da bomba          └─────────────┘
 └────────────┘
```

O ESP32 publica as leituras a cada 2 s e fica à escuta de comandos. O dashboard liga-se ao mesmo broker diretamente pelo browser, por isso **não é preciso programar nenhum servidor**.

| Tópico (`PREFIXO/...`) | Sentido | Conteúdo |
|---|---|---|
| `telemetria` | ESP32 → web | JSON: `nivel`, `dist`, `altura`, `litros`, `temp`, `bomba`, `modo`, `taxa`, `eta`, `alarme`, `rssi`, `uptime` |
| `estado` | ESP32 → web | JSON retido: `bomba`, `modo`, `motivo`, `aviso`, níveis de ligar/desligar ativos, `alvo` |
| `status` | ESP32 → web | `online` / `offline` (retido; o `offline` é enviado pelo broker via *Last Will* se o ESP32 cair) |
| `bomba/cmd` | web → ESP32 | `ON` / `OFF` |
| `modo/cmd` | web → ESP32 | `AUTO`, `MANUAL`, `FAIXA:90:20` (liga:desliga em %) ou `ALVO:50` (nível em %) |

---

## 1. Montagem (igual à versão de testes)

| Componente | ESP32-C6 | Notas |
|---|---|---|
| Ultrassom TRIG | GPIO 4 | |
| Ultrassom ECHO | GPIO 5 | Os pinos do C6 só aguentam 3,3 V. Se o sensor for alimentado a 5 V, o ECHO precisa de divisor (1 kΩ em série, 2 kΩ para GND). |
| DS18B20 DATA | GPIO 6 | Resistência de 4,7 kΩ entre DATA e 3V3 |
| Relé da bomba (IN) | GPIO 7 | Liga com **HIGH** (`RELE_ATIVO_EM_LOW = false`) |
| LED RGB da placa | GPIO 8 | Comando `TOGGLE_BUILTIN_LED` |
| LCD 16x2 I2C (0x27) | SDA GPIO 23 · SCL GPIO 22 | |
| Bomba | contactos COM/NO do relé | Com **fonte própria**. Nunca a alimentem pelo ESP32. |

## 2. Preparar o Arduino IDE

1. *Boards Manager* → **esp32 by Espressif Systems** → placa **ESP32C6 Dev Module**.
2. *Tools* → **USB CDC On Boot: Enabled** (como na versão de testes).
3. *Library Manager* → instalar:
   - **PubSubClient** (Nick O'Leary)
   - **OneWireNg** (Piotr Stolarz)
   - **LiquidCrystal I2C** (Frank de Brabander)
   - **Adafruit NeoPixel**

## 3. Configurar e carregar

As definições pessoais estão no separador **`Configuracao.h`** (abre ao lado do `.ino` no Arduino IDE):

- `WIFI_SSID` e `WIFI_PASS`. O ESP32-C6 só liga a redes de **2,4 GHz**.
- `PREFIXO`: um nome só vosso, por exemplo `tai-fctuc-7319`. Tem de ser igual no dashboard (maiúsculas e minúsculas contam).
- `TANQUE_VOLUME_L` (14 L, capacidade da caixa Leroy Merlin) e `TANQUE_ALTURA_CM`: os 38 × 26,5 × 19 cm da caixa são medidas **exteriores** e a caixa afunila, por isso usamos a capacidade real e a **altura útil** (fundo interior até ao nível dos 14 L). **Medam-na** com uma régua; 18 cm é provisório. Como a caixa não é um paralelepípedo perfeito, os litros são uma aproximação (a percentagem segue a altura).
- `FOLGA_SENSOR_CM`: distância do ultrassom à água com o tanque **cheio**. **Medam-na** (régua do sensor até ao nível de 100 %); o valor provisório é 5 cm. Um erro aqui desloca todas as percentagens.
- `TEMP_OFFSET_C`: correção da temperatura. Comparem o DS18B20 com um termómetro de referência (ambos na mesma água, parados 2-3 min). Se o sensor lê 2 °C a mais, ponham `-2.0`.
- `SIMULAR_SENSORES 1` serve para testar o dashboard só com a placa, sem sensores. Na montagem final fica `0`.

> **Sensor de ultrassom:** o HC-SR04 mede a partir de ~2-3 cm e serve. Os modelos à prova de água tipo JSN-SR04T têm zona morta de ~20 cm e **não servem** num tanque de 19 cm de altura.

Carreguem o código e abram o *Serial Monitor* (9600). Devem ver `[INFO] MQTT ... ligado!` e uma linha `[INFO]` a cada 2 s.

## 4. Abrir o dashboard

1. Abram `dashboard/index.html` (duplo clique).
2. Em **⚙ Definições**, ponham o **mesmo prefixo** e carreguem em **Guardar e ligar**.
3. Ficam verdes *Broker: ligado* e *ESP32: online*, e os gráficos começam a mexer.

Sem placa à mão, em ⚙ Definições carreguem em **Experimentar modo demo** (ou abram `index.html#demo`): o dashboard simula o ESP32 no próprio browser.

O botão **Exportar leituras (CSV)** descarrega as leituras da sessão num ficheiro que abre diretamente no Excel em português. Dá jeito para os gráficos do relatório.

---

## LCD

```
 55% 10.5L 21.3C     ← nível, litros e temperatura
Bomba ON  AUTO *      ← bomba, modo (AUTO/MAN/FAIX/ALVO) e rede
```

O último carácter da linha de baixo indica a rede: `*` = ligado ao broker, `w` = só Wi-Fi, `x` = sem Wi-Fi. Quando há um alarme, essa linha alterna com o aviso (`!Sensor nivel`, `!Transborda`, `!Nivel baixo`, `!Sensor temp`, `!Bomba s/ efeito`, `!Bomba tempo`).

## Comandos pelo Serial Monitor

Os comandos da versão de testes continuam a funcionar, com ou sem Enter:

| Comando | Resposta |
|---|---|
| `TOGGLE_BUILTIN_LED` | Liga/desliga o LED RGB (azul) |
| `STREAMING` / `STOP` | Envia `[REPLY] <distância>` e `[REPLY] temp = <ºC>` a cada 100 ms, no mesmo formato da versão de testes / para |
| `PUMP_ON` / `PUMP_OFF` | Liga/desliga a bomba (passa para MANUAL; as proteções continuam ativas) |
| `MODE_AUTO` / `MODE_MANUAL` | Muda o modo *(novo)* |
| `FAIXA 90 20` / `ALVO 50` | Modo faixa (liga a 90 %, desliga a 20 %) / modo nível alvo (50 %) *(novo)* |
| `STATUS` | Uma linha com todas as leituras, a bomba, o modo, a rede e o alarme *(novo)* |

---

## Calibrar o sensor de nível (tara)

Não é preciso mexer no código para calibrar o ultrassom. Com o tanque **vazio**, e depois com ele **cheio**, façam a tara de uma destas formas:

- **No site:** botão **Calibrar sensor** no painel do nível → *Isto é o vazio* / *Isto é o cheio*.
- **Na placa:** manter o botão **BOOT** carregado 3 s faz a tara do vazio (o LCD mostra "Tara vazio..." e depois "Tara guardada").
- **No Serial:** `TARA_VAZIO`, `TARA_CHEIO` e `TARA_REPOR` (volta aos valores do `Configuracao.h`).

O ESP32 junta 20 medições (~2 s), usa a mediana e guarda o valor na memória: continua guardado depois de desligar a placa. A tara é recusada se o cheio ficar a menos de 3 cm do vazio. O tópico MQTT é `PREFIXO/calib/cmd` (`VAZIO`, `CHEIO` ou `REPOR`).

Não carreguem no BOOT ao ligar ou reiniciar a placa: assim ela entra em modo de programação.

## Modos e proteções

| | O que faz |
|---|---|
| **AUTO** | A bomba **esvazia**: liga a ≥ 90 % e desliga a ≤ 20 %. A diferença (histerese) evita ligar/desligar sem parar. |
| **MANUAL → Direto** | Ligam e desligam a bomba à mão (dashboard ou Serial). Só as proteções a podem cortar. Um comando à bomba em qualquer modo passa a Direto. |
| **MANUAL → Faixa** | Escolhem o nível em que **liga** e o nível em que **desliga** (ex.: 70 % e 30 %). Mínimo: desligar ≥ 5 % e ligar pelo menos 5 % acima. |
| **MANUAL → Nível alvo** | Escolhem **um** nível (em %, litros ou cm). A bomba esvazia sozinha até lá e **mantém** o nível: volta a ligar se a água subir 3 % acima do alvo. Se o nível já estiver abaixo do alvo não faz nada, porque a bomba não enche. O dashboard mostra quantos litros vai tirar e o tempo estimado. |
| **Nível mínimo (5 %)** | Corta a bomba e recusa ligá-la, em todos os modos. Evita trabalhar a seco. |
| **Bomba sem efeito** | Ligada 60 s sem o nível baixar pelo menos 1 %: corta, passa a MANUAL e dá alarme (sem água, entupida, ou entra mais água do que sai). |
| **Sensor de nível avariado** | Sem leitura do ultrassom durante ~6 s: corta a bomba e dá alarme. |
| **Tempo máximo** | Bomba ligada mais de 15 min seguidos: corta e passa a MANUAL. |
| **Risco de transbordar** | Só alarme (≥ 95 %): a bomba esvazia, portanto não a cortamos. |

Ao reiniciar, o ESP32 volta a AUTO (90 % / 20 %).

Todas as proteções correm **dentro do ESP32**, por isso funcionam mesmo sem Wi-Fi ou sem Internet. Se o Wi-Fi ou o broker caírem, o ESP32 continua a controlar a bomba e volta a ligar-se sozinho.

---

## Versão final segura (recomendado para a apresentação)

No broker público `broker.hivemq.com` **qualquer pessoa que saiba o vosso prefixo pode ver os dados e ligar a bomba**. Para testar não há problema; para a apresentação usem o **HiveMQ Cloud** (o plano *Serverless* é gratuito):

1. Criem uma conta em [console.hivemq.cloud](https://console.hivemq.cloud), criem um cluster *Serverless* e, em **Access Management**, criem um utilizador e uma password.
2. No ESP32:
   ```cpp   // em Configuracao.h
   #define MQTT_USAR_TLS 1
   const char*    MQTT_HOST = "o-vosso-cluster.s1.eu.hivemq.cloud";   // aparece na consola
   const uint16_t MQTT_PORT = 8883;
   const char*    MQTT_USER = "utilizador";
   const char*    MQTT_PASS = "password";
   ```
3. No dashboard (⚙ Definições): endereço `wss://o-vosso-cluster.s1.eu.hivemq.cloud:8884/mqtt`, mais o mesmo utilizador e a mesma password.

O código usa `setInsecure()`: a ligação vai encriptada, mas o ESP32 não verifica o certificado do servidor. Para o projeto chega.

Estas definições ficam em `Configuracao.h`.

**Não façam commit das passwords reais** (do Wi-Fi ou do broker) num repositório público.

## Pôr o dashboard online

O `index.html` funciona aberto diretamente no PC. Para terem um link que abre no telemóvel, podem ativar o **GitHub Pages** neste repositório ou arrastar a pasta `dashboard` para [app.netlify.com/drop](https://app.netlify.com/drop). O site tem de ser `https://`, e por isso o broker tem de ser `wss://` (já é, por defeito).

---

## Resolução de problemas

| Sintoma | Causa provável |
|---|---|
| Não aparece nada no Serial Monitor | *USB CDC On Boot* não está em *Enabled*. |
| `Wi-Fi ainda sem ligacao` | SSID ou password errados, ou rede de 5 GHz. |
| `falhou (rc=-2)` | Broker inacessível: o endereço ou a porta estão errados, ou a rede bloqueia essas portas (acontece em algumas redes institucionais). Testem com o hotspot do telemóvel. |
| `falhou (rc=4)` ou `rc=5` | Utilizador ou password do broker errados. |
| Dashboard: *ESP32: à espera* para sempre | O prefixo do dashboard é diferente do `PREFIXO` do ESP32. Atenção que distingue maiúsculas de minúsculas. |
| LCD em branco | Contraste (potenciómetro atrás do LCD) ou endereço I2C diferente de 0x27 (alguns módulos usam 0x3F). |
| `Niv --%` / alarme `!Sensor nivel` | O ultrassom não responde: verifiquem TRIG/ECHO, a alimentação e o divisor no ECHO. |
| `T --.-C` / alarme `!Sensor temp` | Falta a resistência de 4,7 kΩ ou a ligação DATA está trocada. |
| A bomba faz o contrário | `RELE_ATIVO_EM_LOW`. |
