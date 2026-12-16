#include "kiko_display.h"

#include "application.h"
#include "board.h"
#include "display/lvgl_display/lvgl_theme.h"
#include "settings.h"
#include "wifi_manager.h"

#include <esp_app_desc.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_timer.h>

#include <cmath>
#include <cstring>
#include <ctime>

namespace {

constexpr int kFrameMs = 40;
constexpr uint32_t kSecond = 1000 / kFrameMs;
constexpr uint32_t kYawnAt = 45 * kSecond;   // idle time before a yawn
constexpr uint32_t kSleepAt = 60 * kSecond;  // idle time before falling asleep

// Face layout on the 320x480 portrait screen
constexpr int kWidth = 320;
constexpr int kHeight = 480;
constexpr int kEyeCx[2] = {85, 235};
constexpr int kEyeY = 200;
constexpr int kBrowY = 128;
constexpr int kBlushY = 268;
constexpr int kMouthY = 318;

constexpr uint32_t kInk = 0x3B2414;      // eyebrows, pupils, mouth
constexpr uint32_t kTongue = 0xFF6B81;
constexpr uint32_t kBlush = 0xFF6F91;
constexpr uint32_t kTear = 0x4FB3FF;

struct NamedColor {
    const char* name;
    uint32_t rgb;
};
constexpr NamedColor kFaceColors[] = {
    {"yellow", 0xFFD45C}, {"orange", 0xFFAA5C}, {"pink", 0xFF9CC7},
    {"red", 0xFF7B7B},    {"purple", 0xC9A7FF}, {"blue", 0x8EC5FF},
    {"teal", 0x7FE3D6},   {"green", 0x9BE28C},  {"white", 0xF5F5F5},
};

lv_obj_t* MakeBlob(lv_obj_t* parent, uint32_t color, bool circle) {
    lv_obj_t* obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    if (circle) {
        lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, 0);
    }
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

lv_obj_t* MakeArc(lv_obj_t* parent, int width) {
    lv_obj_t* arc = lv_arc_create(parent);
    lv_obj_remove_style(arc, nullptr, LV_PART_KNOB);
    lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_pad_all(arc, 0, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, lv_color_hex(kInk), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    return arc;
}

void Show(lv_obj_t* obj, bool visible) {
    if (obj == nullptr) {
        return;
    }
    bool hidden = lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
    if (visible && hidden) {
        lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else if (!visible && !hidden) {
        lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
}

// Center an object on (cx, cy) with the given size
void Place(lv_obj_t* obj, float cx, float cy, float w, float h) {
    int iw = std::lround(w);
    int ih = std::lround(h);
    lv_obj_set_size(obj, iw, ih);
    lv_obj_set_pos(obj, std::lround(cx) - iw / 2, std::lround(cy) - ih / 2);
}

void Ease(float& value, float goal, float k) {
    value = std::fabs(goal - value) < 0.6f ? goal : value + (goal - value) * k;
}

}  // namespace

KikoDisplay::KikoDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                         int width, int height, int offset_x, int offset_y, bool mirror_x,
                         bool mirror_y, bool swap_xy)
    : SpiLcdDisplay(panel_io, panel, width, height, offset_x, offset_y, mirror_x, mirror_y,
                    swap_xy) {
    // Dark text on the colorful face reads best; a theme chosen by the user still wins.
    Settings display_settings("display", false);
    if (display_settings.GetString("theme").empty()) {
        auto* light = LvglThemeManager::GetInstance().GetTheme("light");
        if (light != nullptr) {
            current_theme_ = light;
        }
    }
    Settings settings("kiko", false);
    user_color_ = kFaceColors[0].rgb;
    std::string saved = settings.GetString("face_color");
    for (const auto& c : kFaceColors) {
        if (saved == c.name) {
            user_color_ = c.rgb;
        }
    }
}

const char* KikoDisplay::ColorNames() {
    return "yellow, orange, pink, red, purple, blue, teal, green, white";
}

const char* KikoDisplay::ExpressionNames() {
    return "happy, love, wink, sad, angry, surprised, thinking, sleepy, neutral";
}

void KikoDisplay::SetupUI() {
    if (setup_ui_called_) {
        return;
    }
    SpiLcdDisplay::SetupUI();

    DisplayLockGuard lock(this);
    auto screen = lv_screen_active();
    lv_obj_add_flag(emoji_box_, LV_OBJ_FLAG_HIDDEN);

    BuildFace(screen);
    BuildClock(screen);
    BuildInfo(screen);
    // Pages sit just above the background container, below the bars and popups
    lv_obj_move_to_index(info_root_, 1);
    lv_obj_move_to_index(clock_root_, 1);
    lv_obj_move_to_index(face_root_, 1);

    StyleSubtitle();
    SetFaceBackground(user_color_);
    ApplyPage();

    // Runs in the LVGL task, which already holds the display lock
    timer_ = lv_timer_create(
        [](lv_timer_t* timer) {
            static_cast<KikoDisplay*>(lv_timer_get_user_data(timer))->Animate();
        },
        kFrameMs, this);
}

void KikoDisplay::BuildFace(lv_obj_t* screen) {
    face_root_ = lv_obj_create(screen);
    lv_obj_remove_style_all(face_root_);
    lv_obj_set_size(face_root_, kWidth, kHeight);
    lv_obj_remove_flag(face_root_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(face_root_, LV_OBJ_FLAG_CLICKABLE);

    for (int i = 0; i < 2; i++) {
        blush_[i] = MakeBlob(face_root_, kBlush, true);
        Place(blush_[i], kEyeCx[i] + (i == 0 ? -22 : 22), kBlushY, 60, 30);

        brow_[i] = MakeBlob(face_root_, kInk, true);
        lv_obj_set_style_transform_pivot_x(brow_[i], lv_pct(50), 0);
        lv_obj_set_style_transform_pivot_y(brow_[i], lv_pct(50), 0);

        eye_white_[i] = MakeBlob(face_root_, 0xFFFFFF, true);
        lv_obj_set_style_border_color(eye_white_[i], lv_color_hex(kInk), 0);
        lv_obj_set_style_border_width(eye_white_[i], 4, 0);

        pupil_[i] = MakeBlob(eye_white_[i], kInk, true);
        lv_obj_t* shine = MakeBlob(pupil_[i], 0xFFFFFF, true);
        lv_obj_set_size(shine, 13, 13);
        lv_obj_align(shine, LV_ALIGN_TOP_LEFT, 7, 6);

        happy_eye_[i] = MakeArc(face_root_, 13);
        lv_arc_set_bg_angles(happy_eye_[i], 0, 360);
        lv_arc_set_angles(happy_eye_[i], 200, 340);
        Place(happy_eye_[i], kEyeCx[i], kEyeY + 22, 84, 84);
    }

    mouth_arc_ = MakeArc(face_root_, 11);
    lv_arc_set_bg_angles(mouth_arc_, 0, 360);

    mouth_open_ = MakeBlob(face_root_, kInk, true);
    lv_obj_set_style_clip_corner(mouth_open_, true, 0);
    tongue_ = MakeBlob(mouth_open_, kTongue, true);

    mouth_bar_ = MakeBlob(face_root_, kInk, true);
    lv_obj_set_style_transform_pivot_x(mouth_bar_, lv_pct(50), 0);
    lv_obj_set_style_transform_pivot_y(mouth_bar_, lv_pct(50), 0);

    tear_ = MakeBlob(face_root_, kTear, true);
    lv_obj_set_size(tear_, 16, 22);

    for (int i = 0; i < 3; i++) {
        zzz_[i] = lv_label_create(face_root_);
        lv_label_set_text(zzz_[i], i == 2 ? "Z" : "z");
        lv_obj_set_style_text_color(zzz_[i], lv_color_hex(0xFFFFFF), 0);
        lv_obj_set_style_text_font(zzz_[i], i == 2 ? &lv_font_montserrat_48 : &lv_font_montserrat_14, 0);

        dots_[i] = MakeBlob(face_root_, 0xFFFFFF, true);
        Place(dots_[i], 236 + i * 22, 84 - i * 10, 14 + i * 4, 14 + i * 4);
    }
}

void KikoDisplay::BuildClock(lv_obj_t* screen) {
    clock_root_ = lv_obj_create(screen);
    lv_obj_remove_style_all(clock_root_);
    lv_obj_set_size(clock_root_, kWidth, kHeight);
    lv_obj_remove_flag(clock_root_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(clock_root_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(clock_root_, lv_color_hex(0x6A5BFF), 0);
    lv_obj_set_style_bg_grad_color(clock_root_, lv_color_hex(0xFF7AB6), 0);
    lv_obj_set_style_bg_grad_dir(clock_root_, LV_GRAD_DIR_VER, 0);

    clock_scale_ = lv_scale_create(clock_root_);
    lv_obj_set_size(clock_scale_, 250, 250);
    lv_obj_align(clock_scale_, LV_ALIGN_TOP_MID, 0, 56);
    lv_scale_set_mode(clock_scale_, LV_SCALE_MODE_ROUND_INNER);
    lv_scale_set_range(clock_scale_, 0, 60);
    lv_scale_set_total_tick_count(clock_scale_, 61);
    lv_scale_set_major_tick_every(clock_scale_, 5);
    lv_scale_set_angle_range(clock_scale_, 360);
    lv_scale_set_rotation(clock_scale_, 270);
    lv_scale_set_label_show(clock_scale_, true);
    static const char* kHours[] = {"12", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10",
                                   "11", "12", nullptr};
    lv_scale_set_text_src(clock_scale_, kHours);
    lv_obj_set_style_bg_opa(clock_scale_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(clock_scale_, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_radius(clock_scale_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(clock_scale_, 8, 0);
    lv_obj_set_style_border_color(clock_scale_, lv_color_hex(0xFFD45C), 0);
    lv_obj_set_style_arc_width(clock_scale_, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(clock_scale_, 14, 0);
    lv_obj_set_style_length(clock_scale_, 12, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(clock_scale_, 3, LV_PART_INDICATOR);
    lv_obj_set_style_line_color(clock_scale_, lv_color_hex(0x6A5BFF), LV_PART_INDICATOR);
    lv_obj_set_style_text_color(clock_scale_, lv_color_hex(0x3B2414), LV_PART_INDICATOR);
    lv_obj_set_style_text_font(clock_scale_, &lv_font_montserrat_14, LV_PART_INDICATOR);
    lv_obj_set_style_length(clock_scale_, 5, LV_PART_ITEMS);
    lv_obj_set_style_line_width(clock_scale_, 1, LV_PART_ITEMS);
    lv_obj_set_style_line_color(clock_scale_, lv_color_hex(0xB0A8FF), LV_PART_ITEMS);

    struct HandStyle {
        lv_obj_t** hand;
        int width;
        uint32_t color;
    } hands[] = {
        {&hour_hand_, 8, 0x3B2414},
        {&minute_hand_, 5, 0x6A5BFF},
        {&second_hand_, 2, 0xFF4F81},
    };
    for (auto& h : hands) {
        *h.hand = lv_line_create(clock_scale_);
        lv_obj_set_style_line_width(*h.hand, h.width, 0);
        lv_obj_set_style_line_color(*h.hand, lv_color_hex(h.color), 0);
        lv_obj_set_style_line_rounded(*h.hand, true, 0);
    }
    lv_obj_t* cap = MakeBlob(clock_scale_, 0xFF4F81, true);
    lv_obj_set_size(cap, 14, 14);
    lv_obj_center(cap);

    clock_digits_ = lv_label_create(clock_root_);
    lv_obj_set_style_text_font(clock_digits_, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(clock_digits_, lv_color_hex(0xFFFFFF), 0);
    lv_label_set_text(clock_digits_, "--:--");
    lv_obj_align(clock_digits_, LV_ALIGN_TOP_MID, 0, 322);

    clock_date_ = lv_label_create(clock_root_);
    lv_obj_set_style_text_color(clock_date_, lv_color_hex(0xFFFFFF), 0);
    lv_label_set_text(clock_date_, "");
    lv_obj_align(clock_date_, LV_ALIGN_TOP_MID, 0, 380);
}

void KikoDisplay::BuildInfo(lv_obj_t* screen) {
    info_root_ = lv_obj_create(screen);
    lv_obj_remove_style_all(info_root_);
    lv_obj_set_size(info_root_, kWidth, kHeight);
    lv_obj_remove_flag(info_root_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(info_root_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(info_root_, lv_color_hex(0x1FB5A8), 0);
    lv_obj_set_style_bg_grad_color(info_root_, lv_color_hex(0x2A4D9C), 0);
    lv_obj_set_style_bg_grad_dir(info_root_, LV_GRAD_DIR_VER, 0);

    lv_obj_t* title = lv_label_create(info_root_);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0xFFFFFF), 0);
    lv_label_set_text(title, "KiKo");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 44);

    static const uint32_t kCardColors[] = {0xFF9CC7, 0xFFD45C, 0x9BE28C,
                                           0x8EC5FF, 0xC9A7FF, 0xFFAA5C};
    for (int i = 0; i < 6; i++) {
        lv_obj_t* card = MakeBlob(info_root_, kCardColors[i], false);
        lv_obj_set_style_radius(card, 14, 0);
        lv_obj_set_size(card, kWidth - 40, 46);
        lv_obj_set_pos(card, 20, 116 + i * 54);
        info_rows_[i] = lv_label_create(card);
        lv_obj_set_style_text_color(info_rows_[i], lv_color_hex(kInk), 0);
        lv_label_set_long_mode(info_rows_[i], LV_LABEL_LONG_DOT);
        lv_obj_set_width(info_rows_[i], kWidth - 70);
        lv_label_set_text(info_rows_[i], "");
        lv_obj_align(info_rows_[i], LV_ALIGN_LEFT_MID, 14, 0);
    }
}

void KikoDisplay::StyleSubtitle() {
    if (bottom_bar_ == nullptr || chat_message_label_ == nullptr) {
        return;
    }
    // A white speech bubble floating above the bottom edge
    lv_obj_set_width(bottom_bar_, kWidth - 24);
    lv_obj_set_style_max_height(bottom_bar_, 124, 0);
    lv_obj_set_style_radius(bottom_bar_, 18, 0);
    lv_obj_set_style_bg_color(bottom_bar_, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(bottom_bar_, LV_OPA_90, 0);
    lv_obj_set_style_pad_all(bottom_bar_, 12, 0);
    lv_obj_set_width(chat_message_label_, kWidth - 24 - 24);
    lv_obj_set_style_text_color(chat_message_label_, lv_color_hex(kInk), 0);
    lv_obj_align(bottom_bar_, LV_ALIGN_BOTTOM_MID, 0, -10);
}

void KikoDisplay::SetChatMessage(const char* role, const char* content) {
    SpiLcdDisplay::SetChatMessage(role, content);
    DisplayLockGuard lock(this);
    if (bottom_bar_ != nullptr) {
        lv_obj_align(bottom_bar_, LV_ALIGN_BOTTOM_MID, 0, -10);
    }
}

void KikoDisplay::SetTheme(Theme* theme) {
    SpiLcdDisplay::SetTheme(theme);
    DisplayLockGuard lock(this);
    StyleSubtitle();
    uint32_t color = shown_color_;
    shown_color_ = 0;
    SetFaceBackground(color != 0 ? color : user_color_);
}

void KikoDisplay::SetFaceBackground(uint32_t color) {
    if (color == shown_color_ || container_ == nullptr) {
        return;
    }
    shown_color_ = color;
    lv_obj_set_style_bg_color(container_, lv_color_hex(color), 0);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(color), 0);
}

bool KikoDisplay::SetEmotion(const char* emotion) {
    if (emotion == nullptr) {
        return false;
    }
    static const struct {
        const char* name;
        Mood mood;
    } kMoods[] = {
        {"happy", Mood::kHappy},       {"laughing", Mood::kHappy},   {"funny", Mood::kHappy},
        {"relaxed", Mood::kHappy},     {"delicious", Mood::kHappy},  {"confident", Mood::kHappy},
        {"loving", Mood::kLove},       {"kissy", Mood::kLove},       {"silly", Mood::kWink},
        {"winking", Mood::kWink},      {"cool", Mood::kWink},        {"sad", Mood::kSad},
        {"crying", Mood::kSad},        {"embarrassed", Mood::kSad},  {"angry", Mood::kAngry},
        {"surprised", Mood::kSurprised}, {"shocked", Mood::kSurprised},
        {"thinking", Mood::kThinking}, {"confused", Mood::kThinking}, {"sleepy", Mood::kSleepy},
    };
    Mood mood = Mood::kNeutral;
    for (const auto& entry : kMoods) {
        if (strcmp(emotion, entry.name) == 0) {
            mood = entry.mood;
        }
    }
    DisplayLockGuard lock(this);
    mood_ = mood;
    return true;
}

bool KikoDisplay::SetFaceColor(const std::string& name) {
    for (const auto& c : kFaceColors) {
        if (name == c.name) {
            {
                Settings settings("kiko", true);
                settings.SetString("face_color", c.name);
            }
            DisplayLockGuard lock(this);
            user_color_ = c.rgb;
            return true;
        }
    }
    return false;
}

bool KikoDisplay::ShowPage(const std::string& name) {
    Page page;
    if (name == "face") {
        page = Page::kFace;
    } else if (name == "clock") {
        page = Page::kClock;
    } else if (name == "info") {
        page = Page::kInfo;
    } else {
        return false;
    }
    DisplayLockGuard lock(this);
    page_ = page;
    ApplyPage();
    return true;
}

void KikoDisplay::NextPage() {
    DisplayLockGuard lock(this);
    page_ = page_ == Page::kFace ? Page::kClock : page_ == Page::kClock ? Page::kInfo : Page::kFace;
    ApplyPage();
}

bool KikoDisplay::PlayExpression(const std::string& name, int seconds) {
    static const struct {
        const char* name;
        Mood mood;
    } kExpressions[] = {
        {"happy", Mood::kHappy}, {"love", Mood::kLove},           {"wink", Mood::kWink},
        {"sad", Mood::kSad},     {"angry", Mood::kAngry},         {"surprised", Mood::kSurprised},
        {"thinking", Mood::kThinking}, {"sleepy", Mood::kSleepy}, {"neutral", Mood::kNeutral},
    };
    for (const auto& e : kExpressions) {
        if (name == e.name) {
            DisplayLockGuard lock(this);
            override_mood_ = e.mood;
            override_frames_ = static_cast<uint32_t>(seconds) * kSecond;
            page_ = Page::kFace;
            ApplyPage();
            return true;
        }
    }
    return false;
}

void KikoDisplay::ApplyPage() {
    Show(face_root_, page_ == Page::kFace);
    Show(clock_root_, page_ == Page::kClock);
    Show(info_root_, page_ == Page::kInfo);
    last_second_ = -1;  // refresh the page content on the next frame
}

KikoDisplay::Look KikoDisplay::LookFor(Mood mood) const {
    Look l;
    switch (mood) {
        case Mood::kNeutral:
            break;
        case Mood::kHappy:
            l.brow_dy_l = l.brow_dy_r = -10;
            l.eye_l = l.eye_r = EyeStyle::kHappy;
            l.mouth = MouthStyle::kBigSmile;
            l.mouth_w = 120;
            l.mouth_h = 66;
            l.blush = 200;
            break;
        case Mood::kLove:
            l.brow_dy_l = l.brow_dy_r = -10;
            l.eye_l = l.eye_r = EyeStyle::kHappy;
            l.mouth = MouthStyle::kSmile;
            l.mouth_w = 120;
            l.blush = 255;
            l.color = 0xFF9CC7;
            break;
        case Mood::kWink:
            l.brow_dy_r = 6;
            l.eye_r = EyeStyle::kClosed;
            l.mouth = MouthStyle::kSmile;
            l.mouth_w = 120;
            l.look_x = -6;
            l.blush = 170;
            break;
        case Mood::kSad:
            l.brow_tilt = 18;
            l.brow_dy_l = l.brow_dy_r = -4;
            l.eye_w = 82;
            l.eye_h = 92;
            l.look_y = 12;
            l.mouth = MouthStyle::kFrown;
            l.mouth_w = 100;
            l.blush = 40;
            l.color = 0x8EC5FF;
            l.tear = true;
            break;
        case Mood::kAngry:
            l.brow_tilt = -24;
            l.brow_dy_l = l.brow_dy_r = 8;
            l.eye_h = 80;
            l.pupil = 36;
            l.mouth = MouthStyle::kFrown;
            l.mouth_w = 110;
            l.blush = 0;
            l.color = 0xFF6B6B;
            break;
        case Mood::kSurprised:
            l.brow_dy_l = l.brow_dy_r = -22;
            l.eye_w = 100;
            l.eye_h = 118;
            l.pupil = 30;
            l.mouth = MouthStyle::kRound;
            l.mouth_w = 48;
            l.mouth_h = 60;
            l.color = 0xC9A7FF;
            break;
        case Mood::kThinking:
            l.brow_dy_l = -18;
            l.brow_dy_r = 2;
            l.look_x = 14;
            l.look_y = -16;
            l.mouth = MouthStyle::kFlat;
            l.mouth_w = 54;
            l.blush = 60;
            l.color = 0x7FE3D6;
            l.dots = true;
            break;
        case Mood::kSleepy:
            l.brow_dy_l = l.brow_dy_r = 6;
            l.eye_l = l.eye_r = EyeStyle::kClosed;
            l.mouth = MouthStyle::kRound;
            l.mouth_w = 26;
            l.mouth_h = 26;
            l.blush = 60;
            l.color = 0x6C77C9;
            l.zzz = true;
            break;
        case Mood::kListening:
            l.brow_dy_l = l.brow_dy_r = -12;
            l.eye_w = 92;
            l.eye_h = 108;
            l.mouth = MouthStyle::kRound;
            l.mouth_w = 32;
            l.mouth_h = 36;
            break;
        case Mood::kYawn:
            l.brow_dy_l = l.brow_dy_r = -14;
            l.eye_l = l.eye_r = EyeStyle::kClosed;
            l.mouth = MouthStyle::kRound;
            l.mouth_w = 64;
            l.mouth_h = 84;
            break;
    }
    return l;
}

void KikoDisplay::Animate() {
    frame_++;
    const int state = static_cast<int>(Application::GetInstance().GetDeviceState());

    // Track how long KiKo has been idle, and startle when woken from sleep
    if (state != last_state_) {
        if (last_state_ == kDeviceStateIdle && idle_frames_ >= kSleepAt) {
            wake_frames_ = kSecond;
        }
        if (state == kDeviceStateListening || state == kDeviceStateSpeaking ||
            state == kDeviceStateConnecting) {
            if (page_ != Page::kFace) {
                page_ = Page::kFace;
                ApplyPage();
            }
        }
        last_state_ = state;
    }
    idle_frames_ = state == kDeviceStateIdle ? idle_frames_ + 1 : 0;

    if (page_ != Page::kFace) {
        time_t now = time(nullptr);
        struct tm tm_now;
        localtime_r(&now, &tm_now);
        if (tm_now.tm_sec != last_second_) {
            last_second_ = tm_now.tm_sec;
            if (page_ == Page::kClock) {
                UpdateClock();
            } else {
                UpdateInfo();
            }
        }
        return;
    }

    // Pick the mood to show
    Mood mood = mood_;
    if (override_frames_ > 0) {
        override_frames_--;
        mood = override_mood_;
    } else if (wake_frames_ > 0) {
        wake_frames_--;
        mood = Mood::kSurprised;
    } else if (state == kDeviceStateListening) {
        mood = Mood::kListening;
    } else if (state == kDeviceStateConnecting || state == kDeviceStateActivating) {
        mood = Mood::kThinking;
    } else if (state == kDeviceStateIdle && mood == Mood::kNeutral) {
        if (idle_frames_ >= kSleepAt) {
            mood = Mood::kSleepy;
        } else if (idle_frames_ >= kYawnAt && idle_frames_ < kYawnAt + 2 * kSecond) {
            mood = Mood::kYawn;
        }
    }

    Look look = LookFor(mood);
    if (state == kDeviceStateSpeaking && mood != Mood::kSleepy) {
        look.mouth = MouthStyle::kTalk;
        look.mouth_w = 70;
    }

    // Small idle behaviors: glances, a wink, a raised eyebrow
    if (state == kDeviceStateIdle && mood == Mood::kNeutral) {
        if (frame_ >= next_behavior_) {
            behavior_ = esp_random() % 4;
            behavior_frames_ = behavior_ == 3 ? 12 : 30;
            glance_x_ = static_cast<float>(static_cast<int>(esp_random() % 3) - 1) * 16;
            glance_y_ = static_cast<float>(static_cast<int>(esp_random() % 3) - 1) * 10;
            next_behavior_ = frame_ + 4 * kSecond + esp_random() % (5 * kSecond);
        }
        if (behavior_frames_ > 0) {
            behavior_frames_--;
            if (behavior_ <= 1) {
                look.look_x = glance_x_;
                look.look_y = glance_y_;
            } else if (behavior_ == 2) {
                look.brow_dy_l = -16;
            } else {
                look.eye_r = EyeStyle::kClosed;
                look.blush = 160;
            }
        }
    }

    bool blink = false;
    if (frame_ >= next_blink_) {
        blink = true;
        if (frame_ >= next_blink_ + 3) {
            next_blink_ = frame_ + 2 * kSecond + esp_random() % (4 * kSecond);
        }
    }

    Render(look, blink, state);
}

void KikoDisplay::Render(const Look& look, bool blink, int state) {
    SetFaceBackground(look.color != 0 ? look.color : user_color_);

    // Ease toward the target look
    const float k = 0.35f;
    Ease(cur_.brow_tilt, look.brow_tilt, k);
    Ease(cur_.brow_dy_l, look.brow_dy_l, k);
    Ease(cur_.brow_dy_r, look.brow_dy_r, k);
    Ease(cur_.eye_w, look.eye_w, k);
    Ease(cur_.pupil, look.pupil, k);
    Ease(cur_.look_x, look.look_x, 0.25f);
    Ease(cur_.look_y, look.look_y, 0.25f);
    Ease(cur_.blush, look.blush, 0.2f);

    float eye_h_l = (look.eye_l == EyeStyle::kOpen && !blink) ? look.eye_h : 10;
    float eye_h_r = (look.eye_r == EyeStyle::kOpen && !blink) ? look.eye_h : 10;
    Ease(cur_.eye_h_l, eye_h_l, blink ? 0.75f : k);
    Ease(cur_.eye_h_r, eye_h_r, blink ? 0.75f : k);

    float mouth_h = look.mouth_h;
    if (look.mouth == MouthStyle::kTalk) {
        // Pseudo lip-sync: a wobbling open mouth
        float wave = std::fabs(std::sin(frame_ * 0.55f)) * 0.7f + std::fabs(std::sin(frame_ * 0.23f)) * 0.3f;
        mouth_h = 14 + 42 * wave;
    }
    Ease(cur_.mouth_w, look.mouth_w, k);
    Ease(cur_.mouth_h, mouth_h, look.mouth == MouthStyle::kTalk ? 0.6f : k);

    // Eyebrows
    for (int i = 0; i < 2; i++) {
        float dy = i == 0 ? cur_.brow_dy_l : cur_.brow_dy_r;
        Place(brow_[i], kEyeCx[i], kBrowY + dy, 76, 14);
        int rotation = std::lround((i == 0 ? -cur_.brow_tilt : cur_.brow_tilt) * 10);
        if (lv_obj_get_style_transform_rotation(brow_[i], LV_PART_MAIN) != rotation) {
            lv_obj_set_style_transform_rotation(brow_[i], rotation, 0);
        }
    }

    // Eyes
    RenderEye(0, blink && look.eye_l == EyeStyle::kHappy ? EyeStyle::kHappy : look.eye_l, cur_.eye_h_l);
    RenderEye(1, blink && look.eye_r == EyeStyle::kHappy ? EyeStyle::kHappy : look.eye_r, cur_.eye_h_r);

    // Cheeks
    lv_opa_t blush = static_cast<lv_opa_t>(std::lround(cur_.blush));
    for (auto* cheek : blush_) {
        if (lv_obj_get_style_bg_opa(cheek, LV_PART_MAIN) != blush) {
            lv_obj_set_style_bg_opa(cheek, blush, 0);
        }
    }

    RenderMouth(look.mouth, cur_.mouth_w, cur_.mouth_h);
    RenderExtras(look);
    (void)state;
}

void KikoDisplay::RenderEye(int index, EyeStyle style, float height) {
    const bool happy = style == EyeStyle::kHappy;
    Show(happy_eye_[index], happy);
    Show(eye_white_[index], !happy);
    if (happy) {
        return;
    }

    const float w = cur_.eye_w;
    Place(eye_white_[index], kEyeCx[index], kEyeY, w, height);

    // A nearly shut eye becomes a dark line
    const bool shut = height < 24;
    uint32_t fill = shut ? kInk : 0xFFFFFF;
    lv_color_t current = lv_obj_get_style_bg_color(eye_white_[index], LV_PART_MAIN);
    if (!lv_color_eq(current, lv_color_hex(fill))) {
        lv_obj_set_style_bg_color(eye_white_[index], lv_color_hex(fill), 0);
    }
    Show(pupil_[index], !shut);
    if (shut) {
        return;
    }

    const float d = std::fmin(cur_.pupil, height - 16);
    const float max_x = (w - d) / 2 - 8;
    const float max_y = (height - d) / 2 - 8;
    const float px = std::fmax(-max_x, std::fmin(max_x, cur_.look_x));
    const float py = std::fmax(-max_y, std::fmin(max_y, cur_.look_y));
    Place(pupil_[index], w / 2 + px - 4, height / 2 + py - 4, d, d);
}

void KikoDisplay::RenderMouth(MouthStyle style, float w, float h) {
    const bool arc = style == MouthStyle::kSmile || style == MouthStyle::kFrown;
    const bool open = style == MouthStyle::kBigSmile || style == MouthStyle::kRound ||
                      style == MouthStyle::kTalk;
    Show(mouth_arc_, arc);
    Show(mouth_open_, open);
    Show(mouth_bar_, style == MouthStyle::kFlat);

    if (arc) {
        const bool smile = style == MouthStyle::kSmile;
        const int start = smile ? 35 : 215;
        // Setting angles always invalidates, so only do it on a change
        if (static_cast<int>(lv_arc_get_angle_start(mouth_arc_)) != start) {
            lv_arc_set_angles(mouth_arc_, start, start + 110);
        }
        Place(mouth_arc_, kWidth / 2, smile ? kMouthY + 14 - w / 2 : kMouthY + w / 2, w, w);
    } else if (open) {
        Place(mouth_open_, kWidth / 2, kMouthY, w, h);
        Place(tongue_, w / 2, h * 0.85f, w * 0.62f, h * 0.55f);
    } else {
        Place(mouth_bar_, kWidth / 2, kMouthY, w, 11);
        if (lv_obj_get_style_transform_rotation(mouth_bar_, LV_PART_MAIN) != -80) {
            lv_obj_set_style_transform_rotation(mouth_bar_, -80, 0);
        }
    }
}

void KikoDisplay::RenderExtras(const Look& look) {
    // Tear rolling down from the left eye
    Show(tear_, look.tear);
    if (look.tear) {
        float t = static_cast<float>(frame_ % 30) / 30.0f;
        lv_obj_set_pos(tear_, kEyeCx[0] - 30, kEyeY + 44 + std::lround(t * 50));
    }

    // Zzz floating up while asleep
    for (int i = 0; i < 3; i++) {
        Show(zzz_[i], look.zzz);
        if (look.zzz) {
            float t = static_cast<float>((frame_ + i * 20) % 60) / 60.0f;
            lv_obj_set_pos(zzz_[i], 232 + i * 18 + std::lround(t * 10), 100 - std::lround(t * 60));
            lv_obj_set_style_text_opa(zzz_[i], static_cast<lv_opa_t>(255 * (1 - t)), 0);
        }
    }

    // Thinking dots pulsing one after another
    for (int i = 0; i < 3; i++) {
        Show(dots_[i], look.dots);
        if (look.dots) {
            bool lit = (frame_ / 8) % 4 > static_cast<uint32_t>(i);
            lv_opa_t opa = lit ? LV_OPA_COVER : LV_OPA_30;
            if (lv_obj_get_style_bg_opa(dots_[i], LV_PART_MAIN) != opa) {
                lv_obj_set_style_bg_opa(dots_[i], opa, 0);
            }
        }
    }
}

void KikoDisplay::UpdateClock() {
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    if (t.tm_year < 2025 - 1900) {
        lv_label_set_text(clock_digits_, "--:--");
        return;
    }
    lv_scale_set_line_needle_value(clock_scale_, hour_hand_, 60,
                                   (t.tm_hour % 12) * 5 + t.tm_min / 12);
    lv_scale_set_line_needle_value(clock_scale_, minute_hand_, 88, t.tm_min);
    lv_scale_set_line_needle_value(clock_scale_, second_hand_, 96, t.tm_sec);

    char digits[8];
    char date[32];
    strftime(digits, sizeof(digits), "%H:%M", &t);
    strftime(date, sizeof(date), "%A, %d %B", &t);
    if (strcmp(lv_label_get_text(clock_digits_), digits) != 0) {
        lv_label_set_text(clock_digits_, digits);
        lv_label_set_text(clock_date_, date);
    }
}

void KikoDisplay::UpdateInfo() {
    auto& wifi = WifiManager::GetInstance();
    auto* codec = Board::GetInstance().GetAudioCodec();
    const int64_t up = esp_timer_get_time() / 1000000;
    char text[96];

    snprintf(text, sizeof(text), "Wi-Fi: %s (%d dBm)", wifi.GetSsid().c_str(), wifi.GetRssi());
    lv_label_set_text(info_rows_[0], text);
    snprintf(text, sizeof(text), "IP: %s", wifi.GetIpAddress().c_str());
    lv_label_set_text(info_rows_[1], text);
    snprintf(text, sizeof(text), "Volume: %d%%", codec != nullptr ? codec->output_volume() : 0);
    lv_label_set_text(info_rows_[2], text);
    snprintf(text, sizeof(text), "Firmware: %s", esp_app_get_description()->version);
    lv_label_set_text(info_rows_[3], text);
    snprintf(text, sizeof(text), "Uptime: %lldh %02lldm %02llds", up / 3600, (up / 60) % 60, up % 60);
    lv_label_set_text(info_rows_[4], text);
    snprintf(text, sizeof(text), "Free RAM: %u KB",
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    lv_label_set_text(info_rows_[5], text);
}
