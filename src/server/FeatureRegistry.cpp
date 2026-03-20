/*
 * FeatureRegistry.cpp — Implementación del registro de features
 * ThuleTech HackTools v3.0
 */
#include "FeatureRegistry.h"

// Helper: append string with JSON escaping (quotes + backslashes)
static void jsonStr(String& j, const char* s) {
    for (const char* p = s; *p; p++) {
        if (*p == '"')       j += "\\\"";
        else if (*p == '\\') j += "\\\\";
        else                  j += *p;
    }
}

int8_t FeatureRegistry::registerFeature(const FeatureDescriptor& feat) {
    if (count_ >= MAX_FEATURES) return -1;
    features_[count_] = feat;
    return count_++;
}

void FeatureRegistry::setAvailable(const char* featureId, bool available) {
    for (uint8_t i = 0; i < count_; i++) {
        if (strcmp(features_[i].id, featureId) == 0) {
            features_[i].available = available;
            return;
        }
    }
}

FeatureDescriptor* FeatureRegistry::getFeature(uint8_t index) {
    if (index >= count_) return nullptr;
    return &features_[index];
}

FeatureDescriptor* FeatureRegistry::getFeatureById(const char* id) {
    for (uint8_t i = 0; i < count_; i++) {
        if (strcmp(features_[i].id, id) == 0)
            return &features_[i];
    }
    return nullptr;
}

String FeatureRegistry::buildFeatureJSON(const FeatureDescriptor& f) {
    String j;
    j.reserve(512);
    j = "{\"id\":\""; j += f.id;
    j += "\",\"name\":\""; j += f.name;
    j += "\",\"icon\":\""; j += f.icon;
    j += "\",\"desc\":\""; jsonStr(j, f.desc);
    j += "\",\"cat\":\""; j += CATEGORY_NAMES[f.category];
    j += "\",\"available\":"; j += f.available ? "true" : "false";
    j += ",\"reqCAN\":"; j += f.requiresCAN ? "true" : "false";
    j += ",\"reqSWCAN\":"; j += f.requiresSWCAN ? "true" : "false";
    j += ",\"reqOBD\":"; j += f.requiresOBD ? "true" : "false";

    // Actions
    j += ",\"actions\":[";
    for (uint8_t i = 0; i < f.actionCount; i++) {
        if (i > 0) j += ",";
        const UIAction& a = f.actions[i];
        j += "{\"id\":\""; j += a.id;
        j += "\",\"label\":\""; j += a.label;
        j += "\",\"icon\":\""; j += a.icon;
        j += "\",\"type\":"; j += String(a.type);
        j += ",\"ws\":\"";
        jsonStr(j, a.wsCmd);
        j += "\"";
        if (a.confirm[0]) {
            j += ",\"confirm\":\""; jsonStr(j, a.confirm); j += "\"";
        }
        if (a.dangerous) j += ",\"danger\":true";
        j += "}";
    }
    j += "]";

    // Widgets
    j += ",\"widgets\":[";
    for (uint8_t i = 0; i < f.widgetCount; i++) {
        if (i > 0) j += ",";
        const UIWidget& w = f.widgets[i];
        j += "{\"id\":\""; j += w.id;
        j += "\",\"label\":\""; j += w.label;
        j += "\",\"type\":"; j += String(w.type);
        if (w.dataKey[0]) {
            j += ",\"key\":\""; j += w.dataKey; j += "\"";
        }
        j += "}";
    }
    j += "]}";
    return j;
}

String FeatureRegistry::buildCategoriesJSON() {
    // Descubrir qué categorías tienen features
    bool hasCat[CAT_COUNT] = {};
    for (uint8_t i = 0; i < count_; i++) {
        hasCat[features_[i].category] = true;
    }
    String j = "[";
    bool first = true;
    for (uint8_t c = 0; c < CAT_COUNT; c++) {
        if (!hasCat[c]) continue;
        if (!first) j += ",";
        j += "{\"id\":\""; j += CATEGORY_NAMES[c];
        j += "\",\"label\":\""; j += CATEGORY_LABELS[c];
        j += "\",\"icon\":\""; j += CATEGORY_ICONS[c];
        j += "\"}";
        first = false;
    }
    j += "]";
    return j;
}

String FeatureRegistry::buildManifestJSON() {
    String j;
    j.reserve(2048);
    j = "{\"type\":\"manifest\",\"version\":\"3.0\",\"categories\":";
    j += buildCategoriesJSON();
    j += ",\"features\":[";
    for (uint8_t i = 0; i < count_; i++) {
        if (i > 0) j += ",";
        j += buildFeatureJSON(features_[i]);
    }
    j += "]}";
    return j;
}
