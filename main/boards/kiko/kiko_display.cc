#include "kiko_display.h"

#include "application.h"
#include "display/lvgl_display/lvgl_theme.h"
#include "settings.h"

#include <esp_random.h>

#include <cmath>
#include <cstring>
#include <ctime>

namespace {
constexpr int kFrameMs = 40;
constexpr uint32_t kSleepAfterFrames = 60 * 1000 / kFrameMs;  // sleepy after 1 minute idle
constexpr int kEyeSpacing = 140;                               // center to center
constexpr int kFaceWidth = 320;
constexpr int kFaceHeight = 170;
constexpr uint32_t kEyeColor = 0x38E1FF;
}  // namespace

KikoDisplay::KikoDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                         int width, int height, int offset_x, int offset_y, bool mirror_x,
                         bool mirror_y, bool swap_xy)
    : SpiLcdDisplay(panel_io, panel, width, height, offset_x, offset_y, mirror_x, mirror_y,
                    swap_xy) {
    // The eyes look best on a dark background; a theme chosen by the user still wins.
    Settings settings("display", false);
    if (settings.GetString("theme").empty()) {
        auto* dark = LvglThemeManager::GetInstance().GetTheme("dark");
        if (dark != nullptr) {
            current_theme_ = dark;
        }
    }
}

void KikoDisplay::SetupUI() {
    if (setup_ui_called_) {
        return;
    }
    SpiLcdDisplay::SetupUI();

    DisplayLockGuard lock(this);
    auto screen = lv_screen_active();

    lv_obj_add_flag(emoji_label_, LV_OBJ_FLAG_HIDDEN);

    face_ = lv_obj_create(screen);
    lv_obj_remove_style_all(face_);
    lv_obj_set_size(face_, kFaceWidth, kFaceHeight);
    lv_obj_align(face_, LV_ALIGN_CENTER, 0, -5);
    lv_obj_remove_flag(face_, LV_OBJ_FLAG_SCROLLABLE);
    // Keep preview images, bars and popups above the face
    lv_obj_move_to_index(face_, lv_obj_get_index(emoji_box_));

    for (auto& eye : eyes_) {
        eye.body = lv_obj_create(face_);
        lv_obj_remove_style_all(eye.body);
        lv_obj_set_style_bg_opa(eye.body, LV_OPA_COVER, 0);
        lv_obj_remove_flag(eye.body, LV_OBJ_FLAG_SCROLLABLE);

        eye.lid = lv_obj_create(eye.body);
        lv_obj_remove_style_all(eye.lid);
        lv_obj_set_style_bg_opa(eye.lid, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(eye.lid, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_size(eye.lid, kLidSize, kLidSize);
    }

    clock_label_ = lv_label_create(screen);
    lv_obj_set_style_text_font(clock_label_, &lv_font_montserrat_48, 0);
    lv_label_set_text(clock_label_, "");
    lv_obj_align(clock_label_, LV_ALIGN_TOP_MID, 0, 40);

    date_label_ = lv_label_create(screen);
    lv_label_set_text(date_label_, "");
    lv_obj_align(date_label_, LV_ALIGN_TOP_MID, 0, 96);

    if (bottom_bar_ != nullptr) {
        lv_obj_set_style_max_height(bottom_bar_, 140, 0);
    }

    ApplyColors();
    for (int i = 0; i < 2; i++) {
        eyes_[i].current = TargetShape(Mood::kNeutral, i);
        Apply(i, eyes_[i].current);
    }

    // Runs inside the LVGL task, so the callback needs no display lock
    timer_ = lv_timer_create(
        [](lv_timer_t* timer) {
            static_cast<KikoDisplay*>(lv_timer_get_user_data(timer))->Animate();
        },
        kFrameMs, this);
}

bool KikoDisplay::SetEmotion(const char* emotion) {
    if (emotion == nullptr) {
        return false;
    }
    static const struct {
        const char* name;
        Mood mood;
    } kMoods[] = {
        {"happy", Mood::kHappy},          {"laughing", Mood::kHappy},
        {"funny", Mood::kHappy},          {"loving", Mood::kHappy},
        {"delicious", Mood::kHappy},      {"relaxed", Mood::kHappy},
        {"confident", Mood::kHappy},      {"silly", Mood::kWink},
        {"winking", Mood::kWink},         {"kissy", Mood::kWink},
        {"cool", Mood::kWink},            {"sad", Mood::kSad},
        {"crying", Mood::kSad},           {"embarrassed", Mood::kSad},
        {"angry", Mood::kAngry},          {"surprised", Mood::kSurprised},
        {"shocked", Mood::kSurprised},    {"thinking", Mood::kThinking},
        {"confused", Mood::kThinking},    {"sleepy", Mood::kSleepy},
    };

    Mood mood = Mood::kNeutral;
    for (const auto& entry : kMoods) {
        if (strcmp(emotion, entry.name) == 0) {
            mood = entry.mood;
            break;
        }
    }

    DisplayLockGuard lock(this);
    mood_ = mood;
    idle_frames_ = 0;
    return true;
}

void KikoDisplay::SetStatus(const char* status) {
    // The base class puts HH:MM in the status bar while idle; the large clock
    // already shows it.
    if (status != nullptr && strlen(status) == 5 && status[2] == ':') {
        status = "";
    }
    SpiLcdDisplay::SetStatus(status);
}

void KikoDisplay::UpdateStatusBar(bool update_all) {
    SpiLcdDisplay::UpdateStatusBar(update_all);

    time_t now = time(nullptr);
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    if (tm_now.tm_year < 2025 - 1900) {
        return;  // time not set yet
    }
    char clock_text[8];
    char date_text[24];
    strftime(clock_text, sizeof(clock_text), "%H:%M", &tm_now);
    strftime(date_text, sizeof(date_text), "%a, %d %b", &tm_now);

    DisplayLockGuard lock(this);
    if (clock_label_ == nullptr) {
        return;
    }
    if (strcmp(lv_label_get_text(clock_label_), clock_text) != 0) {
        lv_label_set_text(clock_label_, clock_text);
        lv_label_set_text(date_label_, date_text);
    }
}

void KikoDisplay::SetTheme(Theme* theme) {
    SpiLcdDisplay::SetTheme(theme);
    DisplayLockGuard lock(this);
    ApplyColors();
}

void KikoDisplay::ApplyColors() {
    auto* theme = static_cast<LvglTheme*>(current_theme_);
    for (auto& eye : eyes_) {
        if (eye.body != nullptr) {
            lv_obj_set_style_bg_color(eye.body, lv_color_hex(kEyeColor), 0);
            lv_obj_set_style_bg_color(eye.lid, theme->background_color(), 0);
        }
    }
}

KikoDisplay::Shape KikoDisplay::TargetShape(Mood mood, int index) const {
    constexpr float kHidden = 400;  // lid far outside the eye
    Shape s{90, 120, 32, 0, 0, 0, kHidden};

    switch (mood) {
        case Mood::kNeutral:
            break;
        case Mood::kHappy:  // lid from below leaves an upward arc
            s = {96, 100, 45, 0, -6, 0, 85};
            break;
        case Mood::kSad:  // lid over the outer top corner
            s = {86, 100, 30, 0, 14, 45, -90};
            break;
        case Mood::kAngry:  // lid over the inner top corner
            s = {90, 96, 26, 0, 4, -45, -84};
            break;
        case Mood::kSurprised:
            s = {100, 140, 50, 0, 0, 0, kHidden};
            break;
        case Mood::kThinking:  // look up and to the right
            s = {84, static_cast<float>(index == 0 ? 90 : 110), 30, 16, -16, 0, kHidden};
            break;
        case Mood::kSleepy:
            s = {94, 22, 11, 0, 30, 0, kHidden};
            break;
        case Mood::kWink:
            if (index == 1) {
                s = {96, 18, 9, 0, 0, 0, kHidden};
            } else {
                s = {96, 100, 45, 0, -6, 0, 85};
            }
            break;
    }
    return s;
}

void KikoDisplay::Animate() {
    frame_++;
    auto state = Application::GetInstance().GetDeviceState();

    Mood mood = mood_;
    idle_frames_ = state == kDeviceStateIdle ? idle_frames_ + 1 : 0;
    if (mood == Mood::kNeutral) {
        if (state == kDeviceStateConnecting || state == kDeviceStateActivating) {
            mood = Mood::kThinking;
        } else if (idle_frames_ > kSleepAfterFrames) {
            mood = Mood::kSleepy;
        }
    }

    if (frame_ >= next_glance_) {
        glance_x_ = static_cast<float>(static_cast<int>(esp_random() % 3) - 1) * 18;
        next_glance_ = frame_ + 40 + esp_random() % 80;
    }
    bool blinking = false;
    if (frame_ >= next_blink_) {
        blinking = true;
        if (frame_ >= next_blink_ + 3) {
            next_blink_ = frame_ + 50 + esp_random() % 100;
        }
    }

    for (int i = 0; i < 2; i++) {
        Shape target = TargetShape(mood, i);
        if (state == kDeviceStateListening && mood == Mood::kNeutral) {
            target.width += 6;
            target.height += 10;
        } else if (state == kDeviceStateSpeaking) {
            target.height += 10 * std::sin(frame_ * 0.7f);
            target.offset_y += 4 * std::sin(frame_ * 0.35f);
        } else if (state == kDeviceStateIdle && mood == Mood::kNeutral) {
            target.offset_x += glance_x_;
        }
        if (blinking && mood != Mood::kSleepy) {
            target.height = 10;
            target.radius = 5;
        }

        // Ease toward the target; blinks move faster than mood changes
        Shape& c = eyes_[i].current;
        const float k = blinking ? 0.7f : 0.35f;
        auto ease = [k](float& value, float goal) {
            value = std::fabs(goal - value) < 1.0f ? goal : value + (goal - value) * k;
        };
        ease(c.width, target.width);
        ease(c.height, target.height);
        ease(c.radius, target.radius);
        ease(c.offset_x, target.offset_x);
        ease(c.offset_y, target.offset_y);
        ease(c.lid_x, target.lid_x);
        ease(c.lid_y, target.lid_y);
        Apply(i, c);
    }
}

void KikoDisplay::Apply(int index, const Shape& s) {
    Eye& eye = eyes_[index];
    const int side = index == 0 ? -1 : 1;  // outward direction
    const int width = std::lround(s.width);
    const int height = std::lround(s.height);
    const int x = kFaceWidth / 2 + side * kEyeSpacing / 2 + std::lround(s.offset_x) - width / 2;
    const int y = kFaceHeight / 2 + std::lround(s.offset_y) - height / 2;

    // LVGL ignores a size or position that has not changed; styles are compared here
    lv_obj_set_pos(eye.body, x, y);
    lv_obj_set_size(eye.body, width, height);
    const int radius = std::lround(s.radius);
    if (lv_obj_get_style_radius(eye.body, LV_PART_MAIN) != radius) {
        lv_obj_set_style_radius(eye.body, radius, 0);
    }
    lv_obj_set_pos(eye.lid, width / 2 + side * std::lround(s.lid_x) - kLidSize / 2,
                   height / 2 + std::lround(s.lid_y) - kLidSize / 2);
}
