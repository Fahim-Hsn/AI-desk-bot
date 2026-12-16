#ifndef _BOARD_CONFIG_H_
#define _BOARD_CONFIG_H_

// KiKo desk bot: ESP32-S3 N16R8 on a breadboard.
// Audio and display pins match bread-compact-wifi-lcd; the display is an
// ILI9488 3.5" 320x480 panel on 4-wire SPI (no touch).

#include <driver/gpio.h>

#define AUDIO_INPUT_SAMPLE_RATE  16000
#define AUDIO_OUTPUT_SAMPLE_RATE 24000

// INMP441 microphone and MAX98357A amplifier on separate I2S buses (simplex)
#define AUDIO_I2S_MIC_GPIO_WS   GPIO_NUM_4
#define AUDIO_I2S_MIC_GPIO_SCK  GPIO_NUM_5
#define AUDIO_I2S_MIC_GPIO_DIN  GPIO_NUM_6
#define AUDIO_I2S_SPK_GPIO_DOUT GPIO_NUM_7
#define AUDIO_I2S_SPK_GPIO_BCLK GPIO_NUM_15
#define AUDIO_I2S_SPK_GPIO_LRCK GPIO_NUM_16

#define BUILTIN_LED_GPIO        GPIO_NUM_48
#define BOOT_BUTTON_GPIO        GPIO_NUM_0

// ILI9488 SPI display
#define DISPLAY_BACKLIGHT_PIN   GPIO_NUM_42
#define DISPLAY_MOSI_PIN        GPIO_NUM_47
#define DISPLAY_CLK_PIN         GPIO_NUM_21
#define DISPLAY_DC_PIN          GPIO_NUM_40
#define DISPLAY_RST_PIN         GPIO_NUM_45
#define DISPLAY_CS_PIN          GPIO_NUM_41

#define DISPLAY_WIDTH           320
#define DISPLAY_HEIGHT          480
#define DISPLAY_MIRROR_X        false
#define DISPLAY_MIRROR_Y        false
#define DISPLAY_SWAP_XY         false
#define DISPLAY_INVERT_COLOR    false
#define DISPLAY_RGB_ORDER       LCD_RGB_ELEMENT_ORDER_BGR
#define DISPLAY_OFFSET_X        0
#define DISPLAY_OFFSET_Y        0
#define DISPLAY_BACKLIGHT_OUTPUT_INVERT false
#define DISPLAY_SPI_MODE        0

// The ILI9488 only accepts 18-bit color over SPI, so every pixel is sent as
// 3 bytes. The datasheet write-cycle limit is about 15 MHz; breadboard jumper
// wires need margin, so start at 10 MHz and raise once the image is stable.
#define DISPLAY_SPI_PCLK_HZ     (10 * 1000 * 1000)

// 1 = fill the screen red, green, blue at boot, straight through the panel
// driver (no LVGL). Used to check display wiring; set to 0 once it works.
#define DISPLAY_BOOT_TEST_PATTERN 0

// Pixels converted per flush. Must cover the largest LVGL flush, which
// SpiLcdDisplay sizes as width * 20 lines; use the longer side to stay safe
// if the display is rotated later.
#define DISPLAY_CONVERSION_BUFFER_PIXELS (DISPLAY_HEIGHT * 20)

// Servo head (Phase 4), powered from a separate 5 V supply
#define SERVO_GPIO              GPIO_NUM_38

// Weather on the home screen (open-meteo.com, no API key)
#define WEATHER_CITY            "Chattogram"
#define WEATHER_LATITUDE        22.3569
#define WEATHER_LONGITUDE       91.7832

#endif // _BOARD_CONFIG_H_
