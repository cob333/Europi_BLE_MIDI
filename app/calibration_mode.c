#include "app/calibration_mode.h"

#include <stdio.h>
#include <string.h>

#include "board/europi_board.h"
#include "pico/stdlib.h"

#define CAL_SAMPLE_COUNT 32u
#define CAL_SAMPLE_DELAY_US 500u
#define CAL_DEBOUNCE_MS 20u

typedef enum {
    CAL_MODE_LOW_10 = 0,
    CAL_MODE_LOW_5,
    CAL_MODE_HIGH,
    CAL_MODE_COUNT
} calibration_mode_t;

static const char *const CAL_MODE_LABELS[CAL_MODE_COUNT] = {
    "Low (10V in)",
    "Low (5V in)",
    "High (0-10V)"
};

static void cal_wait_buttons_released(void) {
    while (europi_board_read_button(0u) || europi_board_read_button(1u)) {
        sleep_ms(10);
    }
}

static void cal_wait_button_press(uint8_t button_index) {
    while (!europi_board_read_button(button_index)) {
        sleep_ms(5);
    }
    sleep_ms(CAL_DEBOUNCE_MS);
    while (europi_board_read_button(button_index)) {
        sleep_ms(5);
    }
    sleep_ms(CAL_DEBOUNCE_MS);
}

static uint16_t cal_read_sample(void) {
    uint16_t samples[CAL_SAMPLE_COUNT];
    uint32_t total = 0u;
    uint8_t i;
    uint8_t j;

    for (i = 0u; i < CAL_SAMPLE_COUNT; ++i) {
        samples[i] = europi_board_read_ain_raw();
        sleep_us(CAL_SAMPLE_DELAY_US);
    }

    for (i = 1u; i < CAL_SAMPLE_COUNT; ++i) {
        uint16_t key = samples[i];
        j = i;
        while (j > 0u && samples[j - 1u] > key) {
            samples[j] = samples[j - 1u];
            --j;
        }
        samples[j] = key;
    }

    for (i = CAL_SAMPLE_COUNT / 4u; i < (CAL_SAMPLE_COUNT * 3u) / 4u; ++i) {
        total += samples[i];
    }

    return (uint16_t) (total / (CAL_SAMPLE_COUNT / 2u));
}

static void cal_wait_for_b1_prompt(const char *line0, const char *line1, const char *line2) {
    europi_board_oled_draw_centered(line0, line1, line2, "Done: Button 1");
    cal_wait_button_press(0u);
}

static uint16_t cal_wait_for_voltage(uint8_t voltage) {
    char line1[17];

    if (voltage == 0u) {
        cal_wait_for_b1_prompt("Unplug all", "", "");
    } else {
        snprintf(line1, sizeof(line1), "Plug in %u.0V", (unsigned) voltage);
        cal_wait_for_b1_prompt(line1, "", "");
    }

    snprintf(line1, sizeof(line1), "AIN @ %u.0V", (unsigned) voltage);
    europi_board_oled_draw_centered("Calibrating...", line1, "", "");
    sleep_ms(300);
    return cal_read_sample();
}

static uint16_t cal_coarse_output(
    uint8_t cv_index,
    uint16_t goal_sample,
    uint16_t start_duty,
    uint16_t step_size
) {
    uint16_t read_sample = cal_read_sample();
    uint32_t duty = start_duty;

    while ((read_sample + step_size) < goal_sample && duty <= (65535u - step_size)) {
        duty += step_size;
        europi_board_write_cv_duty_u16(cv_index, (uint16_t) duty);
        read_sample = cal_read_sample();
    }

    return (uint16_t) duty;
}

static uint16_t cal_fine_output(
    uint8_t cv_index,
    uint16_t goal_sample,
    uint16_t start_duty,
    uint16_t step_size,
    uint16_t prev_step_size
) {
    uint16_t max_count = (uint16_t) (prev_step_size * 2u);
    uint16_t count = 0u;
    uint16_t read_sample = cal_read_sample();
    uint32_t duty = start_duty;

    while (count < max_count) {
        uint16_t delta = read_sample > goal_sample ? (uint16_t) (read_sample - goal_sample)
                                                   : (uint16_t) (goal_sample - read_sample);

        if (delta < (uint16_t) (step_size * 2u)) {
            break;
        }

        ++count;
        if (read_sample < goal_sample && duty <= (65535u - step_size)) {
            duty += step_size;
        } else if (read_sample > goal_sample && duty >= step_size) {
            duty -= step_size;
        } else {
            break;
        }

        europi_board_write_cv_duty_u16(cv_index, (uint16_t) duty);
        sleep_ms(50);
        read_sample = cal_read_sample();
    }

    return (uint16_t) duty;
}

static void cal_calibrate_output(
    uint8_t cv_index,
    const uint16_t *input_readings,
    uint16_t *output_calibration
) {
    uint16_t duty = 0u;
    uint8_t volts;
    char line1[17];
    char line2[17];

    snprintf(line1, sizeof(line1), "Plug CV%u into", (unsigned) (cv_index + 1u));
    cal_wait_for_b1_prompt(line1, "analogue in", "");

    output_calibration[0] = 0u;
    europi_board_write_cv_duty_u16(cv_index, duty);

    for (volts = 1u; volts <= 10u; ++volts) {
        snprintf(line1, sizeof(line1), "CV%u @ %uV", (unsigned) (cv_index + 1u), (unsigned) volts);
        europi_board_oled_draw_centered("Calibrating...", line1, "1/3", "");
        sleep_ms(200);
        duty = cal_coarse_output(cv_index, input_readings[volts], duty, 50u);

        europi_board_oled_draw_centered("Calibrating...", line1, "2/3", "");
        duty = cal_fine_output(cv_index, input_readings[volts], duty, 5u, 50u);

        europi_board_oled_draw_centered("Calibrating...", line1, "3/3", "");
        duty = cal_fine_output(cv_index, input_readings[volts], duty, 1u, 5u);

        output_calibration[volts] = duty;
        snprintf(line2, sizeof(line2), "%u/%u", (unsigned) volts, 10u);
        europi_board_oled_draw_centered("Calibrating...", line1, "Done", line2);
        sleep_ms(80);
    }

    europi_board_write_cv_duty_u16(cv_index, 0u);
}

static calibration_mode_t cal_choose_mode(void) {
    calibration_mode_t last_mode = CAL_MODE_COUNT;

    while (true) {
        calibration_mode_t mode = (calibration_mode_t) (((uint32_t) europi_board_read_knob_raw(1u) * CAL_MODE_COUNT) / 4096u);

        if (mode >= CAL_MODE_COUNT) {
            mode = (calibration_mode_t) (CAL_MODE_COUNT - 1u);
        }
        if (mode != last_mode) {
            europi_board_oled_draw_centered("Choose mode", CAL_MODE_LABELS[mode], "", "Done: Button 2");
            last_mode = mode;
        }
        if (europi_board_read_button(1u)) {
            cal_wait_button_press(1u);
            return mode;
        }
        sleep_ms(20);
    }
}

static void cal_build_input_readings(calibration_mode_t mode, uint16_t *input_readings) {
    uint8_t volts;

    switch (mode) {
        case CAL_MODE_LOW_10:
            input_readings[0] = cal_wait_for_voltage(0u);
            input_readings[10] = cal_wait_for_voltage(10u);
            for (volts = 1u; volts < 10u; ++volts) {
                uint32_t delta = input_readings[10] - input_readings[0];
                input_readings[volts] = (uint16_t) (input_readings[0] + ((delta * volts) / 10u));
            }
            break;

        case CAL_MODE_LOW_5: {
            uint16_t zero = cal_wait_for_voltage(0u);
            uint16_t five = cal_wait_for_voltage(5u);
            uint32_t step = (uint32_t) (five - zero) / 5u;

            input_readings[0] = zero;
            for (volts = 1u; volts <= 10u; ++volts) {
                input_readings[volts] = (uint16_t) (zero + (step * volts));
            }
            break;
        }

        case CAL_MODE_HIGH:
        default:
            for (volts = 0u; volts <= 10u; ++volts) {
                input_readings[volts] = cal_wait_for_voltage(volts);
            }
            break;
    }
}

bool ble_midi_calibration_run(ble_midi_storage_t *storage, const ble_midi_config_t *config) {
    calibration_mode_t mode;
    uint16_t input_readings[BLE_MIDI_CALIBRATION_POINTS];
    uint16_t output_calibration[BLE_MIDI_CV_COUNT][BLE_MIDI_CALIBRATION_POINTS];
    uint8_t cv_index;

    cal_wait_buttons_released();
    europi_board_oled_draw_centered("Calibration", "Mode", "", "");
    sleep_ms(600);
    cal_wait_for_b1_prompt("Make sure rack", "power is on", "");

    mode = cal_choose_mode();
    cal_build_input_readings(mode, input_readings);

    for (cv_index = 0u; cv_index < BLE_MIDI_CV_COUNT; ++cv_index) {
        cal_calibrate_output(cv_index, input_readings, output_calibration[cv_index]);
    }

    europi_board_oled_draw_centered("Saving", "calibration...", "", "");
    ble_midi_storage_set_output_calibration(storage, output_calibration);
    europi_board_set_output_calibration_all(output_calibration);
    if (!ble_midi_storage_save(storage, config)) {
        europi_board_oled_draw_centered("Calibration", "save failed", "", "Done: Button 1");
        cal_wait_button_press(0u);
        return false;
    }

    europi_board_oled_draw_centered("Calibration", "complete", "Applied live", "Done: Button 1");
    cal_wait_button_press(0u);
    return true;
}
