#include "board/europi_board.h"

#include <stdio.h>
#include <string.h>

#include "hardware/adc.h"
#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "hardware/pwm.h"
#include "pico/stdlib.h"

#define OLED_PAGE_COUNT (EUROPI_OLED_HEIGHT / 8u)
#define OLED_BUFFER_SIZE (EUROPI_OLED_WIDTH * OLED_PAGE_COUNT)
#define OLED_TEXT_LINE_COUNT 4u
#define OLED_TEXT_WIDTH 16u
#define OLED_CHAR_WIDTH 8u
#define OLED_CHAR_HEIGHT 8u
#define OLED_DATA_CHUNK 32u
#define OLED_I2C_BAUD 1000000u
#define EUROPI_DEBUG_OLED_MIRROR 0
#define EUROPI_PWM_MAX_DUTY 65535u

static const uint16_t EUROPI_DEFAULT_OUTPUT_CALIBRATION[11] = {
    0u,
    6300u,
    12575u,
    19150u,
    25375u,
    31625u,
    38150u,
    44225u,
    50525u,
    56950u,
    63475u
};

typedef struct {
    uint pwm_gpio[BLE_MIDI_CV_COUNT];
    uint pwm_slice[BLE_MIDI_CV_COUNT];
    uint pwm_channel[BLE_MIDI_CV_COUNT];
    uint16_t current_level[BLE_MIDI_CV_COUNT];
    uint16_t output_calibration[BLE_MIDI_CV_COUNT][BLE_MIDI_CALIBRATION_POINTS];
    uint16_t gate_level_low[BLE_MIDI_CV_COUNT];
    uint16_t gate_level_high[BLE_MIDI_CV_COUNT];
    bool oled_ready;
    uint8_t oled_addr;
    char last_lines[OLED_TEXT_LINE_COUNT][OLED_TEXT_WIDTH + 1u];
    uint8_t oled_buffer[OLED_BUFFER_SIZE];
    uint8_t oled_tx[OLED_DATA_CHUNK + 1u];
} europi_board_state_t;

static europi_board_state_t g_board;

static uint16_t board_level_from_mv(uint8_t cv_index, uint16_t millivolts) {
    uint32_t duty_u16;
    uint16_t whole_volts;
    uint16_t mv_remainder;
    uint32_t base;
    uint32_t next;
    uint32_t gradient;

    if (millivolts > BLE_MIDI_MAX_CV_MV) {
        millivolts = BLE_MIDI_MAX_CV_MV;
    }
    if (cv_index >= BLE_MIDI_CV_COUNT) {
        return 0u;
    }

    whole_volts = (uint16_t) (millivolts / 1000u);
    mv_remainder = (uint16_t) (millivolts % 1000u);
    base = g_board.output_calibration[cv_index][whole_volts];
    if (whole_volts >= 10u) {
        duty_u16 = base;
    } else {
        next = g_board.output_calibration[cv_index][whole_volts + 1u];
        gradient = next - base;
        duty_u16 = base + ((gradient * mv_remainder) / 1000u);
    }
    if (duty_u16 > EUROPI_PWM_MAX_DUTY) {
        duty_u16 = EUROPI_PWM_MAX_DUTY;
    }

    return (uint16_t) ((duty_u16 * EUROPI_PWM_WRAP) / EUROPI_PWM_MAX_DUTY);
}

static void board_refresh_gate_levels(void) {
    uint8_t cv_index;

    for (cv_index = 0u; cv_index < BLE_MIDI_CV_COUNT; ++cv_index) {
        g_board.gate_level_low[cv_index] = board_level_from_mv(cv_index, 0u);
        g_board.gate_level_high[cv_index] = board_level_from_mv(cv_index, BLE_MIDI_GATE_HIGH_MV);
    }
}

static void board_init_pwm_output(uint8_t cv_index, uint gpio_pin) {
    gpio_set_function(gpio_pin, GPIO_FUNC_PWM);
    g_board.pwm_gpio[cv_index] = gpio_pin;
    g_board.pwm_slice[cv_index] = pwm_gpio_to_slice_num(gpio_pin);
    g_board.pwm_channel[cv_index] = pwm_gpio_to_channel(gpio_pin);

    pwm_set_wrap(g_board.pwm_slice[cv_index], EUROPI_PWM_WRAP);
    pwm_set_clkdiv_int_frac(g_board.pwm_slice[cv_index], 1u, 0u);
    pwm_set_chan_level(g_board.pwm_slice[cv_index], g_board.pwm_channel[cv_index], 0u);
    pwm_set_enabled(g_board.pwm_slice[cv_index], true);
}

static void oled_write_cmd(uint8_t value) {
    uint8_t tx[2];

    tx[0] = 0x00u;
    tx[1] = value;
    (void) i2c_write_blocking(EUROPI_OLED_I2C, g_board.oled_addr, tx, 2u, false);
}

static bool oled_probe_addr(uint8_t addr) {
    uint8_t control = 0x00u;
    int written = i2c_write_blocking(EUROPI_OLED_I2C, addr, &control, 1u, false);

    return written >= 0;
}

static bool oled_init(void) {
    static const uint8_t INIT_SEQUENCE[] = {
        0xAEu,
        0x20u, 0x00u,
        0x40u,
        0xA1u,
        0xC8u,
        0x81u, 0x7Fu,
        0xA8u, 0x1Fu,
        0xD3u, 0x00u,
        0xD5u, 0x80u,
        0xD9u, 0xF1u,
        0xDAu, 0x02u,
        0xDBu, 0x20u,
        0x8Du, 0x14u,
        0xA4u,
        0xA6u,
        0x2Eu,
        0xAFu
    };
    uint8_t index;

    g_board.oled_addr = EUROPI_OLED_ADDR;
    if (!oled_probe_addr(g_board.oled_addr)) {
        g_board.oled_addr = 0x3Du;
    }
    if (!oled_probe_addr(g_board.oled_addr)) {
        return false;
    }

    sleep_ms(50);
    for (index = 0u; index < sizeof(INIT_SEQUENCE); ++index) {
        oled_write_cmd(INIT_SEQUENCE[index]);
    }
    return true;
}

static void oled_clear_buffer(void) {
    memset(g_board.oled_buffer, 0, sizeof(g_board.oled_buffer));
}

static const uint8_t *oled_glyph(char ch) {
    static const uint8_t GLYPH_SPACE[5] = {0x00u, 0x00u, 0x00u, 0x00u, 0x00u};
    static const uint8_t GLYPH_PLUS[5] = {0x08u, 0x08u, 0x3Eu, 0x08u, 0x08u};
    static const uint8_t GLYPH_MINUS[5] = {0x08u, 0x08u, 0x08u, 0x08u, 0x08u};
    static const uint8_t GLYPH_COLON[5] = {0x00u, 0x14u, 0x00u, 0x14u, 0x00u};
    static const uint8_t GLYPH_HASH[5] = {0x14u, 0x3Eu, 0x14u, 0x3Eu, 0x14u};
    static const uint8_t GLYPH_QMARK[5] = {0x02u, 0x01u, 0x2Du, 0x05u, 0x02u};
    static const uint8_t GLYPH_SLASH[5] = {0x20u, 0x10u, 0x08u, 0x04u, 0x02u};
    static const uint8_t GLYPH_0[5] = {0x3Eu, 0x51u, 0x49u, 0x45u, 0x3Eu};
    static const uint8_t GLYPH_1[5] = {0x00u, 0x42u, 0x7Fu, 0x40u, 0x00u};
    static const uint8_t GLYPH_2[5] = {0x42u, 0x61u, 0x51u, 0x49u, 0x46u};
    static const uint8_t GLYPH_3[5] = {0x21u, 0x41u, 0x45u, 0x4Bu, 0x31u};
    static const uint8_t GLYPH_4[5] = {0x18u, 0x14u, 0x12u, 0x7Fu, 0x10u};
    static const uint8_t GLYPH_5[5] = {0x27u, 0x45u, 0x45u, 0x45u, 0x39u};
    static const uint8_t GLYPH_6[5] = {0x3Cu, 0x4Au, 0x49u, 0x49u, 0x30u};
    static const uint8_t GLYPH_7[5] = {0x01u, 0x71u, 0x09u, 0x05u, 0x03u};
    static const uint8_t GLYPH_8[5] = {0x36u, 0x49u, 0x49u, 0x49u, 0x36u};
    static const uint8_t GLYPH_9[5] = {0x06u, 0x49u, 0x49u, 0x29u, 0x1Eu};
    static const uint8_t GLYPH_A[5] = {0x7Eu, 0x11u, 0x11u, 0x11u, 0x7Eu};
    static const uint8_t GLYPH_B[5] = {0x7Fu, 0x49u, 0x49u, 0x49u, 0x36u};
    static const uint8_t GLYPH_C[5] = {0x3Eu, 0x41u, 0x41u, 0x41u, 0x22u};
    static const uint8_t GLYPH_D[5] = {0x7Fu, 0x41u, 0x41u, 0x22u, 0x1Cu};
    static const uint8_t GLYPH_E[5] = {0x7Fu, 0x49u, 0x49u, 0x49u, 0x41u};
    static const uint8_t GLYPH_F[5] = {0x7Fu, 0x09u, 0x09u, 0x09u, 0x01u};
    static const uint8_t GLYPH_G[5] = {0x3Eu, 0x41u, 0x49u, 0x49u, 0x7Au};
    static const uint8_t GLYPH_H[5] = {0x7Fu, 0x08u, 0x08u, 0x08u, 0x7Fu};
    static const uint8_t GLYPH_I[5] = {0x00u, 0x41u, 0x7Fu, 0x41u, 0x00u};
    static const uint8_t GLYPH_J[5] = {0x20u, 0x40u, 0x41u, 0x3Fu, 0x01u};
    static const uint8_t GLYPH_K[5] = {0x7Fu, 0x08u, 0x14u, 0x22u, 0x41u};
    static const uint8_t GLYPH_L[5] = {0x7Fu, 0x40u, 0x40u, 0x40u, 0x40u};
    static const uint8_t GLYPH_M[5] = {0x7Fu, 0x02u, 0x0Cu, 0x02u, 0x7Fu};
    static const uint8_t GLYPH_N[5] = {0x7Fu, 0x04u, 0x08u, 0x10u, 0x7Fu};
    static const uint8_t GLYPH_O[5] = {0x3Eu, 0x41u, 0x41u, 0x41u, 0x3Eu};
    static const uint8_t GLYPH_P[5] = {0x7Fu, 0x09u, 0x09u, 0x09u, 0x06u};
    static const uint8_t GLYPH_Q[5] = {0x3Eu, 0x41u, 0x51u, 0x21u, 0x5Eu};
    static const uint8_t GLYPH_R[5] = {0x7Fu, 0x09u, 0x19u, 0x29u, 0x46u};
    static const uint8_t GLYPH_S[5] = {0x46u, 0x49u, 0x49u, 0x49u, 0x31u};
    static const uint8_t GLYPH_T[5] = {0x01u, 0x01u, 0x7Fu, 0x01u, 0x01u};
    static const uint8_t GLYPH_U[5] = {0x3Fu, 0x40u, 0x40u, 0x40u, 0x3Fu};
    static const uint8_t GLYPH_V[5] = {0x1Fu, 0x20u, 0x40u, 0x20u, 0x1Fu};
    static const uint8_t GLYPH_W[5] = {0x7Fu, 0x20u, 0x18u, 0x20u, 0x7Fu};
    static const uint8_t GLYPH_X[5] = {0x63u, 0x14u, 0x08u, 0x14u, 0x63u};
    static const uint8_t GLYPH_Y[5] = {0x03u, 0x04u, 0x78u, 0x04u, 0x03u};
    static const uint8_t GLYPH_Z[5] = {0x61u, 0x51u, 0x49u, 0x45u, 0x43u};

    switch (ch) {
        case ' ':
            return GLYPH_SPACE;
        case '+':
            return GLYPH_PLUS;
        case '-':
            return GLYPH_MINUS;
        case ':':
            return GLYPH_COLON;
        case '#':
            return GLYPH_HASH;
        case '?':
            return GLYPH_QMARK;
        case '/':
            return GLYPH_SLASH;
        case '0':
            return GLYPH_0;
        case '1':
            return GLYPH_1;
        case '2':
            return GLYPH_2;
        case '3':
            return GLYPH_3;
        case '4':
            return GLYPH_4;
        case '5':
            return GLYPH_5;
        case '6':
            return GLYPH_6;
        case '7':
            return GLYPH_7;
        case '8':
            return GLYPH_8;
        case '9':
            return GLYPH_9;
        case 'A':
        case 'a':
            return GLYPH_A;
        case 'B':
        case 'b':
            return GLYPH_B;
        case 'C':
        case 'c':
            return GLYPH_C;
        case 'D':
        case 'd':
            return GLYPH_D;
        case 'E':
        case 'e':
            return GLYPH_E;
        case 'F':
        case 'f':
            return GLYPH_F;
        case 'G':
        case 'g':
            return GLYPH_G;
        case 'H':
        case 'h':
            return GLYPH_H;
        case 'I':
        case 'i':
            return GLYPH_I;
        case 'J':
        case 'j':
            return GLYPH_J;
        case 'K':
        case 'k':
            return GLYPH_K;
        case 'L':
        case 'l':
            return GLYPH_L;
        case 'M':
        case 'm':
            return GLYPH_M;
        case 'N':
        case 'n':
            return GLYPH_N;
        case 'O':
        case 'o':
            return GLYPH_O;
        case 'P':
        case 'p':
            return GLYPH_P;
        case 'Q':
        case 'q':
            return GLYPH_Q;
        case 'R':
        case 'r':
            return GLYPH_R;
        case 'S':
        case 's':
            return GLYPH_S;
        case 'T':
        case 't':
            return GLYPH_T;
        case 'U':
        case 'u':
            return GLYPH_U;
        case 'V':
        case 'v':
            return GLYPH_V;
        case 'W':
        case 'w':
            return GLYPH_W;
        case 'X':
        case 'x':
            return GLYPH_X;
        case 'Y':
        case 'y':
            return GLYPH_Y;
        case 'Z':
        case 'z':
            return GLYPH_Z;
        default:
            return GLYPH_QMARK;
    }
}

static void oled_draw_char(uint8_t x, uint8_t page, char ch) {
    const uint8_t *glyph = oled_glyph(ch);
    uint16_t base = ((uint16_t) page * EUROPI_OLED_WIDTH) + x;
    uint8_t column;

    if (page >= OLED_PAGE_COUNT || x + OLED_CHAR_WIDTH > EUROPI_OLED_WIDTH) {
        return;
    }

    g_board.oled_buffer[base] = 0x00u;
    for (column = 0u; column < 5u; ++column) {
        g_board.oled_buffer[base + 1u + column] = glyph[column];
    }
    g_board.oled_buffer[base + 6u] = 0x00u;
    g_board.oled_buffer[base + 7u] = 0x00u;
}

static void oled_draw_char_y(uint8_t x, uint8_t y, char ch) {
    const uint8_t *glyph = oled_glyph(ch);
    uint8_t column;
    uint8_t top_page;
    uint8_t bit_shift;

    if (x + OLED_CHAR_WIDTH > EUROPI_OLED_WIDTH || y >= EUROPI_OLED_HEIGHT) {
        return;
    }

    top_page = (uint8_t) (y / 8u);
    bit_shift = (uint8_t) (y & 0x07u);

    for (column = 0u; column < OLED_CHAR_WIDTH; ++column) {
        uint8_t glyph_column = 0u;
        uint8_t page = top_page;
        uint16_t base = ((uint16_t) page * EUROPI_OLED_WIDTH) + x + column;

        if (column >= 1u && column <= 5u) {
            glyph_column = glyph[column - 1u];
        }

        if (page < OLED_PAGE_COUNT) {
            g_board.oled_buffer[base] |= (uint8_t) (glyph_column << bit_shift);
        }
        if (bit_shift != 0u && (page + 1u) < OLED_PAGE_COUNT) {
            base = ((uint16_t) (page + 1u) * EUROPI_OLED_WIDTH) + x + column;
            g_board.oled_buffer[base] |= (uint8_t) (glyph_column >> (8u - bit_shift));
        }
    }
}

static void oled_draw_line_text(uint8_t line_index, const char *text) {
    uint8_t column;

    for (column = 0u; column < OLED_TEXT_WIDTH; ++column) {
        char ch = ' ';

        if (text != NULL && text[column] != '\0') {
            ch = text[column];
        }
        oled_draw_char((uint8_t) (column * OLED_CHAR_WIDTH), line_index, ch);
    }
}

static void oled_draw_text_y(uint8_t y, const char *text) {
    uint8_t column;

    for (column = 0u; column < OLED_TEXT_WIDTH; ++column) {
        char ch = ' ';

        if (text != NULL && text[column] != '\0') {
            ch = text[column];
        }
        oled_draw_char_y((uint8_t) (column * OLED_CHAR_WIDTH), y, ch);
    }
}

static void oled_flush(void) {
    uint8_t page;

    if (!g_board.oled_ready) {
        return;
    }

    for (page = 0u; page < OLED_PAGE_COUNT; ++page) {
        uint16_t offset = (uint16_t) page * EUROPI_OLED_WIDTH;
        uint8_t chunk;

        oled_write_cmd((uint8_t) (0xB0u + page));
        oled_write_cmd(0x00u);
        oled_write_cmd(0x10u);

        g_board.oled_tx[0] = 0x40u;
        for (chunk = 0u; chunk < (EUROPI_OLED_WIDTH / OLED_DATA_CHUNK); ++chunk) {
            memcpy(&g_board.oled_tx[1], &g_board.oled_buffer[offset + ((uint16_t) chunk * OLED_DATA_CHUNK)], OLED_DATA_CHUNK);
            (void) i2c_write_blocking(EUROPI_OLED_I2C, g_board.oled_addr, g_board.oled_tx, OLED_DATA_CHUNK + 1u, false);
        }
    }
}

void europi_board_init(void) {
    uint8_t cv_index;

    memset(&g_board, 0, sizeof(g_board));
    for (cv_index = 0u; cv_index < BLE_MIDI_CV_COUNT; ++cv_index) {
        memcpy(
            g_board.output_calibration[cv_index],
            EUROPI_DEFAULT_OUTPUT_CALIBRATION,
            sizeof(EUROPI_DEFAULT_OUTPUT_CALIBRATION)
        );
    }
    board_refresh_gate_levels();

    stdio_init_all();

    adc_init();
    adc_gpio_init(EUROPI_PIN_AIN);
    adc_gpio_init(EUROPI_PIN_K1);
    adc_gpio_init(EUROPI_PIN_K2);

    gpio_init(EUROPI_PIN_B1);
    gpio_set_dir(EUROPI_PIN_B1, GPIO_IN);
    gpio_pull_up(EUROPI_PIN_B1);

    gpio_init(EUROPI_PIN_B2);
    gpio_set_dir(EUROPI_PIN_B2, GPIO_IN);
    gpio_pull_up(EUROPI_PIN_B2);

    board_init_pwm_output(0u, EUROPI_PIN_CV1);
    board_init_pwm_output(1u, EUROPI_PIN_CV2);
    board_init_pwm_output(2u, EUROPI_PIN_CV3);
    board_init_pwm_output(3u, EUROPI_PIN_CV4);
    board_init_pwm_output(4u, EUROPI_PIN_CV5);
    board_init_pwm_output(5u, EUROPI_PIN_CV6);

    i2c_init(EUROPI_OLED_I2C, OLED_I2C_BAUD);
    gpio_set_function(EUROPI_OLED_SDA, GPIO_FUNC_I2C);
    gpio_set_function(EUROPI_OLED_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(EUROPI_OLED_SDA);
    gpio_pull_up(EUROPI_OLED_SCL);

    g_board.oled_ready = oled_init();
    oled_clear_buffer();
    if (g_board.oled_ready) {
        europi_board_oled_draw_lines("EuroPi BLE MIDI", "Booting RP2350", "OLED:OK", "BLE:STARTING");
    } else {
        printf("[OLED] init failed at I2C addresses 0x3C/0x3D\n");
    }
}

uint32_t europi_board_millis(void) {
    return to_ms_since_boot(get_absolute_time());
}

uint32_t __time_critical_func(europi_board_micros)(void) {
    return time_us_32();
}

uint16_t europi_board_read_knob_raw(uint8_t knob_index) {
    uint16_t raw;

    switch (knob_index) {
        case 0u:
            adc_select_input(1u);
            raw = adc_read();
            break;
        case 1u:
            adc_select_input(2u);
            raw = adc_read();
            break;
        default:
            return 0u;
    }

    return (uint16_t) (4095u - raw);
}

uint16_t europi_board_read_ain_raw(void) {
    adc_select_input(0u);
    return adc_read();
}

bool europi_board_read_button(uint8_t button_index) {
    switch (button_index) {
        case 0u:
            return gpio_get(EUROPI_PIN_B1) == 0u;
        case 1u:
            return gpio_get(EUROPI_PIN_B2) == 0u;
        default:
            return false;
    }
}

void __time_critical_func(europi_board_write_cv_mv)(uint8_t cv_index, uint16_t millivolts) {
    uint16_t level;

    if (cv_index >= BLE_MIDI_CV_COUNT) {
        return;
    }
    level = board_level_from_mv(cv_index, millivolts);
    if (g_board.current_level[cv_index] == level) {
        return;
    }

    g_board.current_level[cv_index] = level;
    pwm_set_chan_level(g_board.pwm_slice[cv_index], g_board.pwm_channel[cv_index], level);
}

void __time_critical_func(europi_board_write_cv_duty_u16)(uint8_t cv_index, uint16_t duty_u16) {
    uint16_t level;

    if (cv_index >= BLE_MIDI_CV_COUNT) {
        return;
    }

    level = (uint16_t) (((uint32_t) duty_u16 * EUROPI_PWM_WRAP) / EUROPI_PWM_MAX_DUTY);
    if (g_board.current_level[cv_index] == level) {
        return;
    }

    g_board.current_level[cv_index] = level;
    pwm_set_chan_level(g_board.pwm_slice[cv_index], g_board.pwm_channel[cv_index], level);
}

void __time_critical_func(europi_board_write_gate)(uint8_t cv_index, bool high) {
    uint16_t level;

    if (cv_index >= BLE_MIDI_CV_COUNT) {
        return;
    }

    level = high ? g_board.gate_level_high[cv_index] : g_board.gate_level_low[cv_index];
    if (g_board.current_level[cv_index] == level) {
        return;
    }

    g_board.current_level[cv_index] = level;
    pwm_set_chan_level(g_board.pwm_slice[cv_index], g_board.pwm_channel[cv_index], level);
}

void europi_board_set_output_calibration_all(
    const uint16_t calibration[BLE_MIDI_CV_COUNT][BLE_MIDI_CALIBRATION_POINTS]
) {
    memcpy(g_board.output_calibration, calibration, sizeof(g_board.output_calibration));
    board_refresh_gate_levels();
}

void europi_board_get_output_calibration(
    uint16_t calibration[BLE_MIDI_CV_COUNT][BLE_MIDI_CALIBRATION_POINTS]
) {
    memcpy(calibration, g_board.output_calibration, sizeof(g_board.output_calibration));
}

void europi_board_oled_draw_lines(const char *line0, const char *line1, const char *line2, const char *line3) {
    const char *lines[OLED_TEXT_LINE_COUNT] = {line0, line1, line2, line3};
    bool changed = false;
    uint8_t index;

    for (index = 0u; index < OLED_TEXT_LINE_COUNT; ++index) {
        char formatted[OLED_TEXT_WIDTH + 1u];
        snprintf(formatted, sizeof(formatted), "%-16.16s", lines[index] != NULL ? lines[index] : "");
        if (memcmp(g_board.last_lines[index], formatted, sizeof(formatted)) != 0) {
            memcpy(g_board.last_lines[index], formatted, sizeof(formatted));
            changed = true;
        }
    }

    if (!changed) {
        return;
    }

    oled_clear_buffer();
    for (index = 0u; index < OLED_TEXT_LINE_COUNT; ++index) {
        oled_draw_line_text(index, g_board.last_lines[index]);
    }
    oled_flush();

#if EUROPI_DEBUG_OLED_MIRROR
    printf("\n[OLED]\n%s\n%s\n%s\n%s\n",
           g_board.last_lines[0],
           g_board.last_lines[1],
           g_board.last_lines[2],
           g_board.last_lines[3]);
#endif
}

void europi_board_oled_draw_three_lines_spread(const char *line0, const char *line1, const char *line2) {
    const char *lines[OLED_TEXT_LINE_COUNT] = {line0, line1, line2, ""};
    static const uint8_t y_positions[3] = {0u, 12u, 24u};
    bool changed = false;
    uint8_t index;

    for (index = 0u; index < OLED_TEXT_LINE_COUNT; ++index) {
        char formatted[OLED_TEXT_WIDTH + 1u];
        snprintf(formatted, sizeof(formatted), "%-16.16s", lines[index] != NULL ? lines[index] : "");
        if (memcmp(g_board.last_lines[index], formatted, sizeof(formatted)) != 0) {
            memcpy(g_board.last_lines[index], formatted, sizeof(formatted));
            changed = true;
        }
    }

    if (!changed) {
        return;
    }

    oled_clear_buffer();
    for (index = 0u; index < 3u; ++index) {
        oled_draw_text_y(y_positions[index], g_board.last_lines[index]);
    }
    oled_flush();

#if EUROPI_DEBUG_OLED_MIRROR
    printf("\n[OLED]\n%s\n%s\n%s\n\n",
           g_board.last_lines[0],
           g_board.last_lines[1],
           g_board.last_lines[2]);
#endif
}

void europi_board_oled_draw_centered(const char *line0, const char *line1, const char *line2, const char *line3) {
    const char *lines[OLED_TEXT_LINE_COUNT] = {line0, line1, line2, line3};
    char centered[OLED_TEXT_LINE_COUNT][OLED_TEXT_WIDTH + 1u];
    uint8_t index;

    for (index = 0u; index < OLED_TEXT_LINE_COUNT; ++index) {
        const char *text = lines[index] != NULL ? lines[index] : "";
        size_t len = strlen(text);
        size_t left_pad;

        if (len > OLED_TEXT_WIDTH) {
            len = OLED_TEXT_WIDTH;
        }
        memset(centered[index], ' ', OLED_TEXT_WIDTH);
        centered[index][OLED_TEXT_WIDTH] = '\0';
        left_pad = (OLED_TEXT_WIDTH - len) / 2u;
        memcpy(&centered[index][left_pad], text, len);
    }

    europi_board_oled_draw_lines(centered[0], centered[1], centered[2], centered[3]);
}

bool europi_board_oled_ready(void) {
    return g_board.oled_ready;
}
