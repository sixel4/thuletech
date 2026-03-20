COMPILACIÓN y RESOLUCIÓN DE ERRORES
════════════════════════════════════════════════════════════════════════════════

Este documento te guía para compilar exitosamente el proyecto ESP32 con el
nuevo SimulationEngine y resolver el error de compilación actual.

════════════════════════════════════════════════════════════════════════════════
PARTE 1: ERROR ACTUAL Y SOLUCIONES
════════════════════════════════════════════════════════════════════════════════

PROBLEMA:
  "fatal error: tasks/vParkingSimulationTask.h: No such file or directory"
  Ubicación: src/main.cpp:34

CAUSA:
  El archivo src/main.cpp intenta incluir un header que no existe:
  #include "tasks/vParkingSimulationTask.h"

OPCIONES DE SOLUCIÓN:

1. ✅ RECOMENDADO: Crear stub vacío (más seguro)
   ├─ Crea carpeta: src/tasks/
   └─ Crea archivo vacío: src/tasks/vParkingSimulationTask.h
      Con contenido:
      
      ```cpp
      #ifndef V_PARKING_SIMULATION_TASK_H
      #define V_PARKING_SIMULATION_TASK_H
      
      // TODO: Implementar vParkingSimulationTask si es necesario
      // Por ahora este archivo es un placeholder
      
      #endif
      ```

2. ALTERNATIVA: Comentar include en main.cpp (si no lo necesitas)
   ├─ Abre src/main.cpp
   └─ Localiza línea 34 (incluye vParkingSimulationTask.h)
   └─ Comenta: // #include "tasks/vParkingSimulationTask.h"

3. ALTERNATIVA: Remover completamente (si no se usa)
   ├─ Elimina la línea #include "tasks/vParkingSimulationTask.h"
   └─ Verifica que no haya código que lo use

RECOMENDACIÓN:
  Usa la Opción 1 (crear stub). Es la más segura porque:
  - No afecta la funcionalidad actual
  - Permite compilar sin advertencias
  - Prepara la carpeta para futuras características
  - No elimina código existente (máxima compatibilidad)

════════════════════════════════════════════════════════════════════════════════
PARTE 2: CREAR EL ARCHIVO STUB
════════════════════════════════════════════════════════════════════════════════

PASO 1: Crear carpeta tasks
   $ mkdir -p src/tasks

PASO 2: Crear archivo vParkingSimulationTask.h
   
   Contenido completo:

---8<---
#ifndef V_PARKING_SIMULATION_TASK_H
#define V_PARKING_SIMULATION_TASK_H

/*
 * vParkingSimulationTask placeholder
 * 
 * Este archivo es un header stub para permitir la compilación.
 * Implementa la funcionalidad de simulación de estacionamiento virtual
 * cuando sea necesario.
 * 
 * NOTA: Este archivo no contiene implementación real en este momento.
 * Será completado en futuras versiones si se requiere simulación
 * de parking específica.
 */

// Placeholder para mantener compatibilidad con main.cpp
// TODO: Agregar implementación de vParkingSimulationTask

#endif // V_PARKING_SIMULATION_TASK_H
---8<---

   Guardar como: src/tasks/vParkingSimulationTask.h

════════════════════════════════════════════════════════════════════════════════
PARTE 3: VERIFICAR DIRECTORIOS NECESARIOS
════════════════════════════════════════════════════════════════════════════════

Asegurate de que existan estas carpetas en ESP32_FRONT/:

src/
├── main.cpp                          ← El archivo principal
├── simulation/
│   ├── SimulationEngine.h            ← Ya existe
│   ├── SimulationEngine.cpp          ← Ya existe
│   ├── SimulationHandlers.h          ← Ya existe
│   ├── README.md
│   ├── INTEGRACION_MAIN.md
│   ├── REVENG_DASHBOARD_CLEANUP.md   ← Ya existe
│   └── REVENG_CARD_HTML_JS.md        ← Recién creado
└── tasks/                            ← CREAR si no existe
    └── vParkingSimulationTask.h      ← CREAR (contenido arriba)

Si alguna carpeta no existe, crearla:
  $ mkdir -p src/simulation
  $ mkdir -p src/tasks

════════════════════════════════════════════════════════════════════════════════
PARTE 4: CONFIGURACIÓN DE platformio.ini
════════════════════════════════════════════════════════════════════════════════

Verifica que tu platformio.ini tenga las configuraciones correctas:

[env:esp32-s3-devkitc-1]
platform = espressif32
board = esp32-s3-devkitc-1
framework = arduino
monitor_speed = 115200
upload_speed = 921600
board_build.mcu = esp32s3

; Compilador y flags
build_flags = 
    -std=c++17
    -Wno-unused-parameter
    -Wno-sign-compare

; Librerías requeridas
lib_deps =
    Wire
    SPI
    AsyncTCP
    ESP Async WebServer
    ArduinoJson@^6
    ; Agregar cualquier otra librería que uses

monitor_filters = esp32_exception_decoder

════════════════════════════════════════════════════════════════════════════════
PARTE 5: COMPILACIÓN PASO A PASO
════════════════════════════════════════════════════════════════════════════════

OPCIÓN A: Desde terminal (Recomendado)

1. Navega a la carpeta del proyecto:
   $ cd /mnt/54DC1683DC166012/THULECODE/ESP32_FRONT

2. Limpiar compilaciones previas (recomendado):
   $ platformio run --target clean

3. Compilar para esp32-s3-devkitc-1:
   $ platformio run -e esp32-s3-devkitc-1

   SALIDA ESPERADA:
   ✓ Processing esp32-s3-devkitc-1 (...)
   ✓ Compiling .pio/build/esp32-s3-devkitc-1/...
   ✓ Linking .pio/build/esp32-s3-devkitc-1/firmware.elf
   ✓ Building .pio/build/esp32-s3-devkitc-1/firmware.bin
   === [SUCCESS] ===

   DURACIÓN ESPERADA: 45-60 segundos (primera vez)

OPCIÓN B: Desde VS Code

1. Click en icono PlatformIO en lateral izquierdo
2. Project Tasks → esp32-s3-devkitc-1 → Build
3. Esperar a que complete

════════════════════════════════════════════════════════════════════════════════
PARTE 6: ERRORES COMUNES Y SOLUCIONES
════════════════════════════════════════════════════════════════════════════════

ERROR: "undefined reference to `SimulationEngine::getInstance()'"
CAUSA: No compiló SimulationEngine.cpp
SOLUCIÓN: 
  1. Verifica que SimulationEngine.cpp esté en src/simulation/
  2. Ejecuta: platformio run --target clean
  3. Recompila: platformio run -e esp32-s3-devkitc-1

---

ERROR: "undefined reference to `HealthyVehicleSimulator::begin()'"
CAUSA: Falta implementación de HealthyVehicleSimulator en .cpp
SOLUCIÓN:
  1. Verifica que líneas 630+ en SimulationEngine.cpp tengan código
  2. Si están vacías, revisa el commit anterior o pide al desarrollador

---

ERROR: "fatal error: AsyncWebServer.h: No such file or directory"
CAUSA: Falta instalar librería en PlatformIO
SOLUCIÓN:
  1. Abre platformio.ini
  2. Busca sección [env:...]
  3. Agrega en lib_deps:
     lib_deps =
       AsyncTCP
       ESP Async WebServer
  4. Guarda y recompila

---

ERROR: "fatal error: ArduinoJson.h: No such file or directory"
CAUSA: Falta ArduinoJson
SOLUCIÓN:
  1. Abre platformio.ini
  2. Agrega en lib_deps:
     ArduinoJson@^6
  3. Guarda y recompila

---

ERROR: "error: 'nullptr' was not declared in this scope"
CAUSA: Compilador muy antiguo o std=c++11
SOLUCIÓN:
  1. Abre platformio.ini
  2. Verifica: build_flags = -std=c++17
  3. Si no está, agrégalo:
     build_flags = -std=c++17
  4. Recompila

---

WARNING: "deprecation warning: ArduinoJson..."
CAUSA: Versión de ArduinoJson deprecated
SOLUCIÓN:
  ✓ Esto NO impide la compilación
  ✓ Puedes ignorarlo o actualizar:
    ArduinoJson@^6.19.0
  
---

WARNING: "variable set but not used"
CAUSA: Variables sin usar en código
SOLUCIÓN:
  ✓ Warnings, no errores
  ✓ Se pueden ignorar para compilación exitosa
  ✓ Buena práctica: limpiar variables no usadas

════════════════════════════════════════════════════════════════════════════════
PARTE 7: VERIFICAR COMPILACIÓN EXITOSA
════════════════════════════════════════════════════════════════════════════════

Una compilación exitosa muestra:

```
Processing esp32-s3-devkitc-1 (...@2.0.0, framework: arduino, platform: espressif32)
───────────────────────────────────────────────────────────────────────────────────────
CONFIGURATION: https://docs.platformio.org/page/boards/espressif32/esp32-s3-devkitc-1.html
PLATFORM: Espressif 32 (IDF: 4.4.0, Arduino: 2.0.0) @ 5.3.1
HARDWARE: ESP32S3 with 8MB PSRAM
───────────────────────────────────────────────────────────────────────────────────────
Building in release mode
Compiling .pio/build/esp32-s3-devkitc-1/src/main.cpp.o
Compiling .pio/build/esp32-s3-devkitc-1/src/simulation/SimulationEngine.cpp.o
Compiling .pio/build/esp32-s3-devkitc-1/lib....
Linking .pio/build/esp32-s3-devkitc-1/firmware.elf
Building .pio/build/esp32-s3-devkitc-1/firmware.bin
Building .pio/build/esp32-s3-devkitc-1/firmware.partitions.bin
=============== [SUCCESS] =============== Took X.XX seconds
```

KEY INDICATORS:
  ✅ [SUCCESS] al final
  ✅ Mensaje "Took X.XX seconds"
  ❌ NO [FAILED] en ningún lado
  ❌ NO "errors:"
  ⚠️ Warnings son OK (pero no son errores)

════════════════════════════════════════════════════════════════════════════════
PARTE 8: PRÓXIMO PASO: INTEGRACIÓN EN main.cpp
════════════════════════════════════════════════════════════════════════════════

Una vez que la compilación sea exitosa, necesitas integrar el SimulationEngine
en tu main.cpp. Ver documento: INTEGRACION_MAIN.md

Resumen rápido:
1. Agregar includes en top de main.cpp
2. Llamar initSimulationEngine() en setup()
3. Llamar updateSimulations() en loop()
4. Agregar manejadores de comandos WebSocket
5. Integrar callbacks de CAN

════════════════════════════════════════════════════════════════════════════════
PARTE 9: UPLOAD A ESP32 (Después de compilación exitosa)
════════════════════════════════════════════════════════════════════════════════

Una vez compilado exitosamente:

OPCIÓN A: Terminal
  $ platformio run -e esp32-s3-devkitc-1 --target upload

OPCIÓN B: VS Code
  1. PlatformIO → Project Tasks → esp32-s3-devkitc-1 → Upload
  2. O presiona: Upload button en la barra inferior

VERIFICA LA CONEXIÓN USB:
  $ platformio device list
  # Debes ver: /dev/ttyUSB0 (o COM3 en Windows)

ESPERADO:
  Connecting.......
  Establishing initial connection
  ......
  Hard resetting via RTS pin...

════════════════════════════════════════════════════════════════════════════════
PARTE 10: VERIFICACIÓN DESPUÉS DE UPLOAD
════════════════════════════════════════════════════════════════════════════════

1. Abre monitor serie:
   $ platformio device monitor -p /dev/ttyUSB0 -b 115200

2. Espera a que el ESP32 bootee

3. Busca estos mensajes en el monitor:
   ✓ "[SIM] SimulationEngine iniciado"
   ✓ "[SIM] HealthyVehicleSimulator registrado"
   ✓ "[SIM] Dashboard cleanup init: 5 mensajes"

4. Si ves estos mensajes → ✅ COMPILACIÓN Y UPLOAD EXITOSOS

5. Prueba en navegador:
   http://192.168.X.X/
   → Tab REVENG → Card "Dashboard Cleanup"

════════════════════════════════════════════════════════════════════════════════
PARTE 11: TROUBLESHOOTING TABLA RÁPIDA
════════════════════════════════════════════════════════════════════════════════

┌──────────────────────────────────────┬─────────────────────────────────────┐
│ PROBLEMA                             │ SOLUCIÓN RÁPIDA                     │
├──────────────────────────────────────┼─────────────────────────────────────┤
│ vParkingSimulationTask.h not found   │ mkdir -p src/tasks && touch src/... │
│ Undefined reference SimulationEngine │ platformio clean                    │
│ ArduinoJson.h not found              │ Agrega ArduinoJson@^6 en lib_deps  │
│ AsyncWebServer not found             │ Agrega ESP Async WebServer en deps │
│ Compilation takes too long           │ Normal (45-60s primera vez)        │
│ Upload fails after build             │ Verifica USB con: pio device list │
│ Monitor muestra garbage              │ Verifica baud rate (115200)        │
│ ESP32 no aparece en /dev/ttyUSB0    │ Instala CH340 drivers (USB-serial) │
└──────────────────────────────────────┴─────────────────────────────────────┘

════════════════════════════════════════════════════════════════════════════════
RESUMEN RÁPIDO: 5 MINUTOS PARA COMPILACIÓN EXITOSA
════════════════════════════════════════════════════════════════════════════════

1. Crea stub (1 minuto):
   mkdir -p src/tasks
   touch src/tasks/vParkingSimulationTask.h
   # Pega contenido mostrado en PARTE 2

2. Limpiar (30 segundos):
   platformio run --target clean

3. Compilar (3-5 minutos):
   platformio run -e esp32-s3-devkitc-1

4. Verificar resultado:
   Busca: "=== [SUCCESS] ===" al final

5. Si [SUCCESS]: ✅ Listo para integración en main.cpp

════════════════════════════════════════════════════════════════════════════════
