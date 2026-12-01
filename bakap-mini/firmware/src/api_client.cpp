#include "api_client.h"
#include <ArduinoJson.h>

ApiClient::ApiClient() {}

void ApiClient::configure(const String& newBaseUrl, const String& newToken) {
    baseUrl = newBaseUrl;
    while (baseUrl.endsWith("/")) baseUrl.remove(baseUrl.length() - 1);
    token = newToken;
}

String ApiClient::buildUrl(const char* path) {
    return baseUrl + "/api" + path;
}

ApiResult ApiClient::request(const char* url, const char* method, const char* body) {
    HTTPClient http;
    http.begin(url);
    if (!token.isEmpty()) http.addHeader("Authorization", String("Bearer ") + token);
    http.addHeader("Content-Type", "application/json");
    http.setTimeout(BAKAP_API_TIMEOUT_MS);

    int code;
    if (strcmp(method, "POST") == 0) {
        code = http.POST(body);
    } else if (strcmp(method, "PUT") == 0) {
        code = http.PUT(body);
    } else if (strcmp(method, "DELETE") == 0) {
        code = http.sendRequest("DELETE", body);
    } else {
        code = http.GET();
    }

    ApiResult result;
    result.httpCode = code;

    if (code >= 200 && code < 300) {
        result.body = http.getString();
        result.success = true;
    } else {
        result.success = false;
        Serial.printf("[API] %s -> %d\n", url, code);
    }

    http.end();
    return result;
}

ApiResult ApiClient::get(const char* path) {
    return request(buildUrl(path).c_str(), "GET", nullptr);
}

ApiResult ApiClient::post(const char* path, const char* body) {
    return request(buildUrl(path).c_str(), "POST", body);
}

bool ApiClient::refreshToken() {
    HTTPClient http;
    http.begin(baseUrl + "/api/auth/refresh");
    http.addHeader("Authorization", String("Bearer ") + token);
    http.addHeader("Content-Type", "application/json");
    http.setTimeout(BAKAP_API_TIMEOUT_MS);

    int code = http.POST("{}");
    String response = "";
    if (code == 200) {
        response = http.getString();
    }
    http.end();

    if (code == 200 && !response.isEmpty()) {
        DynamicJsonDocument doc(1024);
        if (deserializeJson(doc, response) == DeserializationError::Ok) {
            if (doc["token"].as<String>().length() > 0) {
                String newToken = doc["token"].as<String>();
                token = newToken;
                Serial.println("[API] Token actualizado!");
                return true;
            }
        }
    }

    Serial.printf("[API] Token refresh FAIL: %d\n", code);
    return false;
}
