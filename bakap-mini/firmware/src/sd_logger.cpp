#include "sd_logger.h"
#include <mbedtls/sha256.h>
#include <HTTPClient.h>
#include <memory>

namespace {
constexpr size_t DOWNLOAD_BUFFER_SIZE = 64 * 1024;
constexpr uint64_t DOWNLOAD_SYNC_INTERVAL = 8ULL * 1024ULL * 1024ULL;
}

SdLogger::SdLogger() : ready(false), capacityBytes(0) {}

bool SdLogger::init() {
    SPI.begin(BAKAP_MINI_SD_CLK, BAKAP_MINI_SD_MISO, BAKAP_MINI_SD_MOSI, BAKAP_MINI_SD_CS);
    uint8_t selectedMhz = 0;
    const uint8_t speeds[] = {20, 10, 4};
    for (const uint8_t mhz : speeds) {
        // The OLED uses I2C, so the microSD can own the hardware SPI bus.
        // Dedicated mode plus SdFat bulk transfers substantially reduces the
        // per-byte driver overhead measured on the Touch prototype.
        if (sd.begin(SdSpiConfig(BAKAP_MINI_SD_CS, DEDICATED_SPI,
                                 SD_SCK_MHZ(mhz), &SPI))) {
            selectedMhz = mhz;
            break;
        }
        sd.end();
        delay(100);
    }
    spiMhz = selectedMhz;
    if (selectedMhz) {
        ready = true;
        capacityBytes = sd.card() ? static_cast<uint64_t>(sd.card()->sectorCount()) * 512ULL : 0;
        Serial.printf("[SD] Init OK a %u MHz\n", selectedMhz);
        Serial.printf("[SD] Capacidad detectada: %.2f GiB\n",
                      capacityBytes / (1024.0 * 1024.0 * 1024.0));
    } else {
        ready = false;
        Serial.println("[SD] Init FAIL");
    }
    return ready;
}

bool SdLogger::log(const char* message) {
    if (!ready) return false;

    SdFile f;
    if (f.open("/bakap.log", O_CREAT | O_WRONLY | O_APPEND)) {
        f.print(millis());
        f.print(" - ");
        f.println(message);
        f.close();
        return true;
    }
    return false;
}

bool SdLogger::readLog(String& content) {
    if (!ready) return false;

    SdFile f;
    if (f.open("/bakap.log", O_RDONLY)) {
        content = "";
        while (f.available()) {
            content += (char)f.read();
        }
        f.close();
        return true;
    }
    return false;
}

bool SdLogger::isOk() const {
    return ready;
}

uint64_t SdLogger::totalBytes() {
    return ready ? capacityBytes : 0;
}

uint64_t SdLogger::freeBytes() {
    if (!ready || !sd.vol()) return 0;
    int32_t freeClusters = sd.vol()->freeClusterCount();
    if (freeClusters < 0) return 0;
    return static_cast<uint64_t>(freeClusters) * sd.vol()->bytesPerCluster();
}

bool SdLogger::verifyFile(const char* path, uint64_t expectedSize, const char* expectedSha256) {
    if (!ready) return false;
    FsFile file = sd.open(path, O_RDONLY);
    if (!file || file.fileSize() != expectedSize) { file.close(); return false; }
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts_ret(&ctx, 0);
    uint8_t buffer[2048];
    int count;
    while ((count = file.read(buffer, sizeof(buffer))) > 0) {
        mbedtls_sha256_update_ret(&ctx, buffer, count);
    }
    file.close();
    uint8_t digest[32];
    mbedtls_sha256_finish_ret(&ctx, digest);
    mbedtls_sha256_free(&ctx);
    char hex[65];
    for (int i = 0; i < 32; ++i) snprintf(hex + i * 2, 3, "%02x", digest[i]);
    return count == 0 && String(hex).equalsIgnoreCase(expectedSha256);
}

bool SdLogger::sha256File(const char* path, String& checksum, uint64_t& size) {
    checksum = "";
    size = 0;
    if (!ready) return false;
    FsFile file = sd.open(path, O_RDONLY);
    if (!file || file.isDir()) { file.close(); return false; }
    size = file.fileSize();
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    mbedtls_sha256_starts_ret(&ctx, 0);
    std::unique_ptr<uint8_t[]> buffer(new (std::nothrow) uint8_t[8192]);
    if (!buffer) { file.close(); mbedtls_sha256_free(&ctx); return false; }
    int count;
    while ((count = file.read(buffer.get(), 8192)) > 0) {
        mbedtls_sha256_update_ret(&ctx, buffer.get(), count);
        delay(0);
    }
    file.close();
    uint8_t digest[32];
    mbedtls_sha256_finish_ret(&ctx, digest);
    mbedtls_sha256_free(&ctx);
    if (count < 0) return false;
    char hex[65] = {0};
    for (int i = 0; i < 32; ++i) snprintf(hex + i * 2, 3, "%02x", digest[i]);
    checksum = hex;
    return true;
}

bool SdLogger::exists(const char* path) {
    return ready && sd.exists(path);
}

uint64_t SdLogger::fileSize(const char* path) {
    if (!ready) return 0;
    FsFile file = sd.open(path, O_RDONLY);
    if (!file) return 0;
    const uint64_t size = file.fileSize();
    file.close();
    return size;
}

bool SdLogger::remove(const char* path) {
    return ready && sd.remove(path);
}

bool SdLogger::rename(const char* from, const char* to) {
    return ready && sd.rename(from, to);
}

bool SdLogger::ensureDir(const char* path) {
    return ready && (sd.exists(path) || sd.mkdir(path, true));
}

bool SdLogger::hasChecksum(const char* indexPath, const char* checksum) {
    if (!ready || !checksum || strlen(checksum) != 64) return false;
    FsFile file = sd.open(indexPath, O_RDONLY);
    if (!file) return false;
    String line;
    while (file.available()) {
        const char c = static_cast<char>(file.read());
        if (c == '\n') {
            if (line.startsWith(String(checksum) + "|")) {
                const int first = line.indexOf('|');
                const int second = line.indexOf('|', first + 1);
                const String storedPath = second > first ? line.substring(first + 1, second) : "";
                if (!storedPath.isEmpty() && sd.exists(storedPath.c_str())) { file.close(); return true; }
            }
            line = "";
        } else if (c != '\r' && line.length() < 180) line += c;
    }
    bool found = false;
    if (line.startsWith(String(checksum) + "|")) {
        const int first = line.indexOf('|');
        const int second = line.indexOf('|', first + 1);
        const String storedPath = second > first ? line.substring(first + 1, second) : "";
        found = !storedPath.isEmpty() && sd.exists(storedPath.c_str());
    }
    file.close();
    return found;
}

bool SdLogger::rememberChecksum(const char* indexPath, const char* checksum, const char* backupPath, uint64_t size) {
    if (!ready || !checksum || strlen(checksum) != 64) return false;
    FsFile file = sd.open(indexPath, O_CREAT | O_WRONLY | O_APPEND);
    if (!file) return false;
    file.print(checksum); file.print('|'); file.print(backupPath); file.print('|');
    file.println(static_cast<unsigned long long>(size));
    file.close();
    return true;
}

void SdLogger::printTree(const char* path, uint8_t depth) {
    if (!ready || depth > 4) return;
    FsFile dir = sd.open(path, O_RDONLY);
    if (!dir || !dir.isDir()) { dir.close(); return; }
    FsFile entry;
    while (entry.openNext(&dir, O_RDONLY)) {
        char name[96] = {0};
        entry.getName(name, sizeof(name));
        for (uint8_t i = 0; i < depth; ++i) Serial.print("  ");
        if (entry.isDir()) {
            Serial.printf("[DIR] %s\n", name);
            String child = String(path);
            if (!child.endsWith("/")) child += "/";
            child += name;
            entry.close();
            printTree(child.c_str(), depth + 1);
        } else {
            Serial.printf("[FILE] %s | %llu bytes\n", name,
                          static_cast<unsigned long long>(entry.fileSize()));
            entry.close();
        }
    }
    dir.close();
}

uint16_t SdLogger::cleanupIncomplete(const char* path, uint8_t depth) {
    if (!ready || depth > 4) return 0;
    FsFile dir = sd.open(path, O_RDONLY);
    if (!dir || !dir.isDir()) { dir.close(); return 0; }
    uint16_t removed = 0;
    FsFile entry;
    while (entry.openNext(&dir, O_RDONLY)) {
        char name[96] = {0};
        entry.getName(name, sizeof(name));
        String child(path);
        if (!child.endsWith("/")) child += "/";
        child += name;
        if (entry.isDir()) {
            entry.close();
            removed += cleanupIncomplete(child.c_str(), depth + 1);
            continue;
        }
        const uint64_t size = entry.fileSize();
        entry.close();
        const String filename(name);
        // Los .part se conservan para reanudar transferencias después de un
        // corte de WiFi o alimentación. Solo un .enc vacío es irrecuperable.
        const bool incomplete = size == 0 && filename.endsWith(".enc");
        if (incomplete && sd.remove(child.c_str())) {
            Serial.printf("[SD] Eliminado incompleto: %s\n", child.c_str());
            ++removed;
        }
    }
    dir.close();
    return removed;
}

bool SdLogger::downloadFile(const String& url, const String& bearerToken, const char* path,
                            uint64_t expectedSize, DownloadProgressCallback onProgress) {
    if (!ready) return false;
    uint64_t resumeOffset = fileSize(path);
    if (expectedSize && resumeOffset == expectedSize) return true;
    if (expectedSize && resumeOffset > expectedSize) {
        sd.remove(path);
        resumeOffset = 0;
    }
    HTTPClient http;
    http.begin(url);
    http.addHeader("Authorization", String("Bearer ") + bearerToken);
    if (resumeOffset) {
        http.addHeader("Range", String("bytes=") + String(resumeOffset) + "-");
    }
    http.setTimeout(60000);
    const int code = http.GET();
    if (code != HTTP_CODE_OK && code != HTTP_CODE_PARTIAL_CONTENT) {
        Serial.printf("[SD] Download HTTP %d\n", code);
        http.end();
        return false;
    }
    // Un servidor que ignora Range responde 200. En ese caso se reinicia de
    // forma segura para no concatenar el archivo completo al parcial.
    if (resumeOffset && code != HTTP_CODE_PARTIAL_CONTENT) {
        Serial.println("[SD] Servidor sin reanudacion; reiniciando descarga");
        resumeOffset = 0;
    }
    const int contentLength = http.getSize();
    const uint64_t total = expectedSize ? expectedSize :
        (contentLength > 0 ? resumeOffset + static_cast<uint64_t>(contentLength) : 0);
    const oflag_t openFlags = resumeOffset
        ? static_cast<oflag_t>(O_CREAT | O_APPEND | O_WRONLY)
        : static_cast<oflag_t>(O_CREAT | O_TRUNC | O_WRONLY);
    FsFile file = sd.open(path, openFlags);
    if (!file) { http.end(); return false; }
    // Some consumer microSD cards take several minutes to preallocate a
    // medium-sized file. Sequential buffered writes start immediately and
    // still remain contiguous enough for this workload.
    WiFiClient* stream = http.getStreamPtr();
    stream->setNoDelay(true);
    size_t bufferSize = DOWNLOAD_BUFFER_SIZE;
    std::unique_ptr<uint8_t[]> buffer;
    while (bufferSize >= 16 * 1024) {
        buffer.reset(new (std::nothrow) uint8_t[bufferSize]);
        if (buffer) break;
        bufferSize /= 2;
    }
    Serial.printf("[SD] Buffer de descarga: %u KiB\n", unsigned(bufferSize / 1024));
    if (!buffer) {
        file.close(); http.end(); return false;
    }
    uint64_t receivedBytes = 0;
    uint64_t written = resumeOffset;
    uint64_t lastSyncedAt = written;
    size_t buffered = 0;
    uint32_t lastProgressAt = millis() - 25;
    uint32_t writeMs = 0, flushMs = 0;
    uint32_t lastDataAt = millis();
    if (onProgress && total) onProgress(min<uint64_t>(100, written * 100 / total));
    Serial.printf("[SD] Descarga desde byte %llu de %llu\n",
                  static_cast<unsigned long long>(written),
                  static_cast<unsigned long long>(total));
    while (http.connected() && (contentLength < 0 || receivedBytes < static_cast<uint64_t>(contentLength))) {
        // The physical button has its own FreeRTOS task. Consume its queued
        // actions at 40 Hz instead of invoking the UI callback for every TCP
        // fragment received.
        if (millis() - lastProgressAt >= 25) {
            lastProgressAt = millis();
            const uint8_t progress = total ? min<uint64_t>(100, written * 100 / total) : 0;
            if (onProgress && !onProgress(progress)) {
                Serial.println("[SD] Descarga pausada por solicitud del usuario");
                if (buffered) file.write(buffer.get(), buffered);
                file.flush(); file.close(); http.end(); return false;
            }
        }
        const size_t available = stream->available();
        if (!available) {
            if (millis() - lastDataAt > 60000) {
                Serial.println("[SD] Descarga detenida por inactividad");
                if (buffered) file.write(buffer.get(), buffered);
                file.flush(); file.close(); http.end(); return false;
            }
            delay(1); continue;
        }
        const int received = stream->read(buffer.get() + buffered,
                                          min(available, bufferSize - buffered));
        if (received <= 0) { delay(1); continue; }
        const size_t amount = static_cast<size_t>(received);
        buffered += amount;
        receivedBytes += amount;
        written += amount;
        lastDataAt = millis();
        const bool responseComplete = contentLength >= 0 && receivedBytes >= static_cast<uint64_t>(contentLength);
        if (buffered == bufferSize || responseComplete) {
            const uint32_t writeStartedAt = millis();
            if (file.write(buffer.get(), buffered) != buffered) {
                file.close(); http.end(); return false;
            }
            writeMs += millis() - writeStartedAt;
            buffered = 0;
            // Persist directory metadata periodically. This makes actual
            // consumption visible during long transfers and limits data loss
            // if power is removed.
            if (written - lastSyncedAt >= DOWNLOAD_SYNC_INTERVAL) {
                const uint32_t flushStartedAt = millis();
                file.flush();
                flushMs += millis() - flushStartedAt;
                lastSyncedAt = written;
            }
        }
    }
    if (buffered) {
        const uint32_t writeStartedAt = millis();
        if (file.write(buffer.get(), buffered) != buffered) {
            file.close(); http.end(); return false;
        }
        writeMs += millis() - writeStartedAt;
    }
    if (onProgress && !onProgress(total ? min<uint64_t>(100, written * 100 / total) : 0)) {
        file.close(); http.end(); return false;
    }
    const uint32_t flushStartedAt = millis();
    file.flush(); file.close();
    flushMs += millis() - flushStartedAt;
    http.end();
    Serial.printf("{\"event\":\"transfer-io\",\"writeMs\":%lu,\"flushMs\":%lu,\"bufferBytes\":%u}\n",
        (unsigned long)writeMs, (unsigned long)flushMs, unsigned(bufferSize));
    const bool ok = written > 0 && (!expectedSize || written == expectedSize);
    return ok;
}

bool SdLogger::uploadFile(const String& url, const String& bearerToken, const char* path) {
    if (!ready) return false;
    FsFile file = sd.open(path, O_RDONLY);
    if (!file) return false;
    const uint64_t size64 = file.fileSize();
    if (size64 == 0 || size64 > SIZE_MAX) { file.close(); return false; }

    HTTPClient http;
    if (!http.begin(url)) { file.close(); return false; }
    // HTTPClient uses a 16-bit per-I/O timeout. Total transfer time may be
    // longer; every successful chunk resets the underlying socket activity.
    http.setTimeout(60000);
    http.addHeader("Authorization", String("Bearer ") + bearerToken);
    http.addHeader("Content-Type", "application/octet-stream");
    const int code = http.sendRequest("POST", &file, static_cast<size_t>(size64));
    file.close();
    if (code < 200 || code >= 300) {
        Serial.printf("[SD] Upload restore fallo HTTP %d\n", code);
        http.end();
        return false;
    }
    http.end();
    return true;
}

void SdLogger::benchmarkSd(uint32_t bytes, uint32_t blockBytes, bool dedicated) {
    if (!ready || !bytes || bytes > 32UL * 1024 * 1024 ||
        (blockBytes != 16384 && blockBytes != 32768 && blockBytes != 65536)) {
        Serial.println("{\"event\":\"benchmark-error\",\"reason\":\"invalid_sd_parameters\"}"); return;
    }
    std::unique_ptr<uint8_t[]> block(new (std::nothrow) uint8_t[blockBytes]);
    if (!block) { Serial.println("{\"event\":\"benchmark-error\",\"reason\":\"no_memory\"}"); return; }
    for (uint32_t i = 0; i < blockBytes; ++i) block[i] = uint8_t((i * 37U + i / 251U) & 255U);
    sd.end();
    ready = sd.begin(SdSpiConfig(BAKAP_MINI_SD_CS, dedicated ? DEDICATED_SPI : SHARED_SPI,
                                 SD_SCK_MHZ(spiMhz), &SPI));
    if (!ready) { Serial.println("{\"event\":\"benchmark-error\",\"reason\":\"remount_failed\"}"); return; }
    char path[48]; snprintf(path, sizeof(path), "/button-bench-%08lx.tmp", (unsigned long)esp_random());
    FsFile file = sd.open(path, O_CREAT | O_EXCL | O_WRONLY);
    if (!file) { Serial.println("{\"event\":\"benchmark-error\",\"reason\":\"create_failed\"}"); return; }
    Serial.printf("{\"event\":\"benchmark-start\",\"mode\":\"sd\",\"dedicated\":%s,\"blockBytes\":%lu}\n",
                  dedicated ? "true" : "false", (unsigned long)blockBytes);
    mbedtls_sha256_context ctx; mbedtls_sha256_init(&ctx); mbedtls_sha256_starts_ret(&ctx, 0);
    bool ok = true; uint32_t written = 0, lastSync = 0; const uint32_t started = millis();
    while (written < bytes) {
        const size_t amount = min<uint32_t>(blockBytes, bytes - written);
        if (file.write(block.get(), amount) != amount) { ok = false; break; }
        mbedtls_sha256_update_ret(&ctx, block.get(), amount); written += amount;
        if (written - lastSync >= DOWNLOAD_SYNC_INTERVAL) { file.flush(); lastSync = written; }
        delay(0);
    }
    file.flush(); file.close(); const uint32_t writeMs = millis() - started;
    uint8_t digest[32]; mbedtls_sha256_finish_ret(&ctx, digest); mbedtls_sha256_free(&ctx);
    char expected[65] = {0}; for (int i = 0; i < 32; ++i) snprintf(expected + i * 2, 3, "%02x", digest[i]);
    String actual; uint64_t actualBytes = 0; const uint32_t verifyStarted = millis();
    ok = ok && written == bytes && sha256File(path, actual, actualBytes) &&
         actualBytes == bytes && actual.equalsIgnoreCase(expected);
    const uint32_t verifyMs = millis() - verifyStarted;
    const bool removed = sd.remove(path);
    Serial.printf("{\"event\":\"benchmark-sd\",\"bytes\":%lu,\"blockBytes\":%lu,\"dedicated\":%s,\"spiMhz\":%u,\"writeMs\":%lu,\"verifyMs\":%lu,\"ok\":%s,\"cleaned\":%s}\n",
        (unsigned long)bytes, (unsigned long)blockBytes, dedicated ? "true" : "false", spiMhz,
        (unsigned long)writeMs, (unsigned long)verifyMs, ok ? "true" : "false", removed ? "true" : "false");
    sd.end();
    ready = sd.begin(SdSpiConfig(BAKAP_MINI_SD_CS, DEDICATED_SPI, SD_SCK_MHZ(spiMhz), &SPI));
}

void SdLogger::benchmarkNetwork(const String& url, const String& token, uint32_t expectedBytes) {
    HTTPClient http; http.begin(url); http.addHeader("Authorization", String("Bearer ") + token); http.setTimeout(60000);
    const uint32_t started = millis(); const int code = http.GET();
    if (code != HTTP_CODE_OK) { http.end(); Serial.printf("{\"event\":\"benchmark-error\",\"httpCode\":%d}\n", code); return; }
    std::unique_ptr<uint8_t[]> block(new (std::nothrow) uint8_t[65536]);
    if (!block) { http.end(); Serial.println("{\"event\":\"benchmark-error\",\"reason\":\"no_memory\"}"); return; }
    auto* stream = http.getStreamPtr(); uint32_t received = 0, lastData = millis();
    mbedtls_sha256_context ctx; mbedtls_sha256_init(&ctx); mbedtls_sha256_starts_ret(&ctx, 0);
    Serial.println("{\"event\":\"benchmark-start\",\"mode\":\"network\"}");
    while (received < expectedBytes && (http.connected() || stream->available())) {
        const size_t available = stream->available();
        if (!available) { if (millis() - lastData > 60000) break; delay(1); continue; }
        const int n = stream->read(block.get(), min<size_t>(available, min<uint32_t>(65536, expectedBytes - received)));
        if (n <= 0) { delay(1); continue; }
        mbedtls_sha256_update_ret(&ctx, block.get(), n); received += n; lastData = millis();
    }
    const uint32_t elapsed = millis() - started; http.end();
    uint8_t digest[32]; mbedtls_sha256_finish_ret(&ctx, digest); mbedtls_sha256_free(&ctx);
    char hex[65] = {0}; for (int i = 0; i < 32; ++i) snprintf(hex + i * 2, 3, "%02x", digest[i]);
    Serial.printf("{\"event\":\"benchmark-network\",\"bytes\":%lu,\"elapsedMs\":%lu,\"rssi\":%d,\"sha256\":\"%s\",\"ok\":%s}\n",
        (unsigned long)received, (unsigned long)elapsed, WiFi.RSSI(), hex,
        received == expectedBytes ? "true" : "false");
}
