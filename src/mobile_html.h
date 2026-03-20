#pragma once
#include <pgmspace.h>

// Embedded fallback mobile HTML (minimal). If LittleFS has /mobile.html, that will be served instead.
static const char MOBILE_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html><head><meta charset="UTF-8"><title>ThuleTech Mobile</title></head><body>
<h3>ThuleTech Mobile</h3>
<p>Usa la versión completa desde LittleFS /mobile.html.</p>
</body></html>
)rawliteral";
