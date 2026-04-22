#include "output/pulse_scheduler.h"

#include <string.h>

#include "pico.h"

static inline uint8_t pop_lowest_set_bit_index_u8(uint8_t *mask) {
    uint8_t index = (uint8_t) __builtin_ctz((unsigned) *mask);
    *mask = (uint8_t) (*mask & (uint8_t) (*mask - 1u));
    return index;
}

uint8_t __time_critical_func(pulse_scheduler_collect_expired)(pulse_scheduler_t *scheduler, uint32_t now_us);

static void __time_critical_func(pulse_scheduler_recompute_deadline)(pulse_scheduler_t *scheduler) {
    uint8_t mask = scheduler->active_mask;
    uint32_t earliest = 0u;
    bool have_deadline = false;

    while (mask != 0u) {
        uint8_t index = pop_lowest_set_bit_index_u8(&mask);
        uint32_t deadline;
        deadline = scheduler->slots[index].deadline_us;
        if (!have_deadline || (int32_t) (deadline - earliest) < 0) {
            earliest = deadline;
            have_deadline = true;
        }
    }

    scheduler->next_deadline_us = have_deadline ? earliest : 0u;
}

void pulse_scheduler_init(pulse_scheduler_t *scheduler, uint32_t pulse_width_us) {
    memset(scheduler, 0, sizeof(*scheduler));
    scheduler->pulse_width_us = pulse_width_us;
}

void pulse_scheduler_set_width_us(pulse_scheduler_t *scheduler, uint32_t pulse_width_us) {
    scheduler->pulse_width_us = pulse_width_us;
}

void __time_critical_func(pulse_scheduler_trigger)(
    pulse_scheduler_t *scheduler,
    uint8_t cv_index,
    uint32_t now_us,
    uint32_t width_us_override
) {
    uint32_t width_us = width_us_override != 0u ? width_us_override : scheduler->pulse_width_us;
    bool was_active;
    uint32_t previous_deadline;
    uint32_t new_deadline;

    if (cv_index >= BLE_MIDI_CV_COUNT) {
        return;
    }

    was_active = scheduler->slots[cv_index].active;
    previous_deadline = scheduler->slots[cv_index].deadline_us;
    new_deadline = now_us + width_us;

    scheduler->slots[cv_index].active = true;
    scheduler->slots[cv_index].deadline_us = new_deadline;
    scheduler->active_mask |= (uint8_t) (1u << cv_index);

    if (!was_active) {
        if (scheduler->next_deadline_us == 0u ||
            (int32_t) (new_deadline - scheduler->next_deadline_us) < 0) {
            scheduler->next_deadline_us = new_deadline;
        }
        return;
    }

    if (scheduler->next_deadline_us == previous_deadline) {
        pulse_scheduler_recompute_deadline(scheduler);
        return;
    }

    if ((int32_t) (new_deadline - scheduler->next_deadline_us) < 0) {
        scheduler->next_deadline_us = new_deadline;
    }
}

bool __time_critical_func(pulse_scheduler_is_active)(const pulse_scheduler_t *scheduler, uint8_t cv_index) {
    if (cv_index >= BLE_MIDI_CV_COUNT) {
        return false;
    }
    return scheduler->slots[cv_index].active;
}

bool __time_critical_func(pulse_scheduler_has_active)(const pulse_scheduler_t *scheduler) {
    return scheduler->active_mask != 0u;
}

void __time_critical_func(pulse_scheduler_cancel)(pulse_scheduler_t *scheduler, uint8_t cv_index) {
    if (cv_index >= BLE_MIDI_CV_COUNT || !scheduler->slots[cv_index].active) {
        return;
    }

    scheduler->slots[cv_index].active = false;
    scheduler->active_mask &= (uint8_t) ~(1u << cv_index);
    if (scheduler->active_mask == 0u) {
        scheduler->next_deadline_us = 0u;
    } else if (scheduler->next_deadline_us == scheduler->slots[cv_index].deadline_us) {
        pulse_scheduler_recompute_deadline(scheduler);
    }
}

void __time_critical_func(pulse_scheduler_service)(
    pulse_scheduler_t *scheduler,
    uint32_t now_us,
    pulse_scheduler_expire_cb_t expire_cb,
    void *user
) {
    uint8_t expired_mask = pulse_scheduler_collect_expired(scheduler, now_us);

    while (expired_mask != 0u) {
        uint8_t index = pop_lowest_set_bit_index_u8(&expired_mask);
        if (expire_cb != NULL) {
            expire_cb(user, index);
        }
    }
}

uint8_t __time_critical_func(pulse_scheduler_collect_expired)(pulse_scheduler_t *scheduler, uint32_t now_us) {
    uint8_t mask;
    uint8_t expired_mask = 0u;

    if (scheduler->active_mask == 0u) {
        return 0u;
    }
    if ((int32_t) (now_us - scheduler->next_deadline_us) < 0) {
        return 0u;
    }

    mask = scheduler->active_mask;
    while (mask != 0u) {
        uint8_t index = pop_lowest_set_bit_index_u8(&mask);
        pulse_slot_t *slot = &scheduler->slots[index];

        if ((int32_t) (now_us - slot->deadline_us) < 0) {
            continue;
        }

        slot->active = false;
        scheduler->active_mask &= (uint8_t) ~(1u << index);
        expired_mask |= (uint8_t) (1u << index);
    }

    pulse_scheduler_recompute_deadline(scheduler);

    return expired_mask;
}
