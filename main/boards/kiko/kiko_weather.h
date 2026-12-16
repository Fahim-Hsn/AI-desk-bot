#ifndef _KIKO_WEATHER_H_
#define _KIKO_WEATHER_H_

#include <functional>

// Current weather from open-meteo.com (free, no API key).
struct KikoWeather {
    bool valid = false;
    float temperature = 0;  // degrees Celsius
    int humidity = 0;       // percent
    int code = -1;          // WMO weather code
    bool is_day = true;
};

// Fetches the weather in a background task every 30 minutes once Wi-Fi is up
// and reports each result through the callback (called from that task).
class KikoWeatherService {
public:
    using Callback = std::function<void(const KikoWeather&)>;

    void Start(Callback callback);

    // Short English description of a WMO weather code, e.g. "Partly cloudy"
    static const char* Describe(int code);

private:
    Callback callback_;

    static void TaskMain(void* arg);
    void Run();
    bool Fetch(KikoWeather& weather);
};

#endif  // _KIKO_WEATHER_H_
