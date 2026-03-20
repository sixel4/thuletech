/*
 * ImmoStatusScanner.h - Scanner de Byte 0 para ID 0x621 (DID 0xB0 Monitor)
 * ThuleTech HackTools v5.5
 * 
 * ===============================================================
 *  OBJETIVO: Encontrar el Byte 0 que desbloquea DID 0xB0
 * ===============================================================
 *  - Rango operacional: 0x00-0x10 (valores reales GM PK3+)
 *  - Pausa TDM vía mutex durante cada UDS request
 *  - Modifica g_tdm_status_byte cada 2 segundos
 *  - Lee DID 0xB0 cada 500ms con mutex
 *  - Detecta cuando DID != 0x40 (unlock)
 */

#ifndef IMMO_STATUS_SCANNER_H
#define IMMO_STATUS_SCANNER_H

#include <Arduino.h>
#include "core/UDSClient.h"
#include "drivers/SWCAN_Driver.h"

// Forward declarations (funciones externas de vTDMPresenceTask.cpp)
extern void setTDMStatusByte(uint8_t value);
extern bool tdmAcquireBus(uint32_t timeoutMs);
extern void tdmReleaseBus();
extern bool safeReadDID(SWCANDriver* swcan, uint16_t did, uint8_t* respData, uint8_t& respLen);

class ImmoStatusScanner {
public:
    // -----------------------------------------------------
    //  ESTRUCTURAS
    // -----------------------------------------------------
    
    struct ScanResult {
        uint8_t statusByte;      // Byte 0 probado
        uint8_t didB0Value;      // Valor de DID 0xB0 obtenido
        uint32_t timestamp;      // Tiempo del scan
        bool isUnlocked;         // true si didB0Value != 0x40
    };
    
    // -----------------------------------------------------
    //  METODOS PUBLICOS
    // -----------------------------------------------------
    
    ImmoStatusScanner() {
        memset(results_, 0, sizeof(results_));
    }
    
    // Start with SWCAN driver (multi-protocol: UDS + KWP + GMLAN)
    void startMultiProto(SWCANDriver* swcan, uint8_t startByte = 0x00, uint8_t endByte = 0x10) {
        swcan_ = swcan;
        start(nullptr, startByte, endByte);
    }
    
    void start(UDSClient* uds, uint8_t startByte = 0x00, uint8_t endByte = 0x10) {
        if (scanning_) {
            Serial.println("[SCANNER] WARNING: Ya esta escaneando");
            return;
        }
        
        if (!uds && !swcan_) {
            Serial.println("[SCANNER] ERROR: UDSClient nulo y SWCAN nulo");
            return;
        }
        
        scanning_ = true;
        currentStatusByte_ = startByte;
        endByte_ = endByte;
        phaseStartMs_ = millis();
        lastPollMs_ = millis();
        resultCount_ = 0;
        uds_ = uds;
        unlockFound_ = false;
        
        // Configurar Byte 0 inicial en tarea TDM
        setTDMStatusByte(currentStatusByte_);
        
        // Abrir sesión diagnóstica extendida en BCM (multi-probe)
        if (tdmAcquireBus(200)) {
            static const struct { uint32_t tx; uint32_t rx; } bcmAddrs[] = {
                { 0x244, 0x644 }, { 0x241, 0x641 }, { 0x7E1, 0x7E9 }
            };
            bool sessionOK = false;
            for (const auto& a : bcmAddrs) {
                if (uds) {
                    uds->setTxRxIDs(a.tx, a.rx);
                    if (uds->diagnosticSessionControl(0x03)) {
                        Serial.printf("[SCANNER] Session extendida (0x03) abierta en 0x%03X\n", a.tx);
                        sessionOK = true;
                        break;
                    }
                }
            }
            if (!sessionOK) {
                Serial.printf("[SCANNER] Session extendida falló en todas las direcciones — continuando\n");
            }
            tdmReleaseBus();
        }
        
        Serial.println("==============================================");
        Serial.println("  IMMO STATUS BYTE SCANNER v4.1 (BCM Multi)");
        Serial.println("  TDM Core 1: Pausa durante UDS poll");
        Serial.println("  Scanner:    Mutex + DID 0xB0 poll");
        Serial.printf("  Rango:      0x%02X -> 0x%02X (%u valores)\n", startByte, endByte, endByte - startByte + 1);
        Serial.printf("  Tiempo:     ~%u segundos\n", 
                     (endByte - startByte + 1) * 2);
        Serial.println("==============================================");
    }
    
    void stop() {
        if (!scanning_) return;
        
        scanning_ = false;
        
        // Restaurar valor default (0x01 = Key Present)
        setTDMStatusByte(0x01);
        
        Serial.println("\n==============================================");
        Serial.println("  SCAN DETENIDO");
        Serial.printf("  Bytes probados: %u\n", resultCount_);
        Serial.printf("  Unlocks encontrados: %u\n", countUnlocks());
        Serial.println("==============================================");
        
        printResults();
    }
    
    void update() {
        if (!scanning_) return;
        
        uint32_t now = millis();
        
        // 1. Leer DID 0xB0 cada 500ms
        if (now - lastPollMs_ >= pollInterval_) {
            pollDIDStatus();
            lastPollMs_ = now;
        }
        
        // 2. Cambiar a siguiente byte despues de phaseTime
        if (now - phaseStartMs_ >= phaseTime_) {
            // Guardar resultado final de este byte
            if (lastDIDValue_ != 0xFF) {  // Si obtuvimos al menos una lectura
                saveResult(currentStatusByte_, lastDIDValue_);
            }
            
            // Avanzar al siguiente byte
            if (currentStatusByte_ == endByte_) {
                // Fin del scan
                Serial.println("\nOK SCAN COMPLETO!");
                stop();
                return;
            }
            
            currentStatusByte_++;
            
            // Actualizar Byte 0 en tarea TDM (thread-safe)
            setTDMStatusByte(currentStatusByte_);
            
            phaseStartMs_ = now;
            lastDIDValue_ = 0xFF;  // Reset
            
            // Progreso
            if (currentStatusByte_ % 16 == 0) {
                Serial.printf("\n[SCANNER] Progreso: 0x%02X / 0x%02X (%u%%)\n", 
                             currentStatusByte_, endByte_,
                             (currentStatusByte_ * 100) / endByte_);
            }
        }
    }
    
    // -----------------------------------------------------
    //  GETTERS
    // -----------------------------------------------------
    
    bool isScanning() const { return scanning_; }
    uint8_t getCurrentByte() const { return currentStatusByte_; }
    uint8_t getEndByte() const { return endByte_; }
    uint8_t getLastDIDValue() const { return lastDIDValue_; }
    uint8_t getLastNRC() const { return uds_ ? uds_->getLastNRC() : 0; }
    const ScanResult* getResults() const { return results_; }
    uint8_t getResultCount() const { return resultCount_; }
    bool wasUnlockFound() const { return unlockFound_; }
    
    uint8_t countUnlocks() const {
        uint8_t count = 0;
        for (uint8_t i = 0; i < resultCount_; i++) {
            if (results_[i].isUnlocked) count++;
        }
        return count;
    }
    
    // -----------------------------------------------------
    //  CONFIGURACION
    // -----------------------------------------------------

    void setPhaseTime(uint32_t ms) {
        if (ms < 1000) ms = 1000;
        if (ms > 10000) ms = 10000;
        phaseTime_ = ms;
    }
    
    void setPollInterval(uint32_t ms) {
        if (ms < 200) ms = 200;
        if (ms > 2000) ms = 2000;
        pollInterval_ = ms;
    }
    
    // -----------------------------------------------------
    //  RESULTADOS
    // -----------------------------------------------------
    
    void printResults() {
        Serial.println("\n==============================================");
        Serial.println("  RESULTADOS DEL SCAN");
        Serial.println("==============================================");
        
        if (resultCount_ == 0) {
            Serial.println("No se obtuvieron resultados.");
            return;
        }
        
        Serial.println("\nValores que DESBLOQUEARON (DID 0xB0 != 0x40):");
        Serial.println("Byte 0  | DID 0xB0 | Timestamp");
        Serial.println("--------|----------|----------");
        
        bool foundAny = false;
        for (uint8_t i = 0; i < resultCount_; i++) {
            if (results_[i].isUnlocked) {
                Serial.printf("  0x%02X  |   0x%02X   | %lu ms\n",
                             results_[i].statusByte,
                             results_[i].didB0Value,
                             results_[i].timestamp);
                foundAny = true;
            }
        }
        
        if (!foundAny) {
            Serial.println("  (Ninguno)");
        }
        
        Serial.println("\nValores que mantuvieron BLOQUEADO (DID 0xB0 = 0x40):");
        uint16_t blockedCount = 0;
        for (uint8_t i = 0; i < resultCount_; i++) {
            if (!results_[i].isUnlocked) {
                blockedCount++;
            }
        }
        Serial.printf("  Total: %u bytes\n", blockedCount);
    }

private:
    // -----------------------------------------------------
    //  METODOS PRIVADOS
    // -----------------------------------------------------
    
    void pollDIDStatus() {
        // ── Multi-protocol mode (preferred) ──
        if (swcan_) {
            uint8_t resp[8] = {};
            uint8_t rLen = 0;
            bool ok = safeReadDID(swcan_, 0x00B0, resp, rLen);
            if (ok && rLen >= 3) {
                uint8_t didValue = 0xFF;
                if (resp[1] == 0x62 && rLen >= 5) didValue = resp[4];
                else if (resp[1] == 0x5A && rLen >= 4) didValue = resp[3];
                else if (resp[1] == 0xEA && rLen >= 5) didValue = resp[4];
                if (didValue != 0xFF) {
                    lastDIDValue_ = didValue;
                    bool isUnlock = (didValue != 0x40);
                    Serial.printf("[0x%02X] DID 0xB0 = 0x%02X %s\n",
                                 currentStatusByte_, didValue,
                                 isUnlock ? "◀◀ UNLOCK!" : "");
                    if (isUnlock && !unlockFound_) {
                        unlockFound_ = true;
                        Serial.printf("  PRIMER UNLOCK: Byte0=0x%02X DID=0x%02X\n",
                                     currentStatusByte_, didValue);
                    }
                } else {
                    Serial.printf("[0x%02X] Multi-proto response but no valid value\n", currentStatusByte_);
                }
            } else {
                Serial.printf("[0x%02X] Multi-proto — no response\n", currentStatusByte_);
            }
            return;
        }

        // ── Legacy UDS mode ──
        if (!uds_) return;
        
        // ── Adquirir mutex (pausa TDM durante UDS) ──
        if (!tdmAcquireBus(150)) {
            Serial.printf("[0x%02X] ⚠ Mutex timeout — skip poll\n", currentStatusByte_);
            return;
        }
        
        uds_->setTxRxIDs(0x244, 0x644);  // BCM (confirmado via VTD-TP probe)
        
        uint8_t resp[128];
        uint8_t respLen = 0;
        
        // Leer DID 0x00B0 (servicio 0x22)
        bool ok = uds_->readDataByIdentifier(0x00B0, resp, &respLen);
        
        // ── Liberar mutex (TDM reanuda) ──
        tdmReleaseBus();
        
        if (ok) {
            // Formato respuesta: 62 00 B0 [VALOR]
            if (respLen >= 4 && resp[0] == 0x62) {
                uint8_t didValue = resp[3];
                lastDIDValue_ = didValue;
                
                // Detectar unlock
                bool isUnlock = (didValue != 0x40);
                
                Serial.printf("[0x%02X] DID 0xB0 = 0x%02X %s\n",
                             currentStatusByte_, didValue,
                             isUnlock ? "◀◀ UNLOCK!" : "");
                
                if (isUnlock && !unlockFound_) {
                    unlockFound_ = true;
                    Serial.println("======================================");
                    Serial.printf("  PRIMER UNLOCK ENCONTRADO!\n");
                    Serial.printf("  Byte 0:    0x%02X\n", currentStatusByte_);
                    Serial.printf("  DID 0xB0:  0x%02X\n", didValue);
                    Serial.println("======================================");
                }
            }
        } else {
            // Distinguir NRC (BCM respondió con error) de timeout real
            uint8_t nrc = uds_->getLastNRC();
            if (nrc != 0) {
                Serial.printf("[0x%02X] NRC=0x%02X (BCM rechazó ReadDID)\n", currentStatusByte_, nrc);
            } else {
                Serial.printf("[0x%02X] TIMEOUT — sin respuesta de 0x644\n", currentStatusByte_);
            }
        }
    }
    
    void saveResult(uint8_t statusByte, uint8_t didValue) {
        if (resultCount_ >= 256) return;
        
        ScanResult& res = results_[resultCount_++];
        res.statusByte = statusByte;
        res.didB0Value = didValue;
        res.timestamp = millis();
        res.isUnlocked = (didValue != 0x40);
    }
    
    // -----------------------------------------------------
    //  ESTADO
    // -----------------------------------------------------
    
    bool scanning_ = false;
    uint8_t currentStatusByte_ = 0x00;
    uint8_t endByte_ = 0xFF;
    uint32_t phaseStartMs_ = 0;
    uint32_t lastPollMs_ = 0;
    uint8_t lastDIDValue_ = 0xFF;
    bool unlockFound_ = false;
    
    UDSClient* uds_ = nullptr;
    SWCANDriver* swcan_ = nullptr;
    
    // Config
    uint32_t phaseTime_ = 2000;     // 2 segundos por byte
    uint32_t pollInterval_ = 500;   // Leer DID cada 500ms
    
    // Resultados
    ScanResult results_[256];
    uint8_t resultCount_ = 0;
};

#endif // IMMO_STATUS_SCANNER_H
