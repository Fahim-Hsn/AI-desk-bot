#include "kiko_display.h"

#include "application.h"
#include "board.h"
#include "config.h"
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
constexpr uint32_t kSleepyAt = 45 * kSecond;  // idle time before the eyes get heavy
constexpr uint32_t kAsleepAt = 75 * kSecond;  // idle time before falling asleep

// Home layout on the 320x480 portrait screen
constexpr int kWidth = 320;
constexpr int kHeight = 480;
constexpr int kEyeCx[2] = {86, 234};
constexpr int kEyeY = 140;
constexpr int kBarsY = 248;
constexpr int kCardY = 274;
constexpr int kCardW = 142;
constexpr int kCardH = 114;

// Warm dark palette
constexpr uint32_t kBg = 0x0E0B08;
constexpr uint32_t kCard = 0x1C1611;
constexpr uint32_t kCardBorder = 0x3A2C1F;
constexpr uint32_t kText = 0xFFF3E0;
constexpr uint32_t kDim = 0x9C8B78;

constexpr uint32_t kSadColor = 0x7FB2FF;
constexpr uint32_t kAngryColor = 0xFF4D2E;
constexpr uint32_t kLoveColor = 0xFF7EB6;

struct NamedColor {
    const char* name;
    uint32_t rgb;
};
constexpr NamedColor kEyeColors[] = {
    {"amber", 0xFFB13B}, {"gold", 0xFFD27A},  {"orange", 0xFF8A3D},
    {"coral", 0xFF6F61}, {"red", 0xFF4D4D},   {"pink", 0xFF7EB6},
    {"cyan", 0x4FD1E8},  {"green", 0x7BE07B}, {"white", 0xF5F0E8},
};

uint32_t Lighten(uint32_t rgb, float amount) {
    auto channel = [&](int shift) {
        int c = (rgb >> shift) & 0xFF;
        return static_cast<uint32_t>(c + (255 - c) * amount) << shift;
    };
    return channel(16) | channel(8) | channel(0);
}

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

lv_obj_t* MakePage(lv_obj_t* screen) {
    lv_obj_t* page = lv_obj_create(screen);
    lv_obj_remove_style_all(page);
    lv_obj_set_size(page, kWidth, kHeight);
    lv_obj_remove_flag(page, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(page, LV_OBJ_FLAG_CLICKABLE);
    return page;
}

lv_obj_t* MakeLabel(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const char* text) {
    lv_obj_t* label = lv_label_create(parent);
    if (font != nullptr) {
        lv_obj_set_style_text_font(label, font, 0);
    }
    lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
    lv_label_set_text(label, text);
    return label;
}

lv_obj_t* MakeCard(lv_obj_t* parent, int x, int y, int w, int h) {
    lv_obj_t* card = MakeBlob(parent, kCard, false);
    lv_obj_set_style_radius(card, 18, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(kCardBorder), 0);
    lv_obj_set_size(card, w, h);
    lv_obj_set_pos(card, x, y);
    return card;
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

void SetText(lv_obj_t* label, const char* text) {
    if (strcmp(lv_label_get_text(label), text) != 0) {
        lv_label_set_text(label, text);
    }
}

void SetRadius(lv_obj_t* obj, int radius) {
    if (lv_obj_get_style_radius(obj, LV_PART_MAIN) != radius) {
        lv_obj_set_style_radius(obj, radius, 0);
    }
}

void SetRotation(lv_obj_t* obj, int rotation) {
    if (lv_obj_get_style_transform_rotation(obj, LV_PART_MAIN) != rotation) {
        lv_obj_set_style_transform_rotation(obj, rotation, 0);
    }
}

void Ease(float& value, float goal, float k) {
    value = std::fabs(goal - value) < 0.5f ? goal : value + (goal - value) * k;
}

uint32_t Random(uint32_t range) {
    return esp_random() % range;
}

}  // namespace

KikoDisplay::KikoDisplay(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_handle_t panel,
                         int width, int height, int offset_x, int offset_y, bool mirror_x,
                         bool mirror_y, bool swap_xy)
    : SpiLcdDisplay(panel_io, panel, width, height, offset_x, offset_y, mirror_x, mirror_y,
                    swap_xy) {
    // The dashboard is designed dark; a theme chosen by the user still wins.
    Settings display_settings("display", false);
    if (display_settings.GetString("theme").empty()) {
        auto* dark = LvglThemeManager::GetInstance().GetTheme("dark");
        if (dark != nullptr) {
            current_theme_ = dark;
        }
    }
    Settings settings("kiko", false);
    user_color_ = kEyeColors[0].rgb;
    std::string saved = settings.GetString("eye_color");
    for (const auto& c : kEyeColors) {
        if (saved == c.name) {
            user_color_ = c.rgb;
        }
    }
}

const char* KikoDisplay::ColorNames() {
    return "amber, gold, orange, coral, red, pink, cyan, green, white";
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

    BuildHome(screen);
    BuildClock(screen);
    BuildInfo(screen);
    // Pages sit just above the background container, below the bars and popups
    lv_obj_move_to_index(info_root_, 1);
    lv_obj_move_to_index(clock_root_, 1);
    lv_obj_move_to_index(home_root_, 1);

    StyleBase();
    SetEyeFill(user_color_);
    UpdateWeather();
    ApplyPage();
    next_blink_ = 4 * kSecond;
    next_glance_ = 5 * kSecond;

    // Runs in the LVGL task, which already holds the display lock
    timer_ = lv_timer_create(
        [](lv_timer_t* timer) {
            static_cast<KikoDisplay*>(lv_timer_get_user_data(timer))->Animate();
        },
        kFrameMs, this);
}

void KikoDisplay::BuildHome(lv_obj_t* screen) {
    home_root_ = MakePage(screen);

    for (int i = 0; i < 2; i++) {
        halo_[i] = MakeBlob(home_root_, user_color_, false);
        lv_obj_set_style_bg_opa(halo_[i], 46, 0);
    }
    for (int i = 0; i < 2; i++) {
        eye_[i] = MakeBlob(home_root_, user_color_, false);
        lv_obj_set_style_bg_grad_dir(eye_[i], LV_GRAD_DIR_VER, 0);
    }
    // Eyelids are background-colored shapes drawn over the eyes
    for (int i = 0; i < 2; i++) {
        lid_top_[i] = MakeBlob(home_root_, kBg, false);
        lv_obj_set_style_transform_pivot_x(lid_top_[i], lv_pct(50), 0);
        lv_obj_set_style_transform_pivot_y(lid_top_[i], lv_pct(100), 0);
        lv_obj_add_flag(lid_top_[i], LV_OBJ_FLAG_HIDDEN);
        lid_bottom_[i] = MakeBlob(home_root_, kBg, true);
        lv_obj_add_flag(lid_bottom_[i], LV_OBJ_FLAG_HIDDEN);
    }

    for (int i = 0; i < 3; i++) {
        zzz_[i] = MakeLabel(home_root_, i == 2 ? nullptr : &lv_font_montserrat_14, user_color_,
                            i == 2 ? "Z" : "z");
        lv_obj_add_flag(zzz_[i], LV_OBJ_FLAG_HIDDEN);
    }
    for (auto& bar : bars_) {
        bar = MakeBlob(home_root_, user_color_, true);
        lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
    }

    greeting_ = MakeLabel(home_root_, nullptr, user_color_, "Hi, I'm KiKo");
    lv_obj_align(greeting_, LV_ALIGN_TOP_MID, 0, kBarsY - 12);
    lv_obj_add_flag(greeting_, LV_OBJ_FLAG_HIDDEN);

    // Clock card
    cards_[0] = MakeCard(home_root_, 12, kCardY, kCardW, kCardH);
    card_time_ = MakeLabel(cards_[0], &lv_font_montserrat_40, kText, "--:--");
    lv_obj_align(card_time_, LV_ALIGN_TOP_MID, 0, 8);
    card_day_ = MakeLabel(cards_[0], &lv_font_montserrat_14, user_color_, "");
    lv_obj_set_pos(card_day_, 14, 64);
    card_date_ = MakeLabel(cards_[0], &lv_font_montserrat_14, kDim, "");
    lv_obj_set_pos(card_date_, 14, 86);

    // Weather card
    cards_[1] = MakeCard(home_root_, 166, kCardY, kCardW, kCardH);
    card_temp_ = MakeLabel(cards_[1], &lv_font_montserrat_40, kText, "--\xC2\xB0");
    lv_obj_set_pos(card_temp_, 14, 8);
    BuildWeatherIcon(cards_[1]);
    card_sky_ = MakeLabel(cards_[1], &lv_font_montserrat_14, user_color_, "");
    lv_obj_set_pos(card_sky_, 14, 64);
    card_city_ = MakeLabel(cards_[1], &lv_font_montserrat_14, kDim, WEATHER_CITY);
    lv_obj_set_pos(card_city_, 14, 86);

    // Cards appear at the end of the intro
    Show(cards_[0], false);
    Show(cards_[1], false);
}

void KikoDisplay::BuildWeatherIcon(lv_obj_t* card) {
    icon_sun_ = MakeBlob(card, 0xFFC84A, true);
    Place(icon_sun_, 112, 28, 26, 26);

    icon_moon_ = MakeBlob(card, 0xF3E6C8, true);
    Place(icon_moon_, 112, 28, 24, 24);
    icon_moon_cut_ = MakeBlob(card, kCard, true);
    Place(icon_moon_cut_, 119, 23, 20, 20);

    icon_cloud_ = lv_obj_create(card);
    lv_obj_remove_style_all(icon_cloud_);
    lv_obj_set_size(icon_cloud_, 40, 30);
    lv_obj_set_pos(icon_cloud_, 96, 22);
    lv_obj_t* bump1 = MakeBlob(icon_cloud_, 0x8C7E70, true);
    Place(bump1, 16, 10, 20, 20);
    lv_obj_t* bump2 = MakeBlob(icon_cloud_, 0x8C7E70, true);
    Place(bump2, 27, 14, 14, 14);
    lv_obj_t* base = MakeBlob(icon_cloud_, 0x8C7E70, false);
    lv_obj_set_style_radius(base, 8, 0);
    Place(base, 20, 21, 40, 16);

    for (int i = 0; i < 3; i++) {
        icon_drops_[i] = MakeBlob(card, 0x6FA8DC, false);
        lv_obj_set_style_radius(icon_drops_[i], 2, 0);
        Place(icon_drops_[i], 106 + i * 10, 58, 3, 9);
    }
}

void KikoDisplay::BuildClock(lv_obj_t* screen) {
    clock_root_ = MakePage(screen);
    lv_obj_set_style_bg_opa(clock_root_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(clock_root_, lv_color_hex(kBg), 0);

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
    lv_obj_set_style_bg_color(clock_scale_, lv_color_hex(kCard), 0);
    lv_obj_set_style_radius(clock_scale_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(clock_scale_, 6, 0);
    lv_obj_set_style_border_color(clock_scale_, lv_color_hex(user_color_), 0);
    lv_obj_set_style_arc_width(clock_scale_, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(clock_scale_, 14, 0);
    lv_obj_set_style_length(clock_scale_, 12, LV_PART_INDICATOR);
    lv_obj_set_style_line_width(clock_scale_, 3, LV_PART_INDICATOR);
    lv_obj_set_style_line_color(clock_scale_, lv_color_hex(user_color_), LV_PART_INDICATOR);
    lv_obj_set_style_text_color(clock_scale_, lv_color_hex(kText), LV_PART_INDICATOR);
    lv_obj_set_style_text_font(clock_scale_, &lv_font_montserrat_14, LV_PART_INDICATOR);
    lv_obj_set_style_length(clock_scale_, 5, LV_PART_ITEMS);
    lv_obj_set_style_line_width(clock_scale_, 1, LV_PART_ITEMS);
    lv_obj_set_style_line_color(clock_scale_, lv_color_hex(kCardBorder), LV_PART_ITEMS);

    struct HandStyle {
        lv_obj_t** hand;
        int width;
        uint32_t color;
    } hands[] = {
        {&hour_hand_, 8, kText},
        {&minute_hand_, 5, user_color_},
        {&second_hand_, 2, kAngryColor},
    };
    for (auto& h : hands) {
        *h.hand = lv_line_create(clock_scale_);
        lv_obj_set_style_line_width(*h.hand, h.width, 0);
        lv_obj_set_style_line_color(*h.hand, lv_color_hex(h.color), 0);
        lv_obj_set_style_line_rounded(*h.hand, true, 0);
    }
    lv_obj_t* cap = MakeBlob(clock_scale_, kAngryColor, true);
    lv_obj_set_size(cap, 14, 14);
    lv_obj_center(cap);

    clock_digits_ = MakeLabel(clock_root_, &lv_font_montserrat_48, kText, "--:--");
    lv_obj_align(clock_digits_, LV_ALIGN_TOP_MID, 0, 322);
    clock_date_ = MakeLabel(clock_root_, nullptr, user_color_, "");
    lv_obj_align(clock_date_, LV_ALIGN_TOP_MID, 0, 380);
}

void KikoDisplay::BuildInfo(lv_obj_t* screen) {
    info_root_ = MakePage(screen);
    lv_obj_set_style_bg_opa(info_root_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(info_root_, lv_color_hex(kBg), 0);

    lv_obj_t* title = MakeLabel(info_root_, &lv_font_montserrat_48, user_color_, "KiKo");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 44);

    for (int i = 0; i < 6; i++) {
        lv_obj_t* card = MakeCard(info_root_, 20, 116 + i * 54, kWidth - 40, 46);
        lv_obj_set_style_radius(card, 14, 0);
        lv_obj_t* accent = MakeBlob(card, user_color_, true);
        lv_obj_set_size(accent, 4, 22);
        lv_obj_align(accent, LV_ALIGN_LEFT_MID, 12, 0);
        info_rows_[i] = MakeLabel(card, nullptr, kText, "");
        lv_label_set_long_mode(info_rows_[i], LV_LABEL_LONG_DOT);
        lv_obj_set_width(info_rows_[i], kWidth - 80);
        lv_obj_align(info_rows_[i], LV_ALIGN_LEFT_MID, 26, 0);
    }
}

void KikoDisplay::StyleBase() {
    if (container_ == nullptr) {
        return;
    }
    lv_obj_set_style_bg_color(container_, lv_color_hex(kBg), 0);
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(kBg), 0);

    if (bottom_bar_ == nullptr || chat_message_label_ == nullptr) {
        return;
    }
    // Subtitle as a dark bubble below the cards
    lv_obj_set_width(bottom_bar_, kWidth - 24);
    lv_obj_set_style_max_height(bottom_bar_, 78, 0);
    lv_obj_set_style_radius(bottom_bar_, 16, 0);
    lv_obj_set_style_bg_color(bottom_bar_, lv_color_hex(kCard), 0);
    lv_obj_set_style_bg_opa(bottom_bar_, LV_OPA_90, 0);
    lv_obj_set_style_border_width(bottom_bar_, 1, 0);
    lv_obj_set_style_border_color(bottom_bar_, lv_color_hex(kCardBorder), 0);
    lv_obj_set_style_pad_all(bottom_bar_, 10, 0);
    lv_obj_set_width(chat_message_label_, kWidth - 24 - 20);
    lv_obj_set_style_text_color(chat_message_label_, lv_color_hex(kText), 0);
    lv_obj_align(bottom_bar_, LV_ALIGN_BOTTOM_MID, 0, -6);
}

void KikoDisplay::SetChatMessage(const char* role, const char* content) {
    SpiLcdDisplay::SetChatMessage(role, content);
    DisplayLockGuard lock(this);
    if (bottom_bar_ != nullptr) {
        lv_obj_align(bottom_bar_, LV_ALIGN_BOTTOM_MID, 0, -6);
    }
}

void KikoDisplay::SetTheme(Theme* theme) {
    SpiLcdDisplay::SetTheme(theme);
    DisplayLockGuard lock(this);
    StyleBase();
}

void KikoDisplay::SetEyeFill(uint32_t color) {
    if (color == shown_color_ || eye_[0] == nullptr) {
        return;
    }
    shown_color_ = color;
    for (int i = 0; i < 2; i++) {
        lv_obj_set_style_bg_color(eye_[i], lv_color_hex(Lighten(color, 0.35f)), 0);
        lv_obj_set_style_bg_grad_color(eye_[i], lv_color_hex(color), 0);
        lv_obj_set_style_bg_color(halo_[i], lv_color_hex(color), 0);
    }
    for (auto* bar : bars_) {
        lv_obj_set_style_bg_color(bar, lv_color_hex(color), 0);
    }
    for (auto* z : zzz_) {
        lv_obj_set_style_text_color(z, lv_color_hex(color), 0);
    }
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

bool KikoDisplay::SetEyeColor(const std::string& name) {
    for (const auto& c : kEyeColors) {
        if (name == c.name) {
            {
                Settings settings("kiko", true);
                settings.SetString("eye_color", c.name);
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
    if (name == "home" || name == "face" || name == "dashboard") {
        page = Page::kHome;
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
    page_ = page_ == Page::kHome ? Page::kClock : page_ == Page::kClock ? Page::kInfo : Page::kHome;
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
            page_ = Page::kHome;
            ApplyPage();
            return true;
        }
    }
    return false;
}

void KikoDisplay::SetWeather(const KikoWeather& weather) {
    DisplayLockGuard lock(this);
    weather_ = weather;
    weather_dirty_ = true;
}

void KikoDisplay::ApplyPage() {
    Show(home_root_, page_ == Page::kHome);
    Show(clock_root_, page_ == Page::kClock);
    Show(info_root_, page_ == Page::kInfo);
    last_second_ = -1;  // refresh the page content on the next frame
    last_minute_ = -1;
}

KikoDisplay::Look KikoDisplay::LookFor(Mood mood) const {
    Look l;
    switch (mood) {
        case Mood::kNeutral:
            break;
        case Mood::kHappy:
            l.h = 104;
            l.lid_bottom = 0.42f;
            break;
        case Mood::kLove:
            l.h = 104;
            l.lid_bottom = 0.42f;
            l.color = kLoveColor;
            break;
        case Mood::kWink:
            l.closed_r = true;
            l.lid_bottom = 0.3f;
            break;
        case Mood::kSad:
            l.h = 100;
            l.lid_top = 0.32f;
            l.lid_tilt = -18;
            l.look_y = 10;
            l.color = kSadColor;
            break;
        case Mood::kAngry:
            l.h = 100;
            l.lid_top = 0.34f;
            l.lid_tilt = 22;
            l.color = kAngryColor;
            break;
        case Mood::kSurprised:
            l.w = 96;
            l.h = 128;
            break;
        case Mood::kThinking:
            l.look_x = 18;
            l.look_y = -14;
            l.h_scale_l = 0.78f;
            l.lid_top = 0.12f;
            break;
        case Mood::kSleepy:
            l.lid_top = 0.5f;
            l.lid_tilt = -6;
            l.look_y = 6;
            break;
        case Mood::kAsleep:
            l.closed_l = l.closed_r = true;
            l.look_y = 8;
            l.zzz = true;
            break;
        case Mood::kListening:
            l.w = 90;
            l.h = 120;
            l.color = Lighten(user_color_, 0.3f);
            break;
    }
    return l;
}

void KikoDisplay::Animate() {
    frame_++;
    const int state = static_cast<int>(Application::GetInstance().GetDeviceState());

    if (state != last_state_) {
        // Startled when woken from a nap
        if (last_state_ == kDeviceStateIdle && idle_frames_ >= kSleepyAt) {
            wake_frames_ = kSecond;
        }
        if ((state == kDeviceStateListening || state == kDeviceStateSpeaking ||
             state == kDeviceStateConnecting) &&
            page_ != Page::kHome) {
            page_ = Page::kHome;
            ApplyPage();
        }
        last_state_ = state;
    }
    idle_frames_ = state == kDeviceStateIdle ? idle_frames_ + 1 : 0;

    time_t now = time(nullptr);
    struct tm tm_now;
    localtime_r(&now, &tm_now);

    if (page_ != Page::kHome) {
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

    if (!intro_done_) {
        PlayIntro();
        return;
    }

    if (tm_now.tm_min != last_minute_) {
        last_minute_ = tm_now.tm_min;
        UpdateCards();
    }
    if (weather_dirty_) {
        weather_dirty_ = false;
        UpdateWeather();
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
        if (idle_frames_ >= kAsleepAt) {
            mood = Mood::kAsleep;
        } else if (idle_frames_ >= kSleepyAt) {
            mood = Mood::kSleepy;
        }
    }

    Look look = LookFor(mood);
    const bool speaking = state == kDeviceStateSpeaking;
    if (speaking) {
        look.look_y += 3 * std::sin(frame_ * 0.25f);  // gentle bob while talking
    }

    // Calm idle glances
    if (mood == Mood::kNeutral && !speaking) {
        if (frame_ >= next_glance_) {
            if (Random(10) < 4) {
                glance_x_ = 0;
                glance_y_ = 0;
            } else {
                glance_x_ = static_cast<float>(static_cast<int>(Random(41)) - 20);
                glance_y_ = static_cast<float>(static_cast<int>(Random(25)) - 12);
            }
            next_glance_ = frame_ + 2 * kSecond + Random(3 * kSecond);
        }
        look.look_x = glance_x_;
        look.look_y = glance_y_;
    }

    SetEyeFill(look.color != 0 ? look.color : user_color_);
    RenderEyes(look, mood == Mood::kAsleep ? 1.0f : BlinkFactor());
    RenderBars(speaking);
    RenderZzz(look.zzz);
}

void KikoDisplay::PlayIntro() {
    // Two thin lines appear, open into eyes, blink, say hello, then the cards show up.
    intro_frame_++;
    Look look;
    float blink = 1;
    if (intro_frame_ < 14) {
        look.closed_l = look.closed_r = true;
    } else if (intro_frame_ >= 34 && intro_frame_ < 39) {
        static const float kProfile[] = {0.5f, 0.12f, 0.07f, 0.4f, 0.8f};
        blink = kProfile[intro_frame_ - 34];
    } else if (intro_frame_ >= 42) {
        look.lid_bottom = 0.42f;  // happy to be awake
        look.h = 104;
    }
    if (intro_frame_ == 42) {
        Show(greeting_, true);
    }
    if (intro_frame_ == 52) {
        UpdateCards();
        Show(cards_[0], true);
        Show(cards_[1], true);
    }
    if (intro_frame_ >= 95) {
        Show(greeting_, false);
        intro_done_ = true;
        last_minute_ = -1;
    }
    SetEyeFill(user_color_);
    RenderEyes(look, blink);
}

float KikoDisplay::BlinkFactor() {
    static const float kProfile[] = {0.55f, 0.15f, 0.07f, 0.35f, 0.75f};
    if (frame_ == next_blink_) {
        blink_start_ = frame_;
    }
    if (blink_start_ == 0) {
        return 1;
    }
    uint32_t d = frame_ - blink_start_;
    if (d < 5) {
        return kProfile[d];
    }
    blink_start_ = 0;
    if (!double_blink_ && Random(5) == 0) {
        double_blink_ = true;
        next_blink_ = frame_ + 2;
    } else {
        double_blink_ = false;
        next_blink_ = frame_ + 5 * kSecond / 2 + Random(4 * kSecond);
    }
    return 1;
}

void KikoDisplay::RenderEyes(const Look& look, float blink) {
    const float k = 0.3f;
    Ease(cur_.w, look.w, k);
    Ease(cur_.lid_top, look.lid_top, k);
    Ease(cur_.lid_tilt, look.lid_tilt, k);
    Ease(cur_.lid_bottom, look.lid_bottom, k);
    Ease(cur_.look_x, look.look_x, 0.22f);
    Ease(cur_.look_y, look.look_y, 0.22f);
    Ease(cur_.h_l, look.closed_l ? 8 : look.h * look.h_scale_l, k);
    Ease(cur_.h_r, look.closed_r ? 8 : look.h * look.h_scale_r, k);

    for (int i = 0; i < 2; i++) {
        const float w = cur_.w;
        const float h = std::fmax(8.0f, (i == 0 ? cur_.h_l : cur_.h_r) * blink);
        const float cx = kEyeCx[i] + cur_.look_x;
        const float cy = kEyeY + cur_.look_y;

        Place(eye_[i], cx, cy, w, h);
        Place(halo_[i], cx, cy, w + 20, h + 20);
        const int radius = std::lround(std::fmin(26.0f, h / 2));
        SetRadius(eye_[i], radius);
        SetRadius(halo_[i], radius + 10);

        // Lids only shape an open eye
        const bool open = h > 24;
        const bool top = open && cur_.lid_top > 0.02f;
        Show(lid_top_[i], top);
        if (top) {
            const float lid_w = w + 50;
            const float lid_h = h + 40;
            const float bottom_edge = (cy - h / 2) + cur_.lid_top * h;
            Place(lid_top_[i], cx, bottom_edge - lid_h / 2, lid_w, lid_h);
            const float tilt = i == 0 ? cur_.lid_tilt : -cur_.lid_tilt;
            SetRotation(lid_top_[i], std::lround(tilt * 10));
        }

        const bool bottom = open && cur_.lid_bottom > 0.02f;
        Show(lid_bottom_[i], bottom);
        if (bottom) {
            const float ew = w * 1.5f;
            const float eh = w * 1.1f;
            const float top_edge = (cy + h / 2) - cur_.lid_bottom * h;
            Place(lid_bottom_[i], cx, top_edge + eh / 2, ew, eh);
        }
    }
}

void KikoDisplay::RenderBars(bool speaking) {
    for (int i = 0; i < 7; i++) {
        Show(bars_[i], speaking);
    }
    if (!speaking) {
        for (auto& h : bar_h_) {
            h = 6;
        }
        return;
    }
    static float targets[7] = {};
    if (frame_ % 3 == 0) {
        for (int i = 0; i < 7; i++) {
            // Taller in the middle, like a voice
            const float center = 1.0f - std::fabs(i - 3) * 0.18f;
            targets[i] = 6 + Random(29) * center;
        }
    }
    for (int i = 0; i < 7; i++) {
        Ease(bar_h_[i], targets[i], 0.45f);
        Place(bars_[i], 112 + i * 16, kBarsY, 8, bar_h_[i]);
    }
}

void KikoDisplay::RenderZzz(bool visible) {
    for (int i = 0; i < 3; i++) {
        Show(zzz_[i], visible);
        if (visible) {
            const float t = static_cast<float>((frame_ + i * 25) % 75) / 75.0f;
            lv_obj_set_pos(zzz_[i], 262 + i * 10 + std::lround(t * 16), 96 - std::lround(t * 44));
            const lv_opa_t opa = static_cast<lv_opa_t>(255 * (1 - t));
            if (lv_obj_get_style_text_opa(zzz_[i], LV_PART_MAIN) != opa) {
                lv_obj_set_style_text_opa(zzz_[i], opa, 0);
            }
        }
    }
}

void KikoDisplay::UpdateCards() {
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    if (t.tm_year < 2025 - 1900) {
        SetText(card_time_, "--:--");
        SetText(card_day_, "Syncing time");
        SetText(card_date_, "");
        return;
    }
    char text[32];
    snprintf(text, sizeof(text), "%d:%02d", t.tm_hour % 12 == 0 ? 12 : t.tm_hour % 12, t.tm_min);
    SetText(card_time_, text);
    strftime(text, sizeof(text), "%A", &t);
    SetText(card_day_, text);
    strftime(text, sizeof(text), "%d %b, %p", &t);
    SetText(card_date_, text);
}

void KikoDisplay::UpdateWeather() {
    char text[48];
    if (!weather_.valid) {
        SetText(card_temp_, "--\xC2\xB0");
        SetText(card_sky_, "Loading...");
        SetText(card_city_, WEATHER_CITY);
    } else {
        snprintf(text, sizeof(text), "%ld\xC2\xB0", std::lround(weather_.temperature));
        SetText(card_temp_, text);
        SetText(card_sky_, KikoWeatherService::Describe(weather_.code));
        snprintf(text, sizeof(text), "%s  %d%%", WEATHER_CITY, weather_.humidity);
        SetText(card_city_, text);
    }

    // Icon: sun or moon, a cloud, and drops for rain, snow or storms
    const int c = weather_.code;
    const bool clear = c >= 0 && c <= 2;
    const bool cloud = c >= 2;
    const bool rain = (c >= 51 && c <= 67) || (c >= 80 && c <= 82) || c >= 95;
    const bool snow = (c >= 71 && c <= 77) || c == 85 || c == 86;
    Show(icon_sun_, clear && weather_.is_day);
    Show(icon_moon_, clear && !weather_.is_day);
    Show(icon_moon_cut_, clear && !weather_.is_day);
    Show(icon_cloud_, cloud || !weather_.valid);
    uint32_t drop_color = c >= 95 ? 0xFFC84A : snow ? 0xF5F0E8 : 0x6FA8DC;
    for (auto* drop : icon_drops_) {
        Show(drop, rain || snow);
        lv_obj_set_style_bg_color(drop, lv_color_hex(drop_color), 0);
    }
}

void KikoDisplay::UpdateClock() {
    time_t now = time(nullptr);
    struct tm t;
    localtime_r(&now, &t);
    if (t.tm_year < 2025 - 1900) {
        SetText(clock_digits_, "--:--");
        return;
    }
    lv_scale_set_line_needle_value(clock_scale_, hour_hand_, 60,
                                   (t.tm_hour % 12) * 5 + t.tm_min / 12);
    lv_scale_set_line_needle_value(clock_scale_, minute_hand_, 88, t.tm_min);
    lv_scale_set_line_needle_value(clock_scale_, second_hand_, 96, t.tm_sec);

    char digits[16];
    char date[32];
    snprintf(digits, sizeof(digits), "%d:%02d", t.tm_hour % 12 == 0 ? 12 : t.tm_hour % 12,
             t.tm_min);
    strftime(date, sizeof(date), "%A, %d %B", &t);
    SetText(clock_digits_, digits);
    SetText(clock_date_, date);
}

void KikoDisplay::UpdateInfo() {
    auto& wifi = WifiManager::GetInstance();
    auto* codec = Board::GetInstance().GetAudioCodec();
    const int64_t up = esp_timer_get_time() / 1000000;
    char text[96];

    snprintf(text, sizeof(text), "Wi-Fi: %s (%d dBm)", wifi.GetSsid().c_str(), wifi.GetRssi());
    SetText(info_rows_[0], text);
    snprintf(text, sizeof(text), "IP: %s", wifi.GetIpAddress().c_str());
    SetText(info_rows_[1], text);
    snprintf(text, sizeof(text), "Volume: %d%%", codec != nullptr ? codec->output_volume() : 0);
    SetText(info_rows_[2], text);
    snprintf(text, sizeof(text), "Firmware: %s", esp_app_get_description()->version);
    SetText(info_rows_[3], text);
    snprintf(text, sizeof(text), "Uptime: %lldh %02lldm %02llds", up / 3600, (up / 60) % 60, up % 60);
    SetText(info_rows_[4], text);
    snprintf(text, sizeof(text), "Free RAM: %u KB",
             static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    SetText(info_rows_[5], text);
}
