#include "kiko_weather.h"

#include "board.h"
#include "config.h"
#include "wifi_manager.h"

#include <cJSON.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <memory>
#include <string>

#define TAG "KikoWeather"

namespace {

constexpr int kStartDelayMs = 20 * 1000;        // let activation and the server link go first
constexpr int kRefreshMs = 30 * 60 * 1000;
constexpr int kRetryMs = 2 * 60 * 1000;

std::string WeatherUrl() {
    char url[256];
    snprintf(url, sizeof(url),
             "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
             "&current=temperature_2m,relative_humidity_2m,weather_code,is_day&timezone=auto",
             WEATHER_LATITUDE, WEATHER_LONGITUDE);
    return url;
}

}  // namespace

void KikoWeatherService::Start(Callback callback) {
    callback_ = std::move(callback);
    xTaskCreate(TaskMain, "kiko_weather", 6144, this, 2, nullptr);
}

void KikoWeatherService::TaskMain(void* arg) {
    static_cast<KikoWeatherService*>(arg)->Run();
    vTaskDelete(nullptr);
}

void KikoWeatherService::Run() {
    while (!WifiManager::GetInstance().IsConnected()) {
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
    vTaskDelay(pdMS_TO_TICKS(kStartDelayMs));

    while (true) {
        KikoWeather weather;
        bool ok = WifiManager::GetInstance().IsConnected() && Fetch(weather);
        if (ok && callback_) {
            callback_(weather);
        }
        vTaskDelay(pdMS_TO_TICKS(ok ? kRefreshMs : kRetryMs));
    }
}

bool KikoWeatherService::Fetch(KikoWeather& weather) {
    auto* network = Board::GetInstance().GetNetwork();
    if (network == nullptr) {
        return false;
    }
    auto http = network->CreateHttp(3);
    http->SetTimeout(10000);
    if (auto opened = http->Open("GET", WeatherUrl()); !opened) {
        ESP_LOGW(TAG, "Open failed: %s", opened.error().ToString().c_str());
        return false;
    }
    auto status = http->GetStatusCode();
    if (!status || *status != 200) {
        ESP_LOGW(TAG, "HTTP status %d", status ? *status : -1);
        http->Close();
        return false;
    }
    std::string body = http->ReadAll();
    http->Close();

    std::unique_ptr<cJSON, decltype(&cJSON_Delete)> root(cJSON_Parse(body.c_str()), cJSON_Delete);
    cJSON* current = root ? cJSON_GetObjectItem(root.get(), "current") : nullptr;
    if (current == nullptr) {
        ESP_LOGW(TAG, "Unexpected response");
        return false;
    }
    cJSON* temperature = cJSON_GetObjectItem(current, "temperature_2m");
    cJSON* humidity = cJSON_GetObjectItem(current, "relative_humidity_2m");
    cJSON* code = cJSON_GetObjectItem(current, "weather_code");
    cJSON* is_day = cJSON_GetObjectItem(current, "is_day");
    if (!cJSON_IsNumber(temperature) || !cJSON_IsNumber(code)) {
        ESP_LOGW(TAG, "Missing fields");
        return false;
    }
    weather.valid = true;
    weather.temperature = static_cast<float>(temperature->valuedouble);
    weather.humidity = cJSON_IsNumber(humidity) ? humidity->valueint : 0;
    weather.code = code->valueint;
    weather.is_day = !cJSON_IsNumber(is_day) || is_day->valueint != 0;
    ESP_LOGI(TAG, "%.1f C, %d%%, code %d (%s)", weather.temperature, weather.humidity,
             weather.code, Describe(weather.code));
    return true;
}

const char* KikoWeatherService::Describe(int code) {
    switch (code) {
        case 0: return "Clear";
        case 1: return "Mostly clear";
        case 2: return "Partly cloudy";
        case 3: return "Overcast";
        case 45:
        case 48: return "Fog";
        case 51:
        case 53:
        case 55:
        case 56:
        case 57: return "Drizzle";
        case 61:
        case 63:
        case 65:
        case 66:
        case 67: return "Rain";
        case 71:
        case 73:
        case 75:
        case 77:
        case 85:
        case 86: return "Snow";
        case 80:
        case 81:
        case 82: return "Showers";
        case 95:
        case 96:
        case 99: return "Thunderstorm";
        default: return "Unknown";
    }
}
