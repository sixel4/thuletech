# BENCH WIRING — Suzuki XL7 2009
## BCM + ECM + Chapa de Ignición (5 pines) + ESP32-S3

> Documento de referencia para cableado de banco de pruebas.
> Fuente: Manual de Servicio Suzuki XL7 2009, Sección 10B Data Communications / 1A Engine.

---

## 1. CHAPA DE IGNICIÓN — PINOUT (5 Pines)

```
    ┌─────────────────────────────────┐
    │   VISTA FRONTAL CHAPA (Barril)  │
    │                                 │
    │         ┌───┐                   │
    │      ┌──┤ 5 ├──┐               │
    │      │  └───┘  │               │
    │   ┌──┴──┐   ┌──┴──┐            │
    │   │  4  │   │  1  │            │
    │   └──┬──┘   └──┬──┘            │
    │      │  ┌───┐  │               │
    │      └──┤ 3 ├──┘               │
    │         └─┬─┘                  │
    │      ┌────┴────┐               │
    │      │    2    │               │
    │      └─────────┘               │
    └─────────────────────────────────┘
    NOTA: Verificar con multímetro la
    numeración real de tu switch.
```

### Tabla de Funciones por Pin

| Pin | Circuito | Función                      | Descripción                                     |
|-----|----------|------------------------------|-------------------------------------------------|
| **3** | B+       | Battery Positive Voltage     | Entrada común — SIEMPRE conectado a +12V        |
| **1** | ckt 3    | Ignition 1 Voltage (IGN1)    | Salida a BCM: activo en RUN y START             |
| **2** | ckt 4    | Accessory Voltage (ACC)      | Salida a BCM: activo en ACC y RUN               |
| **5** | ckt 1884 | Ignition Key Resistor Signal | Detección llave insertada (Key-In)              |
| **4** | ckt 1390 | O






























































ff/Run/Crank Voltage        | Referencia Run/Crank (conecta via Pin 5)        |

### Tabla de Resistencia entre Pines (Verificar con Multímetro)

```
┌─────────────────────┬────────┬────────┬────────┬────────┬────────┐
│ Posición Switch     │ 3 ↔ 1  │ 3 ↔ 2  │ 3 ↔ 5  │ 3 ↔ 4  │ 5 ↔ 4  │
├─────────────────────┼────────┼────────┼────────┼────────┼────────┤
│ OFF (llave fuera)   │   ∞    │   ∞    │   ∞    │   ∞    │   ∞    │
│ OFF (llave dentro)  │   ∞    │   ∞    │  <5 Ω  │   ∞    │   ∞    │
│ ACC (Accesorios)    │   ∞    │  <5 Ω  │   ∞    │   ∞    │   ∞    │
│ RUN (Contacto/ON)   │  <5 Ω  │  <5 Ω  │   ∞    │   ∞    │  <5 Ω  │
│ START (Arranque)    │  <5 Ω  │   ∞    │   ∞    │   ∞    │ 1300 Ω │
└─────────────────────┴────────┴────────┴────────┴────────┴────────┘
                                                    ↑ Resistencia interna
                                                      1275-1325 Ω
```

### Cómo Simular Cada Posición (sin chapa, con jumpers)

```
OFF:      Todo abierto (nada conectado)
ACC:      Puente  +12V ──→ Pin 2
RUN/ON:   Puente  +12V ──→ Pin 1  +  +12V ──→ Pin 2  +  Pin5 ──→ Pin4
START:    Puente  +12V ──→ Pin 1  +  R(1300Ω) entre Pin5 y Pin4
```

---

## 2. BCM — Conectores y Pines Relevantes para Bench

El BCM de la XL7 tiene 6 conectores (C1 a C6). Para bench solo necesitas:

### BCM C1 — Señales de Ignición (25-Way, color WH/Blanco)

```
┌──────────────────────────────────────────────────┐
│                  BCM CONECTOR C1                  │
│            (Entradas desde Chapa)                 │
├──────┬────────┬───────┬──────────────────────────┤
│ Pin  │ Color  │ Ckt   │ Función                  │
├──────┼────────┼──────

2   │ WH     │ 1390  │ Off/Run/Crank Voltage    │ ◄── Chapa Pin 4
│  3   │ GY     │ 1884  │ Key Resistor Signal      │ ◄── Chapa Pin 5
│  14  │ PK     │  3    │ Ignition 1 Voltage       │ ◄── Chapa Pin 1
│  21  │ BN     │  4    │ Accessory Voltage        │ ◄── Chapa Pin 2
└──────┴────────┴───────┴──────────────────────────┘
   IN     IN       IN     Todas son ENTRADAS al BCM
```

### BCM C2 — Alimentación Batería (27-Way, color L-GN/Verde claro)

```
┌──────────────────────────────────────────────────┐
│                  BCM CONECTOR C2                  │
│           (Alimentación + Señales)                │
├──────┬────────┬───────┬──────────────────────────┤
│ Pin  │ Color  │ Ckt   │ Función                  │
├──────┼────────┼───────┼──────────────────────────┤
│  2   │ RD/WH  │ 1240  │ Battery Positive Voltage │ ◄── +12V Batería
└──────┴────────┴───────┴──────────────────────────┘
   IN                      ENTRADA: B+ permanente
```

### BCM C3 — Alimentación + GMLAN (25-Way, color L-BU/Azul claro)

```
┌──────────────────────────────────────────────────┐
│                  BCM CONECTOR C3                  │
│       (Alimentación + Bus de Datos)               │
├──────┬────────┬───────┬──────────────────────────┤
│ Pin  │ Color  │ Ckt   │ Función                  │
├──────┼────────┼───────┼──────────────────────────┤
│  1   │ BK/WH  │ 1551  │ ■ GROUND                 │ ◄── GND Batería
│  2   │ RD/WH  │  240  │ ■ Battery Positive       │ ◄── +12V Batería
│  3   │ RD/WH  │ 1040  │ ■ Battery Positive       │ ◄── +12V Batería
│  5   │ BK/WH  │ 1551  │ ■ GROUND                 │ ◄── GND Batería
│  8   │ TN/BK  │ 2500  │ GMLAN HS Bus+ (CAN-H)   │ ◄─► ECM + ESP32
│  9   │ TN     │ 2501  │ GMLAN HS Bus- (CAN-L)    │ ◄─► ECM + ESP32
│ 10   │ D-GN   │ 5060  │ Low Speed GMLAN (SWCAN)  │ ◄─► ESP32 TJA1054
│ 16   │ TN/BK  │ 2500  │ GMLAN HS Bus+ (CAN-H)   │ ◄─► (paralelo a 8)
│ 17   │ TN     │ 2501  │ GMLAN HS Bus- (CAN-L)    │ ◄─► (paralelo a 9)
└──────┴────────┴───────┴──────────────────────────┘
  ■ = Alimentación crítica para encendido
```

### BCM C4 — Relays y Salidas de Potencia (25-Way, color BK/Negro)

```
┌──────────────────────────────────────────────────┐
│                  BCM CONECTOR C4                  │
│         (Entradas B+ para Relays Internos         │
│          + Salidas Switched)                      │
├──────┬────────┬───────┬──────────────────────────┤
│ Pin  │ Color  │ Ckt   │ Función                  │
├──────┼────────┼───────┼──────────────────────────┤
│  1   │ RD/WH  │  340  │ Battery Positive Voltage │ ◄── +12V (feed relay)
│  2   │ RD/WH  │  240  │ Battery Positive Voltage │ ◄── +12V (feed relay)
│  3   │ RD/WH  │  440  │ Battery Positive Voltage │ ◄── +12V (feed relay)
│  4   │ RD/WH  │ 1240  │ Battery Positive Voltage │ ◄── +12V (feed relay)
│  9   │ BK     │   50  │ ■ GROUND                 │ ◄── GND Batería
│ 10   │ RD/WH  │ 2440  │ Battery Positive Voltage │ ◄── +12V (feed relay)
│ 19   │ BN     │    4  │ Accessory Voltage        │ ──► SALIDA a ECM
│ 21   │ PK     │ 1439  │ Ignition 1 Voltage       │ ──► SALIDA a Fusiblera
└──────┴────────┴───────┴──────────────────────────┘
   IN (1-4,10)              OUT (19,21)
   ■ = Ground de relays internos
```

> **IMPORTANTE**: Los pines 1,2,3,4,10 de C4 son las ENTRADAS de +12V que
> alimentan los relays internos del BCM. Sin estos, el BCM no puede
> conmutar las salidas de IGN1 y ACC hacia la ECM y fusiblera.

---

## 3. ECM — Conectores y Pines Relevantes para Bench

La ECM tiene 2 conectores: C1 (96-Way) y C2 (58-Way).
Para bench solo necesitas el C2.

### ECM C2 — Alimentación + GMLAN (58-Way, color BK/Negro)

```
┌───────────────────────────────────────────────────┐
│                   ECM CONECTOR C2                  │
│         (Alimentación + Bus de Datos)              │
├──────┬────────┬───────┬───────────────────────────┤
│ Pin  │ Color  │ Ckt   │ Función                   │
├──────┼────────┼───────┼───────────────────────────┤
│  1   │ BK/WH  │  451  │ ■ GROUND                  │ ◄── GND Batería
│  2   │ BK/WH  │  451  │ ■ GROUND                  │ ◄── GND Batería
│  4   │ BK/WH  │  451  │ ■ GROUND                  │ ◄── GND Batería
│  5   │ PK/BK  │ 5290  │ Ignition 1 Voltage        │ ◄── +12V en RUN/START
│ 41   │ BN     │    4  │ Accessory Voltage (Wake)  │ ◄── BCM C4 Pin 19
│ 42   │ TN/BK  │ 2500  │ GMLAN HS Bus+ (CAN-H)    │ ◄─► BCM + ESP32
│ 54   │ PK     │  439  │ Ignition 1 Voltage        │ ◄── BCM C4 Pin 21 (via fuse)
│ 55   │ TN     │ 2501  │ GMLAN HS Bus- (CAN-L)     │ ◄─► BCM + ESP32
│ 56   │ RD/WH  │ 1540  │ Battery Positive Voltage  │ ◄── +12V directo (Main Relay)
│ 57   │ YE     │  447  │ Starter Relay Control      │ ──► SALIDA (no conectar)
│ 58   │ BN     │ 5069  │ Engine Main Relay Control  │ ──► SALIDA (no conectar)
└──────┴────────┴───────┴───────────────────────────┘
  ■ = Ground crítico — CONECTAR LOS 3 PINES
```

> **NOTA**: En el vehículo, Pin 56 recibe +12V a través del Engine Main Relay
> (controlado por Pin 58). Para bench, alimenta Pin 56 directamente con +12V.
> Pin 5 y Pin 54 son dos entradas de IGN1 separadas — ambas necesitan +12V en RUN.

---

## 4. ESP32-S3 — Conexiones al Bench

```
┌──────────────────────────────────────────────────┐
│              ESP32-S3 THULETECH                   │
├──────────────────────────────────────────────────┤
│                                                   │
│  MCP2515 (GMLAN HS 500kbps):                     │
│    CAN-H  ──────────► Bus GMLAN HS+  (ckt 2500)  │
│    CAN-L  ──────────► Bus GMLAN HS-  (ckt 2501)  │
│                                                   │
│  TJA1054T (SWCAN 33.3kbps):                      │
│    CANH   ──────────► Bus SWCAN      (ckt 5060)  │
│    CANL   ──────────► GND (OBLIGATORIO)           │
│                                                   │
│  Alimentación:                                    │
│    VIN/5V ──────────► Fuente USB o regulador      │
│    GND    ──────────► GND común del bench         │
│                                                   │
└──────────────────────────────────────────────────┘
```

---

## 5. DIAGRAMA DE CABLEADO COMPLETO DEL BENCH

```
═══════════════════════════════════════════════════════════════════════════════
                    FUENTE DE ALIMENTACIÓN 12V / BATERÍA
═══════════════════════════════════════════════════════════════════════════════
     (+12V) ─────────────────────────────────────────┐
     (GND)  ─────────────────────────────────────┐   │
                                                 │   │
    ┌────────────────────────────────────────────┼───┼──────────────────────┐
    │                                            │   │                      │
    │   ╔════════════════════════════════════╗    │   │                      │
    │   ║       CHAPA DE IGNICIÓN           ║    │   │                      │
    │   ║          (5 PINES)                ║    │   │                      │
    │   ╠════╤═══════════════════════════════╣    │   │                      │
    │   ║    │  Pin 3 ◄─── +12V (B+)  ◄────╫────┼───┘  Alimentación        │
    │   ║    │                              ║    │      constante           │
    │   ║    ├─ Pin 1 ───► IGN1 ──────────────────────────────────┐         │
    │   ║    ├─ Pin 2 ───► ACC  ──────────────────────────┐       │         │
    │   ║    ├─ Pin 5 ───► KEY RESISTOR ──────────┐       │       │         │
    │   ║    └─ Pin 4 ───► OFF/RUN/CRANK ─────┐   │       │       │         │
    │   ╚════════════════════════════════════╝ │   │       │       │         │
    │                                          │   │       │       │         │
    │                                          │   │       │       │         │
    │   ╔═══════════════════════════════════════════════════════════════╗    │
    │   ║                         B C M                                ║    │
    │   ║                  (Power Mode Master)                         ║    │
    │   ╠══════════════════════════════════════════════════════════════╣    │
    │   ║                                                              ║    │
    │   ║  ┌─── C1 (Entradas Ignición) ──────────────────────────┐    ║    │
    │   ║  │ Pin  2 (WH,  ckt 1390) ◄── Off/Run/Crank ◄─────────┘    ║    │
    │   ║  │ Pin  3 (GY,  ckt 1884) ◄── Key Resistor  ◄──────────┘   ║    │
    │   ║  │ Pin 14 (PK,  ckt    3) ◄── Ignition 1    ◄───────────┘  ║    │
    │   ║  │ Pin 21 (BN,  ckt    4) ◄── Accessory     ◄────────────┘ ║    │
    │   ║  └──────────────────────────────────────────────────────┘    ║    │
    │   ║                                                              ║    │
    │   ║  ┌─── C2 (Alimentación) ──────────────────────────────┐     ║    │
    │   ║  │ Pin  2 (RD/WH, ckt 1240) ◄── +12V Batería  ◄──────┼─── +12V  │
    │   ║  └─────────────────────────────────────────────────────┘     ║    │
    │   ║                                                              ║    │
    │   ║  ┌─── C3 (Alim + GMLAN) ─────────────────────────────┐     ║    │
    │   ║  │ Pin  1 (BK/WH, ckt 1551) ◄── GND  ◄───────────────┼─── GND   │
    │   ║  │ Pin  2 (RD/WH, ckt  240) ◄── +12V ◄───────────────┼─── +12V  │
    │   ║  │ Pin  3 (RD/WH, ckt 1040) ◄── +12V ◄───────────────┼─── +12V  │
    │   ║  │ Pin  5 (BK/WH, ckt 1551) ◄── GND  ◄───────────────┼─── GND   │
    │   ║  │ Pin  8 (TN/BK, ckt 2500) ◄──► GMLAN HS+ ──────────┼──┐       │
    │   ║  │ Pin  9 (TN,    ckt 2501) ◄──► GMLAN HS- ──────────┼──┼─┐     │
    │   ║  │ Pin 10 (D-GN,  ckt 5060) ◄──► SWCAN ──────────────┼──┼─┼─┐   │
    │   ║  └─────────────────────────────────────────────────────┘  │ │ │   │
    │   ║                                                           │ │ │   │
    │   ║  ┌─── C4 (Relays + Salidas) ────────────────────────┐    │ │ │   │
    │   ║  │ Pin  1 (RD/WH, ckt  340) ◄── +12V ◄───────────┐ │    │ │ │   │
    │   ║  │ Pin  2 (RD/WH, ckt  240) ◄── +12V ◄───────────┤ │    │ │ │   │
    │   ║  │ Pin  3 (RD/WH, ckt  440) ◄── +12V ◄───────────┤ │    │ │ │   │
    │   ║  │ Pin  4 (RD/WH, ckt 1240) ◄── +12V ◄───────────┤ │    │ │ │   │
    │   ║  │ Pin  9 (BK,    ckt   50) ◄── GND  ◄──── GND   │ │    │ │ │   │
    │   ║  │ Pin 10 (RD/WH, ckt 2440) ◄── +12V ◄───────────┤ │    │ │ │   │
    │   ║  │                                     ◄───────────┘ │    │ │ │   │
    │   ║  │ Pin 19 (BN,    ckt    4) ──► ACC OUT ──────────────┼───┼─┼─┼─┐│
    │   ║  │ Pin 21 (PK,    ckt 1439) ──► IGN1 OUT ─────────────┼──┼─┼─┼─┤│
    │   ║  └────────────────────────────────────────────────────┘│  │ │ │ ││
    │   ╚═══════════════════════════════════════════════════════════════╝  ││
    │                                                            │  │ │ │ ││
    │                    BUS GMLAN HS (500 kbps)                 │  │ │   ││
    │                ┌───────────────────────────────────────────┘  │ │   ││
    │                │  ┌──────────────────────────────────────────┘ │   ││
    │                │  │           BUS SWCAN (33.3 kbps)           │   ││
    │                │  │  ┌───────────────────────────────────────┘    ││
    │                │  │  │                                            ││
    │   ╔════════════╪══╪══╪════════════════════════════════════════╗   ││
    │   ║            │  │  │            E C M                       ║   ││
    │   ║            │  │  │    (Engine Control Module)             ║   ││
    │   ╠════════════╪══╪══╪═══════════════════════════════════════╣   ││
    │   ║            │  │  │                                        ║   ││
    │   ║  ┌─── C2 (Alimentación + GMLAN) ──────────────────┐      ║   ││
    │   ║  │ Pin  1 (BK/WH, ckt  451) ◄── GND  ◄───── GND  │      ║   ││
    │   ║  │ Pin  2 (BK/WH, ckt  451) ◄── GND  ◄───── GND  │      ║   ││
    │   ║  │ Pin  4 (BK/WH, ckt  451) ◄── GND  ◄───── GND  │      ║   ││
    │   ║  │ Pin  5 (PK/BK, ckt 5290) ◄── IGN1  ◄──── +12V │      ║   ││
    │   ║  │                                     (en RUN)    │      ║   ││
    │   ║  │ Pin 41 (BN,    ckt    4) ◄── ACC Wake ◄────────┼──────╫───┘│
    │   ║  │ Pin 42 (TN/BK, ckt 2500) ◄──► GMLAN HS+ ◄─────┘      ║    │
    │   ║  │ Pin 54 (PK,    ckt  439) ◄── IGN1 ◄───────────────────╫────┘
    │   ║  │ Pin 55 (TN,    ckt 2501) ◄──► GMLAN HS- ◄─────┘      ║
    │   ║  │ Pin 56 (RD/WH, ckt 1540) ◄── +12V Directo ◄── +12V   ║
    │   ║  │ Pin 57 (YE,    ckt  447)  ──► Starter Relay (N/C)     ║
    │   ║  │ Pin 58 (BN,    ckt 5069)  ──► Main Relay   (N/C)      ║
    │   ║  └────────────────────────────────────────────────┘       ║
    │   ╚══════════════════════════════════════════════════════════╝
    │
    │   ╔══════════════════════════════════════════════════════════╗
    │   ║                 ESP32-S3 THULETECH                       ║
    │   ╠══════════════════════════════════════════════════════════╣
    │   ║                                                          ║
    │   ║  MCP2515 (GMLAN HS):                                    ║
    │   ║    CAN-H ──────────► Bus GMLAN HS+ (ckt 2500)           ║
    │   ║    CAN-L ──────────► Bus GMLAN HS- (ckt 2501)           ║
    │   ║                                                          ║
    │   ║  TJA1054T (SWCAN):                                       ║
    │   ║    CANH  ──────────► Bus SWCAN      (ckt 5060)           ║
    │   ║    CANL  ──────────► GND  (OBLIGATORIO en bench)         ║
    │   ║                                                          ║
    │   ║  GND ──────────────► GND común del bench                 ║
    │   ╚══════════════════════════════════════════════════════════╝
    │
    └──────────────────────────────────────────────────────────────────────┘
```

---

## 6. DIAGRAMA SIMPLIFICADO — Vista de Buses

```
                           BUS GMLAN HS (500 kbps, twisted pair)
                    ┌──────────────────┬──────────────────────────┐
                    │                  │                          │
              ┌─────┴─────┐     ┌──────┴──────┐          ┌───────┴──────┐
              │   B C M   │     │    E C M    │          │   ESP32-S3   │
              │  C3 p8/9  │     │  C2 p42/55  │          │   MCP2515    │
              └─────┬─────┘     └─────────────┘          └──────────────┘
                    │
                    │  BUS SWCAN (33.3 kbps, single wire)
              ┌─────┴─────┐                              ┌──────────────┐
              │   B C M   │                              │   ESP32-S3   │
              │  C3 p10   │──────────────────────────────│   TJA1054T   │
              └───────────┘                              └──────────────┘
```

---

## 7. LISTA DE CABLES — Resumen para Armar

### Alimentación +12V (cable rojo grueso, 14-16 AWG)

```
Fuente +12V ──┬──► Chapa Pin 3 (entrada B+)
              ├──► BCM C3  Pin 2  (ckt 240,  B+ permanente)
              ├──► BCM C3  Pin 3  (ckt 1040, B+ permanente)
              ├──► BCM C2  Pin 2  (ckt 1240, B+ permanente)
              ├──► BCM C4  Pin 1  (ckt 340,  feed relay)
              ├──► BCM C4  Pin 2  (ckt 240,  feed relay)
              ├──► BCM C4  Pin 3  (ckt 440,  feed relay)
              ├──► BCM C4  Pin 4  (ckt 1240, feed relay)
              ├──► BCM C4  Pin 10 (ckt 2440, feed relay)
              └──► ECM C2  Pin 56 (ckt 1540, B+ directo — bypass Main Relay)
```

### Ground GND (cable negro grueso, 14-16 AWG)

```
Fuente GND ───┬──► BCM C3  Pin 1  (ckt 1551, GND)
              ├──► BCM C3  Pin 5  (ckt 1551, GND)
              ├──► BCM C4  Pin 9  (ckt 50,   GND relays)
              ├──► ECM C2  Pin 1  (ckt 451,  GND)
              ├──► ECM C2  Pin 2  (ckt 451,  GND)
              ├──► ECM C2  Pin 4  (ckt 451,  GND)
              ├──► ESP32   GND
              └──► TJA1054 CANL (GND obligatorio)
```

### Señales Chapa → BCM (cable 18-20 AWG)

```
Chapa Pin 1 (IGN1)         ───► BCM C1  Pin 14 (PK,  ckt 3)
Chapa Pin 2 (ACC)          ───► BCM C1  Pin 21 (BN,  ckt 4)
Chapa Pin 4 (Off/Run/Crank)───► BCM C1  Pin 2  (WH,  ckt 1390)
Chapa Pin 5 (Key Resistor) ───► BCM C1  Pin 3  (GY,  ckt 1884)
```

### Señales BCM → ECM (cable 18-20 AWG)

```
BCM C4  Pin 19 (ACC OUT,  ckt 4)    ───► ECM C2  Pin 41 (ACC Wake)
BCM C4  Pin 21 (IGN1 OUT, ckt 1439) ───► ECM C2  Pin 54 (IGN1, ckt 439)
```

### IGN1 Directo a ECM (cuando chapa en RUN/START)

```
En el vehículo esto viene de la fusiblera. En bench:
BCM C4  Pin 21 (ckt 1439) ──┬──► ECM C2 Pin 54 (ckt 439)
                             └──► ECM C2 Pin 5  (ckt 5290)
   ó alternativamente:
+12V directo ──────────────────► ECM C2 Pin 5 (ckt 5290)
   (cuando quieres forzar IGN1 sin depender del BCM)
```

### Bus GMLAN HS (cable twisted pair, 120Ω terminación)

```
                   ┌─── BCM C3 Pin 8/16 (TN/BK, ckt 2500)
GMLAN HS+ (CAN-H) ┤─── ECM C2 Pin 42   (TN/BK, ckt 2500)
                   └─── ESP32 MCP2515 CAN-H

                   ┌─── BCM C3 Pin 9/17 (TN,    ckt 2501)
GMLAN HS- (CAN-L)  ┤─── ECM C2 Pin 55   (TN,    ckt 2501)
                   └─── ESP32 MCP2515 CAN-L

   Terminación: 120Ω entre CAN-H y CAN-L en cada extremo del bus
```

### Bus SWCAN Low Speed (cable single wire)

```
SWCAN (ckt 5060) ──┬──► BCM C3 Pin 10 (D-GN, ckt 5060)
                   └──► ESP32 TJA1054T CANH
```

---

## 8. FLUJO DE ENERGÍA — Paso a Paso

```
                    ┌─────────────────────────────────────────────────┐
                    │           SECUENCIA DE ENCENDIDO                │
                    └─────────────────────────────────────────────────┘

    ┌──── PASO 1: Conectar batería ──────────────────────────────────────┐
    │                                                                     │
    │  BATERÍA +12V ──► BCM C3 p2,p3 + BCM C2 p2 + BCM C4 p1-4,p10     │
    │  BATERÍA GND  ──► BCM C3 p1,p5 + BCM C4 p9                        │
    │                                                                     │
    │  Resultado: BCM se enciende, entra en modo SLEEP/OFF               │
    │             BCM tiene +12V permanente para despertar               │
    └────────────────────────────────────────────────────────────────────┘
                                    │
                                    ▼
    ┌──── PASO 2: Girar chapa a ACC ─────────────────────────────────────┐
    │                                                                     │
    │  Chapa Pin 3 ──► Pin 2  (conecta B+ a ACC)                        │
    │  BCM C1 Pin 21 recibe +12V                                         │
    │                                                                     │
    │  Resultado: BCM detecta modo ACCESSORY                              │
    │             BCM activa salida ACC (C4 Pin 19) ──► ECM C2 Pin 41    │
    │             ECM se DESPIERTA (wake-up por Accessory Voltage)       │
    │             BCM broadcast Power Mode = ACC por GMLAN               │
    └────────────────────────────────────────────────────────────────────┘
                                    │
                                    ▼
    ┌──── PASO 3: Girar chapa a RUN ─────────────────────────────────────┐
    │                                                                     │
    │  Chapa Pin 3 ──► Pin 1  (conecta B+ a IGN1)                       │
    │  Chapa Pin 3 ──► Pin 2  (mantiene B+ a ACC)                       │
    │  Chapa Pin 5 ──► Pin 4  (conecta Key Res a Off/Run/Crank, <5Ω)   │
    │                                                                     │
    │  BCM C1 recibe: Pin 14 = HIGH, Pin 21 = HIGH, Pin 2 = HIGH        │
    │                                                                     │
    │  Resultado: BCM detecta modo RUN                                    │
    │             BCM activa relay IGN1 interno                           │
    │             BCM C4 Pin 21 ──► +12V (ckt 1439) ──► ECM Pin 54      │
    │             BCM C4 Pin 19 ──► +12V (ckt 4)    ──► ECM Pin 41      │
    │             ECM recibe IGN1 + ACC = modo RUN completo              │
    │             BCM broadcast Power Mode = RUN por GMLAN               │
    └────────────────────────────────────────────────────────────────────┘
                                    │
                                    ▼
    ┌──── PASO 4: Girar chapa a START ───────────────────────────────────┐
    │                                                                     │
    │  Chapa Pin 3 ──► Pin 1  (mantiene B+ a IGN1)                      │
    │  Chapa Pin 3 ──/  Pin 2  (DESCONECTA ACC)                         │
    │  Chapa Pin 5 ──► Pin 4  (conecta via R=1300Ω — señal CRANK)      │
    │                                                                     │
    │  BCM C1 recibe: Pin 14 = HIGH, Pin 21 = LOW, Pin 2 = 1300Ω       │
    │                                                                     │
    │  Resultado: BCM detecta modo CRANK                                  │
    │             BCM activa señal de arranque                            │
    │             ECM activa Starter Relay (Pin 57, ckt 447)             │
    │             ¡MOTOR ARRANCA! (en bench: sin motor, solo señal)      │
    └────────────────────────────────────────────────────────────────────┘
```

---

## 9. CHECKLIST RÁPIDO ANTES DE ENERGIZAR

```
□  Verificar con multímetro la resistencia de la chapa (tabla Sección 1)
□  Verificar que NO hay cortocircuito entre +12V y GND
□  Conectar TODOS los GND antes de conectar +12V
□  Conectar +12V a BCM C3, C2, C4 (alimentación permanente)
□  Conectar +12V a ECM C2 Pin 56 (bypass Main Relay)
□  Conectar cables chapa ──► BCM C1
□  Conectar cables BCM C4 ──► ECM C2 (ACC y IGN1)
□  Conectar bus GMLAN HS entre BCM C3, ECM C2, y ESP32 MCP2515
□  Conectar SWCAN entre BCM C3 Pin 10 y ESP32 TJA1054T
□  TJA1054T CANL ──► GND (obligatorio)
□  Verificar terminación 120Ω en bus GMLAN HS
□  ESP32 alimentado por USB (GND compartido con bench)
□  Chapa en OFF antes de energizar
□  Encender fuente 12V
□  Verificar consumo (BCM en sleep ~50mA, normal)
□  Girar chapa a RUN — verificar que BCM y ECM despiertan
```

---

## 10. NOTAS IMPORTANTES

1. **Engine Main Relay**: En el vehículo, la ECM controla su propio relay de
   alimentación principal (Pin 58 → relay → Pin 56). En bench, conecta +12V
   directo a Pin 56 para bypass.

2. **Fusiblera**: En el vehículo hay fusibles entre el BCM y la ECM. En bench,
   si conectas directamente BCM → ECM, pon un fusible de 15A en línea.

3. **Immobilizer**: El TDM (Theft Deterrent Module) comunica con la ECM vía
   BCM (gateway GMLAN HS ↔ LS). Sin TDM, la ECM podría no autorizar arranque.
   Para bench de comunicación CAN, esto no afecta.
----------------------------------
4. **SWCAN 10V Wake**: El bus SWCAN usa pulsos de +10V para despertar módulos.
   Con IGN ON, el BCM envía este pulso. El TJA1054T debe estar en modo NORMAL
   o HIGH_VOLTAGE para recibirlos.

5. **Consumo aproximado en bench**:
   - BCM sleep: ~50 mA
   - BCM RUN: ~200-500 mA (dependiendo de cargas)
   - ECM idle (sin motor): ~500 mA - 1A
   - Total bench: ~1-2A (usar fuente de al menos 5A)

6. **Colores de cables de referencia** (manual GM/Suzuki):
   ```
   RD/WH = Rojo/Blanco   → +12V Battery
   BK/WH = Negro/Blanco   → Ground
   BK    = Negro           → Ground
   PK    = Rosa            → Ignition 1
   BN    = Café/Marrón     → Accessory
   WH    = Blanco          → Off/Run/Crank
   GY    = Gris            → Key Resistor
   TN/BK = Tostado/Negro   → GMLAN HS+
   TN    = Tostado          → GMLAN HS-
   D-GN  = Verde oscuro     → SWCAN Low Speed
   ```

---

## 11. PRUEBA CON LEDs — Simulación de Starter Motor y Fuel Pump

> **Objetivo**: Verificar que la secuencia CHAPA → BCM → ECM funciona
> correctamente usando LEDs como indicadores visuales, SIN necesitar
> motor, bomba de gasolina ni relays externos.

### Principio de Funcionamiento

La ECM tiene **salidas LOW-SIDE** (proporciona GND cuando activa).
Esto significa que el pin normalmente está "flotante/alto" y cuando la
ECM quiere activar algo, **conecta el pin a GND internamente**.

```
    SALIDA INACTIVA:  Pin ECM = flotante (~12V por pull-up del relay)
    SALIDA ACTIVA:    Pin ECM = GND (0V) ← ECM cierra switch interno a masa
```

Por lo tanto, los LEDs se conectan entre **+12V** y el **pin de la ECM**:
cuando la ECM activa la salida (GND), el LED se enciende.

### Pines de Salida de la ECM (Conector C2)

```
┌──────────────────────────────────────────────────────────────────┐
│              ECM C2 — SALIDAS DE CONTROL (para LEDs)            │
├──────┬────────┬───────┬──────────────────────────────────────────┤
│ Pin  │ Color  │ Ckt   │ Función                                  │
├──────┼────────┼───────┼──────────────────────────────────────────┤
│  57  │ YE     │  447  │ ★ Starter Relay Control (LED ROJO)      │
│  58  │ BN     │ 5069  │ ★ Engine Main Relay Control (LED VERDE) │
└──────┴────────┴───────┴──────────────────────────────────────────┘
```

> **NOTA sobre Fuel Pump**: En la Suzuki XL7 2009, la bomba de
> gasolina (fuel pump) es controlada por la ECM a través del
> **conector C1** (96 pines), NO desde C2. Para probar la fuel pump
> con LED, necesitas el pin de C1 (ver sección 11.3 abajo).
> Sin embargo, el **Engine Main Relay (Pin 58)** es un excelente
> indicador: si la ECM activa el Main Relay, significa que la ECM
> está viva y LISTA para arrancar — la fuel pump se activa
> simultáneamente en la secuencia normal.

---

### 11.1 Diagrama de Conexión de LEDs

```
    MATERIALES NECESARIOS:
    ─────────────────────
    • 1x LED Rojo  (Starter Motor)     — 5mm estándar
    • 1x LED Verde (Engine Main Relay)  — 5mm estándar
    • 1x LED Amarillo (Fuel Pump, opcional) — 5mm estándar
    • 3x Resistencia 1kΩ (1/4W)
    • Cable dupont o 22AWG
```

```
═══════════════════════════════════════════════════════════════════════
                CABLEADO DE LEDs INDICADORES EN BENCH
═══════════════════════════════════════════════════════════════════════

                        +12V (desde fuente)
                            │
                ┌───────────┼───────────┐
                │           │           │
              ┌─┴─┐      ┌─┴─┐      ┌──┴──┐
              │1kΩ│      │1kΩ│      │ 1kΩ │  ← Resistencias limitadoras
              └─┬─┘      └─┬─┘      └──┬──┘
                │           │           │
              ┌─┴─┐      ┌─┴─┐      ┌──┴──┐
              │ ▼ │      │ ▼ │      │  ▼  │  ← LEDs (ánodo arriba)
              │LED│      │LED│      │ LED │
              │ROJ│      │VER│      │ AMA │
              └─┬─┘      └─┬─┘      └──┬──┘
                │           │           │
         (cátodo)     (cátodo)     (cátodo)
                │           │           │
                │           │           │
    ┌───────────┼───────────┼───────────┼────────────────────┐
    │    ECM    │           │           │                     │
    │   ┌───────┴──┐  ┌────┴───┐  ┌────┴───┐                │
    │   │ Pin 57   │  │ Pin 58 │  │ C1 FP  │                │
    │   │ STARTER  │  │ MAIN   │  │ FUEL   │                │
    │   │ RELAY    │  │ RELAY  │  │ PUMP   │                │
    │   │ (YE 447) │  │(BN5069)│  │(ver 👇)│                │
    │   └──────────┘  └────────┘  └────────┘                │
    │        ↓              ↓           ↓                    │
    │   Cuando ECM     Cuando ECM   Cuando ECM              │
    │   comanda        se auto-     activa bomba             │
    │   ARRANQUE →     enciende →   gasolina →              │
    │   pin = GND      pin = GND    pin = GND               │
    │   LED ON ★       LED ON ★     LED ON ★                │
    └────────────────────────────────────────────────────────┘
```

### 11.2 Conexión Detallada Pin a Pin

```
═══════════════════════════════════════════════════════════════
  LED ROJO — STARTER MOTOR RELAY
═══════════════════════════════════════════════════════════════

  +12V fuente ──── R(1kΩ) ──── LED ROJO (A→K) ──── ECM C2 Pin 57

  Interpretación:
    LED APAGADO = ECM no comanda arranque (normal en RUN)
    LED ENCENDIDO = ECM está comandando el starter motor
                    (solo durante CRANK / START)

═══════════════════════════════════════════════════════════════
  LED VERDE — ENGINE MAIN RELAY (auto-alimentación ECM)
═══════════════════════════════════════════════════════════════

  +12V fuente ──── R(1kΩ) ──── LED VERDE (A→K) ──── ECM C2 Pin 58

  Interpretación:
    LED APAGADO = ECM dormida / no inicializada
    LED ENCENDIDO = ECM viva, se auto-alimenta
                    (se enciende ~1 seg después de IGN ON)
                    ★ Si este LED enciende = ECM FUNCIONAL

═══════════════════════════════════════════════════════════════
  LED AMARILLO — FUEL PUMP (requiere ECM C1)
═══════════════════════════════════════════════════════════════

  +12V fuente ──── R(1kΩ) ──── LED AMARILLO (A→K) ──── ECM C1 Pin ?

  En la XL7 2009, el control de fuel pump está en el conector C1
  (96 pines). El pin típico en plataforma GM Theta/J-body es:
    • ECM C1 Pin 36 o Pin 50 (ckt 465 — Fuel Pump Relay Control)
    • Verificar con manual de servicio sección 1A - Engine

  ► ALTERNATIVA SIN C1: Usar el LED VERDE del Main Relay (Pin 58)
    como indicador equivalente — si la ECM activa el Main Relay,
    la fuel pump se activa dentro de la misma secuencia.
```

---

### 11.3 Secuencia Esperada con LEDs (paso a paso)

```
═══════════════════════════════════════════════════════════════════
          SECUENCIA DE PRUEBA — QUÉ ESPERAR EN CADA PASO
═══════════════════════════════════════════════════════════════════

┌─── PASO 0: Todo desconectado ────────────────────────────────┐
│                                                               │
│  LED ROJO (Starter):     ○ APAGADO                           │
│  LED VERDE (Main Relay): ○ APAGADO                           │
│                                                               │
└───────────────────────────────────────────────────────────────┘
                          │
                          ▼
┌─── PASO 1: Conectar batería (+12V al bench) ─────────────────┐
│                                                               │
│  LED ROJO (Starter):     ○ APAGADO                           │
│  LED VERDE (Main Relay): ○ APAGADO                           │
│                                                               │
│  Estado: BCM recibe B+, entra en SLEEP (~50mA)               │
│          ECM sin IGN = dormida                                │
└───────────────────────────────────────────────────────────────┘
                          │
                          ▼
┌─── PASO 2: Chapa a ACC ──────────────────────────────────────┐
│  (Puente: +12V → Chapa Pin 2)                                │
│                                                               │
│  LED ROJO (Starter):     ○ APAGADO                           │
│  LED VERDE (Main Relay): ○ APAGADO                           │
│                                                               │
│  Estado: BCM detecta ACC, envía wake a ECM (Pin 41)          │
│          ECM se despierta pero NO activa Main Relay aún      │
└───────────────────────────────────────────────────────────────┘
                          │
                          ▼
┌─── PASO 3: Chapa a RUN ──────────────────────────────────────┐
│  (Puente: +12V → Pin 1 + +12V → Pin 2 + Pin5 ↔ Pin4)       │
│                                                               │
│  LED ROJO (Starter):     ○ APAGADO                           │
│  LED VERDE (Main Relay): ★ ENCENDIDO (~1-2 seg después)     │
│                                                               │
│  Estado: BCM detecta RUN, envía IGN1 + ACC a ECM             │
│          ECM inicializa, activa Main Relay (Pin 58 = GND)    │
│          ► LED VERDE = ECM VIVA Y FUNCIONAL                  │
│                                                               │
│  ⚠ Si LED VERDE NO enciende después de 3 seg:               │
│     → Verificar +12V en ECM Pin 5 y Pin 54                  │
│     → Verificar GND en ECM Pin 1,2,4                        │
│     → Verificar que BCM envía IGN1 por C4 Pin 21            │
│                                                               │
│  NOTA: La fuel pump también se activa aquí por ~2 segundos   │
│  (prime) — si tuvieras el LED amarillo, parpadearía 2 seg    │
└───────────────────────────────────────────────────────────────┘
                          │
                          ▼
┌─── PASO 4: Chapa a START ─────────────────────────────────────┐
│  (Puente: +12V → Pin 1 + R(1300Ω) entre Pin5 y Pin4)        │
│  (QUITAR puente de Pin 2 — ACC se desconecta en START)       │
│                                                               │
│  LED ROJO (Starter):     ★ ENCENDIDO (mientras mantienes)    │
│  LED VERDE (Main Relay): ★ ENCENDIDO (se mantiene)           │
│                                                               │
│  Estado: BCM detecta CRANK (R=1300Ω en Pin 2 C1)            │
│          ECM recibe comando de arranque via GMLAN             │
│          ECM activa Starter Relay (Pin 57 = GND)             │
│          ► LED ROJO = ECM COMANDA ARRANQUE                   │
│                                                               │
│  ⚠ IMPORTANTE — Condiciones para que LED ROJO encienda:      │
│     1. ECM debe tener VIN programado (no 0xFF)               │
│     2. Immobilizer (VTD) debe estar deshabilitado o OK       │
│     3. ECM no debe tener DTCs críticos que bloqueen start    │
│     4. BCM debe enviar señal CRANK correcta por GMLAN        │
│                                                               │
│  ⚠ Si LED ROJO NO enciende:                                  │
│     → PROBABLE: VTD activo / VIN sin programar               │
│     → Usar ESP32: {"cmd":"reveng_vtd_disable"}               │
│     → Luego:     {"cmd":"uds_write_vin_ecm","vin":"..."}    │
│     → Re-intentar START                                       │
└───────────────────────────────────────────────────────────────┘
                          │
                          ▼
┌─── PASO 5: Soltar chapa (vuelve a RUN) ──────────────────────┐
│  (Quitar puente START, restablecer puentes RUN)              │
│                                                               │
│  LED ROJO (Starter):     ○ APAGADO (deja de cranquear)       │
│  LED VERDE (Main Relay): ★ ENCENDIDO (ECM sigue viva)       │
│                                                               │
│  Estado: En vehículo real, motor ya estaría corriendo        │
│          En bench: ECM queda en modo RUN sin motor           │
│          Puede generar DTCs por falta de sensores            │
└───────────────────────────────────────────────────────────────┘
```

---

### 11.4 Diagrama de Cableado Completo con LEDs

```
═══════════════════════════════════════════════════════════════════════
           BENCH COMPLETO CON LEDs INDICADORES
═══════════════════════════════════════════════════════════════════════

    BATERÍA / FUENTE 12V (mín 5A)
    (+) ─────────────────────────────────────────────────────┐
    (-) ──────────────────────────────────────────────────┐  │
                                                          │  │
     ┌────────────────────────────────────────────────────┼──┼──────┐
     │                                                    │  │      │
     │  ╔═══════════╗        ╔═══════════════════════╗    │  │      │
     │  ║  CHAPA    ║        ║       B C M           ║    │  │      │
     │  ║  5 PINES  ║        ║                       ║    │  │      │
     │  ╠═══════════╣        ╠═══════════════════════╣    │  │      │
     │  ║ 3←── +12V ╫────────╫── C3 p2,p3 ←── +12V  ╫────┼──┘      │
     │  ║ 1──► IGN1 ╫────────╫──► C1 p14 (IGN1)     ║    │         │
     │  ║ 2──► ACC  ╫────────╫──► C1 p21 (ACC)      ║    │         │
     │  ║ 5──► KEY  ╫────────╫──► C1 p3  (Key Res)  ║    │         │
     │  ║ 4──► CRNK ╫────────╫──► C1 p2  (Run/Crnk) ║    │         │
     │  ╚═══════════╝        ║                       ║    │         │
     │                       ║   C3 p1,p5 ←── GND   ╫────┘         │
     │                       ║   C4 p9    ←── GND   ╫────┘         │
     │                       ║   C4 p1-4,10 ← +12V  ╫──── +12V    │
     │                       ║                       ║              │
     │                       ║   C4 p19 (ACC OUT) ───╫───┐         │
     │                       ║   C4 p21 (IGN1 OUT)───╫──┐│         │
     │                       ║                       ║  ││         │
     │                       ║   C3 p8/9  GMLAN HS ──╫──┼┼── ┐    │
     │                       ║   C3 p10   SWCAN   ───╫──┼┼── ┤    │
     │                       ╚═══════════════════════╝  ││   │    │
     │                                                   ││   │    │
     │  ╔════════════════════════════════════════════╗   ││   │    │
     │  ║              E C M                         ║   ││   │    │
     │  ╠════════════════════════════════════════════╣   ││   │    │
     │  ║  C2 Pin  1,2,4 ◄── GND                    ║   ││   │    │
     │  ║  C2 Pin  56    ◄── +12V directo            ║   ││   │    │
     │  ║  C2 Pin  41    ◄── ACC Wake  ◄─────────────╫───┘│   │    │
     │  ║  C2 Pin  5,54  ◄── IGN1     ◄─────────────╫────┘   │    │
     │  ║  C2 Pin  42/55 ◄──► GMLAN HS ◄────────────╫────────┘    │
     │  ║                                            ║              │
     │  ║  ┌────────────────────────────────────┐    ║              │
     │  ║  │  ★ SALIDAS CON LEDs INDICADORES ★  │    ║              │
     │  ║  │                                    │    ║              │
     │  ║  │  Pin 57 (Starter) ──────────┐      │    ║              │
     │  ║  │  Pin 58 (Main Relay) ───┐   │      │    ║              │
     │  ║  └─────────────────────────┼───┼──────┘    ║              │
     │  ╚════════════════════════════╪═══╪═══════════╝              │
     │                               │   │                          │
     │    ┌──────────────────────────┘   │                          │
     │    │    ┌─────────────────────────┘                          │
     │    │    │                                                    │
     │    │    │  ╔══════════════════════════════════════════╗      │
     │    │    │  ║         PANEL DE LEDs                    ║      │
     │    │    │  ╠══════════════════════════════════════════╣      │
     │    │    │  ║                                          ║      │
     │    │    │  ║            +12V                          ║      │
     │    │    │  ║             │                            ║      │
     │    │    │  ║      ┌──── ┤ ────┐                      ║      │
     │    │    │  ║      │     │     │                      ║      │
     │    │    │  ║    [1kΩ] [1kΩ] [1kΩ]                   ║      │
     │    │    │  ║      │     │     │                      ║      │
     │    │    │  ║    [LED]  [LED] [LED]                   ║      │
     │    │    │  ║    VERDE  ROJO  AMAR                    ║      │
     │    │    │  ║      │     │     │                      ║      │
     │    │    └──╫──────┘     │     │                      ║      │
     │    └───────╫────────────┘     │                      ║      │
     │            ║                  │  (solo si tienes     ║      │
     │            ║                  │   ECM C1 conectado)  ║      │
     │            ╚══════════════════╪══════════════════════╝      │
     │                               │                              │
     │                          (ECM C1 FP pin)                    │
     └──────────────────────────────────────────────────────────────┘

    LEYENDA:
    ════════
    LED VERDE  → ECM Main Relay (Pin 58) = ECM VIVA
    LED ROJO   → Starter Motor  (Pin 57) = ARRANCANDO
    LED AMARILLO → Fuel Pump (ECM C1)    = BOMBA GASOLINA (opcional)
```

---

### 11.5 Tabla Resumen — Estado de LEDs por Posición de Chapa

```
┌────────────────┬───────────────┬───────────────┬──────────────────────┐
│ Posición Chapa │  LED VERDE    │  LED ROJO     │  Significado         │
│                │ (Main Relay)  │ (Starter)     │                      │
├────────────────┼───────────────┼───────────────┼──────────────────────┤
│ OFF            │  ○ Apagado    │  ○ Apagado    │ Todo dormido         │
│ ACC            │  ○ Apagado    │  ○ Apagado    │ BCM wake, ECM sleep  │
│ RUN (IGN ON)   │  ★ ENCENDIDO  │  ○ Apagado    │ ECM viva, Main OK   │
│ START (CRANK)  │  ★ ENCENDIDO  │  ★ ENCENDIDO  │ ¡MOTOR ARRANCANDO!  │
│ Vuelve a RUN   │  ★ ENCENDIDO  │  ○ Apagado    │ Motor "corriendo"   │
│ OFF            │  ○ (apaga 3s) │  ○ Apagado    │ ECM shutdown         │
└────────────────┴───────────────┴───────────────┴──────────────────────┘

  ⚠ Si en START el LED ROJO NO enciende pero el VERDE sí:
     → La ECM está viva pero NO autoriza arranque
     → Causa probable: VTD (antirrobo) activo
     → Solución: Deshabilitar VTD via ESP32 o programar VIN
```

---

### 11.6 Lista de Materiales para Panel de LEDs

```
┌────┬────────────────────────────────┬──────────┬──────────────┐
│ #  │ Componente                     │ Cantidad │ Nota         │
├────┼────────────────────────────────┼──────────┼──────────────┤
│ 1  │ LED Rojo 5mm (Starter)        │    1     │ 2V, 20mA     │
│ 2  │ LED Verde 5mm (Main Relay)    │    1     │ 2.2V, 20mA   │
│ 3  │ LED Amarillo 5mm (Fuel Pump)  │    1     │ Opcional      │
│ 4  │ Resistencia 1kΩ 1/4W          │    3     │ ~10mA por LED │
│ 5  │ Cable dupont o 22AWG          │  ~30cm   │ 3 colores     │
│ 6  │ Protoboard pequeña (opcional) │    1     │ Para montar   │
└────┴────────────────────────────────┴──────────┴──────────────┘

  Cálculo de resistencia:
  R = (Vsupply - Vled) / Iled = (12V - 2V) / 10mA = 1000Ω = 1kΩ
  Potencia: P = I² × R = 0.01² × 1000 = 0.1W → 1/4W sobra
```

---

### 11.7 Troubleshooting con LEDs

```
┌───────────────────────────────────────────────────────────────────┐
│              DIAGNÓSTICO RÁPIDO POR ESTADO DE LEDs               │
├───────────────────────────────────────────────────────────────────┤
│                                                                   │
│  ● VERDE OFF + ROJO OFF (en RUN):                                │
│    → ECM no recibe alimentación o IGN1                           │
│    → Verificar: ECM C2 Pin 5,54 = +12V con multímetro           │
│    → Verificar: ECM C2 Pin 56 = +12V (B+ directo)               │
│    → Verificar: ECM C2 Pin 1,2,4 = GND                          │
│    → Verificar: BCM C4 Pin 21 tiene +12V (IGN1 OUT)             │
│                                                                   │
│  ● VERDE ON + ROJO OFF (en START):                               │
│    → ECM viva pero NO autoriza arranque                          │
│    → Causa 1: VTD (antirrobo) no ha validado llave              │
│      Solución: ESP32 → {"cmd":"reveng_vtd_disable"}             │
│    → Causa 2: VIN no programado (0xFF×17)                        │
│      Solución: ESP32 → {"cmd":"uds_write_vin_ecm","vin":"..."}  │
│    → Causa 3: DTCs críticos bloquean arranque                    │
│      Solución: ESP32 → {"cmd":"uds_clear_dtc","canhs":true}     │
│    → Causa 4: BCM no envía señal CRANK por GMLAN                │
│      Verificar: Chapa Pin 5 → Pin 4 con R=1300Ω                │
│                                                                   │
│  ● VERDE PARPADEA (en RUN):                                      │
│    → ECM está en ciclo de reset                                  │
│    → Verificar alimentación estable (no caídas de voltaje)       │
│    → Fuente debe soportar picos de 2A                            │
│                                                                   │
│  ● VERDE ON + ROJO ON (permanente, no solo en START):            │
│    → Pin 57 cortocircuito a GND                                  │
│    → Verificar cableado del LED rojo                             │
│                                                                   │
│  ● AMBOS ON al conectar batería (sin chapa):                     │
│    → Cortocircuito en cableado, DESCONECTAR INMEDIATAMENTE       │
│                                                                   │
└───────────────────────────────────────────────────────────────────┘
```
