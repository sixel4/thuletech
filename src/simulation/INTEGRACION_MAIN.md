INTEGRACIÓN DEL MOTOR DE SIMULACIÓN EN MAIN.CPP
================================================

Este documento explica cómo integrar SimulationEngine en tu main.cpp existente de forma NO DESTRUCTIVA.

═══════════════════════════════════════════════════════════════════════════════
PASO 1: AÑADIR INCLUDES AL INICIO DE MAIN.CPP
═══════════════════════════════════════════════════════════════════════════════

Encuentra la sección de #include en main.cpp y añade DESPUÉS de los otros includes:

```cpp
#include "simulation/SimulationEngine.h"
#include "simulation/SimulationHandlers.h"
```

Linea aproximada: línea 1-50 (depende de tu estructura)


═══════════════════════════════════════════════════════════════════════════════
PASO 2: INICIALIZAR EN SETUP()
═══════════════════════════════════════════════════════════════════════════════

Encuentra tu función setup() y añade esta línea DESPUÉS de inicializar WebSocket:

```cpp
void setup() {
    Serial.begin(115200);
    // ... resto de setup ...
    
    // Inicializar WebSocket
    initAsyncWebServer();
    
    // ← AÑADE AQUÍ:
    initSimulationEngine();
    
    // ... resto del setup ...
}
```


═══════════════════════════════════════════════════════════════════════════════
PASO 3: AÑADIR UPDATE EN MAIN LOOP
═══════════════════════════════════════════════════════════════════════════════

Encuentra tu función loop() o la tarea principal que se ejecuta continuamente:

```cpp
void loop() {
    // ... código existente ...
    
    // ← AÑADE ESTA LÍNEA en el loop principal (~100 veces/segundo):
    updateSimulations();
    
    // ... resto del loop ...
}
```

O si usas tasks de FreeRTOS:

```cpp
void mainTask(void *param) {
    while (1) {
        // ... código existente ...
        
        updateSimulations();  // ← AQUÍ
        
        // ... resto ...
    }
}
```


═══════════════════════════════════════════════════════════════════════════════
PASO 4: INTEGRAR MANEJADOR DE COMANDOS WEBSOCKET
═══════════════════════════════════════════════════════════════════════════════

Encuentra donde manejáis los comandos WebSocket. Típicamente en handleTask() o 
handleMessage(). Añade ANTES de los otros handlers:

```cpp
void handleTask(String taskName) {
    // ← AÑADE AL INICIO (comprueba primero si es comando de simulación):
    if (handleSimulationCommand(taskName)) {
        return;  // Comando de simulación procesado
    }
    
    // ... resto de los handlers existentes ...
    
    if (taskName.startsWith("task:obd_...")) {
        // ... código OBD ...
    }
    
    // ...
}
```

O en WebBridge.cpp:

```cpp
void WebBridge::handleMessage(const String &msg) {
    // Comprueba si es comando de simulación
    if (msg.startsWith("sim:")) {
        if (handleSimulationCommand(msg)) {
            return;
        }
    }
    
    // ... resto del código ...
}
```


═══════════════════════════════════════════════════════════════════════════════
PASO 5: CONECTAR CALLBACKS DE ENVÍO DE FRAMES
═══════════════════════════════════════════════════════════════════════════════

En initSimulationEngine() (dentro de SimulationHandlers.h), completa los callbacks:

Si tienes función sendCAN_HS():

```cpp
engine.setSendCallback([](uint32_t id, const uint8_t *data, uint8_t dlc, BusType bus) {
    if (bus == BusType::SWCAN) {
        sendSWCAN(id, data, dlc);  // o tu función SWCAN
    } else {
        sendCAN_HS(id, data, dlc);  // tu función CAN existente
    }
});
```

O si usas canDriver:

```cpp
engine.setSendCallback([](uint32_t id, const uint8_t *data, uint8_t dlc, BusType bus) {
    CANMessage msg;
    msg.id = id;
    msg.dlc = dlc;
    memcpy(msg.data, data, dlc);
    
    if (bus == BusType::SWCAN) {
        swcanDriver.send(msg);
    } else {
        canDriver.send(msg);
    }
});
```


═══════════════════════════════════════════════════════════════════════════════
PASO 6: PROCESAR FRAMES RECIBIDOS (OPCIONAL PERO IMPORTANTE)
═══════════════════════════════════════════════════════════════════════════════

Para que los simuladores detecten automáticamente los IDs correctos de tu vehículo:

Donde recibes frames CAN, añade:

```cpp
void onCANFrame(const CANMessage &frame) {
    // ... tu procesamiento existente ...
    
    feedFrameToSimulators(frame);  // ← AÑADE ESTA LÍNEA
    
    // ... resto del procesamiento ...
}
```


═══════════════════════════════════════════════════════════════════════════════
COMANDOS DISPONIBLES DESDE FRONTEND
═══════════════════════════════════════════════════════════════════════════════

Después de estar integrado en main.cpp, puedes usar estos comandos desde index.html:

// Iniciar simuladores
ws.send("sim:start:prndl");     // Inicia PRNDL
ws.send("sim:start:tcm");       // Inicia TCM
ws.send("sim:start:abs");       // Inicia ABS
ws.send("sim:start:esc");       // Inicia ESC/Estabilidad
ws.send("sim:start:hvac");      // Inicia HVAC/AC
ws.send("sim:start:tpms");      // Inicia TPMS

// Detener simuladores
ws.send("sim:stop:prndl");      // Detiene PRNDL
ws.send("sim:stop:tcm");        // Detiene TCM
// ... etc

// Obtener estado
ws.send("sim:status");          // Lista simuladores activos
ws.send("sim:stats:prndl");     // Estadísticas de PRNDL
ws.send("sim:stats:tcm");       // Estadísticas de TCM
// ... etc

// Detener todos
ws.send("sim:stopall");         // Detiene todos


═══════════════════════════════════════════════════════════════════════════════
ORDEN RECOMENDADO DE PASOS
═══════════════════════════════════════════════════════════════════════════════

1. Crea carpeta: src/simulation/
   
2. Copia estos archivos ya creados:
   - src/simulation/SimulationEngine.h  (ya existe)
   - src/simulation/SimulationEngine.cpp (ya creado)
   - src/simulation/SimulationHandlers.h (ya creado)

3. Ejecuta: pio run
   Esto debe compilar sin errores

4. Si hay errores de compilación:
   - Verifica que los includes sean correctos
   - Asegúrate de que SimulationEngine.h esté en la carpeta correcta
   - Compila nuevamente

5. Una vez que compila, integra en main.cpp según los pasos 1-6 arriba

6. Prueba cada comando desde WebSocket:
   - Abre consola del navegador
   - Prueba: ws.send("sim:start:prndl")
   - Verifica que lleguen frames CAN correctamente

7. Integra con UI de Reveng tab cuando esté funcionando


═══════════════════════════════════════════════════════════════════════════════
NOTAS IMPORTANTES
═══════════════════════════════════════════════════════════════════════════════

✓ NO BORRA código existente - solo añade las líneas indicadas
✓ Los simuladores corren en paralelo sin bloquearse mutuamente
✓ update() debe llamarse ~100 veces/segundo (depende de config.interval_ms)
✓ Usa auto_detect = true para que aprendan automáticamente los IDs del vehículo
✓ Los payloads por defecto son genéricos - ajústalos según tu vehículo
✓ Los checksums se calculan automáticamente si use_checksum = true

═══════════════════════════════════════════════════════════════════════════════
DEBUGGING
═══════════════════════════════════════════════════════════════════════════════

Si los simuladores no envían frames:

1. Verifica que send() esté conectado correctamente en setSendCallback()
2. Abre serial monitor y busca "[SIM]" messages
3. Ejecuta: ws.send("sim:status") y verifica output en console
4. Comprueba wsLog() esté funcionando correctamente
5. Verifica que la función that receives frames esté llamando feedFrameToSimulators()

Si hay lag o freezes:

1. updateSimulations() ocupa ~2-3% CPU con 6 simuladores
2. Verificar que update() se llama ~100 veces/segundo
3. Si hay lag, aumentar interval_ms en config
4. No debe bloquear WebSocket - si bloquea, hay otro problema en tu código

═══════════════════════════════════════════════════════════════════════════════
