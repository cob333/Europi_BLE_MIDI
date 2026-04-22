#ifndef BLE_MIDI_PULSE_SCHEDULER_H
#define BLE_MIDI_PULSE_SCHEDULER_H

#include <stdbool.h>
#include <stdint.h>

#include "ble_midi_types.h"

typedef struct {
    bool active;
    uint32_t deadline_us;
} pulse_slot_t;

typedef struct {
    pulse_slot_t slots[BLE_MIDI_CV_COUNT];
    uint32_t pulse_width_us;
    uint8_t active_mask;
    uint32_t next_deadline_us;
} pulse_scheduler_t;

typedef void (*pulse_scheduler_expire_cb_t)(void *user, uint8_t cv_index);

void pulse_scheduler_init(pulse_scheduler_t *scheduler, uint32_t pulse_width_us);
void pulse_scheduler_set_width_us(pulse_scheduler_t *scheduler, uint32_t pulse_width_us);
void pulse_scheduler_trigger(
    pulse_scheduler_t *scheduler,
    uint8_t cv_index,
    uint32_t now_us,
    uint32_t width_us_override
);
bool pulse_scheduler_is_active(const pulse_scheduler_t *scheduler, uint8_t cv_index);
bool pulse_scheduler_has_active(const pulse_scheduler_t *scheduler);
void pulse_scheduler_cancel(pulse_scheduler_t *scheduler, uint8_t cv_index);
void pulse_scheduler_service(
    pulse_scheduler_t *scheduler,
    uint32_t now_us,
    pulse_scheduler_expire_cb_t expire_cb,
    void *user
);
uint8_t pulse_scheduler_collect_expired(pulse_scheduler_t *scheduler, uint32_t now_us);

#endif
