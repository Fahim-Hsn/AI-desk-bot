#ifndef _KIKO_DISPLAY_H_
#define _KIKO_DISPLAY_H_

#include "display/lcd_display.h"
#include "kiko_weather.h"

#include <string>

// KiKo's screen. The home page is a dark dashboard: two glowing robot eyes on
// top that react to the assistant state and emotions, a voice bar while
// speaking, and clock and weather cards below. An analog clock page and a
// device info page are one double click away. The base LCD UI (status bar,
// notifications, subtitles) stays on top of every page.
class KikoDisplay : public SpiLcdDisplay {
public:
    KikoDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel, int width,
                int height, int offset_x, int offset_y, bool mirror_x, bool mirror_y,
                bool swap_xy);

    void SetupUI() override;
    bool SetEmotion(const char* emotion) override;
    void SetChatMessage(const char* role, const char* content) override;
    void SetTheme(Theme* theme) override;

    // Used by the board's button, MCP tools and weather service.
    // Each bool method returns false for an unknown name.
    bool SetEyeColor(const std::string& name);
    bool ShowPage(const std::string& name);
    bool PlayExpression(const std::string& name, int seconds);
    void NextPage();
    void SetWeather(const KikoWeather& weather);

    static const char* ColorNames();
    static const char* ExpressionNames();

private:
    enum class Page { kHome, kClock, kInfo };
    enum class Mood {
        kNeutral, kHappy, kLove, kWink, kSad, kAngry, kSurprised, kThinking, kSleepy,
        kAsleep, kListening
    };

    // Target look of the eyes; numbers are eased toward every frame.
    struct Look {
        float w = 84;             // eye width
        float h = 112;            // eye height
        float h_scale_l = 1;      // per-eye height factor
        float h_scale_r = 1;
        float lid_top = 0;        // 0..1 of the eye covered from the top
        float lid_tilt = 0;       // degrees; positive lowers the inner corners (angry)
        float lid_bottom = 0;     // 0..1 arch pushed up from below (happy)
        float look_x = 0;
        float look_y = 0;
        uint32_t color = 0;       // 0 = the user's eye color
        bool closed_l = false;
        bool closed_r = false;
        bool zzz = false;
    };

    struct Current {
        float w = 0, h_l = 4, h_r = 4;
        float lid_top = 0, lid_tilt = 0, lid_bottom = 0;
        float look_x = 0, look_y = 0;
    };

    // Home page
    lv_obj_t* home_root_ = nullptr;
    lv_obj_t* halo_[2] = {};
    lv_obj_t* eye_[2] = {};
    lv_obj_t* lid_top_[2] = {};
    lv_obj_t* lid_bottom_[2] = {};
    lv_obj_t* zzz_[3] = {};
    lv_obj_t* bars_[7] = {};
    lv_obj_t* greeting_ = nullptr;
    lv_obj_t* cards_[2] = {};
    lv_obj_t* card_time_ = nullptr;
    lv_obj_t* card_date_ = nullptr;
    lv_obj_t* card_day_ = nullptr;
    lv_obj_t* card_temp_ = nullptr;
    lv_obj_t* card_sky_ = nullptr;
    lv_obj_t* card_city_ = nullptr;
    lv_obj_t* icon_sun_ = nullptr;
    lv_obj_t* icon_moon_ = nullptr;
    lv_obj_t* icon_moon_cut_ = nullptr;
    lv_obj_t* icon_cloud_ = nullptr;
    lv_obj_t* icon_drops_[3] = {};

    // Clock page
    lv_obj_t* clock_root_ = nullptr;
    lv_obj_t* clock_scale_ = nullptr;
    lv_obj_t* hour_hand_ = nullptr;
    lv_obj_t* minute_hand_ = nullptr;
    lv_obj_t* second_hand_ = nullptr;
    lv_obj_t* clock_digits_ = nullptr;
    lv_obj_t* clock_date_ = nullptr;

    // Info page
    lv_obj_t* info_root_ = nullptr;
    lv_obj_t* info_rows_[6] = {};

    lv_timer_t* timer_ = nullptr;
    Page page_ = Page::kHome;
    Mood mood_ = Mood::kNeutral;
    Mood override_mood_ = Mood::kNeutral;
    uint32_t override_frames_ = 0;
    uint32_t user_color_ = 0;
    uint32_t shown_color_ = 0;
    KikoWeather weather_;
    bool weather_dirty_ = false;

    Current cur_;
    uint32_t frame_ = 0;
    uint32_t intro_frame_ = 0;
    bool intro_done_ = false;
    uint32_t idle_frames_ = 0;
    uint32_t wake_frames_ = 0;
    uint32_t next_blink_ = 0;
    uint32_t blink_start_ = 0;
    bool double_blink_ = false;
    uint32_t next_glance_ = 0;
    float glance_x_ = 0;
    float glance_y_ = 0;
    float bar_h_[7] = {};
    int last_state_ = -1;
    int last_second_ = -1;
    int last_minute_ = -1;

    void BuildHome(lv_obj_t* screen);
    void BuildWeatherIcon(lv_obj_t* card);
    void BuildClock(lv_obj_t* screen);
    void BuildInfo(lv_obj_t* screen);
    void StyleBase();
    void ApplyPage();

    void Animate();
    void PlayIntro();
    Look LookFor(Mood mood) const;
    float BlinkFactor();
    void RenderEyes(const Look& look, float blink);
    void RenderBars(bool speaking);
    void RenderZzz(bool visible);
    void UpdateCards();
    void UpdateWeather();
    void UpdateClock();
    void UpdateInfo();
    void SetEyeFill(uint32_t color);
};

#endif  // _KIKO_DISPLAY_H_
