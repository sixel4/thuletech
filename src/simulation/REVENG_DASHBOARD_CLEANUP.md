REVENG TAB: DASHBOARD CLEANUP - SIMULADOR DE VEHÍCULO SANO
═════════════════════════════════════════════════════════════════════════════

📋 DESCRIPCIÓN GENERAL
─────────────────────────────────────────────────────────────────────────────

El simulador "Dashboard Cleanup" emula un vehículo en perfecto estado de salud,
enviando periódicamente los mensajes CAN críticos que el ECM/BCM requieren para:

  ✅ Limpiar testigos de falla en el tablero (Dashboard)
  ✅ Habilitar condiciones de arranque (Start/Crank)
  ✅ Mantener la comunicación con módulos críticos (TCM, ABS, Airbag)
  ✅ Simular estado de "puerta cerrada, cinturón abrochado, etc"

🎯 CASO DE USO PRINCIPAL
─────────────────────────────────────────────────────────────────────────────

Cuando intentas hacer START en un vehículo:

  ANTES (sin dashboard cleanup):
    [Apretar botón START]
    ❌ EEngine Control Module (ECM) no recibe datos de TCM
    ❌ ECM no sabe si estás en Park
    ❌ ABS/EBCM reporta "module disconnected"
    ❌ Airbag light enciende
    ❌ RESULTADO: No arranca, testigos prendidos

  DESPUÉS (con dashboard cleanup):
    [Iniciar Dashboard Cleanup]
    ✅ TCM dice "estoy aquí, estás en P"
    ✅ ABS dice "todos los frenos ok"
    ✅ Airbag dice "sin problemas"
    ✅ Engine Controller dice "ready"
    ✅ RESULTADO: Sistema cree que el vehículo es "sano"

═════════════════════════════════════════════════════════════════════════════
MENSAJES CAN ENVIADOS
═════════════════════════════════════════════════════════════════════════════

1️⃣  TCM (Transmission Control Module) - CRÍTICO
─────────────────────────────────────────────
  ID:        0x1F5
  Payload:   02 00 00 00 00 00 00 00
  Frecuencia: 20ms
  Función:   Informa al ECM que transmisión está en Park
  Byte 0:    0x02 = Posición P (Park)
  ⚠️  SIN ESTO: No hay arranque posible

2️⃣  ABS/EBCM (Frenos y Control de Tracción)
─────────────────────────────────────────────
  ID:        0x1A1
  Payload:   00 00 00 00 01 00 00 00
  Frecuencia: 50ms
  Función:   Sistema de frenos OK, tracción OK
  Byte 4:    0x01 = Pedal de freno presionado (lógico)
  Byte 0-3:  Estado de ruedas (sin deslizamiento)

3️⃣  Airbag (SDM - Sensing & Diagnostic Module)
────────────────────────────────────────────────
  ID:        0x430
  Payload:   00 00 00 00 00 00 00 00
  Frecuencia: 100ms
  Función:   Sistema de airbags intacto
  Todos:     0x00 = Sin fallos detectados
  ⚠️  Si ECM no ve esto: Prende airbag warning light

4️⃣  Engine Status
──────────────────
  ID:        0x19D
  Payload:   00 00 00 1F 00 00 00 00
  Frecuencia: 25ms
  Función:   Estado del motor, sensores OK
  Byte 3:    0x1F = Máscara de sensores activos
  
5️⃣  TPMS (Tire Pressure Monitoring System)
────────────────────────────────────────────
  ID:        0x34A
  Payload:   1E 1E 1E 1E 00 00 00 00
  Frecuencia: 100ms
  Función:   Presión de neumáticos normal
  Bytes 0-3: 0x1E = 30 PSI (presión normal)
  Todos los neumáticos reportan OK

═════════════════════════════════════════════════════════════════════════════
CÓMO USAR EN REVENG TAB
═════════════════════════════════════════════════════════════════════════════

A. INICIACIÓN RÁPIDA
─────────────────────
1. Abre tab REVENG
2. Busca card "Dashboard Cleanup"
3. Click en botón "🚀 START CLEANUP"
4. Verás log: "[SIM] Dashboard cleanup iniciado - Vehículo simulado como SANO"

FIN. El vehículo simulado ahora:
  - Está en Park (TCM)
  - Frenos OK (ABS)
  - Airbags OK (SDM)
  - Motor ready (Engine Status)
  - Neumáticos OK (TPMS)

B. MONITOREO
────────────
1. Tab "Monitor" - Verás frames cada 20-100ms:
   0x1F5 ← TCM confirmando Park
   0x1A1 ← ABS confirmando frenos OK
   0x430 ← Airbag confirmando intacto
   
2. Tab "Dashboard" - Testigos deberían desaparecer:
   ❌ ABS Warning → desaparece
   ❌ Airbag Warning → desaparece
   ❌ Check Engine → desaparece (si solo era por módulos desconectados)

C. DETENER
───────────
1. Click en "🛑 STOP CLEANUP"
2. Los testigos pueden volver a prenderse si ECM nota que los módulos
   dejan de responder (en ~2-5 segundos)

═════════════════════════════════════════════════════════════════════════════
CONFIGURACIÓN AVANZADA
═════════════════════════════════════════════════════════════════════════════

COMANDO VÍA WEBSOCKET (Console del navegador):

  Iniciar:
  ws.send("sim:start:healthy");
  
  O con alias de "dashboard":
  ws.send("sim:start:dashboard");
  
  Obtener información:
  ws.send("sim:dashboard:info");
  
  Resultado:
  [SIM] Dashboard Cleanup Messages:
        0x1F5 @ 20ms - TCM: Gear = Park
        0x1A1 @ 50ms - ABS/EBCM: All OK + Brake
        0x430 @ 100ms - Airbag SDM: OK
        0x19D @ 25ms - Engine Status: OK
        0x34A @ 100ms - TPMS: 30 PSI all tires
  
  Detener:
  ws.send("sim:stop:healthy");
  
  Ver estado:
  ws.send("sim:status");

═════════════════════════════════════════════════════════════════════════════
FLUJO TÉCNICO EXACTO
═════════════════════════════════════════════════════════════════════════════

TIMELINE CUANDO INICIAS DASHBOARD CLEANUP:

  t=0ms:
    → Función: initSimulationEngine()
    → Crea: HealthyVehicleSimulator
    → Registra: 5 mensajes de "vehículo sano"

  t=20ms: primer ciclo
    → send(0x1F5, [02 00 00 00 00 00 00 00])  ← TCM Park
    → ECM recibe: "transmisión en P"
    
  t=25ms:
    → send(0x19D, [00 00 00 1F 00 00 00 00])  ← Engine Status
    → ECM recibe: "motor y sensores OK"
    
  t=40ms:
    → send(0x1F5, [02 00 00 00 00 00 00 00])  ← TCM Park (repite)
    
  t=50ms:
    → send(0x1A1, [00 00 00 00 01 00 00 00])  ← ABS OK
    → ECM recibe: "frenos en orden"
    
  t=100ms:
    → send(0x430, [00 00 00 00 00 00 00 00])  ← Airbag OK
    → send(0x34A, [1E 1E 1E 1E 00 00 00 00])  ← TPMS OK
    → ECM recibe: "SDM y neumáticos ok"
    
  t=120ms:
    → send(0x1F5, [...])  ← TCM vuelve a repetir
    → Bucle continúa indefinidamente

  RESULTADO:
    ECM ve:
      ✅ TCM conectado y respondiendo
      ✅ ABS conectado y respondiendo
      ✅ Airbag conectado y respondiendo
      ✅ Motor en estado listo
      ✅ Todos los sensores OK
    → DASHBOARD LIMPIO

═════════════════════════════════════════════════════════════════════════════
INTEGRACIÓN CON OTROS SIMULADORES
═════════════════════════════════════════════════════════════════════════════

Puedes ejecutar simultáneamente:

  ws.send("sim:start:dashboard");      ← Limpia el tablero
  ws.send("sim:start:tcm");            ← Simula rampa RPM
  ws.send("sim:start:prndl");          ← Simula cambios P→D→R
  
Resultado:
  - Dashboard limpio (baseline)
  - TCM ramping realista (valores dinámicos)
  - PRNDL mostrando cambios de marcha
  - Todo en paralelo sin bloqueos

═════════════════════════════════════════════════════════════════════════════
TROUBLESHOOTING
═════════════════════════════════════════════════════════════════════════════

❌ Problema: Testigos siguen prendidos después de iniciar
   ✅ Solución: El tablero requiere que TODOS los módulos respondan
                Verifica en Monitor que ves 0x1F5, 0x1A1, 0x430 llegando
                Si no llegan, revisar SIM card en Reveng

❌ Problema: "Command not found" cuando envío sim:start:dashboard
   ✅ Solución: Asegurate que handleSimulationCommand() está integrado
                en main.cpp (ver INTEGRACION_MAIN.md)

❌ Problema: Dashboard cleanup iniciado pero frames no salen al bus
   ✅ Solución: Revisar que setSendCallback() está correctamente implementado
                Buscar: "sendCAN_HS" en SimulationHandlers.h
                Puede estar descomentado erróneamente

═════════════════════════════════════════════════════════════════════════════
VENTAJAS VS MÉTODOS ANTERIORES
═════════════════════════════════════════════════════════════════════════════

ANTES (kill_* functions):
  ❌ Se enviaban una sola vez
  ❌ ECM notaba que módulos desconectaban
  ❌ Testigos se prendían de nuevo (~2s)
  ❌ Bloqueaba la interface (delays)
  ❌ No escalable a múltiples módulos

AHORA (Dashboard Cleanup):
  ✅ Envío cíclico, emula vehículo "VIVO"
  ✅ ECM y BCM creen que todo funciona
  ✅ Testigos desaparecen y se mantienen limpios
  ✅ No bloqueante, corre en background
  ✅ Fácil de extender con más mensajes

═════════════════════════════════════════════════════════════════════════════
NOTAS IMPORTANTES
═════════════════════════════════════════════════════════════════════════════

⚡ QUÉ PASA SI ENCIENDES DASHBOARD CLEANUP Y PRESIONAS START:
   1. ECM recibe "estás en P" de TCM
   2. ECM recibe "frenos OK" de ABS
   3. ECM recibe "airbags OK" de SDM
   4. ECM envía comando START al motor virtual
   5. Motor arranca en la simulación
   6. RPM suben si TCM simulator también corre
   7. Velocidad aumenta si tienes sensor de velocidad

⚠️  CUIDADO:
   - Dashboard Cleanup NO controla el arranque del motor
   - Solo prepara las condiciones NECESARIAS para que ECM PERMITA el arranque
   - Aún necesitas activar el motor vía otro medio (OBD inyección, etc)

🔐 SEGURIDAD:
   - Este simulador solo afecta a vehículos de prueba/banco
   - No funciona en vehículos reales (requiere acceso directo al CAN)
   - Es educativo y para debugging de protocolos

═════════════════════════════════════════════════════════════════════════════

PRÓXIMAS MEJORAS SUGERIDAS:

1. Agregararespuestas del ECM (0x510, 0x411) cuando recibe comandos
2. Agregar variabilidad de RPM en Engine Status (0x19D)
3. Agregar detección de "START button pressed" para manejo automático
4. Agregar módulos adicionales (BCM, DIM, etc)
5. Grabar/reproducir secuencias reales de vehículos

═════════════════════════════════════════════════════════════════════════════
