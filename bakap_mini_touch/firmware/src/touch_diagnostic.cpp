#include "display.h"

DisplayManager diagnosticDisplay;
void setup() {
    Serial.begin(115200);
    if (!diagnosticDisplay.init()) {
        Serial.println("[TOUCH] ERROR: display init");
        while (true) delay(1000);
    }
    diagnosticDisplay.clear();
    diagnosticDisplay.showMessage("Prueba tactil", "");
}
void loop() {
    diagnosticDisplay.tick();
    delay(5);
}
