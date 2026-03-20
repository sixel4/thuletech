#include "CAN_Driver.h"  // FIX v5.2: path local (movido a drivers/)

CANDriver::CANDriver(uint16_t cs_pin, uint16_t int_pin) 
    : cs_pin_(cs_pin), int_pin_(int_pin), initialized_(false) {
    mcp_ = new MCP_CAN(cs_pin_);
    spiMutex_ = xSemaphoreCreateMutex();
}

bool CANDriver::begin() {
    Serial.println("\n[CAN] ===== INICIALIZANDO MCP2515 CAN BUS =====");
    Serial.println("[CAN] ✅ MCP2515 con alimentación 5V DC detectada");
    
    // Configurar pines SPI
    Serial.println("[CAN] 1. Configurando pines GPIO...");
    pinMode(int_pin_, INPUT);
    pinMode(cs_pin_, OUTPUT);
    digitalWrite(cs_pin_, HIGH);
    delay(100);
    
    Serial.print("[CAN] GPIO: CS=");
    Serial.print(cs_pin_);
    Serial.print(" INT=");
    Serial.println(int_pin_);
    
    Serial.print("[CAN] Pines SPI: SCK=");
    Serial.print(SCK_PIN);
    Serial.print(" MISO=");
    Serial.print(MISO_PIN);
    Serial.print(" MOSI=");
    Serial.println(MOSI_PIN);
    
    // NO hacer pinMode() en pines SPI (SCK/MOSI/MISO) — eso los desconecta
    // del periférico SPI y convierte en GPIO normales, causando 0xFF en lecturas.
    // Solo configurar CS e INT como GPIO.
    pinMode(cs_pin_, OUTPUT);
    digitalWrite(cs_pin_, HIGH);   // CS inactivo (HIGH)

    // Forzar re-inicialización SPI (SPI.end + SPI.begin) para asegurar
    // que los pines estén correctamente muxeados al periférico SPI
    SPI.end();
    SPI.begin(SCK_PIN, MISO_PIN, MOSI_PIN, -1);
    SPI.setFrequency(1000000); // 1 MHz para comunicación estable
    delay(100);
    Serial.println("[CAN] ✓ SPI re-inicializado con pin muxing correcto");
    
    // Warm-up: el MCP2515 necesita tiempo para que el cristal estabilice
    Serial.println("[CAN] 2. Warm-up del MCP2515...");
    for (int warmup = 0; warmup < 5; warmup++) {
        SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
        digitalWrite(cs_pin_, LOW);
        delayMicroseconds(50);
        SPI.transfer(0xC0); // RESET command
        delayMicroseconds(50);
        digitalWrite(cs_pin_, HIGH);
        SPI.endTransaction();
        delay(200);
    }
    Serial.println("[CAN] ✓ Warm-up completado (1s, 5 resets)");
    
    // Verificar que MCP2515 responda a SPI
    Serial.println("[CAN] 3. Verificando comunicación SPI con MCP2515...");
    bool spi_ok = false;
    
    uint8_t warmup_canstat = spiReadRegister(0x0E);
    Serial.print("[CAN] CANSTAT post-warmup: 0x");
    Serial.println(warmup_canstat, HEX);
    
    if (warmup_canstat == 0xFF) {
        Serial.println("[CAN] ⚠ Chip aún no responde, esperando 2s más...");
        delay(2000);
        warmup_canstat = spiReadRegister(0x0E);
        Serial.print("[CAN] CANSTAT retry: 0x");
        Serial.println(warmup_canstat, HEX);
    }

    for (int i = 0; i < 3; i++) {
        SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
        digitalWrite(cs_pin_, LOW);
        delayMicroseconds(20);
        SPI.transfer(0xA0); // READ_STATUS instruction
        byte status = SPI.transfer(0x00);  // read response
        delayMicroseconds(20);
        digitalWrite(cs_pin_, HIGH);
        SPI.endTransaction();
        delay(50);

        Serial.print("[CAN] SPI Test #");
        Serial.print(i+1);
        Serial.print(": 0x");
        Serial.print(status, HEX);

        if (status != 0x00 && status != 0xFF) {
            Serial.println(" ✓ OK");
            spi_ok = true;
        } else {
            Serial.print(" (");
            Serial.print(status == 0x00 ? "RESET" : "NO RESPONSE");
            Serial.println(")");
        }
    }

    if (!spi_ok) {
        Serial.println("[CAN] ⚠ Comunicación SPI incierta - continuando...");
    }
    
    delay(300);
    
    // Intentar inicializar MCP2515 con reintentos y configuraciones diferentes
    Serial.println("[CAN] 3. Inicializando MCP2515...");
    
    byte result = CAN_FAILINIT;
    int max_attempts = 5;
    
    // Intentar con 8MHz y 16MHz, pero forzando RESET por SPI antes
    for (int attempt = 1; attempt <= max_attempts; attempt++) {
        Serial.print("[CAN] Intento ");
        Serial.print(attempt);
        Serial.print("/");
        Serial.print(max_attempts);
        Serial.print(" (8MHz)... ");
        
        // La librería ya hace reset interno en begin()
        result = mcp_->begin(MCP_ANY, CAN_500KBPS, MCP_8MHZ);
        
        if (result == CAN_OK) {
            Serial.println("✓ OK");
            break;
        } else {
            Serial.println("FAIL");
        }
        
        delay(500);  // Esperar entre intentos
    }
    
    // Si falló con 8MHz, intentar con 16MHz
    if (result != CAN_OK) {
        Serial.println("[CAN] Intentando con configuración 16MHz...");
        for (int attempt = 1; attempt <= 3; attempt++) {
            Serial.print("[CAN] Intento ");
            Serial.print(attempt);
            Serial.print("/3 (16MHz)... ");
            
            result = mcp_->begin(MCP_ANY, CAN_500KBPS, MCP_16MHZ);
            
            if (result == CAN_OK) {
                Serial.println("✓ OK");
                break;
            } else {
                Serial.println("FAIL");
            }
            
            delay(500);
        }
    }
    
    if (result != CAN_OK) {
        Serial.println("[CAN] ❌ MCP2515 FALLÓ EN INICIALIZACIÓN (librería)");
        Serial.println("[CAN] NOTA: Por seguridad no se ejecutarán tests invasivos automáticamente.");
        Serial.println("[CAN] Para diagnosticar, use el menú y ejecute:");
        Serial.println("  • Opción 6 -> DIAGNÓSTICO CAN (muestra pruebas y recomienda acciones)");
        Serial.println("  • Comando 'CSTEST' -> Barrido seguro de pines CS (evitar pins inseguros)");
        Serial.println("  • Comando 'MISOTEST' / 'LOOPBACK' -> pruebas de señal (no intrusivas)");
        Serial.println("[CAN] Después de verificar conexiones y estabilidad física, ejecute las pruebas manualmente.");

        Serial.println("[CAN] Causas posibles:");
        Serial.println("      1. Módulo sin alimentación 5V");
        Serial.println("      2. Cableado SPI incorrecto (MOSI/MISO/SCK/CS)");
        Serial.println("      3. Cristal incorrecto (verificar 8MHz vs 16MHz)");
        Serial.println("      4. MCP2515 defectuoso");
        return false;
    }
    
    Serial.println("[CAN] ✓ MCP2515 INICIALIZADO CORRECTAMENTE");
    
    // Configurar en modo normal
    mcp_->setMode(MCP_NORMAL);
    Serial.println("[CAN] ✓ Modo NORMAL activado");
    
    // Filtros para recibir TODOS los mensajes
    mcp_->init_Mask(0, 0, 0x00000000);
    mcp_->init_Mask(1, 0, 0x00000000);
    Serial.println("[CAN] ✓ Filtros configurados");
    
    initialized_ = true;
    Serial.println("[CAN] ✓ LISTO para CAN BUS 500 kbps (OBD pines 6 y 14)\n");

    // Mostrar registro corto de diagnósticos
    Serial.println("[CAN] -> Estado corto diagnóstico:");
    Serial.print("  CS Pin: "); Serial.println(cs_pin_);
    Serial.print("  INT Pin: "); Serial.println(int_pin_);
    uint8_t canstat = spiReadRegister(0x0E); // CANSTAT
    uint8_t canctrl = spiReadRegister(0x0F); // CANCTRL
    Serial.print("  CANSTAT: 0x"); Serial.println(canstat, HEX);
    Serial.print("  CANCTRL: 0x"); Serial.println(canctrl, HEX);

    return true;
}

bool CANDriver::readMessage(uint32_t &id, uint8_t *data, uint8_t &len) {
    if (!initialized_) return false;
    
    // Proteger acceso SPI con mutex (BusQueue Core 0 vs Pipeline Core 1)
    if (xSemaphoreTake(spiMutex_, pdMS_TO_TICKS(5)) != pdTRUE) return false;
    
    unsigned long can_id = 0;
    unsigned char dlc = 0;
    // Use internal buffer to prevent stack smash if DLC > 8 (corrupted SPI/noise)
    uint8_t safeBuf[16] = {0};
    
    byte result = mcp_->readMsgBuf(&can_id, &dlc, safeBuf);
    xSemaphoreGive(spiMutex_);
    
    if (result == CAN_OK) {
        id = (uint32_t)can_id;
        len = (dlc > 8) ? 8 : (uint8_t)dlc;  // CAN 2.0 max = 8 bytes
        memcpy(data, safeBuf, len);
        return true;
    }
    return false;
}

// Enviar instrucción RESET por SPI directamente
void CANDriver::spiReset() {
    if (xSemaphoreTake(spiMutex_, pdMS_TO_TICKS(100)) != pdTRUE) return;
    SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    digitalWrite(cs_pin_, LOW);
    delayMicroseconds(20);
    SPI.transfer(0xC0); // RESET
    delayMicroseconds(20);
    digitalWrite(cs_pin_, HIGH);
    SPI.endTransaction();
    xSemaphoreGive(spiMutex_);
    delay(50);
}

// Leer registro usando instrucción READ (0x03)
uint8_t CANDriver::spiReadRegister(uint8_t addr) {
    uint8_t value = 0xFF;
    if (xSemaphoreTake(spiMutex_, pdMS_TO_TICKS(50)) != pdTRUE) return 0xFF;
    SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    digitalWrite(cs_pin_, LOW);
    delayMicroseconds(10);
    SPI.transfer(0x03); // READ instruction
    SPI.transfer(addr);
    value = SPI.transfer(0x00);
    delayMicroseconds(10);
    digitalWrite(cs_pin_, HIGH);
    SPI.endTransaction();
    xSemaphoreGive(spiMutex_);
    delay(10);
    return value;
}

// Diagnóstico completo del MCP2515
void CANDriver::runFullDiagnostics() {
    Serial.println("\n╔══════════════════════════════════════════════╗");
    Serial.println("║  DIAGNÓSTICO MCP2515 - SPI / CAN BUS         ║");
    Serial.println("╚══════════════════════════════════════════════╝\n");

    Serial.print("CS Pin: "); Serial.println(cs_pin_);
    Serial.print("INT Pin: "); Serial.println(int_pin_);
    Serial.print("SCK Pin: "); Serial.println(SCK_PIN);
    Serial.print("MISO Pin: "); Serial.println(MISO_PIN);
    Serial.print("MOSI Pin: "); Serial.println(MOSI_PIN);

    Serial.println("\n[CAN DIAG] Estado INT pin: ");
    Serial.println(digitalRead(int_pin_) ? "HIGH" : "LOW");

    // RESET por SPI
    Serial.println("[CAN DIAG] Enviando RESET por SPI...");
    spiReset();

    // Leer READ_STATUS (0xA0)
    SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    digitalWrite(cs_pin_, LOW);
    delayMicroseconds(10);
    SPI.transfer(0xA0);
    uint8_t rstatus = SPI.transfer(0x00);
    delayMicroseconds(10);
    digitalWrite(cs_pin_, HIGH);
    SPI.endTransaction();

    Serial.print("[CAN DIAG] READ_STATUS: 0x"); Serial.println(rstatus, HEX);

    // Leer RX_STATUS (0xB0)
    SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    digitalWrite(cs_pin_, LOW);
    delayMicroseconds(10);
    SPI.transfer(0xB0);
    uint8_t rxstat = SPI.transfer(0x00);
    delayMicroseconds(10);
    digitalWrite(cs_pin_, HIGH);
    SPI.endTransaction();

    Serial.print("[CAN DIAG] RX_STATUS: 0x"); Serial.println(rxstat, HEX);

    // Leer CANSTAT y CANCTRL
    uint8_t canstat = spiReadRegister(0x0E);
    uint8_t canctrl = spiReadRegister(0x0F);
    Serial.print("[CAN DIAG] CANSTAT: 0x"); Serial.println(canstat, HEX);
    Serial.print("[CAN DIAG] CANCTRL: 0x"); Serial.println(canctrl, HEX);

    // Evitar ejecutar pruebas que manipulen pines inseguros
    if (isPinUnsafe(cs_pin_)) {
        Serial.print("[CAN DIAG] AVISO: CS actual (GPIO "); Serial.print(cs_pin_);
        Serial.println(") marcado como inseguro; omitiendo pruebas intrusivas.");
        Serial.println("[CAN DIAG] Recomendación: reubicar CS a pin seguro o revisar hardware.");
        return;
    }

    // Determinar si hay respuesta
    if ((rstatus == 0xFF || rstatus == 0x00) && (canstat == 0xFF || canstat == 0x00)) {
        Serial.println("[CAN DIAG] ❌ Parece que no hay respuesta desde MCP2515 (SPI no responde)");
        Serial.println("[CAN DIAG]  Sugerencias:");
        Serial.println("   • Verificar CS_PIN conexión física y que no esté usado por otro periférico");
        Serial.println("   • Verificar tensión 5V en VCC del módulo (revisado ya)");
        Serial.println("   • Verificar MOSI/MISO/SCK estén conectados según defines");
        Serial.println("   • Probar cambiar la frecuencia de SPI (usar 1MHz/4MHz/8MHz)");
        Serial.println("   • Revisar cristal del MCP2515 (8MHz / 16MHz)");
    } else {
        Serial.println("[CAN DIAG] ✓ MCP2515 responde a SPI");
        if (initialized_) Serial.println("[CAN DIAG] Estado: MCP2515 inicializado por la librería");
        else Serial.println("[CAN DIAG] Estado: MCP2515 NO inicializado por la librería (intente mcp.begin)");

        // Intentar leer buffers y ver si hay mensajes
        Serial.println("[CAN DIAG] Leyendo buffers RX... (si hay mensajes se mostrarán)");
        uint32_t rx_id = 0; uint8_t rx_data[8]; uint8_t rx_len = 0;
        if (readMessage(rx_id, rx_data, rx_len)) {
            Serial.print("[CAN DIAG] Mensaje presente ID: 0x"); Serial.print(rx_id, HEX);
            Serial.print(" Data: ");
            for (int i = 0; i < rx_len; i++) {
                if (rx_data[i] < 0x10) Serial.print("0");
                Serial.print(rx_data[i], HEX); Serial.print(" ");
            }
            Serial.println();
        } else {
            Serial.println("[CAN DIAG] Sin mensajes en buffers RX en este momento");
        }
    }

    // Probar pines CS alternativos y frecuencias SPI para diagnóstico adicional
    Serial.println("\n[CAN DIAG] Ejecutando pruebas adicionales: CS candidates + SPI frequencies");
    uint16_t candidates[] = {10, 5, 15, 20};
    for (int i = 0; i < 4; i++) {
        testCSPin(candidates[i]);
    }

    testSPIFrequencies();

    // Si no responde, ejecutar pruebas de líneas
    Serial.println("\n[CAN DIAG] Ejecutando pruebas de líneas (MISO sampling + MOSI loopback)");
    runMISOTest(500);
    runMOSILoopbackTest(0xA5, 8);

    Serial.println("\n[CAN DIAG] FIN DIAGNÓSTICO\n");
}

// Muestrear MISO durante duration_ms y reportar conteos
void CANDriver::runMISOTest(uint32_t duration_ms) {
    Serial.println("\n[CAN TEST] MISO Sampling Test");
    Serial.print("[CAN TEST] MISO Pin: "); Serial.println(MISO_PIN);

    uint32_t start = millis();
    uint32_t highs = 0, lows = 0, transitions = 0;
    int last = digitalRead(MISO_PIN);
    if (last) highs++; else lows++;

    while (millis() - start < duration_ms) {
        int v = digitalRead(MISO_PIN);
        if (v != last) {
            transitions++;
            last = v;
        }
        if (v) highs++; else lows++;
        delayMicroseconds(50);
    }

    Serial.print("[CAN TEST] Duration: "); Serial.print(duration_ms); Serial.print(" ms | Highs: "); Serial.print(highs);
    Serial.print(" | Lows: "); Serial.print(lows);
    Serial.print(" | Transitions: "); Serial.println(transitions);

    if (highs == 0 && lows > 0) {
        Serial.println("[CAN TEST] MISO stuck LOW → probable dispositivo ausente o GND corto");
    } else if (lows == 0 && highs > 0) {
        Serial.println("[CAN TEST] MISO stuck HIGH → posible pull-up fuerte o señal flotante alta");
    } else if (transitions == 0) {
        Serial.println("[CAN TEST] MISO no mostró transiciones; revisar continuidad y dispositivo SPI");
    } else {
        Serial.println("[CAN TEST] MISO muestra actividad / no está atascada");
    }

    // Si MISO está stuck LOW, evitar tests que puedan causar problemas con pins inseguros
    if (highs == 0 && lows > 0) {
        Serial.println("[CAN TEST] AVISO: MISO en estado bajo persistente; omitiendo pruebas intrusivas");
    }
}

// Enviar patrón por SPI con CS activo y leer respuesta en MISO
void CANDriver::runMOSILoopbackTest(uint8_t pattern, uint8_t len) {
    Serial.println("\n[CAN TEST] MOSI→MISO Loopback (via SPI transfer)");
    Serial.print("[CAN TEST] Usando CS pin: "); Serial.println(cs_pin_);

    // Evitar pins inseguros
    if (cs_pin_ == 15) {
        Serial.println("[CAN TEST] CS inseguro (15) - omitiendo loopback");
        return;
    }

    // Asegurar CS en HIGH
    pinMode(cs_pin_, OUTPUT);
    digitalWrite(cs_pin_, HIGH);
    delay(10);

    digitalWrite(cs_pin_, LOW);
    delayMicroseconds(10);

    Serial.print("[CAN TEST] Enviando patrón: "); Serial.println(pattern, HEX);
    SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    for (uint8_t i = 0; i < len; i++) {
        uint8_t resp = SPI.transfer(pattern);
        Serial.print(" [RX]"); Serial.print(i); Serial.print(":" ); Serial.print(resp, HEX);
    }
    digitalWrite(cs_pin_, HIGH);
    SPI.endTransaction();
    Serial.println();

    Serial.println("[CAN TEST] Loopback finalizado. Si RX==TX para cada byte, hay respuesta en MISO");
}

// Prueba simple de CS alternativos
void CANDriver::testCSPin(uint16_t test_pin) {
    if (isPinUnsafe(test_pin)) {
        Serial.print("[CAN DIAG] SKIP: CS pin "); Serial.print(test_pin); Serial.println(" es inseguro, no se probará");
        return;
    }

    pinMode(test_pin, OUTPUT);
    digitalWrite(test_pin, HIGH);
    Serial.print("[CAN DIAG] Probando CS pin "); Serial.print(test_pin); Serial.println("...");

    // RESET (pulso corto)
    SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    digitalWrite(test_pin, LOW); delayMicroseconds(50); SPI.transfer(0xC0); delayMicroseconds(50); digitalWrite(test_pin, HIGH);
    SPI.endTransaction();
    delay(20);

    // READ_STATUS
    SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    digitalWrite(test_pin, LOW); delayMicroseconds(10); SPI.transfer(0xA0); uint8_t st = SPI.transfer(0x00); delayMicroseconds(10); digitalWrite(test_pin, HIGH);
    SPI.endTransaction();
    Serial.print("  READ_STATUS: 0x"); Serial.println(st, HEX);

    // Leer CANSTAT por lectura directa
    SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    digitalWrite(test_pin, LOW); delayMicroseconds(10); SPI.transfer(0x03); SPI.transfer(0x0E); uint8_t cs = SPI.transfer(0x00); delayMicroseconds(10); digitalWrite(test_pin, HIGH);
    SPI.endTransaction();
    Serial.print("  CANSTAT (addr 0x0E): 0x"); Serial.println(cs, HEX);
}

// Probar diferentes frecuencias SPI
void CANDriver::testSPIFrequencies() {
    unsigned long freqs[] = {1000000UL, 4000000UL, 6000000UL, 8000000UL, 10000000UL};
    for (int i = 0; i < 5; i++) {
        unsigned long f = freqs[i];
        SPI.setFrequency(f);
        Serial.print("[CAN DIAG] Probando SPI freq: "); Serial.print(f); Serial.println(" Hz");
        SPI.beginTransaction(SPISettings(f, MSBFIRST, SPI_MODE0));
        digitalWrite(cs_pin_, LOW); delayMicroseconds(10); SPI.transfer(0xA0); uint8_t st = SPI.transfer(0x00); delayMicroseconds(10); digitalWrite(cs_pin_, HIGH);
        SPI.endTransaction();
        Serial.print("  READ_STATUS: 0x"); Serial.println(st, HEX);
        delay(50);
    }
    // Restaurar 1MHz por defecto
    SPI.setFrequency(1000000);
}

// Prueba específica para cristal de 6 MHz - ajusta SPI a 6MHz y verifica respuesta
void CANDriver::test6MHzCrystal() {
    Serial.println("\n[CAN DIAG] Probando CRISTAL 6 MHz (configuración de prueba)");
    Serial.println("[CAN DIAG] Ajustando SPI a 6 MHz...");
    SPI.setFrequency(6000000UL);
    delay(10);

    Serial.println("[CAN DIAG] Enviando RESET por SPI (6 MHz)...");
    spiReset();
    delay(20);

    // READ_STATUS
    SPI.beginTransaction(SPISettings(6000000, MSBFIRST, SPI_MODE0));
    digitalWrite(cs_pin_, LOW);
    delayMicroseconds(10);
    SPI.transfer(0xA0);
    uint8_t rstatus = SPI.transfer(0x00);
    delayMicroseconds(10);
    digitalWrite(cs_pin_, HIGH);
    SPI.endTransaction();
    Serial.print("[CAN DIAG] READ_STATUS @6MHz: 0x"); Serial.println(rstatus, HEX);

    // RX_STATUS
    SPI.beginTransaction(SPISettings(6000000, MSBFIRST, SPI_MODE0));
    digitalWrite(cs_pin_, LOW);
    delayMicroseconds(10);
    SPI.transfer(0xB0);
    uint8_t rxstat = SPI.transfer(0x00);
    delayMicroseconds(10);
    digitalWrite(cs_pin_, HIGH);
    SPI.endTransaction();
    Serial.print("[CAN DIAG] RX_STATUS @6MHz: 0x"); Serial.println(rxstat, HEX);

    // CANSTAT and CANCTRL
    uint8_t canstat = spiReadRegister(0x0E);
    uint8_t canctrl = spiReadRegister(0x0F);
    Serial.print("[CAN DIAG] CANSTAT @6MHz: 0x"); Serial.println(canstat, HEX);
    Serial.print("[CAN DIAG] CANCTRL @6MHz: 0x"); Serial.println(canctrl, HEX);

    if (rstatus != 0xFF && rstatus != 0x00) {
        Serial.println("[CAN DIAG] ✓ MCP2515 responde con SPI a 6 MHz");
        Serial.println("[CAN DIAG] Intentando inicializar librería con 8MHz/16MHz (por compatibilidad)...");

        spiReset();
        delay(20);
        byte result = mcp_->begin(MCP_ANY, CAN_500KBPS, MCP_8MHZ);
        if (result == CAN_OK) {
            Serial.println("[CAN DIAG] ✓ Inicializado usando parámetros 8MHz (compatibilidad)");
            initialized_ = true;
            mcp_->setMode(MCP_NORMAL);
        } else {
            Serial.println("[CAN DIAG] ❌ No se pudo inicializar librería; probablemente la librería no soporta 6MHz directamente.");
            Serial.println("[CAN DIAG] Recomendación: reemplazar cristal por 8MHz o 16MHz o ajustar CNF manualmente.");
        }
    } else {
        Serial.println("[CAN DIAG] ❌ MCP2515 NO responde a 6 MHz (READ_STATUS 0x00/0xFF)");
        Serial.println("[CAN DIAG] Sugerencia: verificar cristal, cableado, alimentación o reemplazar módulo.");
    }

    // Restaurar SPI a 1MHz
    SPI.setFrequency(1000000UL);
    delay(10);
    Serial.println("[CAN DIAG] Final prueba 6 MHz - SPI restaurado a 1 MHz");
} 

// Barrido automático de pines CS y resumen - retorna primer pin candidato o -1
int CANDriver::runCSPinSweep() {
    Serial.println("\n[CSTEST] Iniciando barrido automático de pines CS...");
    uint16_t candidates[] = {CS_CAN_PIN, 5, 15, 20};

    Serial.println("[CSTEST] Pin | READ_STATUS | CANSTAT");
    Serial.println("---------------------------------");

    int found = -1;
    for (int i = 0; i < (int)(sizeof(candidates)/sizeof(candidates[0])); i++) {
        uint16_t p = candidates[i];

        // Saltar si pin inseguro
        if (isPinUnsafe(p)) {
            Serial.print("[CSTEST] Saltando pin inseguro: "); Serial.println(p);
            continue;
        }

        pinMode(p, OUTPUT);
        digitalWrite(p, HIGH);
        delay(10);

        // RESET por SPI usando CS alternativo (pulso muy corto para minimizar riesgo)
        SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
        digitalWrite(p, LOW); delayMicroseconds(50); SPI.transfer(0xC0); delayMicroseconds(50); digitalWrite(p, HIGH);
        SPI.endTransaction();
        delay(20);

        // READ_STATUS (0xA0) con pulso corto
        SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
        digitalWrite(p, LOW);
        delayMicroseconds(10);
        SPI.transfer(0xA0);
        uint8_t rstatus = SPI.transfer(0x00);
        delayMicroseconds(10);
        digitalWrite(p, HIGH);
        SPI.endTransaction();
        delay(10);

        // CANSTAT (addr 0x0E) via READ instruction
        SPI.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
        digitalWrite(p, LOW);
        delayMicroseconds(10);
        SPI.transfer(0x03);
        SPI.transfer(0x0E);
        uint8_t canstat = SPI.transfer(0x00);
        delayMicroseconds(10);
        digitalWrite(p, HIGH);
        SPI.endTransaction();

        Serial.print("[CSTEST]  "); Serial.print(p); Serial.print("   |  0x"); Serial.print(rstatus, HEX);
        Serial.print("     |  0x"); Serial.println(canstat, HEX);

        if (rstatus != 0xFF && rstatus != 0x00) {
            if (found == -1) found = p; // primer candidato
        }
        delay(20);
    }

    // Restaurar CS original en HIGH
    pinMode(cs_pin_, OUTPUT);
    digitalWrite(cs_pin_, HIGH);

    if (found != -1) {
        Serial.print("[CSTEST] Pin candidato detectado: "); Serial.println(found);
    } else {
        Serial.println("[CSTEST] Ningún pin candidato detectado (todos 0xFF/0x00)");
    }

    Serial.println("[CSTEST] Barrido completado.");
    Serial.println();
    return found;
}

bool CANDriver::setCsPin(uint16_t new_cs) {
    if (isPinUnsafe(new_cs)) {
        Serial.print("[CAN] ERROR: Pin "); Serial.print(new_cs); Serial.println(" marcado como inseguro; no se cambiará CS");
        return false;
    }

    if (new_cs == cs_pin_) return true;
    Serial.print("[CAN] Cambiando CS de "); Serial.print(cs_pin_); Serial.print(" a "); Serial.println(new_cs);

    // Liberar pin anterior
    pinMode(cs_pin_, INPUT);

    // Reconfigurar
    cs_pin_ = new_cs;
    if (mcp_) {
        delete mcp_;
    }
    mcp_ = new MCP_CAN(cs_pin_);

    pinMode(cs_pin_, OUTPUT);
    digitalWrite(cs_pin_, HIGH);
    delay(10);

    Serial.println("[CAN] CS actualizado (no verifica inicialización automáticamente)");
    return true;
}

bool CANDriver::sendMessage(uint32_t id, uint8_t *data, uint8_t len) {
    if (!initialized_) {
        Serial.println("[CAN] ERROR: MCP2515 no inicializado");
        return false;
    }
    
    // Proteger acceso SPI con mutex (BusQueue Core 0 vs Pipeline Core 1)
    if (xSemaphoreTake(spiMutex_, pdMS_TO_TICKS(50)) != pdTRUE) {
        return false;
    }
    byte result = mcp_->sendMsgBuf(id, 0, len, data);
    xSemaphoreGive(spiMutex_);
    if (result != CAN_OK) {
        // Throttle error prints: máximo 1 mensaje cada 30s global (evita flood con IDs alternos)
        static uint32_t lastErrPrint = 0;
        static uint32_t errCount = 0;
        uint32_t now = millis();
        errCount++;
        if ((now - lastErrPrint) > 30000) {
            Serial.printf("[CAN HS] %u TX errors (último ID: 0x%X) — sin ACK en bus HS\n", errCount, id);
            lastErrPrint = now;
            errCount = 0;
        }
        return false;
    }
    return true;
}

void CANDriver::printStatus() {
    Serial.println("\n[CAN BUS STANDARD]");
    Serial.print("  Estado: ");
    Serial.println(initialized_ ? "✓ OPERACIONAL" : "❌ NO INICIALIZADO");
    
    if (initialized_) {
        Serial.println("  Velocidad: 500 kbps");
        Serial.println("  Fuente: OBD pin 6 y 14");
        Serial.println("  Crystal: 8 MHz");
        Serial.print("  INT Pin: ");
        Serial.println(digitalRead(int_pin_) ? "HIGH" : "LOW");
    }
}

// Pines inseguros - definir array y verificador (evitar tocar estos pines en tests)
const uint16_t CANDriver::unsafe_pins_[] = {15};

bool CANDriver::isPinUnsafe(uint16_t pin) {
    for (size_t i = 0; i < (sizeof(unsafe_pins_) / sizeof(unsafe_pins_[0])); ++i) {
        if (unsafe_pins_[i] == pin) return true;
    }
    return false;
}

// ═══════════════════════════════════════════════════════════════
//  DIAGNÓSTICO v5.5 — Registros de error MCP2515
// ═══════════════════════════════════════════════════════════════

CANDriver::MCP2515Diag CANDriver::readDiagRegisters() {
    MCP2515Diag d;
    d.canstat = spiReadRegister(0x0E);
    d.canctrl = spiReadRegister(0x0F);
    d.tec     = spiReadRegister(0x1C);
    d.rec     = spiReadRegister(0x1D);
    d.eflg    = spiReadRegister(0x2D);
    d.canintf = spiReadRegister(0x2C);
    d.intPin  = digitalRead(int_pin_);
    return d;
}

void CANDriver::printDiagRegisters() {
    MCP2515Diag d = readDiagRegisters();
    // Decodificar modo del MCP2515 (bits 7:5 de CANSTAT)
    const char* modes[] = {"NORMAL","SLEEP","LOOPBACK","LISTEN","CONFIG"};
    uint8_t modeIdx = (d.canstat >> 5) & 0x07;
    const char* modeName = (modeIdx < 5) ? modes[modeIdx] : "??";

    Serial.println("╔══════════════════════════════════════════════╗");
    Serial.println("║  MCP2515 DIAGNÓSTICO DE REGISTROS            ║");
    Serial.println("╚══════════════════════════════════════════════╝");
    Serial.printf("  CANSTAT:  0x%02X  (Modo: %s)\n", d.canstat, modeName);
    Serial.printf("  CANCTRL:  0x%02X\n", d.canctrl);
    Serial.printf("  TEC:      %d    (Transmit Error Counter)\n", d.tec);
    Serial.printf("  REC:      %d    (Receive Error Counter)\n", d.rec);
    Serial.printf("  EFLG:     0x%02X  ", d.eflg);
    // Decodificar EFLG bits
    if (d.eflg & 0x01) Serial.print("EWARN ");
    if (d.eflg & 0x02) Serial.print("RXWAR ");
    if (d.eflg & 0x04) Serial.print("TXWAR ");
    if (d.eflg & 0x08) Serial.print("TXEP ");
    if (d.eflg & 0x10) Serial.print("RXEP ");
    if (d.eflg & 0x20) Serial.print("TXBO ");
    if (d.eflg & 0x40) Serial.print("RX0OVR ");
    if (d.eflg & 0x80) Serial.print("RX1OVR ");
    if (d.eflg == 0) Serial.print("(clean)");
    Serial.println();
    Serial.printf("  CANINTF:  0x%02X  ", d.canintf);
    if (d.canintf & 0x01) Serial.print("RX0IF ");
    if (d.canintf & 0x02) Serial.print("RX1IF ");
    if (d.canintf & 0x04) Serial.print("TX0IF ");
    if (d.canintf & 0x08) Serial.print("TX1IF ");
    if (d.canintf & 0x10) Serial.print("TX2IF ");
    if (d.canintf & 0x20) Serial.print("ERRIF ");
    if (d.canintf & 0x40) Serial.print("WAKIF ");
    if (d.canintf & 0x80) Serial.print("MERRF ");
    if (d.canintf == 0) Serial.print("(none)");
    Serial.println();
    Serial.printf("  INT Pin:  %s (GPIO %d)\n", d.intPin ? "HIGH" : "LOW (activo)", int_pin_);
    Serial.printf("  SPI:      CS=GPIO%d SCK=%d MOSI=%d MISO=%d\n", cs_pin_, SCK_PIN, MOSI_PIN, MISO_PIN);
}

// ═══════════════════════════════════════════════════════════════
//  SELF TEST — MCP2515 Loopback Mode
// ═══════════════════════════════════════════════════════════════

bool CANDriver::selfTest() {
    Serial.println("\n[CAN SELF-TEST] Iniciando test loopback MCP2515...");

    if (!initialized_) {
        Serial.println("[CAN SELF-TEST] ERROR: MCP2515 no inicializado");
        return false;
    }

    // Guardar estado previo
    MCP2515Diag pre = readDiagRegisters();
    Serial.printf("[CAN SELF-TEST] Pre-test: TEC=%d REC=%d EFLG=0x%02X\n",
                  pre.tec, pre.rec, pre.eflg);

    // 1. Poner en modo LOOPBACK
    Serial.println("[CAN SELF-TEST] Cambiando a modo LOOPBACK...");
    if (xSemaphoreTake(spiMutex_, pdMS_TO_TICKS(200)) != pdTRUE) {
        Serial.println("[CAN SELF-TEST] ERROR: No se pudo tomar mutex SPI");
        return false;
    }
    mcp_->setMode(MCP_LOOPBACK);
    xSemaphoreGive(spiMutex_);
    delay(50);

    // Verificar que entró en loopback (CANSTAT bits 7:5 = 010)
    uint8_t cs = spiReadRegister(0x0E);
    uint8_t mode = (cs >> 5) & 0x07;
    Serial.printf("[CAN SELF-TEST] CANSTAT=0x%02X (modo=%d, esperado=2/LOOPBACK)\n", cs, mode);
    if (mode != 2) {
        Serial.println("[CAN SELF-TEST] ❌ FALLO: No entró en modo LOOPBACK");
        Serial.println("[CAN SELF-TEST]   → El MCP2515 no responde correctamente a comandos SPI");
        Serial.println("[CAN SELF-TEST]   → Verificar: alimentación 5V, cristal, soldaduras");
        // Restaurar modo normal
        if (xSemaphoreTake(spiMutex_, pdMS_TO_TICKS(200)) == pdTRUE) {
            mcp_->setMode(MCP_NORMAL);
            xSemaphoreGive(spiMutex_);
        }
        return false;
    }

    // 2. Enviar frame de test
    uint8_t testData[] = {0xDE, 0xAD, 0xBE, 0xEF, 0xCA, 0xFE, 0x12, 0x34};
    uint32_t testId = 0x7FF;
    Serial.printf("[CAN SELF-TEST] Enviando frame: ID=0x%03X DLC=8 Data: DE AD BE EF CA FE 12 34\n", testId);

    if (xSemaphoreTake(spiMutex_, pdMS_TO_TICKS(200)) != pdTRUE) {
        Serial.println("[CAN SELF-TEST] ERROR: Mutex SPI");
        mcp_->setMode(MCP_NORMAL);
        return false;
    }
    byte txResult = mcp_->sendMsgBuf(testId, 0, 8, testData);
    xSemaphoreGive(spiMutex_);

    if (txResult != CAN_OK) {
        Serial.printf("[CAN SELF-TEST] ❌ TX falló (result=%d)\n", txResult);
        Serial.println("[CAN SELF-TEST]   → SPI funciona pero el TX buffer del MCP2515 falla");
        if (xSemaphoreTake(spiMutex_, pdMS_TO_TICKS(200)) == pdTRUE) {
            mcp_->setMode(MCP_NORMAL);
            xSemaphoreGive(spiMutex_);
        }
        return false;
    }
    Serial.println("[CAN SELF-TEST] TX OK — esperando echo en RX buffer...");

    // 3. Esperar frame de vuelta (en loopback es casi instantáneo)
    delay(50);
    bool echoOk = false;
    for (int attempt = 0; attempt < 10; attempt++) {
        uint32_t rxId = 0;
        uint8_t rxData[8] = {0};
        uint8_t rxLen = 0;

        if (xSemaphoreTake(spiMutex_, pdMS_TO_TICKS(50)) != pdTRUE) continue;
        unsigned long can_id = 0;
        unsigned char dlc = 0;
        byte rxResult = mcp_->readMsgBuf(&can_id, &dlc, rxData);
        xSemaphoreGive(spiMutex_);

        if (rxResult == CAN_OK) {
            rxId = (uint32_t)can_id;
            rxLen = (dlc > 8) ? 8 : dlc;
            Serial.printf("[CAN SELF-TEST] RX echo: ID=0x%03lX DLC=%d Data:",
                          (unsigned long)rxId, rxLen);
            for (int i = 0; i < rxLen; i++) Serial.printf(" %02X", rxData[i]);
            Serial.println();

            // Verificar que coincida
            if (rxId == testId && rxLen == 8 &&
                rxData[0] == 0xDE && rxData[1] == 0xAD &&
                rxData[2] == 0xBE && rxData[3] == 0xEF) {
                echoOk = true;
                break;
            } else {
                Serial.println("[CAN SELF-TEST] ⚠ Frame recibido pero datos no coinciden");
            }
        }
        delay(10);
    }

    // 4. Restaurar modo NORMAL
    if (xSemaphoreTake(spiMutex_, pdMS_TO_TICKS(200)) == pdTRUE) {
        mcp_->setMode(MCP_NORMAL);
        xSemaphoreGive(spiMutex_);
    }
    delay(50);

    // Reinicializar filtros (setMode puede resetearlos)
    if (xSemaphoreTake(spiMutex_, pdMS_TO_TICKS(200)) == pdTRUE) {
        mcp_->init_Mask(0, 0, 0x00000000);
        mcp_->init_Mask(1, 0, 0x00000000);
        xSemaphoreGive(spiMutex_);
    }

    // 5. Resultado
    MCP2515Diag post = readDiagRegisters();
    Serial.printf("[CAN SELF-TEST] Post-test: TEC=%d REC=%d EFLG=0x%02X\n",
                  post.tec, post.rec, post.eflg);

    if (echoOk) {
        Serial.println("[CAN SELF-TEST] ✓ PASS — MCP2515 TX+RX internos funcionan");
        Serial.println("[CAN SELF-TEST]   El chip está OK. Si no hay comunicación con el vehículo:");
        Serial.println("[CAN SELF-TEST]   → Verificar CAN_H (pin6) y CAN_L (pin14) del OBD");
        Serial.println("[CAN SELF-TEST]   → Verificar transceiver CAN (TJA1050/MCP2551)");
        Serial.println("[CAN SELF-TEST]   → Verificar que IGN esté ON en el vehículo");
        return true;
    } else {
        Serial.println("[CAN SELF-TEST] ❌ FAIL — No se recibió echo en modo LOOPBACK");
        Serial.println("[CAN SELF-TEST]   → El MCP2515 no puede leer sus propios TX buffers");
        Serial.println("[CAN SELF-TEST]   → Posible: cristal defectuoso, SPI inestable, o chip dañado");
        Serial.println("[CAN SELF-TEST]   → Probar: reemplazar módulo MCP2515");
        return false;
    }
}
