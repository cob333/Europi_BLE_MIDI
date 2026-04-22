#include "input/control_scan.h"

#include <string.h>

#include "board/europi_board.h"

#define KNOB_FILTER_SHIFT 5u
#define KNOB_STABLE_TICKS 3u
#define BOTH_HOLD_CALIBRATE_MS 3000u
#define UI_INPUT_RING_MASK (UI_INPUT_RING_CAPACITY - 1u)

static void control_scan_push_event(control_scan_t *scan, ui_input_event_type_t type, int8_t delta) {
    ui_input_ring_t *ring = &scan->events;

    if (ring->count >= UI_INPUT_RING_CAPACITY) {
        return;
    }
    ring->items[ring->write_idx].type = type;
    ring->items[ring->write_idx].delta = delta;
    ring->write_idx = (uint8_t) ((ring->write_idx + 1u) & UI_INPUT_RING_MASK);
    ring->count++;
}

static int16_t quantize_knob(uint16_t raw) {
    return (int16_t) (raw / 32u);
}

static int16_t quantize_k1_mode(uint16_t raw) {
    uint32_t scaled = (uint32_t) raw * CV_OUT_COUNT;
    int16_t mode = (int16_t) (scaled / 4096u);

    if (mode >= (int16_t) CV_OUT_COUNT) {
        mode = (int16_t) CV_OUT_COUNT - 1;
    }
    return mode;
}

static uint16_t filter_knob_raw(uint16_t previous, uint16_t current) {
    uint32_t weighted = ((uint32_t) previous * ((1u << KNOB_FILTER_SHIFT) - 1u)) + current;
    return (uint16_t) ((weighted + (1u << (KNOB_FILTER_SHIFT - 1u))) >> KNOB_FILTER_SHIFT);
}

void control_scan_init(control_scan_t *scan) {
    memset(scan, 0, sizeof(*scan));
}

void control_scan_service(control_scan_t *scan, bool scan_knobs) {
    uint8_t button_index;
    uint8_t knob_index;
    uint32_t now_ms = 0u;

    for (button_index = 0u; button_index < 2u; ++button_index) {
        button_scan_state_t *state = &scan->buttons[button_index];
        bool raw = europi_board_read_button(button_index);

        if (raw != state->raw_pressed) {
            state->raw_pressed = raw;
            state->debounce_ticks = 0u;
        } else if (state->debounce_ticks < 3u) {
            state->debounce_ticks++;
        }

        if (state->debounce_ticks >= 3u && state->stable_pressed != raw) {
            state->stable_pressed = raw;
            if (raw) {
                state->gesture_used = false;
            } else if (!state->gesture_used) {
                control_scan_push_event(scan, button_index == 0u ? UI_EVT_B1_TAP : UI_EVT_B2_TAP, 0);
            }
        }
    }

    if (scan->buttons[0].stable_pressed && scan->buttons[1].stable_pressed) {
        if (!scan->both_pressed_latched) {
            now_ms = europi_board_millis();
            scan->both_pressed_latched = true;
            scan->both_hold_reported = false;
            scan->both_pressed_since_ms = now_ms;
            scan->buttons[0].gesture_used = true;
            scan->buttons[1].gesture_used = true;
            control_scan_push_event(scan, UI_EVT_BOTH_HOLD_SAVE, 0);
        } else if (!scan->both_hold_reported &&
                   (uint32_t) (europi_board_millis() - scan->both_pressed_since_ms) >= BOTH_HOLD_CALIBRATE_MS) {
            scan->both_hold_reported = true;
            control_scan_push_event(scan, UI_EVT_BOTH_HOLD_CALIBRATE, 0);
        }
    } else {
        scan->both_pressed_latched = false;
        scan->both_hold_reported = false;
    }

    if (!scan_knobs) {
        return;
    }

    for (knob_index = 0u; knob_index < 2u; ++knob_index) {
        knob_scan_state_t *state = &scan->knobs[knob_index];
        uint16_t raw = europi_board_read_knob_raw(knob_index);
        int16_t step;

        if (!state->initialized) {
            state->initialized = true;
            state->filtered_raw = raw;
            if (knob_index == 0u) {
                state->stable_step = quantize_k1_mode(raw);
            } else {
                state->stable_step = quantize_knob(raw);
            }
            state->pending_step = state->stable_step;
            continue;
        }

        state->filtered_raw = filter_knob_raw(state->filtered_raw, raw);
        if (knob_index == 0u) {
            step = quantize_k1_mode(state->filtered_raw);
        } else {
            step = quantize_knob(state->filtered_raw);
        }

        if (step == state->stable_step) {
            state->pending_step = step;
            state->pending_ticks = 0u;
            continue;
        }
        if (step != state->pending_step) {
            state->pending_step = step;
            state->pending_ticks = 1u;
            continue;
        }
        if (state->pending_ticks < KNOB_STABLE_TICKS) {
            state->pending_ticks++;
            continue;
        }

        {
            int16_t delta = (int16_t) (step - state->stable_step);
            state->stable_step = step;
            state->pending_ticks = 0u;

            if (knob_index == 0u) {
                control_scan_push_event(scan, UI_EVT_K1_SET, (int8_t) step);
            } else if (scan->buttons[1].stable_pressed) {
                scan->buttons[1].gesture_used = true;
                control_scan_push_event(scan, UI_EVT_K2_WITH_B2_SET, (int8_t) step);
            } else if (scan->buttons[0].stable_pressed) {
                scan->buttons[0].gesture_used = true;
                control_scan_push_event(scan, UI_EVT_K2_WITH_B1_STEP, (int8_t) delta);
            } else {
                control_scan_push_event(scan, UI_EVT_K2_SET, (int8_t) step);
            }
        }
    }
}

bool control_scan_pop_event(control_scan_t *scan, ui_input_event_t *event) {
    ui_input_ring_t *ring = &scan->events;

    if (ring->count == 0u) {
        return false;
    }

    *event = ring->items[ring->read_idx];
    ring->read_idx = (uint8_t) ((ring->read_idx + 1u) & UI_INPUT_RING_MASK);
    ring->count--;
    return true;
}
