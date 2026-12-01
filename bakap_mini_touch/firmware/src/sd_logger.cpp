#include "sd_logger.h"
#include <mbedtls/sha256.h>
#include <HTTPClient.h>
#include <memory>
#include <atomic>
#include <freertos/queue.h>
#include <freertos/semphr.h>

namespace {
constexpr size_t DOWNLOAD_BUFFER_SIZE = 64 * 1024;
constexpr uint64_t DOWNLOAD_SYNC_INTERVAL = 8ULL * 1024ULL * 1024ULL;
uint8_t benchmarkCancelAt = 101;
bool benchmarkCancelled = false;
bool benchmarkProgress(uint8_t progress) {
    if (progress >= benchmarkCancelAt) benchmarkCancelled = true;
    return !benchmarkCancelled;
}
// One task owns SD writes. The downloader owns a block until submission;
// it cannot reuse it until the writer returns it through the free queue.
// Two blocks share the existing allocation, keeping the RAM budget bounded.
class DownloadWriter {
    struct Block { uint8_t* data; size_t size; };
    FsFile& file;
    SdFat& card;
    QueueHandle_t pending = nullptr, unused = nullptr;
    SemaphoreHandle_t done = nullptr;
    bool started = false;
    std::atomic<bool> failed{false};
    static void run(void* arg) {
        auto& self = *static_cast<DownloadWriter*>(arg);
        Block block;
        uint64_t persisted = 0, synced = 0;
        while (xQueueReceive(self.pending, &block, portMAX_DELAY) == pdTRUE) {
            if (!block.data) break;
            if (!self.failed.load()) {
                uint32_t began = millis();
                if (self.file.write(block.data, block.size) != block.size) self.failed.store(true);
                self.writeMs += millis() - began;
                persisted += block.size;
                if (persisted - synced >= DOWNLOAD_SYNC_INTERVAL) {
                    began = millis();
                    if (!self.file.sync()) self.failed.store(true);
                    self.flushMs += millis() - began;
                    synced = persisted;
                }
            }
            xQueueSend(self.unused, &block.data, portMAX_DELAY);
        }
        const uint32_t began = millis();
        const bool fileSynced = self.file.sync();
        const bool busReleased = self.card.card()->syncDevice();
        if (!fileSynced || !busReleased) self.failed.store(true);
        self.flushMs += millis() - began;
        xSemaphoreGive(self.done);
        vTaskDelete(nullptr);
    }
public:
    uint32_t writeMs = 0, flushMs = 0;
    explicit DownloadWriter(FsFile& target, SdFat& volume): file(target), card(volume) {}
    bool begin(uint8_t* memory, size_t bytes) {
        // Dedicated SPI can retain a transaction owned by the calling task.
        // End it before handing the card to another task, and again in run()
        // before handing it back. ESP32 SPI mutex ownership is task-specific.
        if (!card.card() || !card.card()->syncDevice()) return false;
        pending = xQueueCreate(2, sizeof(Block));
        unused = xQueueCreate(2, sizeof(uint8_t*));
        done = xSemaphoreCreateBinary();
        if (!pending || !unused || !done) return false;
        uint8_t* second = memory + bytes / 2;
        xQueueSend(unused, &memory, 0); xQueueSend(unused, &second, 0);
        started = xTaskCreatePinnedToCore(run, "sd-download", 4096, this, 1, nullptr, 1) == pdPASS;
        return started;
    }
    uint8_t* acquire() {
        uint8_t* block = nullptr;
        xQueueReceive(unused, &block, 0);
        return block;
    }
    bool ok() const { return !failed.load(); }
    void submit(uint8_t* data, size_t size) {
        Block block{data, size};
        xQueueSend(pending, &block, portMAX_DELAY);
    }
    void finish() {
        if (!started) return;
        submit(nullptr, 0);
        xSemaphoreTake(done, portMAX_DELAY);
        started = false;
    }
    ~DownloadWriter() {
        finish();
        if (pending) vQueueDelete(pending);
        if (unused) vQueueDelete(unused);
        if (done) vSemaphoreDelete(done);
    }
};

}

SdLogger::SdLogger() : ready(false), capacityBytes(0) {}

bool SdLogger::init() {
    SPI.begin(BAKAP_MINI_SD_CLK, BAKAP_MINI_SD_MISO, BAKAP_MINI_SD_MOSI, BAKAP_MINI_SD_CS);
    uint8_t selectedMhz = 0;
    const uint8_t speeds[] = {20, 10, 4};
    for (const uint8_t mhz : speeds) {
        if (sd.begin(SdSpiConfig(BAKAP_MINI_SD_CS, DEDICATED_SPI, SD_SCK_MHZ(mhz), &SPI))) {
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
        const bool incomplete = filename.endsWith(".part") ||
            (size == 0 && filename.endsWith(".enc"));
        if (incomplete && sd.remove(child.c_str())) {
            Serial.printf("[SD] Eliminado incompleto: %s\n", child.c_str());
            ++removed;
        }
    }
    dir.close();
    return removed;
}

bool SdLogger::downloadFile(const String& url, const String& bearerToken, const char* path,
                            uint64_t expectedSize, DownloadProgressCallback onProgress, bool pipeline) {
    if (!ready) return false;
    HTTPClient http;
    http.begin(url);
    http.addHeader("Authorization", String("Bearer ") + bearerToken);
    http.setTimeout(60000);
    const int code = http.GET();
    if (code != HTTP_CODE_OK) {
        Serial.printf("[SD] Download HTTP %d\n", code);
        http.end();
        return false;
    }
    const int contentLength = http.getSize();
    const uint64_t total = contentLength > 0 ? static_cast<uint64_t>(contentLength) : expectedSize;
    FsFile file = sd.open(path, O_CREAT | O_TRUNC | O_WRONLY);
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
        file.close(); sd.remove(path); http.end(); return false;
    }
    DownloadWriter writer(file, sd);
    const bool overlapping = pipeline && writer.begin(buffer.get(), bufferSize);
    const size_t blockSize = overlapping ? bufferSize / 2 : bufferSize;
    uint8_t* active = overlapping ? nullptr : buffer.get();
    uint64_t written = 0, lastSyncedAt = 0;
    size_t buffered = 0;
    uint32_t lastProgressAt = millis() - 25;
    uint32_t writeMs = 0, flushMs = 0;
    uint32_t lastDataAt = millis();
    bool ok = true;
    // Drain bytes already buffered by HTTPClient even after peer FIN.
    while ((http.connected() || stream->available()) &&
           (contentLength < 0 || written < static_cast<uint64_t>(contentLength))) {
        if (millis() - lastProgressAt >= 25) {
            lastProgressAt = millis();
            const uint8_t progress = total ? min<uint64_t>(100, written * 100 / total) : 0;
            if (onProgress && !onProgress(progress)) { ok = false; break; }
        }
        if (overlapping && !writer.ok()) { ok = false; break; }
        if (!active && overlapping) {
            active = writer.acquire();
            // Waiting on SD is not a network inactivity timeout.
            if (!active) { lastDataAt = millis(); delay(1); continue; }
        }
        const size_t available = stream->available();
        if (!available) {
            if (millis() - lastDataAt > 60000) { ok = false; break; }
            delay(1); continue;
        }
        size_t amount = min(available, blockSize - buffered);
        if (contentLength >= 0) amount = min<uint64_t>(amount, contentLength - written);
        const int received = stream->read(active + buffered, amount);
        if (received <= 0) { delay(1); continue; }
        buffered += received; written += received; lastDataAt = millis();
        const bool complete = contentLength >= 0 && written == static_cast<uint64_t>(contentLength);
        if (buffered == blockSize || complete) {
            if (overlapping) {
                writer.submit(active, buffered);
                active = nullptr;
            } else {
                const uint32_t began = millis();
                if (file.write(active, buffered) != buffered) { ok = false; break; }
                writeMs += millis() - began;
                if (written - lastSyncedAt >= DOWNLOAD_SYNC_INTERVAL) {
                    const uint32_t syncBegan = millis();
                    if (!file.sync()) { ok = false; break; }
                    flushMs += millis() - syncBegan; lastSyncedAt = written;
                }
            }
            buffered = 0;
        }
    }
    if (ok && buffered) {
        if (overlapping) writer.submit(active, buffered);
        else {
            const uint32_t began = millis();
            ok = file.write(active, buffered) == buffered;
            writeMs += millis() - began;
        }
    }
    // Join before touching the file or releasing the shared buffers, on
    // success, cancellation, timeout and write error alike.
    writer.finish();
    if (overlapping) { ok = ok && writer.ok(); writeMs = writer.writeMs; flushMs = writer.flushMs; }
    if (onProgress && !onProgress(total ? min<uint64_t>(100, written * 100 / total) : 0)) ok = false;
    const uint32_t began = millis();
    ok = file.sync() && ok;
    file.close(); flushMs += millis() - began;
    http.end();
    Serial.printf("{\"event\":\"transfer-io\",\"writeMs\":%lu,\"flushMs\":%lu,\"bufferBytes\":%u,\"pipeline\":%s}\n",
        (unsigned long)writeMs, (unsigned long)flushMs, unsigned(bufferSize), overlapping ? "true" : "false");
    ok = ok && written > 0 && (!expectedSize || written == expectedSize) &&
        (contentLength < 0 || written == static_cast<uint64_t>(contentLength));
    if (!ok) sd.remove(path);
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
    ready = sd.begin(SdSpiConfig(BAKAP_MINI_SD_CS, dedicated ? DEDICATED_SPI : SHARED_SPI, SD_SCK_MHZ(spiMhz), &SPI));
    if (!ready) { Serial.println("{\"event\":\"benchmark-error\",\"reason\":\"remount_failed\"}"); return; }
    char path[48]; snprintf(path, sizeof(path), "/touch-bench-%08lx.tmp", (unsigned long)esp_random());
    FsFile file = sd.open(path, O_CREAT | O_EXCL | O_WRONLY);
    if (!file) { Serial.println("{\"event\":\"benchmark-error\",\"reason\":\"create_failed\"}"); return; }
    Serial.printf("{\"event\":\"benchmark-start\",\"mode\":\"sd\",\"dedicated\":%s,\"blockBytes\":%lu}\n", dedicated ? "true" : "false", (unsigned long)blockBytes);
    mbedtls_sha256_context ctx; mbedtls_sha256_init(&ctx); mbedtls_sha256_starts_ret(&ctx, 0);
    bool ok = true; uint32_t written = 0, lastSync = 0;
    const uint32_t started = millis();
    while (written < bytes) {
        const size_t amount = min<uint32_t>(blockBytes, bytes - written);
        if (file.write(block.get(), amount) != amount) { ok = false; break; }
        mbedtls_sha256_update_ret(&ctx, block.get(), amount); written += amount;
        if (written - lastSync >= DOWNLOAD_SYNC_INTERVAL) { file.flush(); lastSync = written; }
        delay(0);
    }
    file.flush(); file.close();
    const uint32_t writeMs = millis() - started;
    uint8_t digest[32]; mbedtls_sha256_finish_ret(&ctx, digest); mbedtls_sha256_free(&ctx);
    char expected[65] = {0}; for (int i = 0; i < 32; ++i) snprintf(expected + i * 2, 3, "%02x", digest[i]);
    String actual; uint64_t actualBytes = 0; const uint32_t verifyStarted = millis();
    ok = ok && written == bytes && sha256File(path, actual, actualBytes) && actualBytes == bytes && actual.equalsIgnoreCase(expected);
    const uint32_t verifyMs = millis() - verifyStarted;
    const bool removed = sd.remove(path); // Only the O_EXCL-created temporary file.
    Serial.printf("{\"event\":\"benchmark-sd\",\"bytes\":%lu,\"blockBytes\":%lu,\"dedicated\":%s,\"spiMhz\":%u,\"writeMs\":%lu,\"verifyMs\":%lu,\"ok\":%s,\"cleaned\":%s}\n",
        (unsigned long)bytes, (unsigned long)blockBytes, dedicated ? "true" : "false", spiMhz,
        (unsigned long)writeMs, (unsigned long)verifyMs, ok ? "true" : "false", removed ? "true" : "false");
    sd.end(); ready = sd.begin(SdSpiConfig(BAKAP_MINI_SD_CS, DEDICATED_SPI, SD_SCK_MHZ(spiMhz), &SPI));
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
    const uint32_t elapsed = millis() - started;
    http.end(); uint8_t digest[32]; mbedtls_sha256_finish_ret(&ctx, digest); mbedtls_sha256_free(&ctx);
    char hex[65] = {0}; for (int i = 0; i < 32; ++i) snprintf(hex + i * 2, 3, "%02x", digest[i]);
    Serial.printf("{\"event\":\"benchmark-network\",\"bytes\":%lu,\"elapsedMs\":%lu,\"rssi\":%d,\"sha256\":\"%s\",\"ok\":%s}\n",
        (unsigned long)received, (unsigned long)elapsed, WiFi.RSSI(), hex, received == expectedBytes ? "true" : "false");
}

void SdLogger::benchmarkDownload(const String& url, const String& token, uint32_t bytes, bool pipeline, uint8_t cancelAt) {
    if (!ready || !bytes || bytes > 32UL * 1024 * 1024) return;
    char path[48]; snprintf(path, sizeof(path), "/touch-dl-%08lx.tmp", (unsigned long)esp_random());
    // Reserve a fresh name before calling the normal downloader.
    FsFile reserve = sd.open(path, O_CREAT | O_EXCL | O_WRONLY);
    if (!reserve) { Serial.println("{\"event\":\"benchmark-error\",\"reason\":\"create_failed\"}"); return; }
    reserve.close();
    Serial.println("{\"event\":\"benchmark-start\",\"mode\":\"download\"}");
    const uint32_t started = millis();
    benchmarkCancelAt = cancelAt; benchmarkCancelled = false;
    bool ok = downloadFile(url, token, path, bytes, cancelAt <= 100 ? benchmarkProgress : nullptr, pipeline);
    const uint32_t elapsed = millis() - started;
    String hash; uint64_t actualBytes = 0;
    ok = ok && sha256File(path, hash, actualBytes) && actualBytes == bytes;
    const bool cleaned = !sd.exists(path) || sd.remove(path);
    Serial.printf("{\"event\":\"benchmark-download\",\"pipeline\":%s,\"elapsedMs\":%lu,\"bytes\":%llu,\"sha256\":\"%s\",\"ok\":%s,\"cleaned\":%s,\"cancelled\":%s}\n",
        pipeline ? "true" : "false", (unsigned long)elapsed, (unsigned long long)actualBytes,
        hash.c_str(), ok ? "true" : "false", cleaned ? "true" : "false", benchmarkCancelled ? "true" : "false");
}
