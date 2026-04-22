#ifndef EUROPI_BOARD_H
#define EUROPI_BOARD_H

#include <stdbool.h>
#include <stdint.h>

#include "ble_midi_types.h"

#define EUROPI_PIN_K1 27u
#define EUROPI_PIN_K2 28u
#define EUROPI_PIN_AIN 26u
#define EUROPI_PIN_B1 4u
#define EUROPI_PIN_B2 5u
#define EUROPI_PIN_CV1 21u
#define EUROPI_PIN_CV2 20u
#define EUROPI_PIN_CV3 16u
#define EUROPI_PIN_CV4 17u
#define EUROPI_PIN_CV5 18u
#define EUROPI_PIN_CV6 19u
#define EUROPI_OLED_SDA 0u
#define EUROPI_OLED_SCL 1u
#define EUROPI_OLED_I2C i2c0
#define EUROPI_OLED_ADDR 0x3Cu
#define EUROPI_OLED_WIDTH 128u
#define EUROPI_OLED_HEIGHT 32u
#define EUROPI_PWM_WRAP 1249u

void europi_board_init(void);
uint32_t europi_board_millis(void);
uint32_t europi_board_micros(void);

uint16_t europi_board_read_knob_raw(uint8_t knob_index);
uint16_t europi_board_read_ain_raw(void);
bool europi_board_read_button(uint8_t button_index);

void europi_board_write_cv_mv(uint8_t cv_index, uint16_t millivolts);
void europi_board_write_cv_duty_u16(uint8_t cv_index, uint16_t duty_u16);
void europi_board_write_gate(uint8_t cv_index, bool high);
void europi_board_set_output_calibration_all(
    const uint16_t calibration[BLE_MIDI_CV_COUNT][BLE_MIDI_CALIBRATION_POINTS]
);
void europi_board_get_output_calibration(
    uint16_t calibration[BLE_MIDI_CV_COUNT][BLE_MIDI_CALIBRATION_POINTS]
);
void europi_board_oled_draw_lines(const char *line0, const char *line1, const char *line2, const char *line3);
void europi_board_oled_draw_three_lines_spread(const char *line0, const char *line1, const char *line2);
void europi_board_oled_draw_centered(const char *line0, const char *line1, const char *line2, const char *line3);
bool europi_board_oled_ready(void);

#endif
