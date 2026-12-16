#ifndef _KIKO_DISPLAY_H_
#define _KIKO_DISPLAY_H_

#include "display/lcd_display.h"

#include <string>

// KiKo's screen: a colorful cartoon face that reacts to the assistant state and
// to emotions, plus an analog clock page and an info page. The base LCD UI
// (status bar, notifications, subtitles) stays on top of every page.
class KikoDisplay : public SpiLcdDisplay {
public:
    KikoDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel, int width,
                int height, int offset_x, int offset_y, bool mirror_x, bool mirror_y,
                bool swap_xy);

    void SetupUI() override;
    bool SetEmotion(const char* emotion) override;
    void SetChatMessage(const char* role, const char* content) override;
    void SetTheme(Theme* theme) override;

    // Used by the board's button and MCP tools. Each returns false for an unknown name.
    bool SetFaceColor(const std::string& name);
    bool ShowPage(const std::string& name);
    bool PlayExpression(const std::string& name, int seconds);
    void NextPage();

    static const char* ColorNames();
    static const char* ExpressionNames();

private:
    enum class Page { kFace, kClock, kInfo };
    enum class Mood {
        kNeutral, kHappy, kLove, kWink, kSad, kAngry, kSurprised, kThinking, kSleepy,
        kListening, kYawn
    };
    enum class EyeStyle { kOpen, kHappy, kClosed };
    enum class MouthStyle { kSmile, kBigSmile, kFrown, kRound, kFlat, kTalk };

    // Target look of the face; numbers are eased toward every frame.
    struct Look {
        float brow_tilt = 0;   // degrees; positive raises the inner ends (worried)
        float brow_dy_l = 0;
        float brow_dy_r = 0;
        EyeStyle eye_l = EyeStyle::kOpen;
        EyeStyle eye_r = EyeStyle::kOpen;
        float eye_w = 88;
        float eye_h = 100;
        float pupil = 42;
        float look_x = 0;
        float look_y = 0;
        MouthStyle mouth = MouthStyle::kSmile;
        float mouth_w = 110;
        float mouth_h = 40;
        float blush = 90;      // opacity 0..255
        uint32_t color = 0;    // 0 = the user's face color
        bool tear = false;
        bool zzz = false;
        bool dots = false;
    };

    // Values currently on screen
    struct Current {
        float brow_tilt = 0, brow_dy_l = 0, brow_dy_r = 0;
        float eye_w = 88, eye_h_l = 100, eye_h_r = 100, pupil = 42;
        float look_x = 0, look_y = 0;
        float mouth_w = 110, mouth_h = 40;
        float blush = 90;
    };

    // Face widgets
    lv_obj_t* face_root_ = nullptr;
    lv_obj_t* brow_[2] = {};
    lv_obj_t* eye_white_[2] = {};
    lv_obj_t* pupil_[2] = {};
    lv_obj_t* happy_eye_[2] = {};
    lv_obj_t* blush_[2] = {};
    lv_obj_t* mouth_arc_ = nullptr;
    lv_obj_t* mouth_open_ = nullptr;
    lv_obj_t* tongue_ = nullptr;
    lv_obj_t* mouth_bar_ = nullptr;
    lv_obj_t* tear_ = nullptr;
    lv_obj_t* zzz_[3] = {};
    lv_obj_t* dots_[3] = {};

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
    Page page_ = Page::kFace;
    Mood mood_ = Mood::kNeutral;
    Mood override_mood_ = Mood::kNeutral;
    uint32_t override_frames_ = 0;
    uint32_t user_color_ = 0;
    uint32_t shown_color_ = 0;

    Current cur_;
    uint32_t frame_ = 0;
    uint32_t idle_frames_ = 0;
    uint32_t wake_frames_ = 0;
    uint32_t next_blink_ = 60;
    uint32_t next_behavior_ = 150;
    uint32_t behavior_frames_ = 0;
    int behavior_ = 0;
    float glance_x_ = 0;
    float glance_y_ = 0;
    int last_state_ = -1;
    int last_second_ = -1;

    void BuildFace(lv_obj_t* screen);
    void BuildClock(lv_obj_t* screen);
    void BuildInfo(lv_obj_t* screen);
    void StyleSubtitle();
    void ApplyPage();

    void Animate();
    Look LookFor(Mood mood) const;
    void Render(const Look& look, bool blink, int state);
    void RenderEye(int index, EyeStyle style, float height);
    void RenderMouth(MouthStyle style, float w, float h);
    void RenderExtras(const Look& look);
    void UpdateClock();
    void UpdateInfo();
    void SetFaceBackground(uint32_t color);
};

#endif  // _KIKO_DISPLAY_H_
