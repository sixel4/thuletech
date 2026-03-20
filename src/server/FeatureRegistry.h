/*
 * FeatureRegistry.h — Registro central de Features + generador de manifest
 * ThuleTech HackTools v3.0
 */
#ifndef FEATURE_REGISTRY_H
#define FEATURE_REGISTRY_H

#include "Feature.h"

class FeatureRegistry {
public:
    static const uint8_t MAX_FEATURES = 16;

    // Registrar un feature (retorna index, -1 si lleno)
    int8_t registerFeature(const FeatureDescriptor& feat);

    // Actualizar disponibilidad por ID
    void setAvailable(const char* featureId, bool available);

    // Obtener feature por índice
    FeatureDescriptor* getFeature(uint8_t index);
    
    // Obtener feature por ID
    FeatureDescriptor* getFeatureById(const char* id);

    // Cantidad de features registrados
    uint8_t getCount() const { return count_; }

    // Construir manifest JSON completo (para el frontend)
    // Formato: { "features": [...], "categories": [...] }
    String buildManifestJSON();

    // Construir JSON de un solo feature
    String buildFeatureJSON(const FeatureDescriptor& f);

    // Construir categorías disponibles
    String buildCategoriesJSON();

private:
    FeatureDescriptor features_[MAX_FEATURES];
    uint8_t count_ = 0;
};

#endif
