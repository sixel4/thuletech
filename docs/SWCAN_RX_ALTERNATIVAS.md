# SWCAN RX — ALTERNATIVAS DE CAPTURA

## 🔴 PROBLEMA ACTUAL

**SÍNTOMA**: ESP32 NO recibe frames por SWCAN desde que se cambió a TWAI
- Antes (V7): Usaba GPIO16 + bitbanging + Serial1 → **FUNCIONABA**
- Ahora: Usa GPIO15 + TWAI → **NO FUNCIONA**

**ROOT CAUSE**:
1. **GPIO15 problemático**: Puede estar en conflicto con bootloader/strapping
2. **TWAI muy estricto**: Rechaza frames que no cumplen timing CAN exacto
3. **TJA1054T timing**: Single-wire CAN tiene variaciones que TWAI no tolera

---

## ✅ ALTERNATIVA 1: VOLVER A GPIO16 + TWAI

### Ventajas:
- GPIO16 más estable (V7 lo usaba con éxito)
- Mantiene TWAI para TX (que funciona)
- Cambio mínimo

### Implementación:
```cpp
// En GPIO_CONFIGURATION.h
struct SWCANPins {
    int tx   = 17;   // TX OK (no cambiar)
    int rx   = 16;   // ← CAMBIAR de 15 a 16
    int stb  = 7;
    int en   = 42;
    int wake = 4;
    int err  = 5;
};
```

### Riesgos:
- Si TWAI sigue rechazando frames (timing), no resuelve el problema

---

## ✅ ALTERNATIVA 2: MODO HÍBRIDO (TWAI TX + BITBANGING RX)

### Ventajas:
- TWAI solo para TX (que funciona)
- RX por muestreo directo GPIO (como V7)
- Máxima compatibilidad

### Implementación:
```cpp
// Opción A: Task dedicada para RX
void swcanRxTask(void* param) {
    while(1) {
        int state = gpio_get_level(GPIO_NUM_15);
        // Decodificar bit por bit (código de V7)
        vTaskDelay(pdMS_TO_TICKS(1));  // Sample cada 1ms
    }
}

// Opción B: Polling en loop principal
void loop() {
    static uint32_t lastSample = 0;
    if (micros() - lastSample >= 10) {  // 10µs como V7
        lastSample = micros();
        int state = gpio_get_level(GPIO_NUM_15);
        // Acumular bits y reconstruir frame
    }
}
```

### Riesgos:
- Complejidad: 2 sistemas diferentes (TWAI TX, manual RX)
- CPU usage: Muestreo cada 10µs consume recursos

---

## ✅ ALTERNATIVA 3: SNIFFER MODE (SOLO ESCUCHA, SIN ACK)

### Ventajas:
- TWAI en modo "listen-only" ultra-permisivo
- No intenta ACK (evita bus-off)
- Captura TODO, incluso frames malformados

### Implementación:
```cpp
// En SWCAN_Driver.cpp::begin()
twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(
    (gpio_num_t)pins_.tx,
    (gpio_num_t)pins_.rx,
    TWAI_MODE_LISTEN_ONLY  // ← CAMBIAR de NO_ACK a LISTEN_ONLY
);

// Deshabilitar TODAS las alertas (ultra-permisivo)
g_config.alerts_enabled = 0;

// Triple sampling para mayor tolerancia
twai_timing_config_t t_config = {
    .brp = 120,
    .tseg_1 = 15,
    .tseg_2 = 4,
    .sjw = 3,
    .triple_sampling = true  // ← HABILITAR (antes false)
};
```

### Riesgos:
- Si el problema es hardware (GPIO15 stuck), no ayuda

---

## ✅ ALTERNATIVA 4: DUAL GPIO (15+16 SIMULTÁNEOS)

### Ventajas:
- Prueba ambos GPIOs a la vez
- Detecta cuál recibe datos
- Diagnóstico definitivo

### Implementación:
```cpp
// Configurar GPIO16 como RX alternativo
gpio_set_direction(GPIO_NUM_16, GPIO_MODE_INPUT);
gpio_set_pull_mode(GPIO_NUM_16, GPIO_PULLUP_ONLY);

// Leer ambos en loop
int rx15 = gpio_get_level(GPIO_NUM_15);
int rx16 = gpio_get_level(GPIO_NUM_16);
Serial.printf("[SWCAN] RX: GPIO15=%d GPIO16=%d\n", rx15, rx16);
```

---

## 🎯 RECOMENDACIÓN: PLAN DE ATAQUE

### FASE 1: DIAGNÓSTICO (5 min)
1. Implementar **ALT 4** (dual GPIO logging)
2. Monitorear Serial al recibir frame SWCAN conocido
3. **Si GPIO16 muestra actividad y GPIO15 NO** → problema es GPIO15

### FASE 2: FIX RÁPIDO (10 min)
4. Implementar **ALT 1** (cambiar a GPIO16 en TWAI)
5. Recompilar y probar
6. **Si funciona** → problema resuelto

### FASE 3: FIX ROBUSTO (si ALT 1 falla, 30 min)
7. Implementar **ALT 3** (LISTEN_ONLY + triple_sampling)
8. Si sigue sin funcionar → implementar **ALT 2** (híbrido)

---

## 📊 TABLA COMPARATIVA

| Método            | Complejidad | CPU    | Tolerancia | Éxito V7 |
|-------------------|-------------|--------|------------|----------|
| GPIO16 + TWAI     | Baja ⭐     | Baja   | Media      | ✅ Sí    |
| Híbrido TX/RX     | Alta ⭐⭐⭐  | Alta   | Máxima     | ✅ Sí    |
| LISTEN_ONLY       | Baja ⭐     | Baja   | Alta       | ❓ -     |
| Dual GPIO diag    | Baja ⭐     | Baja   | -          | ❓ -     |
| TWAI actual       | Baja ⭐     | Baja   | Baja       | ❌ No    |

---

## 🔧 CÓDIGO LISTO PARA IMPLEMENTAR

Ver archivos adjuntos:
- `SWCAN_GPIO16.patch` — Cambio rápido a GPIO16
- `SWCAN_LISTEN_ONLY.patch` — Modo sniffer ultra-permisivo
- `SWCAN_HYBRID_RX.cpp` — RX por bitbanging (copia de V7)
