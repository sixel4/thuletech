QUICK START - GUÍA DE INICIO RÁPIDO
════════════════════════════════════════════════════════════════════════════════

Este documento te da un roadmap paso a paso para tener el Dashboard Cleanup
funcionando en menos de 1 hora.

════════════════════════════════════════════════════════════════════════════════
⏱️ TIMELINE: ~60 MINUTOS
════════════════════════════════════════════════════════════════════════════════

  Fase 1: Setup & Compilación        (20 minutos)
  Fase 2: Integración en main.cpp    (20 minutos)
  Fase 3: UI en HTML                 (10 minutos)
  Fase 4: Testing                    (10 minutos)

════════════════════════════════════════════════════════════════════════════════
FASE 1: SETUP Y COMPILACIÓN (20 min)
════════════════════════════════════════════════════════════════════════════════

PASO 1.1: Crear stub para error de compilación
─────────────────────────────────────────────────

Terminal:
  cd /mnt/54DC1683DC166012/THULECODE/ESP32_FRONT
  mkdir -p src/tasks

Crear archivo: src/tasks/vParkingSimulationTask.h

Contenido:
  #ifndef V_PARKING_SIMULATION_TASK_H
  #define V_PARKING_SIMULATION_TASK_H
  // Placeholder
  #endif

⏱️ Tiempo: 2 minutos

PASO 1.2: Verificar archivos de simulación existen
──────────────────────────────────────────────────

Debe haber estos archivos en src/simulation/:
  ✓ SimulationEngine.h          (10.4 KB)
  ✓ SimulationEngine.cpp        (22.1 KB)
  ✓ SimulationHandlers.h        (7.1 KB)
  ✓ REVENG_DASHBOARD_CLEANUP.md (Recientemente creado)

Si faltan, referencia los documentos de sesión anterior.

⏱️ Tiempo: 2 minutos

PASO 1.3: Limpiar build previos
───────────────────────────────

Terminal:
  platformio run --target clean

⏱️ Tiempo: 1 minuto

PASO 1.4: COMPILACIÓN
─────────────────────

Terminal:
  platformio run -e esp32-s3-devkitc-1

RESULTADO ESPERADO:
  === [SUCCESS] === Took 45.23 seconds

Si ves [SUCCESS] → ✅ FASE 1 COMPLETA

Si ves [FAILED]:
  → Ve a COMPILACION_Y_ERRORES.md
  → Busca tu error específico
  → Aplica la solución

⏱️ Tiempo: 10-15 minutos (5-10 primera compilación)

════════════════════════════════════════════════════════════════════════════════
FASE 2: INTEGRACIÓN EN main.cpp (20 min)
════════════════════════════════════════════════════════════════════════════════

Sigue INTEGRACION_MAIN.md con estos 6 pasos:

PASO 2.1: Agregar includes (líneas 1-30)
────────────────────────────
Abre: src/main.cpp
Encontrar: Las primeras líneas con otros #include
Agregar:
  #include "simulation/SimulationEngine.h"
  #include "simulation/SimulationHandlers.h"

⏱️ Tiempo: 2 minutos

PASO 2.2: Inicializar en setup()
─────────────────────────────────
Encontrar: void setup() { ... }
Agregar en algún punto (después de Serial.begin):
  initSimulationEngine();

⏱️ Tiempo: 2 minutos

PASO 2.3: Llamar update en loop()
──────────────────────────────────
Encontrar: void loop() { ... }
Agregar al inicio del loop:
  SimulationEngine::getInstance().update();

⏱️ Tiempo: 2 minutos

PASO 2.4: Agregar CAN send callback
───────────────────────────────────
Encontrar: Sección donde se envía CAN
Agregar callback para que SimEngine sepa cuándo enviamos:
  Referencia: INTEGRACION_MAIN.md líneas ~150-160

⏱️ Tiempo: 3 minutos

PASO 2.5: Agregar WebSocket command handler
────────────────────────────────────────────
Encontrar: Manejador de comandos WebSocket
Agregar:
  if (input.startsWith("sim:")) {
    handleSimulationCommand(input);
  }

⏱️ Tiempo: 3 minutos

PASO 2.6: Validar sin errores de compilación
──────────────────────────────────────────────
Terminal:
  platformio run -e esp32-s3-devkitc-1

Resultado: === [SUCCESS] ===

Si success → ✅ FASE 2 COMPLETA

⏱️ Tiempo: 5 minutos

════════════════════════════════════════════════════════════════════════════════
FASE 3: UI en HTML (10 min)
════════════════════════════════════════════════════════════════════════════════

PASO 3.1: Obtener código HTML
──────────────────────────────
Ve a: REVENG_CARD_HTML_JS.md sección B (ESTRUCTURA HTML)
Copia el código del card completo

⏱️ Tiempo: 1 minuto

PASO 3.2: Agregar HTML a index.html
────────────────────────────────────
Abre: data/www/index.html
Busca: <div class="cards-grid"> dentro de <div id="reveng">
Pega el HTML del card antes de </div> del cards-grid

⏱️ Tiempo: 2 minutos

PASO 3.3: Agregar CSS
─────────────────────
Ve a: REVENG_CARD_HTML_JS.md sección C (ESTILOS CSS)
Copia los estilos
Abre: data/www/styles.css
Pega al final del archivo

⏱️ Tiempo: 2 minutos

PASO 3.4: Agregar JavaScript
─────────────────────────────
Ve a: REVENG_CARD_HTML_JS.md sección D (CÓDIGO JAVASCRIPT)
Copia el código completo
Abre: data/www/scripts.js (o dentro de <script> en index.html)
Pega al final

⏱️ Tiempo: 2 minutos

PASO 3.5: Guardar todos los archivos
─────────────────────────────────────
✓ index.html
✓ styles.css
✓ scripts.js

✅ FASE 3 COMPLETA

════════════════════════════════════════════════════════════════════════════════
FASE 4: TESTING (10 min)
════════════════════════════════════════════════════════════════════════════════

PASO 4.1: Upload del firmware
──────────────────────────────
Terminal:
  platformio run -e esp32-s3-devkitc-1 --target upload

Espera a que complete (conecta USB si no estaba):
  Hard resetting via RTS pin...

⏱️ Tiempo: 2 minutos

PASO 4.2: Abrir navegador
─────────────────────────
URL: http://<IP_ESP32>/
     (ej: http://192.168.1.100/)

Deberías ver la página principal con tabs

⏱️ Tiempo: 1 minuto

PASO 4.3: Navegar a tab REVENG
──────────────────────────────
Click en tab REVENG

Deberías ver el card "🚗 Dashboard Cleanup" con:
  ✓ Botones verdes y rojos
  ✓ Tabla de 5 mensajes CAN
  ✓ Estadísticas (Frames, Tiempo)

⏱️ Tiempo: 1 minuto

PASO 4.4: Prueba de funcionamiento
───────────────────────────────────
1. Click en botón "🚀 Iniciar Cleanup"
2. El botón debe cambiar a color diferente
3. El status badge debe mostrar "Activo"
4. El contador de tiempo debe comenzar a aumentar
5. El contador de frames debe aumentar también

Resultado esperado:
  ✅ Botón de inicio se deshabilita
  ✅ Botón de parada se activa
  ✅ Status muestra "Activo"
  ✅ Tiempos incrementan

⏱️ Tiempo: 2 minutos

PASO 4.5: Verificar logs en Monitor
────────────────────────────────────
Abre Monitor (F6 en VS Code):
  platformio device monitor -b 115200

Deberías ver:
  [SIM] 🚀 Dashboard cleanup iniciado...
  [SIM] Enviando: TCM Park @ 20ms
  [SIM] Enviando: ABS OK @ 50ms
  ...

⏱️ Tiempo: 2 minutos

PASO 4.6: Click en Monitor tab
──────────────────────────────
1. Desde REVENG, click botón "📊 Ver en Monitor"
2. Deberías cambiar a pestaña Monitor
3. Busca IDs CAN: 0x1F5, 0x1A1, 0x430, 0x19D, 0x34A
4. Deberías verlos llegando cada 20-100ms

⏱️ Tiempo: 2 minutos

════════════════════════════════════════════════════════════════════════════════
✅ SUCCESS CHECKLIST
════════════════════════════════════════════════════════════════════════════════

Marca cada elemento cuando esté listo:

COMPILACIÓN
  ☑ platformio run muestra [SUCCESS]
  ☑ Sin errores (warnings OK)
  ☑ firmware.bin creado (~600KB)

INTEGRACIÓN  
  ☑ main.cpp tiene 6 puntos de integración
  ☑ Compila sin errores después de integración
  ☑ Logs muestran "[SIM]" en monitor

INTERFAZ
  ☑ HTML card aparece en tab REVENG
  ☑ CSS estilos renderean (colores correctos)
  ☑ JavaScript inicializa sin errores (F12 Console)

FUNCIONALIDAD
  ☑ Botón START inicia cleanup
  ☑ Status badge cambia a "Activo"
  ☑ Contador de tiempo incrementa
  ☑ Contador de frames aumenta
  ☑ Botón STOP detiene el simulador
  ☑ Monitor muestra IDs CAN llegando
  ☑ Botón "Ver en Monitor" navega correctamente

PERFORMANCE
  ☑ No hay lag en UI al iniciar
  ☑ Monitor no se congela
  ☑ Temperatura ESP32 normal (<50°C)

════════════════════════════════════════════════════════════════════════════════
🚨 TROUBLESHOOTING RÁPIDO
════════════════════════════════════════════════════════════════════════════════

P: Compilación falla con "undefined reference"
R: Ejecuta: platformio run --target clean
   Luego: platformio run -e esp32-s3-devkitc-1

P: Upload falla, dice "No ports found"
R: Verifica USB conectado
   Instala drivers CH340: https://www.wch.cn/products/CH340.html
   Reinicia VS Code

P: Card HTML no aparece en tab REVENG
R: Verifica que pegaste en la ubicación correcta
   Abre: data/www/index.html
   Busca: <div id="reveng" class="tab-content">
   Busca: <div class="cards-grid">
   El card debe estar dentro de ambos divs

P: Botones no responden
R: Abre Console (F12)
   Verifica que no hay errores rojo
   Verifica que ws.readyState === 1 (conectado)
   Abre Monitor para ver logs del backend

P: Monitor no muestra mensajes CAN
R: Verifica CAN-HS está configurado @ 500kbps
   Verifica que SimulationEngine se inicializó (busca "[SIM]" logs)
   Revisa que handleSimulationCommand está conectado en WebSocket

════════════════════════════════════════════════════════════════════════════════
📚 DOCUMENTOS DE REFERENCIA
════════════════════════════════════════════════════════════════════════════════

Ubicación: /src/simulation/

1. COMPILACION_Y_ERRORES.md
   ↳ Para resolver problemas de compilación en detalle
   ↳ Tabla completa de errores comunes

2. INTEGRACION_MAIN.md
   ↳ Pasos exactos para integrar en main.cpp
   ↳ Ejemplos de código

3. REVENG_CARD_HTML_JS.md
   ↳ HTML, CSS, JavaScript completos para el card
   ↳ Explicación de cada componente

4. REVENG_DASHBOARD_CLEANUP.md
   ↳ Documentación técnica del simulador
   ↳ Especificación de los 5 mensajes CAN
   ↳ Troubleshooting técnico

5. README.md (General)
   ↳ Arquitectura general del SimulationEngine
   ↳ Cómo crear nuevos simuladores

════════════════════════════════════════════════════════════════════════════════
🎯 OBJETIVO FINAL
════════════════════════════════════════════════════════════════════════════════

Cuando hayas completado los 4 pasos:

✓ El ESP32 envía continuamente 5 mensajes CAN cada 20-100ms
✓ El navegador muestra un card en REVENG con controles
✓ El usuario puede iniciar/detener el "Dashboard Cleanup"
✓ Los testigos del tablero se limpian
✓ El ECM cree que el vehículo está en perfecto estado
✓ El sistema está listo para comandos de arranque

════════════════════════════════════════════════════════════════════════════════
🚀 EMPEZAR AHORA
════════════════════════════════════════════════════════════════════════════════

1. Terminal: cd /mnt/54DC1683DC166012/THULECODE/ESP32_FRONT
2. Sigue FASE 1, 2, 3, 4 arriba
3. Tendrás todo funcionando en <1 hora

¿Dudas?
  Consulta el documento correspondiente (ver sección "DOCUMENTOS DE REFERENCIA")

════════════════════════════════════════════════════════════════════════════════
