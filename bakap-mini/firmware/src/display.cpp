#include "display.h"

DisplayManager::DisplayManager() : oled(nullptr) {
}

bool DisplayManager::init() {
    Wire.begin(BAKAP_MINI_OLED_SDA, BAKAP_MINI_OLED_SCL);

    oled = new Adafruit_SSD1306(
        BAKAP_OLED_WIDTH,
        BAKAP_OLED_HEIGHT,
        &Wire,
        -1
    );

    if (!oled->begin(SSD1306_SWITCHCAPVCC, BAKAP_MINI_OLED_ADDR)) {
        Serial.println("[Display] Init FAIL");
        delete oled;
        oled = nullptr;
        return false;
    }

    Serial.println("[Display] Init OK");

    oled->clearDisplay();
    oled->setTextColor(SSD1306_WHITE);
    oled->setTextSize(2);
    oled->setCursor(4, 24);
    oled->println("BAKAP");
    oled->display();

    delay(3000);

    clear();

    oled->setTextSize(2);
    oled->setCursor(4, 24);
    oled->println("BAKAP Mini");
    oled->display();

    return true;
}

void DisplayManager::showMessage(const char* line1, const char* line2, const char* line3) {
    if (!oled) return;
    oled->clearDisplay();
    oled->setTextSize(1);
    oled->setCursor(0, 0);
    oled->println("= BAKAP Mini =");
    oled->println("-------------");
    oled->println(line1);
    if (line2) oled->println(line2);
    if (line3) oled->println(line3);
    oled->display();
}

void DisplayManager::showError(const char* msg) {
    if (!oled) return;
    oled->clearDisplay();
    oled->setTextSize(1);
    oled->setCursor(0, 0);
    oled->println("= BAKAP Mini =");
    oled->println("ERROR:");
    oled->println(msg);
    oled->display();
}

void DisplayManager::showWiFi(BakapStatus& s, const char* ip) {
    if (!oled) return;
    oled->clearDisplay();
    oled->setTextSize(1);
    oled->setCursor(0, 0);
    oled->println("= BAKAP Mini =");
    oled->println("-------------");

    if (s.wifiConnected) {
        oled->println("WiFi: OK");
        oled->print("IP: ");
        oled->println(ip);
    } else {
        oled->println("WiFi: Conectando...");
    }

    oled->println();
    oled->print("Servidor: ");
    oled->println(s.serverStatus);

    oled->println(s.apiOk ? "API: OK" : "API: Esperando...");
    if (s.sdOk) {
        oled->print("SD libre: ");
        oled->print(s.sdFreeGb, 1);
        oled->print("/");
        oled->print(s.sdTotalGb, 1);
        oled->println(" GB");
    } else {
        oled->println("SD: --");
    }
    oled->display();
}

void DisplayManager::showServer(BakapStatus& s) {
    if (!oled) return;
    oled->clearDisplay();
    oled->setTextSize(1);
    oled->setCursor(0, 0);
    oled->println("= SERVIDOR =");
    oled->println("-------------");
    oled->println(s.serverName);
    oled->println(s.serverStatus);
    oled->println(s.serverOS);
    oled->println();

    oled->print("CPU: ");
    oled->print(s.cpuCores);
    oled->println(" cores");

    oled->print("RAM: ");
    oled->print(s.ramGb, 1);
    oled->println(" GB");

    oled->print("Disk: ");
    oled->print(s.diskGb, 0);
    oled->println(" GB");

    oled->print("Agente: v");
    oled->println(s.agentVersion);

    oled->display();
}

void DisplayManager::showBackups(BakapStatus& s) {
    if (!oled) return;
    oled->clearDisplay();
    oled->setTextSize(1);
    oled->setCursor(0, 0);
    oled->println("= BACKUPS =");
    oled->println("-------------");

    oled->print("Total: ");
    oled->println(s.totalBackups);
    oled->print("OK: ");
    oled->println(s.completedBackups);
    oled->print("Fallidos: ");
    oled->println(s.failedBackups);
    oled->print("Running: ");
    oled->println(s.runningBackups);

    oled->println();
    oled->print("Cola: ");
    oled->println(s.queueItems);
    oled->print("Prog: ");
    oled->println(s.scheduledItems);
    oled->print("Mini SD: ");
    oled->println(s.miniFileVerified ? "VERIFICADO" : "--");

    oled->display();
}

void DisplayManager::showDashboard(BakapStatus& s) {
    if (!oled) return;
    oled->clearDisplay();
    oled->setTextSize(1);
    oled->setCursor(0, 0);
    oled->println("= DASHBOARD =");
    oled->println("-------------");

    oled->print("Servers: ");
    oled->print(s.onlineServers);
    oled->print("/");
    oled->println(s.totalServers);

    oled->print("Backups: ");
    oled->print(s.completedBackups);
    oled->print("/");
    oled->println(s.totalBackups);

    if (s.failedBackups > 0) {
        oled->println();
        oled->print("!! ");
        oled->print(s.failedBackups);
        oled->println(" FALLIDOS !!");
    }

    oled->println();
    oled->print("v");
    oled->println(s.agentVersion);

    oled->display();
}

void DisplayManager::showBackupProgress(BakapStatus& s) {
    if (!oled) return;
    oled->clearDisplay();
    oled->setTextSize(1);
    oled->setCursor(0, 0);
    oled->println("= PROGRESO =");
    oled->println("-------------");
    oled->println(s.latestBackupDatabase);
    oled->print("Estado: ");
    oled->println(s.latestBackupStatus);

    const int pct = constrain(s.latestBackupProgress, 0, 100);
    oled->drawRect(0, 38, 128, 12, SSD1306_WHITE);
    if (pct > 0) oled->fillRect(2, 40, (124 * pct) / 100, 8, SSD1306_WHITE);
    oled->setCursor(0, 54);
    oled->print(pct);
    oled->print("%  ");
    if (s.latestBackupBytes > 0) {
        oled->print((float)s.latestBackupBytes / (1024.0f * 1024.0f), 1);
        oled->print(" MB");
    }
    oled->display();
}

void DisplayManager::showPairingCode(const char* code, int secondsLeft) {
    if (!oled) return;
    oled->clearDisplay();
    oled->setTextColor(SSD1306_WHITE);
    oled->setTextSize(1);
    oled->setCursor(0, 0);
    oled->println("= PAREAR MINI =");
    oled->println("Codigo por 5 min:");
    oled->setTextSize(2);
    oled->setCursor(25, 25);
    oled->println(code);
    oled->setTextSize(1);
    oled->setCursor(0, 54);
    oled->print("Expira en ");
    oled->print(secondsLeft);
    oled->println("s");
    oled->display();
}

void DisplayManager::clear() {
    if (!oled) return;
    oled->clearDisplay();
    oled->display();
}
