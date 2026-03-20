# 🔧 GUÍA RÁPIDA: PROBAR CONFIGURACIONES SWCAN RX

## 🎯 PROBLEMA
GPIO15 (SWCAN RX) no recibe frames con TWAI, aunque antes funcionaba con GPIO16+bitbanging.
GPIO16 NO se puede usar porque causa conflictos con PSRAM.

## ✅ SOLUCIÓN: 3 CONFIGURACIONES PARA PROBAR

Abre `include/GPIO_CONFIGURATION.h` y **descomenta UNA** de estas líneas:

### 📍 **OPCIÓN 1: LISTEN_ONLY (RECOMENDADO - PROBAR PRIMERO)**
```cpp
#define SWCAN_RX_MODE_LISTEN_ONLY    // TWAI listen-only ultra-permisivo
//#define SWCAN_RX_MODE_BITBANG        // RX por muestreo directo GPIO (como V7)
//#define SWCAN_RX_MODE_RELAXED_TIMING // TWAI con timing más tolerante
```

**Qué hace:**
- TWAI en modo SOLO LECTURA (no transmite ACK)
- No entra en BUS_OFF si hay errores
- Captura TODO incluso frames malformados
- Cola RX grande (128 frames vs 64)
- Sin alertas de error

**Cuándo usar:** Si el problema es que TWAI rechaza frames por timing imperfecto del TJA1054T

---

### 📍 **OPCIÓN 2: RELAXED_TIMING**
```cpp
//#define SWCAN_RX_MODE_LISTEN_ONLY    
//#define SWCAN_RX_MODE_BITBANG        
#define SWCAN_RX_MODE_RELAXED_TIMING // TWAI con timing más tolerante
```

**Qué hace:**
- Triple sampling activado (muestrea cada bit 3 veces)
- SJW aumentado de 3 a 4 (mayor tolerancia a variaciones)
- Mantiene transmisión (NO_ACK mode)

**Cuándo usar:** Si LISTEN_ONLY no ayuda, pero sospechas que el problema es timing

---

### 📍 **OPCIÓN 3: NINGUNA (MODO ORIGINAL)**
```cpp
//#define SWCAN_RX_MODE_LISTEN_ONLY    
//#define SWCAN_RX_MODE_BITBANG        
//#define SWCAN_RX_MODE_RELAXED_TIMING
```

**Qué hace:**
- Configuración actual (NO_ACK sin triple sampling)

**Cuándo usar:** Baseline para comparar

---

## 🚀 PROCEDIMIENTO DE PRUEBA

### PASO 1: Configurar GPIO_CONFIGURATION.h
```bash
nano include/GPIO_CONFIGURATION.h
# Descomentar #define SWCAN_RX_MODE_LISTEN_ONLY
```

### PASO 2: Compilar
```bash
bash pio.sh build
```

**Verificar en output:**
```
[SWCAN] CONFIG: LISTEN_ONLY mode (ultra-permisivo)
[SWCAN] TIMING: Standard (no triple sampling)
```

### PASO 3: Subir firmware
```bash
bash pio.sh upload
```

### PASO 4: Monitorear Serial
```bash
bash pio.sh monitor
```

**Buscar:**
```
[SWCAN] TJA1054T reset: STB cycle done, ERR=LOW (normal en single-wire)
[SWCAN] CONFIG: LISTEN_ONLY mode (ultra-permisivo)  ← CONFIRMA MODO
[SWCAN] GPIO15 RX REAL activo — escuchando bus SWCAN
```

### PASO 5: Activar bus SWCAN
- Enciende BCM con IGN ON
- El BCM debería transmitir frames periódicos en SWCAN
- Busca en Serial Monitor:
  ```
  [SWCAN] RX: 0x1F1 ...  ← ÉXITO
  [SUZUKI TDM] [SW RX] ← 0x1F9 ...  ← ÉXITO
  ```

### PASO 6: Si NO funciona...
Prueba siguiente opción:
1. LISTEN_ONLY → ❌ No funciona
2. RELAXED_TIMING → ❌ No funciona  
3. **Entonces problema es HARDWARE o necesitas bitbanging**

---

## 📊 TABLA COMPARATIVA

| Modo              | TX  | ACK | Alertas | Triple | Cola RX | Uso     |
|-------------------|-----|-----|---------|--------|---------|---------|
| LISTEN_ONLY       | ❌  | ❌  | ❌      | ❌     | 128     | Sniffer |
| RELAXED_TIMING    | ✅  | ❌  | ✅      | ✅     | 64      | Prod    |
| Original (NO_ACK) | ✅  | ❌  | ✅      | ❌     | 64      | Prod    |

---

## 🔍 DIAGNÓSTICO DETALLADO

Si **NINGUNA** configuración TWAI funciona, entonces:

### TEST A: GPIO15 Hardware
```cpp
// Agregar en setup() temporal:
pinMode(15, INPUT_PULLUP);
Serial.printf("GPIO15 direct read: %d\n", digitalRead(15));
// Deberías ver: GPIO15 direct read: 1 (HIGH)
// Si ves 0 (LOW) → problema hardware o TJA1054T RXD
```

### TEST B: TJA1054T RXD con multímetro
```
TJA1054T pin 4 (RXD) → debe medir:
- Idle: 3.0-3.3V (HIGH)
- Con frames: oscila entre 0-3.3V
- Si stuck a 0V → TJA1054T roto o no alimentado
- Si stuck a 3.3V → TJA1054T OK pero bus SWCAN sin actividad
```

### TEST C: SWCAN bus con osciloscopio
```
TJA1054T pin 7 (CANH) → debe medir:
- Idle: ~2.5V (mid-level)
- Con frames: pulsos 0-5V (o hasta 12V en HV mode)
- Si flat line → BCM no transmite o cable desconectado
```

---

## ⚡ SI TODO FALLA: ALTERNATIVA BITBANGING

Si las 3 configuraciones TWAI fallan, última opción es **volver al método V7** (muestreo directo GPIO):

```cpp
// En main.cpp loop():
static uint32_t lastSample = 0;
if (micros() - lastSample >= 30) {  // 30µs para 33.3 kbps
    lastSample = micros();
    int bit = digitalRead(GPIO_SWCAN_RX);
    // Decodificar frames manualmente (complejo)
}
```

**Ventajas:** Funciona 100% (V7 lo probó)  
**Desventajas:** CPU intensivo, complejo, sin hardware CAN

---

## 📝 LOGGING PARA DEBUG

En Serial Monitor busca estas líneas:

### ✅ ÉXITO (frames recibidos):
```
[SWCAN] CONFIG: LISTEN_ONLY mode (ultra-permisivo)
[SWCAN] RX: 0x1F1 len=1 [02]
[SWCAN] RX: 0x1F9 len=1 [04]
[SUZUKI TDM] [SW RX] t=   12345 ← 0x241 #1
```

### ❌ FALLO (sin frames):
```
[SWCAN] CONFIG: LISTEN_ONLY mode (ultra-permisivo)
[SWCAN] GPIO15 RX REAL activo — escuchando bus SWCAN
... silencio total, no aparece "RX: 0x..." ...
[SWCAN] 60s sin RX → revisar cable SWCAN
```

### ⚠️ WARNING (frames pero con errores):
```
[SWCAN] TWAI RX alert: ERR_PASS
[SWCAN] Status: errors=123 state=RECOVERING
→ Indica que TWAI VE los frames pero los rechaza por timing
→ Probar RELAXED_TIMING
```

---

## 🎯 RESUMEN EJECUTIVO

1. **Probar primero:** LISTEN_ONLY (más probable que funcione)
2. **Si falla:** RELAXED_TIMING
3. **Si ambos fallan:** Problema hardware → revisar GPIO15, TJA1054T, cable SWCAN
4. **Último recurso:** Bitbanging (como V7)

**Tiempo estimado por prueba:** 5 minutos (edit → compile → upload → test)
