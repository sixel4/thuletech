# IDEOLOGÍA DEL PROYECTO TDM — Guía para Desarrollo ESP32_FRONT

> **Propósito:** Documento comprehensivo para entender la filosofía, arquitectura y lógica del proyecto TDM antes de crear la interfaz web.

---

## 1. ¿QUÉ ES EL TDM?

El **Theft Deterrent Module (TDM)** es un dispositivo que simula el módulo antirrobo de fábrica en vehículos GM (General Motors). Su función es permitir el **aprendizaje de nuevas llaves** cuando el módulo original no está disponible o está dañado.

### Problema que Resuelve
Cuando un vehículo GM pierde su módulo antirrobo o se reemplaza el BCM (Body Control Module), el vehículo no arranca porque no reconoce ninguna llave. El procedimiento de "re-learn" o "3-Cycle Relearn" requiere que el BCM comunique con un TDM que tenga una llave válida.

### Solución
Este firmware convierte un ESP32-S3 en un TDM funcional que:
1. Lee un tag RFID 125kHz como "llave virtual"
2. Responde al BCM por bus CAN con el ID de esa llave
3. Guía al operador a través de los 3 ciclos de 10 minutos

---

## 2. FLUJO OPERACIONAL COMPLETO

```
┌─────────────────────────────────────────────────────────────────┐
│                     FLUJO DE OPERACIÓN TDM                       │
├─────────────────────────────────────────────────────────────────┤
│                                                                   │
│  PREPARACIÓN                                                      │
│  ├── 1. Conectar TDM al puerto OBD-II del vehículo               │
│  ├── 2. Acercar tag RFID al lector (o usar key guardada)          │
│  └── 3. Verificar conexiones CAN/SWCAN                           │
│                                                                   │
│  PRE-INICIO (3 pasos interactivos)                               │
│  ├── Paso 1: Abrir/cerrar puerta conductor (validar)              │
│  ├── Paso 2: Poner contacto ON sin arrancar (validar)            │
│  └── Paso 3: Verificar luz antirrobo (esperar → IMMO_OFF)        │
│                                                                   │
│  CICLO 1 — DETECCIÓN (10 min)                                    │
│  ├── BCM detecta y aprende ID de llave                            │
│  ├── TDM monitorea bus, captura datos                             │
│  ├── Esperar: luz antirrobo encendida → apagada                   │
│  └── Al finalizar: CUTOFF contacto → esperar → re-ON             │
│                                                                   │
│  CICLO 2 — PREPARACIÓN (10 min)                                  │
│  ├── BCM prepara memoria EEPROM para escritura                    │
│  ├── TDM en standby (no responde aún)                             │
│  └── Al finalizar: CUTOFF contacto → esperar → re-ON             │
│                                                                   │
│  CICLO 3 — PROGRAMACIÓN (10 min)                                 │
│  ├── BCM solicita Key ID → TDM RESPONDE ACTIVAMENTE              │
│  ├── BCM escribe ID en EEPROM permanentemente                     │
│  └── Al finalizar: LLAVE PROGRAMADA ✓                             │
│                                                                   │
│  POST-PROCEDIMIENTO                                               │
│  ├── Desconectar TDM                                              │
│  ├── Probar arranque con llave programada                         │
│  └── Vehículo arranca normalmente                                 │
│                                                                   │
└─────────────────────────────────────────────────────────────────┘
```

---

## 3. BUSES DE COMUNICACIÓN

### 3.1 CAN Bus Standard (500 kbps)
- **Chip:** MCP2515 (SPI)
- **Pines OBD:** Pin 6 (CAN-H) y Pin 14 (CAN-L)
- **Uso:** Comunicación principal con ECUs del vehículo
- **Key Learning:** BCM envía 0x241 → TDM responde 0x641

### 3.2 SWCAN — Single Wire CAN (33.3 kbps)
- **Chip:** TJA1054T
- **Pin OBD:** Pin 1 (solo CANH, CANL flotante)
- **Uso:** Comunicación de baja velocidad con BCM y módulos de carrocería
- **PRESENCE:** TDM puede enviar presencia periódica en este bus

### 3.3 RFID 125kHz
- **Chip:** RDM6300
- **Uso:** Leer tags RFID como "llaves virtuales"
- **Protocolo:** UART 9600 baud, frame ASCII hex

---

## 4. MAPA DE PINES COMPLETO (GPIO ESP32-S3)

### Pines CAN (MCP2515 SPI)
| GPIO | Función |
|------|---------|
| 10 | CS (Chip Select) |
| 11 | MOSI |
| 12 | SCK |
| 13 | MISO |
| 2 | INT (Interrupt) |

### Pines SWCAN (TJA1054T)
| GPIO | Función |
|------|---------|
| 7 | STB (Standby) |
| 42 | EN (Enable) |
| 17 | TX |
| 15 | RX |
| 5 | ERR (Error) |
| 4 | WAKE |


### Pines Prohibidos
| GPIO | Razón |
|------|-------|
| 19 | USB D- nativo |
| 20 | USB D+ nativo |
| 15 | Marcado inseguro (SPI conflicto) |

---

## 5. ESTADOS DEL SISTEMA

### 5.1 Máquina de Estados Principal
```
STATE_IDLE → STATE_WAITING_IGNITION → STATE_CYCLE_1 → STATE_CYCLE_2 → STATE_CYCLE_3 → STATE_FINISH
                                                                                         ↕
                                                                                    STATE_ERROR
```

### 5.2 Modos de Operación
| Modo | Descripción | Para Web UI |
|------|-------------|-------------|
| MODE_MENU | Menú principal | → Dashboard |
| MODE_PRE_START | Pre-verificación | → Wizard de pasos |
| MODE_TIMER | Timer durante ciclos | → Barras de progreso |
| MODE_CAN_MONITOR | Monitor CAN | → Live CAN viewer |
| MODE_SWCAN_MONITOR | Monitor SWCAN | → Live SWCAN viewer |
| MODE_SWCAN_DIAGNOSE | Diagnóstico SWCAN | → Panel diagnóstico |
| MODE_4MIN_TEST | Test 4 minutos | → Test automático |

---

## 6. FUNCIONES CLAVE PARA EXPONER VÍA WEB

### 6.1 Acciones del Operador (→ Botones Web)
| Acción Serial | Acción Web Equivalente |
|---------------|----------------------|
| `START` (opción 1) | Botón "INICIAR PROCEDIMIENTO" |
| `STATUS` (opción 2) | Panel de estado (auto-refresh) |
| `ABORT` | Botón "CANCELAR" (rojo, con confirmación) |
| `CUTOFF` | Botón "CORTAR CONTACTO" |
| `IMMO_OFF` | Botón "LUZ IMMO APAGADA" |
| `READY` | Botón "FORZAR INICIO" |
| `LEARN_KEY` (opción 7) | Botón "APRENDER LLAVE" |
| `SIM_ON` / `SIM_OFF` | Toggle "SIMULACIÓN TDM" |
| `SHOW_KEY` | Mostrar key en panel |
| `SEND_CAN <id> <data>` | Formulario de envío CAN |
| `SEND_SWCAN <id> <data>` | Formulario de envío SWCAN |
| `REINIT_CAN` | Botón "REINICIAR CAN" |
| `FORMAT_FS` | Botón "FORMATEAR STORAGE" |

### 6.2 Información en Tiempo Real (→ WebSocket/SSE)
| Dato | Frecuencia | Widget Web |
|------|-----------|------------|
| Estado actual (FSM) | 1 Hz | Badge con color |
| Tiempo restante ciclo | 1 Hz | Countdown timer |
| Barra de progreso | 1 Hz | Progress bar |
| Paquetes CAN capturados | Live | Tabla scrolleable |
| Paquetes SWCAN capturados | Live | Tabla scrolleable |
| Estado hardware (CAN/SWCAN/RFID) | 5s | Indicadores LED |
| Key ID guardada | Cambio | Display hex |
| Pre-start steps | Evento | Wizard steps |

### 6.3 Diagnósticos (→ Páginas Dedicadas)
| Diagnóstico | Visualización Web |
|-------------|-------------------|
| CAN Full Diagnostics | Tabla con resultados pass/fail |
| CS Pin Sweep | Tabla de pines candidatos |
| MISO Test | Gráfica de niveles |
| SPI Frequencies | Resultados por frecuencia |
| SWCAN Full Diagnostics | Checklist interactivo |
| SWCAN Bus Activity | Indicador live |
| 4-Min Test | Panel con contadores |

---

## 7. PROTOCOLO CAN — MENSAJES CLAVE

### 7.1 Key Learning
```
BCM Request:  ID=0x241  →  Solicita Key ID
TDM Response: ID=0x641  →  [RFID_B0] [RFID_B1] [RFID_B2] [RFID_B3] [00] [00] [00] [00]
```

### 7.2 Módulos GM Conocidos
| ID | Módulo | Período |
|----|--------|---------|
| 0x100 | ENGINE/PCM | 100ms |
| 0x101 | FUEL | 200ms |
| 0x102 | TRANSMISSION | 100ms |
| 0x103 | ABS | 50ms |
| 0x104 | AIRBAG | 500ms |
| 0x105 | BODY_CONTROL | 100ms |
| 0x106 | LIGHTING | 200ms |
| 0x107 | CLIMATE | 500ms |
| 0x108 | DOOR_LOCK | 200ms |
| 0x109 | POWER_WINDOW | 200ms |
| 0x10A | STEERING | 100ms |
| 0x10B | SUSPENSION | 200ms |
| 0x241 | KEY_REQUEST | evento |
| 0x641 | KEY_RESPONSE | evento |

---

## 8. ALMACENAMIENTO Y PERSISTENCIA

### NVS (Non-Volatile Storage)
- **Namespace:** `"tdm"`
- **Keys:** `key` (bytes), `klen` (ushort), `req` (uint), `resp` (uint)
- **Uso:** Persistir key RFID y mapeo CAN entre reinicios

### LittleFS
- **Archivos de captura:** `/capture_C1_*.log`, `/capture_C2_*.log`, `/capture_C3_*.log`
- **Formato:** CSV con timestamp, bus, CAN_ID, DLC, Data
- **Para Web:** Descargar capturas como archivos

---

## 9. CONSIDERACIONES PARA ESP32_FRONT

### 9.1 WiFi (Antes deshabilitado, ahora necesario)
```cpp
// ESP32_SERIAL: WiFi OFF
-D CONFIG_WIFI_ENABLED=0

// ESP32_FRONT: WiFi ON (modo AP)
// Quitar flags de deshabilitación WiFi
WiFi.softAP("TDM-Control", "thuletech2026");
// IP default: 192.168.4.1
```

### 9.2 Arquitectura Web Propuesta
```
ESP32-S3
├── WiFi AP Mode (192.168.4.1)
│   ├── AsyncWebServer (puerto 80)
│   │   ├── GET /           → index.html (SPA)
│   │   ├── GET /api/status → JSON estado actual
│   │   ├── POST /api/start → Iniciar procedimiento
│   │   ├── POST /api/abort → Cancelar
│   │   ├── POST /api/cutoff → Cortar contacto
│   │   ├── POST /api/immo_off → IMMO off
│   │   ├── POST /api/learn_key → Aprender llave
│   │   ├── POST /api/sim/{on|off} → Simulación
│   │   ├── POST /api/send_can → Enviar trama CAN
│   │   ├── POST /api/send_swcan → Enviar trama SWCAN
│   │   ├── POST /api/reinit_can → Reiniciar CAN
│   │   ├── POST /api/format_fs → Formatear LittleFS
│   │   ├── GET /api/key → Key guardada
│   │   ├── GET /api/captures → Lista de capturas
│   │   ├── GET /api/capture/:name → Descargar captura
│   │   └── GET /api/diagnostics → Resultado diagnósticos
│   │
│   └── WebSocket (/ws)
│       ├── Estado FSM en tiempo real
│       ├── Timer countdown
│       ├── Paquetes CAN/SWCAN live
│       ├── Eventos de pre-start
│       └── Log de actividad
│
├── LittleFS (data/www/)
│   ├── index.html
│   ├── style.css
│   ├── app.js
│   └── favicon.ico
│
└── Hardware (mismos drivers)
    ├── CAN_Driver (MCP2515)
    ├── SWCAN_Driver (TJA1054T)
    ├── RFID_Module (RDM6300)
    └── GM_Procedure (FSM)
```

### 9.3 Interfaz Web — Páginas/Secciones
1. **Dashboard** — Estado general, key, hardware LEDs
2. **Procedimiento** — Wizard de 3 ciclos con barras de progreso
3. **Monitor CAN** — Tabla live de paquetes CAN
4. **Monitor SWCAN** — Tabla live de paquetes SWCAN
5. **Diagnósticos** — Tests de hardware con resultados
6. **Configuración** — SET_IMMO_CAN, SET_PRESENCE, WiFi settings
7. **Capturas** — Lista de archivos de captura + descarga
8. **Herramientas** — Envío manual CAN/SWCAN, formatear FS

### 9.4 Diferencias Clave ESP32_SERIAL vs ESP32_FRONT
| Aspecto | ESP32_SERIAL | ESP32_FRONT |
|---------|-------------|-------------|
| Interfaz | Serial 115200 | Web UI (WiFi AP) |
| WiFi | DESHABILITADO | HABILITADO (AP mode) |
| Bluetooth | DESHABILITADO | DESHABILITADO |
| Menú | Texto ASCII art | HTML/CSS/JS responsive |
| Comandos | Texto serial | REST API + WebSocket |
| Diagnósticos | Output serial | JSON → tablas/gráficas |
| Capturas | Impresas en serial | Descargables |
| Consumo | Bajo | Mayor (WiFi) |
| Librerías extra | — | ESPAsyncWebServer, AsyncTCP |

---

## 10. RESUMEN DE DRIVERS QUE SE REUSAN

Los siguientes módulos se **copian directamente** al ESP32_FRONT sin modificación:
- `CAN_Driver.cpp/.h` — Driver MCP2515 completo
- `SWCAN_Driver.cpp/.h` — Driver TJA1054T completo
- `RFID_Module.cpp/.h` — Driver RDM6300 completo
- `GM_Procedure.cpp/.h` — Máquina de estados completa
- `KeyProtocol.cpp/.h` — Persistencia NVS
- `CANMonitor.cpp/.h` — Captura y análisis
- `CycleValidator.cpp/.h` — Validación de ciclos

Lo que **cambia**:
- `main.cpp` → Nuevo main con WebServer + WebSocket en lugar de menú serial
- `ProcedureMenu.cpp/.h` → Se reemplaza por WebUI (HTML/CSS/JS)
- `platformio.ini` → WiFi habilitado, nuevas librerías

---

*Documento de referencia para desarrollo de ESP32_FRONT — Enero 2026*
