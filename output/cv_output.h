#ifndef BLE_MIDI_CV_OUTPUT_H
#define BLE_MIDI_CV_OUTPUT_H

#include <stdbool.h>
#include <stdint.h>

#include "ble_midi_types.h"
#include "output/pulse_scheduler.h"

typedef struct {
    uint16_t voltage_mv[BLE_MIDI_CV_COUNT];
    bool gate_high[BLE_MIDI_CV_COUNT];
    uint32_t last_gate_fall_us[BLE_MIDI_CV_COUNT];
    pulse_scheduler_t pulses;
    pulse_scheduler_t gate_rises;
    int8_t pulse_alarm_num;
    bool pulse_alarm_armed;
    uint32_t pulse_alarm_deadline_us;
    volatile uint8_t timed_activity_mask;
} cv_output_t;

void cv_output_init(cv_output_t *output, uint32_t pulse_width_us);
void cv_output_set_pulse_width_us(cv_output_t *output, uint32_t pulse_width_us);
void cv_output_set_voltage_mv(cv_output_t *output, uint8_t cv_index, uint16_t millivolts);
void cv_output_set_gate(cv_output_t *output, uint8_t cv_index, bool high);
void cv_output_retrigger_gate(cv_output_t *output, uint8_t cv_index, uint32_t now_us, uint32_t low_us);
void cv_output_trigger_pulse(cv_output_t *output, uint8_t cv_index, uint32_t now_us, uint32_t width_us_override);
void cv_output_all_off(cv_output_t *output);
bool cv_output_gate_is_high(const cv_output_t *output, uint8_t cv_index);
bool cv_output_has_active_pulses(const cv_output_t *output);
bool cv_output_is_pulse_active(const cv_output_t *output, uint8_t cv_index);

#endif
