#include "wifi_board.h"
#include "codecs/no_audio_codec.h"
#include "kiko_display.h"
#include "application.h"
#include "button.h"
#include "config.h"
#include "led/single_led.h"
#include "mcp_server.h"

#include <esp_log.h>
#include <esp_heap_caps.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_interface.h>
#include <driver/spi_common.h>
#include "esp_lcd_ili9488.h"

#define TAG "KikoBoard"

namespace {

// SpiLcdDisplay runs LVGL with swap_bytes enabled, so each RGB565 pixel reaches
// draw_bitmap big-endian. The ILI9488 driver reads pixels as native
// (little-endian) RGB565 while converting them to RGB666, so this adapter swaps
// them back in place before forwarding. The buffer is LVGL's draw buffer, which
// esp_lvgl_port already swapped in place, so writing to it is safe.
struct ByteSwapPanel {
    esp_lcd_panel_t base;
    esp_lcd_panel_handle_t inner;
};

esp_lcd_panel_handle_t Inner(esp_lcd_panel_t* panel) {
    return __containerof(panel, ByteSwapPanel, base)->inner;
}

esp_err_t SwapReset(esp_lcd_panel_t* panel) { return esp_lcd_panel_reset(Inner(panel)); }
esp_err_t SwapInit(esp_lcd_panel_t* panel) { return esp_lcd_panel_init(Inner(panel)); }

esp_err_t SwapDel(esp_lcd_panel_t* panel) {
    auto* self = __containerof(panel, ByteSwapPanel, base);
    esp_err_t err = esp_lcd_panel_del(self->inner);
    free(self);
    return err;
}

esp_err_t SwapDrawBitmap(esp_lcd_panel_t* panel, int x_start, int y_start, int x_end, int y_end,
                         const void* color_data) {
    auto* pixels = static_cast<uint16_t*>(const_cast<void*>(color_data));
    const size_t count = static_cast<size_t>(x_end - x_start) * static_cast<size_t>(y_end - y_start);
    for (size_t i = 0; i < count; i++) {
        pixels[i] = __builtin_bswap16(pixels[i]);
    }
    return esp_lcd_panel_draw_bitmap(Inner(panel), x_start, y_start, x_end, y_end, color_data);
}

esp_err_t SwapMirror(esp_lcd_panel_t* panel, bool x_axis, bool y_axis) {
    return esp_lcd_panel_mirror(Inner(panel), x_axis, y_axis);
}
esp_err_t SwapSwapXY(esp_lcd_panel_t* panel, bool swap_axes) {
    return esp_lcd_panel_swap_xy(Inner(panel), swap_axes);
}
esp_err_t SwapSetGap(esp_lcd_panel_t* panel, int x_gap, int y_gap) {
    return esp_lcd_panel_set_gap(Inner(panel), x_gap, y_gap);
}
esp_err_t SwapInvert(esp_lcd_panel_t* panel, bool invert) {
    return esp_lcd_panel_invert_color(Inner(panel), invert);
}
esp_err_t SwapOnOff(esp_lcd_panel_t* panel, bool on) {
    return esp_lcd_panel_disp_on_off(Inner(panel), on);
}
esp_err_t SwapSleep(esp_lcd_panel_t* panel, bool sleep) {
    return esp_lcd_panel_disp_sleep(Inner(panel), sleep);
}

esp_lcd_panel_handle_t WrapWithByteSwap(esp_lcd_panel_handle_t inner) {
    auto* self = static_cast<ByteSwapPanel*>(calloc(1, sizeof(ByteSwapPanel)));
    ESP_ERROR_CHECK(self == nullptr ? ESP_ERR_NO_MEM : ESP_OK);
    self->inner = inner;
    self->base.reset = SwapReset;
    self->base.init = SwapInit;
    self->base.del = SwapDel;
    self->base.draw_bitmap = SwapDrawBitmap;
    self->base.mirror = SwapMirror;
    self->base.swap_xy = SwapSwapXY;
    self->base.set_gap = SwapSetGap;
    self->base.invert_color = SwapInvert;
    self->base.disp_on_off = SwapOnOff;
    self->base.disp_sleep = SwapSleep;
    return &self->base;
}

}  // namespace

class KikoBoard : public WifiBoard {
private:
    Button boot_button_;
    KikoDisplay* display_ = nullptr;
    KikoWeatherService weather_;

    void InitializeSpi() {
        spi_bus_config_t buscfg = {};
        buscfg.mosi_io_num = DISPLAY_MOSI_PIN;
        buscfg.miso_io_num = GPIO_NUM_NC;
        buscfg.sclk_io_num = DISPLAY_CLK_PIN;
        buscfg.quadwp_io_num = GPIO_NUM_NC;
        buscfg.quadhd_io_num = GPIO_NUM_NC;
        // One flush of RGB666 data (3 bytes per pixel)
        buscfg.max_transfer_sz = DISPLAY_CONVERSION_BUFFER_PIXELS * 3;
        ESP_ERROR_CHECK(spi_bus_initialize(SPI3_HOST, &buscfg, SPI_DMA_CH_AUTO));
    }

#if DISPLAY_BOOT_TEST_PATTERN
    // Draws full-screen red, green and blue with native RGB565 pixels, using the
    // ILI9488 driver directly (bypassing LVGL and the byte-swap adapter). If these
    // colors do not appear, the problem is wiring or power, not the UI code.
    static void ShowTestPattern(esp_lcd_panel_handle_t panel) {
        const struct { const char* name; uint16_t rgb565; } colors[] = {
            {"red", 0xF800}, {"green", 0x07E0}, {"blue", 0x001F},
        };
        constexpr int kLines = 20;
        auto* strip = static_cast<uint16_t*>(heap_caps_malloc(
            DISPLAY_WIDTH * kLines * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
        if (strip == nullptr) {
            ESP_LOGE(TAG, "Test pattern: no DMA memory");
            return;
        }
        for (const auto& color : colors) {
            for (int i = 0; i < DISPLAY_WIDTH * kLines; i++) {
                strip[i] = color.rgb565;
            }
            for (int y = 0; y < DISPLAY_HEIGHT; y += kLines) {
                esp_err_t err = esp_lcd_panel_draw_bitmap(panel, 0, y, DISPLAY_WIDTH, y + kLines, strip);
                if (err != ESP_OK) {
                    ESP_LOGE(TAG, "Test pattern draw failed at y=%d: %s", y, esp_err_to_name(err));
                    break;
                }
            }
            ESP_LOGI(TAG, "Test pattern: %s", color.name);
            vTaskDelay(pdMS_TO_TICKS(500));
        }
        heap_caps_free(strip);
    }
#endif

    void InitializeLcdDisplay() {
        esp_lcd_panel_io_handle_t panel_io = nullptr;
        esp_lcd_panel_handle_t ili9488 = nullptr;

        ESP_LOGI(TAG, "Install panel IO");
        esp_lcd_panel_io_spi_config_t io_config = {};
        io_config.cs_gpio_num = DISPLAY_CS_PIN;
        io_config.dc_gpio_num = DISPLAY_DC_PIN;
        io_config.spi_mode = DISPLAY_SPI_MODE;
        io_config.pclk_hz = DISPLAY_SPI_PCLK_HZ;
        io_config.trans_queue_depth = 10;
        io_config.lcd_cmd_bits = 8;
        io_config.lcd_param_bits = 8;
        ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI3_HOST, &io_config, &panel_io));

        ESP_LOGI(TAG, "Install ILI9488 driver (18-bit color over SPI)");
        esp_lcd_panel_dev_config_t panel_config = {};
        panel_config.reset_gpio_num = DISPLAY_RST_PIN;
        panel_config.rgb_ele_order = DISPLAY_RGB_ORDER;
        panel_config.bits_per_pixel = 18;
        ESP_ERROR_CHECK(esp_lcd_new_panel_ili9488(panel_io, &panel_config,
                                                  DISPLAY_CONVERSION_BUFFER_PIXELS, &ili9488));

        esp_lcd_panel_handle_t panel = WrapWithByteSwap(ili9488);
        esp_lcd_panel_reset(panel);
        esp_lcd_panel_init(panel);
        esp_lcd_panel_invert_color(panel, DISPLAY_INVERT_COLOR);
        esp_lcd_panel_swap_xy(panel, DISPLAY_SWAP_XY);
        esp_lcd_panel_mirror(panel, DISPLAY_MIRROR_X, DISPLAY_MIRROR_Y);
        esp_lcd_panel_disp_on_off(panel, true);

#if DISPLAY_BOOT_TEST_PATTERN
        ShowTestPattern(ili9488);
#endif

        display_ = new KikoDisplay(panel_io, panel, DISPLAY_WIDTH, DISPLAY_HEIGHT,
                                     DISPLAY_OFFSET_X, DISPLAY_OFFSET_Y, DISPLAY_MIRROR_X,
                                     DISPLAY_MIRROR_Y, DISPLAY_SWAP_XY);
    }

    void InitializeButtons() {
        boot_button_.OnClick([this]() {
            auto& app = Application::GetInstance();
            if (app.GetDeviceState() == kDeviceStateStarting) {
                EnterWifiConfigMode();
                return;
            }
            app.ToggleChatState();
        });
        // Double click cycles the screens: home -> clock -> info
        boot_button_.OnDoubleClick([this]() { display_->NextPage(); });
    }

    // Voice control of the screen through MCP tools
    void InitializeTools() {
        auto& mcp_server = McpServer::GetInstance();
        mcp_server.AddTool("self.kiko.set_eye_color",
            std::string("Change the color of KiKo's glowing eyes (saved across reboots). "
                        "Colors: ") + KikoDisplay::ColorNames(),
            PropertyList({Property("color", kPropertyTypeString)}),
            [this](const PropertyList& properties) -> ReturnValue {
                return display_->SetEyeColor(properties["color"].value<std::string>());
            });

        mcp_server.AddTool("self.kiko.show_screen",
            "Show one of KiKo's screens: home (eyes with clock and weather cards), "
            "clock (large analog clock) or info (Wi-Fi, IP, volume, firmware, uptime, memory)",
            PropertyList({Property("screen", kPropertyTypeString)}),
            [this](const PropertyList& properties) -> ReturnValue {
                return display_->ShowPage(properties["screen"].value<std::string>());
            });

        mcp_server.AddTool("self.kiko.set_expression",
            std::string("Make KiKo's eyes show an expression for a few seconds. Expressions: ") +
                KikoDisplay::ExpressionNames(),
            PropertyList({Property("expression", kPropertyTypeString),
                          Property("seconds", kPropertyTypeInteger, 5, 1, 30)}),
            [this](const PropertyList& properties) -> ReturnValue {
                return display_->PlayExpression(properties["expression"].value<std::string>(),
                                                properties["seconds"].value<int>());
            });
    }

public:
    KikoBoard() : boot_button_(BOOT_BUTTON_GPIO) {
        InitializeSpi();
        InitializeLcdDisplay();
        InitializeButtons();
        InitializeTools();
        GetBacklight()->RestoreBrightness();
        weather_.Start([this](const KikoWeather& weather) { display_->SetWeather(weather); });
    }

    virtual Led* GetLed() override {
        static SingleLed led(BUILTIN_LED_GPIO);
        return &led;
    }

    virtual AudioCodec* GetAudioCodec() override {
        static NoAudioCodecSimplex audio_codec(AUDIO_INPUT_SAMPLE_RATE, AUDIO_OUTPUT_SAMPLE_RATE,
            AUDIO_I2S_SPK_GPIO_BCLK, AUDIO_I2S_SPK_GPIO_LRCK, AUDIO_I2S_SPK_GPIO_DOUT,
            AUDIO_I2S_MIC_GPIO_SCK, AUDIO_I2S_MIC_GPIO_WS, AUDIO_I2S_MIC_GPIO_DIN);
        return &audio_codec;
    }

    virtual Display* GetDisplay() override {
        return display_;
    }

    virtual Backlight* GetBacklight() override {
        static PwmBacklight backlight(DISPLAY_BACKLIGHT_PIN, DISPLAY_BACKLIGHT_OUTPUT_INVERT);
        return &backlight;
    }
};

DECLARE_BOARD(KikoBoard);
