#ifndef _KIKO_DISPLAY_H_
#define _KIKO_DISPLAY_H_

#include "display/lcd_display.h"

// KiKo face: animated eyes, a large clock and a wrapped subtitle area.
// The base LCD UI (status bar, notifications, chat text) is kept; the emoji
// is replaced by the eyes.
class KikoDisplay : public SpiLcdDisplay {
public:
    KikoDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel, int width,
                int height, int offset_x, int offset_y, bool mirror_x, bool mirror_y,
                bool swap_xy);

    void SetupUI() override;
    bool SetEmotion(const char* emotion) override;
    void SetStatus(const char* status) override;
    void UpdateStatusBar(bool update_all = false) override;
    void SetTheme(Theme* theme) override;

private:
    enum class Mood { kNeutral, kHappy, kSad, kAngry, kSurprised, kThinking, kSleepy, kWink };

    // Geometry of one eye. The lid is a background-colored circle clipped by the
    // eye; its center is given relative to the eye center (x positive = outward).
    struct Shape {
        float width, height, radius;
        float offset_x, offset_y;
        float lid_x, lid_y;
    };

    struct Eye {
        lv_obj_t* body = nullptr;
        lv_obj_t* lid = nullptr;
        Shape current{};
    };

    static constexpr int kLidSize = 150;

    Eye eyes_[2];
    lv_obj_t* face_ = nullptr;
    lv_obj_t* clock_label_ = nullptr;
    lv_obj_t* date_label_ = nullptr;
    lv_timer_t* timer_ = nullptr;

    Mood mood_ = Mood::kNeutral;
    uint32_t frame_ = 0;
    uint32_t idle_frames_ = 0;
    uint32_t next_blink_ = 50;
    uint32_t next_glance_ = 90;
    float glance_x_ = 0;

    void Animate();
    Shape TargetShape(Mood mood, int index) const;
    void Apply(int index, const Shape& shape);
    void ApplyColors();
};

#endif  // _KIKO_DISPLAY_H_
