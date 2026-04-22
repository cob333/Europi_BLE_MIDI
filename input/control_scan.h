#ifndef BLE_MIDI_CONTROL_SCAN_H
#define BLE_MIDI_CONTROL_SCAN_H

#include <stdbool.h>
#include <stdint.h>

#include "app/ble_midi_app.h"
#include "ble_midi_types.h"

#define UI_INPUT_RING_CAPACITY 16u

typedef struct {
    bool stable_pressed;
    bool raw_pressed;
    uint8_t debounce_ticks;
    bool gesture_used;
} button_scan_state_t;

typedef struct {
    bool initialized;
    uint16_t filtered_raw;
    int16_t stable_step;
    int16_t pending_step;
    uint8_t pending_ticks;
} knob_scan_state_t;

typedef struct {
    bool picked_up;
    uint16_t binding_id;
    int16_t target_step;
    uint8_t pickup_window;
} knob_binding_state_t;

typedef struct {
    uint8_t read_idx;
    uint8_t write_idx;
    uint8_t count;
    ui_input_event_t items[UI_INPUT_RING_CAPACITY];
} ui_input_ring_t;

typedef struct {
    button_scan_state_t buttons[2];
    knob_scan_state_t knobs[2];
    knob_binding_state_t k1_binding;
    knob_binding_state_t k2_param_binding;
    knob_binding_state_t k2_b2_binding;
    ui_input_ring_t events;
    bool both_pressed_latched;
    bool both_hold_reported;
    uint32_t both_pressed_since_ms;
    uint16_t active_binding_id[2];
} control_scan_t;

void control_scan_init(control_scan_t *scan);
void control_scan_sync_from_app(control_scan_t *scan, const ble_midi_app_t *app);
void control_scan_service(control_scan_t *scan, bool scan_knobs);
bool control_scan_pop_event(control_scan_t *scan, ui_input_event_t *event);

#endif
