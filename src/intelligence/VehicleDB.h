/*
 * VehicleDB.h — Base de datos de vehículos (LittleFS)
 * ThuleTech HackTools v3.0 — Sistema Saiyan
 *
 * Wrapper sobre VehicleProfile que gestiona múltiples perfiles
 * y el perfil activo. Almacena en /profiles/*.json en LittleFS.
 */
#ifndef VEHICLE_DB_H
#define VEHICLE_DB_H

#include <Arduino.h>
#include <LittleFS.h>
#include "VehicleProfile.h"

class VehicleDB {
public:
    void begin() {
        LittleFS.mkdir("/profiles");
        // Contar perfiles existentes
        vehicleCount_ = 0;
        File dir = LittleFS.open("/profiles");
        if (dir && dir.isDirectory()) {
            File f = dir.openNextFile();
            while (f) {
                if (!f.isDirectory() && String(f.name()).endsWith(".json"))
                    vehicleCount_++;
                f = dir.openNextFile();
            }
        }
        Serial.printf("[VDB] %d perfiles encontrados\n", vehicleCount_);
    }

    int getVehicleCount() { return vehicleCount_; }
    bool hasActiveVehicle() { return active_.profileId[0] != 0; }
    String getActiveId() { return String(active_.profileId); }
    VehicleProfile* getActive() { return hasActiveVehicle() ? &active_ : nullptr; }

    String createVehicle(const String& name, const String& make, 
                         const String& model, int year) {
        active_.clear();
        // Generar ID único
        String id = "v_" + String(millis() % 100000);
        strncpy(active_.profileId, id.c_str(), sizeof(active_.profileId) - 1);
        strncpy(active_.name, name.c_str(), sizeof(active_.name) - 1);
        strncpy(active_.make, make.c_str(), sizeof(active_.make) - 1);
        strncpy(active_.model, model.c_str(), sizeof(active_.model) - 1);
        active_.year = year;
        active_.phase = VehicleProfile::PHASE_NONE;
        active_.save();
        vehicleCount_++;
        Serial.printf("[VDB] Creado: %s (%s %s %d)\n", id.c_str(), make.c_str(), model.c_str(), year);
        return id;
    }

    bool setActive(const String& id) {
        if (active_.load(id.c_str())) {
            Serial.printf("[VDB] Activo: %s\n", id.c_str());
            return true;
        }
        return false;
    }

    bool deleteVehicle(const String& id) {
        String path = "/profiles/" + id + ".json";
        if (LittleFS.remove(path)) {
            vehicleCount_--;
            if (String(active_.profileId) == id) active_.clear();
            Serial.printf("[VDB] Eliminado: %s\n", id.c_str());
            return true;
        }
        return false;
    }

    void updateMeta(const String& make, const String& model, 
                    const String& vin, const String& platform, int year) {
        if (!hasActiveVehicle()) return;
        if (make.length()) strncpy(active_.make, make.c_str(), sizeof(active_.make) - 1);
        if (model.length()) strncpy(active_.model, model.c_str(), sizeof(active_.model) - 1);
        if (vin.length()) strncpy(active_.vin, vin.c_str(), sizeof(active_.vin) - 1);
        if (platform.length()) strncpy(active_.platform, platform.c_str(), sizeof(active_.platform) - 1);
        if (year > 0) active_.year = year;
    }

    bool saveVehicle() {
        if (!hasActiveVehicle()) return false;
        return active_.save();
    }

    String listVehiclesJSON() {
        return VehicleProfile::listProfilesJSON();
    }

    String buildProfileJSON() {
        if (!hasActiveVehicle()) return "{}";
        String j;
        j.reserve(512);
        j = "{\"id\":\""; j += active_.profileId;
        j += "\",\"name\":\""; j += active_.name;
        j += "\",\"make\":\""; j += active_.make;
        j += "\",\"model\":\""; j += active_.model;
        j += "\",\"vin\":\""; j += active_.vin;
        j += "\",\"platform\":\""; j += active_.platform;
        j += "\",\"year\":"; j += active_.year;
        j += ",\"phase\":\""; j += active_.getPhaseName();
        j += "\",\"totalIDs\":"; j += active_.getUniqueIDs();
        j += ",\"unknownIDs\":"; j += active_.getUnknownCount();
        j += ",\"categorizedIDs\":"; j += active_.getCategorizedCount();
        j += ",\"ecus\":"; j += active_.ecus.size();
        j += ",\"functions\":"; j += active_.functions.size();
        j += ",\"captures\":"; j += active_.captures.size();
        j += "}";
        return j;
    }

    String buildECUListJSON() {
        if (!hasActiveVehicle()) return "[]";
        String j = "[";
        bool first = true;
        for (auto& e : active_.ecus) {
            if (!first) j += ",";
            j += "{\"tx\":\"0x";
            char hex[8]; sprintf(hex, "%03X", e.txId); j += hex;
            j += "\",\"rx\":\"0x";
            sprintf(hex, "%03X", e.rxId); j += hex;
            j += "\",\"name\":\""; j += e.name;
            j += "\",\"primary\":"; j += e.isPrimary ? "true" : "false";
            j += ",\"uds\":"; j += e.supportsUDS ? "true" : "false";
            j += "}";
            first = false;
        }
        j += "]";
        return j;
    }

    size_t getTotalUsed() {
        return LittleFS.usedBytes();
    }

    size_t getTotalSpace() {
        return LittleFS.totalBytes();
    }

    void addTrafficID(uint32_t id) {
        // Legacy compatibility — el DiscoveryEngine ahora maneja esto
    }

    template<typename T> void addTrafficID(const T& tid) { addTrafficID(tid.id); }

    void addCapture(uint32_t ts, uint8_t len, uint32_t freq, uint8_t ids, uint8_t errs) {
        // Legacy — usar VehicleProfile.captures
    }

    void setStageComplete(const String& stage) {
        // Legacy — ahora manejado por VehicleProfile.phase
    }

    void addECU(uint32_t tx, uint32_t rx, const String& name, bool isPrimary) {
        if (!hasActiveVehicle()) return;
        DetectedECUInfo e = {};
        e.txId = tx;
        e.rxId = rx;
        strncpy(e.name, name.c_str(), sizeof(e.name) - 1);
        e.isPrimary = isPrimary;
        e.supportsUDS = true;
        active_.ecus.push_back(e);
    }

    void clearTraffic() {
        if (hasActiveVehicle()) active_.ids.clear();
    }

private:
    VehicleProfile active_;
    int vehicleCount_ = 0;
};

#endif