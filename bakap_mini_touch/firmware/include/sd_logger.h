#pragma once
#include "config.h"
#include <SdFat.h>
#include <FS.h>

using DownloadProgressCallback = bool (*)(uint8_t progress);

class SdLogger {
public:
    SdLogger();
    bool init();
    bool log(const char* message);
    bool readLog(String& content);
    bool isOk() const;
    uint64_t totalBytes();
    uint64_t freeBytes();
    bool verifyFile(const char* path, uint64_t expectedSize, const char* expectedSha256);
    bool sha256File(const char* path, String& checksum, uint64_t& size);
    bool exists(const char* path);
    uint64_t fileSize(const char* path);
    bool remove(const char* path);
    bool rename(const char* from, const char* to);
    bool ensureDir(const char* path);
    bool hasChecksum(const char* indexPath, const char* checksum);
    bool rememberChecksum(const char* indexPath, const char* checksum, const char* backupPath, uint64_t size);
    void printTree(const char* path = "/", uint8_t depth = 0);
    uint16_t cleanupIncomplete(const char* path = "/", uint8_t depth = 0);
    bool downloadFile(const String& url, const String& bearerToken, const char* path,
                      uint64_t expectedSize, DownloadProgressCallback onProgress, bool pipeline = true);
    void benchmarkSd(uint32_t bytes, uint32_t blockBytes, bool dedicated);
    void benchmarkDownload(const String& url, const String& token, uint32_t bytes, bool pipeline, uint8_t cancelAt = 101);
    void benchmarkNetwork(const String& url, const String& token, uint32_t expectedBytes);
    bool uploadFile(const String& url, const String& bearerToken, const char* path);

private:
    SdFat sd;
    bool ready;
    uint64_t capacityBytes;
    uint8_t spiMhz = 0;
};
