#include "output/cv_output.h"

#include <string.h>

#include "board/europi_board.h"
#include "hardware/irq.h"
#include "hardware/sync.h"
#include "hardware/timer.h"

static cv_output_t *g_cv_output_alarm_owner = NULL;

static inline uint8_t pop_lowest_set_bit_index_u8(uint8_t *mask) {
    uint8_t index = (uint8_t) __builtin_ctz((unsigned) *mask);
    *mask = (uint8_t) (*mask & (uint8_t) (*mask - 1u));
    return index;
}

static void __time_critical_func(cv_output_arm_alarm_locked)(cv_output_t *output, uint32_t now_us);
static void __time_critical_func(cv_output_hardware_alarm_callback)(uint alarm_num);

static inline void __time_critical_func(cv_output_apply_gate_state)(
    cv_output_t *output,
    uint8_t cv_index,
    bool high
) {
    uint32_t now_us;

    if (cv_index >= BLE_MIDI_CV_COUNT) {
        return;
    }
    if (output->gate_high[cv_index] == high) {
        return;
    }

    now_us = time_us_32();
    output->gate_high[cv_index] = high;
    if (!high) {
        output->last_gate_fall_us[cv_index] = now_us;
    }
    europi_board_write_gate(cv_index, high);
}

static inline void cv_output_update_activity_mask_locked(cv_output_t *output) {
    output->timed_activity_mask = (uint8_t) (output->pulses.active_mask | output->gate_rises.active_mask);
}

static inline uint32_t cv_output_next_alarm_deadline_locked(const cv_output_t *output) {
    bool have_pulse = pulse_scheduler_has_active(&output->pulses);
    bool have_rise = pulse_scheduler_has_active(&output->gate_rises);

    if (have_pulse && have_rise) {
        return (int32_t) (output->pulses.next_deadline_us - output->gate_rises.next_deadline_us) <= 0 ?
               output->pulses.next_deadline_us : output->gate_rises.next_deadline_us;
    }
    if (have_pulse) {
        return output->pulses.next_deadline_us;
    }
    if (have_rise) {
        return output->gate_rises.next_deadline_us;
    }
    return 0u;
}

static void __time_critical_func(cv_output_hardware_alarm_callback)(uint alarm_num) {
    cv_output_t *output = g_cv_output_alarm_owner;
    uint32_t now_us = time_us_32();
    uint8_t expired_rise_mask = 0u;
    uint8_t expired_pulse_mask = 0u;
    uint32_t irq_state = save_and_disable_interrupts();

    if (output == NULL || output->pulse_alarm_num != (int8_t) alarm_num) {
        restore_interrupts(irq_state);
        return;
    }

    output->pulse_alarm_armed = false;
    output->pulse_alarm_deadline_us = 0u;
    expired_rise_mask = pulse_scheduler_collect_expired(&output->gate_rises, now_us);
    expired_pulse_mask = pulse_scheduler_collect_expired(&output->pulses, now_us);
    cv_output_update_activity_mask_locked(output);
    cv_output_arm_alarm_locked(output, now_us);
    restore_interrupts(irq_state);

    while (expired_rise_mask != 0u) {
        uint8_t cv_index = pop_lowest_set_bit_index_u8(&expired_rise_mask);
        cv_output_apply_gate_state(output, cv_index, true);
    }
    while (expired_pulse_mask != 0u) {
        uint8_t cv_index = pop_lowest_set_bit_index_u8(&expired_pulse_mask);
        cv_output_apply_gate_state(output, cv_index, false);
    }
}

static void __time_critical_func(cv_output_arm_alarm_locked)(cv_output_t *output, uint32_t now_us) {
    int32_t delay_us;
    uint32_t deadline_us;
    absolute_time_t target_time;

    deadline_us = cv_output_next_alarm_deadline_locked(output);
    if (deadline_us == 0u) {
        if (output->pulse_alarm_armed) {
            hardware_alarm_cancel((uint) output->pulse_alarm_num);
            output->pulse_alarm_armed = false;
            output->pulse_alarm_deadline_us = 0u;
        }
        return;
    }

    if (output->pulse_alarm_armed &&
        (int32_t) (deadline_us - output->pulse_alarm_deadline_us) >= 0) {
        return;
    }

    if (output->pulse_alarm_armed) {
        hardware_alarm_cancel((uint) output->pulse_alarm_num);
        output->pulse_alarm_armed = false;
    }

    delay_us = (int32_t) (deadline_us - now_us);
    if (delay_us < 0) {
        delay_us = 0;
    }

    update_us_since_boot(&target_time, deadline_us);
    output->pulse_alarm_armed = true;
    output->pulse_alarm_deadline_us = deadline_us;
    if (hardware_alarm_set_target((uint) output->pulse_alarm_num, target_time)) {
        hardware_alarm_force_irq((uint) output->pulse_alarm_num);
    }
}

void cv_output_init(cv_output_t *output, uint32_t pulse_width_us) {
    int alarm_num;

    memset(output, 0, sizeof(*output));
    pulse_scheduler_init(&output->pulses, pulse_width_us);
    pulse_scheduler_init(&output->gate_rises, 0u);
    alarm_num = hardware_alarm_claim_unused(false);
    if (alarm_num < 0) {
        panic("No hardware alarm available for BLE_MIDI pulse output");
    }
    output->pulse_alarm_num = (int8_t) alarm_num;
    output->pulse_alarm_armed = false;
    output->pulse_alarm_deadline_us = 0u;
    output->timed_activity_mask = 0u;
    g_cv_output_alarm_owner = output;
    hardware_alarm_set_callback((uint) output->pulse_alarm_num, cv_output_hardware_alarm_callback);
    irq_set_priority(
        hardware_alarm_get_irq_num((uint) output->pulse_alarm_num),
        (uint8_t) (PICO_DEFAULT_IRQ_PRIORITY - 0x20u)
    );
}

void cv_output_set_pulse_width_us(cv_output_t *output, uint32_t pulse_width_us) {
    pulse_scheduler_set_width_us(&output->pulses, pulse_width_us);
}

void __time_critical_func(cv_output_set_voltage_mv)(cv_output_t *output, uint8_t cv_index, uint16_t millivolts) {
    if (cv_index >= BLE_MIDI_CV_COUNT) {
        return;
    }
    if (millivolts > BLE_MIDI_MAX_CV_MV) {
        millivolts = BLE_MIDI_MAX_CV_MV;
    }
    if (output->voltage_mv[cv_index] == millivolts) {
        return;
    }
    output->voltage_mv[cv_index] = millivolts;
    europi_board_write_cv_mv(cv_index, millivolts);
}

void __time_critical_func(cv_output_set_gate)(cv_output_t *output, uint8_t cv_index, bool high) {
    if (cv_index >= BLE_MIDI_CV_COUNT) {
        return;
    }
    if (!high) {
        pulse_scheduler_cancel(&output->gate_rises, cv_index);
        cv_output_update_activity_mask_locked(output);
    }
    if (output->gate_high[cv_index] == high) {
        return;
    }
    output->gate_high[cv_index] = high;
    if (!high) {
        output->last_gate_fall_us[cv_index] = time_us_32();
    }
    europi_board_write_gate(cv_index, high);
}

void __time_critical_func(cv_output_retrigger_gate)(
    cv_output_t *output,
    uint8_t cv_index,
    uint32_t now_us,
    uint32_t low_us
) {
    uint32_t low_time_us = low_us != 0u ? low_us : 1000u;
    uint32_t irq_state = save_and_disable_interrupts();

    if (cv_index >= BLE_MIDI_CV_COUNT) {
        restore_interrupts(irq_state);
        return;
    }
    if (!output->gate_high[cv_index]) {
        uint32_t elapsed_low_us = now_us - output->last_gate_fall_us[cv_index];

        if (elapsed_low_us >= low_time_us) {
            pulse_scheduler_cancel(&output->gate_rises, cv_index);
            cv_output_update_activity_mask_locked(output);
            cv_output_set_gate(output, cv_index, true);
        } else {
            pulse_scheduler_trigger(&output->gate_rises, cv_index, now_us, low_time_us - elapsed_low_us);
            cv_output_update_activity_mask_locked(output);
            cv_output_arm_alarm_locked(output, now_us);
        }
        restore_interrupts(irq_state);
        return;
    }

    cv_output_set_gate(output, cv_index, false);
    pulse_scheduler_trigger(&output->gate_rises, cv_index, now_us, low_time_us);
    cv_output_update_activity_mask_locked(output);
    cv_output_arm_alarm_locked(output, now_us);
    restore_interrupts(irq_state);
}

void __time_critical_func(cv_output_trigger_pulse)(
    cv_output_t *output,
    uint8_t cv_index,
    uint32_t now_us,
    uint32_t width_us_override
) {
    uint32_t irq_state = save_and_disable_interrupts();

    cv_output_set_gate(output, cv_index, true);
    pulse_scheduler_trigger(&output->pulses, cv_index, now_us, width_us_override);
    cv_output_update_activity_mask_locked(output);
    cv_output_arm_alarm_locked(output, now_us);
    restore_interrupts(irq_state);
}

void cv_output_all_off(cv_output_t *output) {
    uint8_t cv_index;
    uint32_t irq_state = save_and_disable_interrupts();

    pulse_scheduler_init(&output->pulses, output->pulses.pulse_width_us);
    pulse_scheduler_init(&output->gate_rises, 0u);
    output->timed_activity_mask = 0u;
    if (output->pulse_alarm_armed) {
        hardware_alarm_cancel((uint) output->pulse_alarm_num);
        output->pulse_alarm_armed = false;
        output->pulse_alarm_deadline_us = 0u;
    }
    restore_interrupts(irq_state);

    for (cv_index = 0u; cv_index < BLE_MIDI_CV_COUNT; ++cv_index) {
        cv_output_set_gate(output, cv_index, false);
        cv_output_set_voltage_mv(output, cv_index, 0u);
    }
}

bool __time_critical_func(cv_output_has_active_pulses)(const cv_output_t *output) {
    return output->timed_activity_mask != 0u;
}

bool __time_critical_func(cv_output_gate_is_high)(const cv_output_t *output, uint8_t cv_index) {
    bool high;
    uint32_t irq_state = save_and_disable_interrupts();

    if (cv_index >= BLE_MIDI_CV_COUNT) {
        restore_interrupts(irq_state);
        return false;
    }
    high = output->gate_high[cv_index];
    restore_interrupts(irq_state);
    return high;
}

bool __time_critical_func(cv_output_is_pulse_active)(const cv_output_t *output, uint8_t cv_index) {
    uint32_t irq_state = save_and_disable_interrupts();
    bool active = pulse_scheduler_is_active(&output->pulses, cv_index);
    restore_interrupts(irq_state);
    return active;
}
