# Agily Gateway Itagi

Projeto de monitoramento de temperatura e umidade com ESP32, sensores BLE
Xiaomi/ATC, broker MQTT e integracao com Alexa.

O sistema publica leituras ambientais do quarto e do estudio, calcula alertas
virtuais de umidade/temperatura, expoe uma API HTTP para consulta dos estados e
integra esses estados com uma skill Alexa custom e uma Smart Home Skill via AWS
Lambda.

## Visao geral

Fluxo principal:

```text
Termometros BLE
      |
      v
ESP32 Gateway  ---> pagina web local de status
      |
      v
Broker MQTT Mosquitto
      |
      +--> Servidor Node/Express da Alexa
              |
              +--> Skill custom: endpoint /alexa
              +--> API Smart Home: /api/sensors/* e /api/switches/*
              +--> OAuth account linking: /oauth/authorize e /oauth/token
              +--> ChangeReports: Alexa Event Gateway
      |
      v
AWS Lambda Smart Home
      |
      v
Alexa Discovery, ReportState e AcceptGrant
```

## Estrutura do repositorio

```text
.
|-- README.md
|-- esp32-mqtt-thermometers/
|   |-- platformio.ini
|   `-- src/
|       |-- main.cpp
|       |-- secrets.example.h
|       `-- secrets.h
|-- mosquito/
|   |-- docker-compose.yaml
|   `-- .env.example
`-- agily-alexa-skill/
    |-- server.js
    |-- package.json
    |-- Dockerfile
    |-- docker-compose.yaml
    |-- .env.example
    |-- img/
    `-- aws/
        |-- lambda.js
        |-- package.json
        `-- env.example
```

## Componentes

### Firmware ESP32

Local: `esp32-mqtt-thermometers/`

Responsavel por:

- conectar no Wi-Fi;
- escanear termometros BLE Xiaomi/ATC por MAC;
- publicar temperatura, umidade, bateria, RSSI, `last_seen_ms` e
  disponibilidade via MQTT;
- publicar status do gateway com Last Will (`online`/`offline`);
- calcular alertas virtuais automaticos para umidade alta, temperatura alta e
  temperatura baixa;
- manter alertas ligados/desligados com histerese;
- nao desligar alertas quando o sensor fica sem leitura recente;
- servir uma pagina web local na porta 80 com status do gateway, sensores,
  MQTT, BLE e alertas.

Ambientes configurados no firmware:

| Ambiente | MAC no codigo | Base MQTT |
| --- | --- | --- |
| Studio | `STUDIO_MAC` | `agily/gateway-itagi/studio` |
| Bedroom | `BEDROOM_MAC` | `agily/gateway-itagi/bedroom` |

### Broker MQTT

Local: `mosquito/`

Usa `eclipse-mosquitto` via Docker Compose. A configuracao e gerada no start do
container com:

- listener TCP em `1883`;
- persistencia em `/mosquitto/data`;
- logs em stdout;
- autenticacao por arquivo de senha quando usuario/senha forem informados;
- `allow_anonymous` controlado por variavel de ambiente.

### Servidor Alexa/API

Local: `agily-alexa-skill/`

Servidor Node.js/Express responsavel por:

- endpoint da skill custom em `POST /alexa`;
- API autenticada por `x-api-token`;
- leitura e publicacao MQTT;
- OAuth simples para account linking da Alexa;
- armazenamento/renovacao de tokens do Alexa Event Gateway;
- monitor MQTT para envio de ChangeReports quando sensores ou alertas mudam.

### AWS Lambda Smart Home

Local: `agily-alexa-skill/aws/lambda.js`

Handler da Smart Home Skill. Ele nao fala direto com MQTT; chama a API do
servidor Express usando `SMART_HOME_API_BASE` e `SMART_HOME_API_TOKEN`.

Diretivas suportadas:

| Diretiva Alexa | Comportamento |
| --- | --- |
| `Alexa.Authorization.AcceptGrant` | troca o grant code com Login With Amazon e envia os tokens para `/api/alexa/event-gateway-token` |
| `Alexa.Discovery.Discover` | retorna 2 sensores climaticos e 6 sensores virtuais de contato |
| `Alexa.ReportState` | consulta a API e devolve temperatura, umidade, contato e conectividade |

Endpoints descobertos pela Lambda:

| Endpoint | Tipo | Origem |
| --- | --- | --- |
| `sensor-quarto` | temperatura, umidade, saude | `/api/sensors/bedroom` |
| `sensor-estudio` | temperatura, umidade, saude | `/api/sensors/studio` |
| `contact-ar-umido-quarto` | contato virtual | `/api/switches/bedroom-humidity-high` |
| `contact-calor-quarto` | contato virtual | `/api/switches/bedroom-temperature-high` |
| `contact-frio-quarto` | contato virtual | `/api/switches/bedroom-temperature-low` |
| `contact-ar-umido-estudio` | contato virtual | `/api/switches/studio-humidity-high` |
| `contact-calor-estudio` | contato virtual | `/api/switches/studio-temperature-high` |
| `contact-frio-estudio` | contato virtual | `/api/switches/studio-temperature-low` |

## Contrato MQTT

Topico base:

```text
agily/gateway-itagi
```

Status do gateway:

```text
agily/gateway-itagi/status
```

Valores esperados:

- `online`: publicado pelo ESP32 ao conectar no MQTT;
- `offline`: Last Will retido pelo broker quando o cliente cai.

Topicos de sensores:

```text
agily/gateway-itagi/studio/temperature
agily/gateway-itagi/studio/humidity
agily/gateway-itagi/studio/battery
agily/gateway-itagi/studio/rssi
agily/gateway-itagi/studio/last_seen_ms
agily/gateway-itagi/studio/availability

agily/gateway-itagi/bedroom/temperature
agily/gateway-itagi/bedroom/humidity
agily/gateway-itagi/bedroom/battery
agily/gateway-itagi/bedroom/rssi
agily/gateway-itagi/bedroom/last_seen_ms
agily/gateway-itagi/bedroom/availability
```

Topicos de alertas virtuais:

```text
agily/gateway-itagi/studio/humidity_high/state
agily/gateway-itagi/studio/humidity_high/set
agily/gateway-itagi/studio/temperature_high/state
agily/gateway-itagi/studio/temperature_high/set
agily/gateway-itagi/studio/temperature_low/state
agily/gateway-itagi/studio/temperature_low/set

agily/gateway-itagi/bedroom/humidity_high/state
agily/gateway-itagi/bedroom/humidity_high/set
agily/gateway-itagi/bedroom/temperature_high/state
agily/gateway-itagi/bedroom/temperature_high/set
agily/gateway-itagi/bedroom/temperature_low/state
agily/gateway-itagi/bedroom/temperature_low/set
```

O firmware publica estados em `/state`. Os topicos `/set` existem para comandos,
mas os alertas sao derivados dos sensores; o ESP32 ignora comandos manuais para
evitar que uma automacao externa force `OFF` enquanto a medicao ainda esta fora
do limite.

## Regras dos alertas

Umidade alta:

| Ambiente | Liga | Desliga |
| --- | ---: | ---: |
| Bedroom | acima de 60% | abaixo de 55% |
| Studio | acima de 60% | abaixo de 55% |

Temperatura alta:

| Ambiente | Liga | Desliga |
| --- | ---: | ---: |
| Bedroom | acima de 27.5 C | abaixo de 25.5 C |
| Studio | acima de 27.5 C | abaixo de 25.5 C |

Temperatura baixa:

| Ambiente | Liga | Desliga |
| --- | ---: | ---: |
| Bedroom | abaixo de 22.0 C | acima de 23.0 C |
| Studio | abaixo de 22.0 C | acima de 23.0 C |

Se o sensor ficar sem leitura recente, o firmware mantem o ultimo estado do
alerta e espera uma nova leitura valida antes de publicar mudanca.

## Tempos de operacao do firmware

| Item | Valor |
| --- | ---: |
| Scan BLE | 15 segundos |
| Ciclo de leitura/envio | 60 segundos |
| Envio forcado sem mudanca relevante | 10 minutos |
| Sensor considerado sem leitura recente | 3 ciclos sem leitura |
| Mudanca minima para republicar temperatura | 0.2 C |
| Mudanca minima para republicar umidade | 1.0% |
| Monitor serial | 115200 bps |

## API HTTP do servidor

Base: servidor Node em `agily-alexa-skill`, porta padrao `3000`.

Rotas publicas/operacionais:

| Metodo | Rota | Uso |
| --- | --- | --- |
| `GET` | `/` | resumo do servico, rotas e status de token de eventos |
| `GET` | `/health` | healthcheck simples |
| `POST` | `/alexa` | endpoint da skill custom Alexa |
| `GET` | `/oauth/authorize` | inicio do account linking |
| `POST` | `/oauth/token` | troca/refresh de token OAuth |

Rotas autenticadas com header `x-api-token: <SMART_HOME_API_TOKEN>`:

| Metodo | Rota | Uso |
| --- | --- | --- |
| `GET` | `/api/sensors/bedroom` | temperatura, umidade e online do quarto |
| `GET` | `/api/sensors/studio` | temperatura, umidade e online do estudio |
| `GET` | `/api/switches/bedroom-humidity-high` | estado do alerta de umidade alta do quarto |
| `GET` | `/api/switches/bedroom-temperature-high` | estado do alerta de temperatura alta do quarto |
| `GET` | `/api/switches/bedroom-temperature-low` | estado do alerta de temperatura baixa do quarto |
| `GET` | `/api/switches/studio-humidity-high` | estado do alerta de umidade alta do estudio |
| `GET` | `/api/switches/studio-temperature-high` | estado do alerta de temperatura alta do estudio |
| `GET` | `/api/switches/studio-temperature-low` | estado do alerta de temperatura baixa do estudio |
| `POST` | `/api/switches/:name` | publica `ON`/`OFF` no topico `/set` correspondente |
| `POST` | `/api/alexa/event-gateway-token` | recebe tokens do AcceptGrant enviados pela Lambda |

Exemplo de consulta:

```bash
curl -H "x-api-token: $SMART_HOME_API_TOKEN" \
  https://seu-dominio.example.com/api/sensors/bedroom
```

## Skill custom Alexa

Endpoint HTTP:

```text
POST /alexa
```

O servidor valida `ALEXA_SKILL_ID` recebido da Alexa antes de responder.

Intents implementadas:

| Intent | Resposta |
| --- | --- |
| `GetBedroomTemperatureIntent` | temperatura do quarto |
| `GetBedroomHumidityIntent` | umidade do quarto |
| `GetStudioTemperatureIntent` | temperatura do estudio |
| `GetStudioHumidityIntent` | umidade do estudio |
| `GetGatewayStatusIntent` | status `online`/`offline` do gateway |
| `AMAZON.HelpIntent` | ajuda |
| `AMAZON.CancelIntent` / `AMAZON.StopIntent` | encerra sessao |
| `AMAZON.NavigateHomeIntent` | volta para o inicio |
| `AMAZON.FallbackIntent` | mensagem de fallback |

## Smart Home Skill e ChangeReports

A Smart Home Skill usa a Lambda em `agily-alexa-skill/aws/lambda.js`.

Configuracao esperada:

- a Lambda recebe diretivas Smart Home da Alexa;
- para `Discovery`, a Lambda retorna os endpoints configurados no codigo;
- para `ReportState`, a Lambda consulta o servidor Express;
- para `AcceptGrant`, a Lambda troca o codigo com Login With Amazon e envia os
  tokens para o servidor;
- o servidor salva os tokens em arquivo ou variaveis e usa esses tokens para
  publicar ChangeReports no Alexa Event Gateway;
- o monitor MQTT do servidor assina leituras, disponibilidade, status do gateway
  e alertas virtuais.

Quando `ALEXA_CHANGE_REPORTS_ENABLED=true`, o servidor exige
`ALEXA_LWA_CLIENT_ID` e `ALEXA_LWA_CLIENT_SECRET` na inicializacao.

## Configuracao

### 1. Broker MQTT

Crie o arquivo de ambiente em `mosquito/.env` a partir do exemplo e substitua os
valores por credenciais proprias:

```bash
cd mosquito
cp .env.example .env
docker compose up -d
```

Variaveis usadas:

| Variavel | Uso |
| --- | --- |
| `MQTT_USERNAME` ou `SERVICE_USER_MOSQUITTO` | usuario MQTT |
| `MQTT_PASSWORD` ou `SERVICE_PASSWORD_MOSQUITTO` | senha MQTT |
| `ALLOW_ANONYMOUS` | permite conexao anonima quando `true` |

### 2. Firmware ESP32

Entre no firmware:

```bash
cd esp32-mqtt-thermometers
```

Crie o arquivo de segredos:

```bash
cp src/secrets.example.h src/secrets.h
```

Configure:

```cpp
#define WIFI_SSID "sua-rede-wifi"
#define WIFI_PASS "sua-senha-wifi"

#define MQTT_HOST "seu-broker-mqtt.example.com"
#define MQTT_PORT 1883
#define MQTT_USER "seu-usuario-mqtt"
#define MQTT_PASS "sua-senha-mqtt"
```

Se trocar os sensores BLE, altere os MACs em `src/main.cpp`:

```cpp
#define STUDIO_MAC  "a4:c1:38:4b:a3:fe"
#define BEDROOM_MAC "a4:c1:38:8c:91:2f"
```

Compile:

```bash
pio run
```

Grave no ESP32:

```bash
pio run -t upload
```

Abra o monitor serial:

```bash
pio device monitor
```

Se o upload falhar em `Connecting...`, segure `BOOT`, inicie o upload e solte
quando a gravacao comecar. Em algumas placas tambem ajuda pressionar `EN`/`RST`
uma vez enquanto segura `BOOT`.

Depois de conectar no Wi-Fi, o ESP32 mostra o IP no monitor serial. A pagina de
status fica disponivel em:

```text
http://IP_DO_ESP32/
```

### 3. Servidor Alexa/API

Entre no servidor:

```bash
cd agily-alexa-skill
```

Crie o `.env`:

```bash
cp .env.example .env
```

Variaveis principais:

| Variavel | Obrigatoria | Uso |
| --- | --- | --- |
| `PORT` | nao | porta HTTP, padrao `3000` |
| `MQTT_URL` | sim | URL do broker, ex. `mqtt://host:1883` |
| `MQTT_USER` | conforme broker | usuario MQTT |
| `MQTT_PASS` | conforme broker | senha MQTT |
| `ALEXA_SKILL_ID` | sim | ID da skill custom Alexa |
| `SMART_HOME_API_TOKEN` | sim | token usado no header `x-api-token` |
| `OAUTH_CLIENT_ID` | nao | client id de account linking, padrao `agily-smart-home` |
| `OAUTH_CLIENT_SECRET` | sim | segredo OAuth do account linking |
| `OAUTH_ACCESS_TOKEN` | sim | access token estatico retornado para Alexa |
| `OAUTH_REFRESH_TOKEN` | sim | refresh token estatico retornado para Alexa |
| `OAUTH_REDIRECT_URI_ALLOWLIST` | nao | allowlist dos redirect URIs da Amazon |
| `ALEXA_CHANGE_REPORTS_ENABLED` | nao | `true` por padrao; use `false` para desativar |
| `ALEXA_EVENT_GATEWAY_URL` | nao | padrao `https://api.amazonalexa.com/v3/events` |
| `ALEXA_EVENT_GATEWAY_TOKEN_FILE` | recomendado | caminho para persistir tokens do Event Gateway |
| `ALEXA_EVENT_GATEWAY_ACCESS_TOKEN` | opcional | token inicial, se nao usar arquivo |
| `ALEXA_EVENT_GATEWAY_REFRESH_TOKEN` | opcional | refresh inicial, se nao usar arquivo |
| `ALEXA_EVENT_GATEWAY_EXPIRES_AT` | opcional | validade do token inicial |
| `ALEXA_LWA_CLIENT_ID` | condicional | obrigatoria com ChangeReports ativos |
| `ALEXA_LWA_CLIENT_SECRET` | condicional | obrigatoria com ChangeReports ativos |
| `ALEXA_LWA_TOKEN_URL` | nao | padrao `https://api.amazon.com/auth/o2/token` |

Rodando localmente:

```bash
npm install
npm start
```

Rodando com Docker:

```bash
docker compose up -d --build
```

O `docker-compose.yaml` do servidor cria um volume persistente para
`/app/data`, usado pelo arquivo de tokens da Alexa:

```text
/app/data/alexa-tokens.json
```

### 4. AWS Lambda

Arquivos:

- `agily-alexa-skill/aws/lambda.js`
- `agily-alexa-skill/aws/package.json`
- `agily-alexa-skill/aws/env.example`

Variaveis da Lambda:

| Variavel | Uso |
| --- | --- |
| `SMART_HOME_API_BASE` | URL publica do servidor Express, sem barra final |
| `SMART_HOME_API_TOKEN` | mesmo token configurado no servidor |
| `ALEXA_LWA_CLIENT_ID` | client id LWA da skill |
| `ALEXA_LWA_CLIENT_SECRET` | client secret LWA da skill |
| `ALEXA_LWA_TOKEN_URL` | opcional, padrao Login With Amazon |

Runtime esperado: Node.js com suporte a ES Modules e `fetch` global.

Handler:

```text
lambda.handler
```

No console da Alexa Smart Home, a Lambda deve ser o endpoint da skill. O servidor
Express deve estar publico em HTTPS para que a Lambda consiga consultar a API e
para que o account linking funcione.

### 5. Account linking Alexa

Use as rotas do servidor Express:

| Campo | Valor |
| --- | --- |
| Authorization URI | `https://seu-dominio.example.com/oauth/authorize` |
| Access Token URI | `https://seu-dominio.example.com/oauth/token` |
| Client ID | valor de `OAUTH_CLIENT_ID` |
| Client Secret | valor de `OAUTH_CLIENT_SECRET` |

Os redirect URIs aceitos por padrao sao:

```text
https://pitangui.amazon.com/api/skill/link/*
https://layla.amazon.com/api/skill/link/*
https://alexa.amazon.co.jp/api/skill/link/*
```

Para restringir ou alterar a lista, configure `OAUTH_REDIRECT_URI_ALLOWLIST` com
valores separados por virgula.

## Comandos uteis

Firmware:

```bash
cd esp32-mqtt-thermometers
pio run
pio run -t upload
pio device monitor
pio run -t clean
```

Broker:

```bash
cd mosquito
docker compose up -d
docker compose logs -f
```

Servidor:

```bash
cd agily-alexa-skill
npm install
npm start
docker compose up -d --build
```

Teste rapido da API:

```bash
curl https://seu-dominio.example.com/health
curl -H "x-api-token: $SMART_HOME_API_TOKEN" \
  https://seu-dominio.example.com/api/sensors/studio
```

## Seguranca

- Nao commite `esp32-mqtt-thermometers/src/secrets.h`.
- Nao commite arquivos `.env` com credenciais reais.
- Trate `.env.example` apenas como modelo; se algum valor real foi colocado em
  arquivo versionado, rotacione a credencial.
- Use uma conta MQTT com permissao limitada aos topicos `agily/gateway-itagi/#`
  quando possivel.
- Mantenha `SMART_HOME_API_TOKEN`, `OAUTH_CLIENT_SECRET`,
  `OAUTH_ACCESS_TOKEN`, `OAUTH_REFRESH_TOKEN` e credenciais LWA fora do codigo.
- Exponha o servidor Alexa/API somente por HTTPS.

## Observacoes importantes

- A fonte da verdade dos alertas virtuais e o ESP32, nao a API.
- Leituras MQTT sao publicadas com retain para permitir consulta posterior pela
  API e pela Alexa.
- A Lambda Smart Home nao depende de MQTT diretamente; ela depende do servidor
  Express estar online e conseguir ler MQTT.
- Sem token valido do Alexa Event Gateway, `ReportState` continua funcionando,
  mas ChangeReports proativos nao sao enviados.
