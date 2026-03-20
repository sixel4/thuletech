#pragma once
#include <pgmspace.h>

// Embedded fallback HTML (minimal). If LittleFS has /index.html, that will be served instead.
static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head><meta charset="UTF-8"><title>ThuleTech</title></head><body>
<h3>ThuleTech UI</h3>
<p>El archivo completo se sirve desde LittleFS si está disponible.</p>
</body></html>
)rawliteral";
