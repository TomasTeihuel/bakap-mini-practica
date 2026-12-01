#pragma once
#include "config.h"
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <WString.h>

struct ApiResult {
    bool success;
    int httpCode;
    String body;
};

class ApiClient {
public:
    ApiClient();
    void configure(const String& baseUrl, const String& token);

    ApiResult get(const char* path);
    ApiResult post(const char* path, const char* body = "{}");
    bool refreshToken();

private:
    String baseUrl;
    String token;
    String buildUrl(const char* path);
    ApiResult request(const char* url, const char* method, const char* body);
};
