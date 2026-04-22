#include "input/control_scan.h"

#include <stdlib.h>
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

static bool control_scan_in_pickup_window(int16_t step, int16_t target_step, uint8_t pickup_window) {
    return abs((int) step - (int) target_step) <= (int) pickup_window;
}

static uint8_t control_scan_bucket_half_width(uint8_t count) {
    uint16_t bucket_width;

    if (count <= 1u) {
        return 0u;
    }

    bucket_width = (uint16_t) ((128u + count - 1u) / count);
    return (uint8_t) (bucket_width / 2u);
}

static int16_t control_scan_center_step_for_index(uint8_t index, uint8_t count) {
    uint16_t start;
    uint16_t end;

    if (count <= 1u) {
        return 0;
    }

    start = (uint16_t) (((uint32_t) index * 128u) / count);
    end = (uint16_t) ((((uint32_t) (index + 1u) * 128u) / count) - 1u);
    if (end > 127u) {
        end = 127u;
    }
    return (int16_t) ((start + end) / 2u);
}

static void control_scan_sync_binding(
    control_scan_t *scan,
    knob_binding_state_t *binding,
    const knob_scan_state_t *knob,
    uint8_t knob_index,
    uint16_t binding_id,
    int16_t target_step,
    uint8_t pickup_window
) {
    bool binding_changed = binding->binding_id != binding_id;

    binding->binding_id = binding_id;
    binding->target_step = target_step;
    binding->pickup_window = pickup_window;

    if (!knob->initialized) {
        binding->picked_up = false;
        return;
    }

    if (binding_changed && scan->active_binding_id[knob_index] == binding_id) {
        binding->picked_up = control_scan_in_pickup_window(knob->stable_step, target_step, pickup_window);
        return;
    }

    if (!binding->picked_up && control_scan_in_pickup_window(knob->stable_step, target_step, pickup_window)) {
        binding->picked_up = true;
    }
}

static knob_binding_state_t *control_scan_activate_binding(
    control_scan_t *scan,
    uint8_t knob_index,
    knob_binding_state_t *binding,
    const knob_scan_state_t *knob
) {
    if (scan->active_binding_id[knob_index] != binding->binding_id) {
        scan->active_binding_id[knob_index] = binding->binding_id;
        binding->picked_up = knob->initialized &&
                            control_scan_in_pickup_window(
                                knob->stable_step,
                                binding->target_step,
                                binding->pickup_window
                            );
    }
    return binding;
}

static uint16_t filter_knob_raw(uint16_t previous, uint16_t current) {
    uint32_t weighted = ((uint32_t) previous * ((1u << KNOB_FILTER_SHIFT) - 1u)) + current;
    return (uint16_t) ((weighted + (1u << (KNOB_FILTER_SHIFT - 1u))) >> KNOB_FILTER_SHIFT);
}

void control_scan_init(control_scan_t *scan) {
    memset(scan, 0, sizeof(*scan));
}

void control_scan_sync_from_app(control_scan_t *scan, const ble_midi_app_t *app) {
    const cv_route_config_t *route = &app->config.routes[app->config.selected_cv];
    uint16_t selected_cv = app->config.selected_cv;
    int16_t k2_target_step = 0;
    uint8_t k2_pickup_window = 0u;
    int16_t channel_target_step = control_scan_center_step_for_index(
        (uint8_t) (ble_midi_clamp_channel(route->midi_channel) - 1u),
        16u
    );

    switch (route->type) {
        case CV_OUT_NOTE:
            k2_target_step = control_scan_center_step_for_index(
                (uint8_t) (ble_midi_clamp_octave_shift(route->param.note.octave_shift) + 8),
                17u
            );
            k2_pickup_window = control_scan_bucket_half_width(17u);
            break;
        case CV_OUT_CC:
            k2_target_step = route->param.cc.cc_number;
            k2_pickup_window = 1u;
            break;
        case CV_OUT_TRANSPORT:
            k2_target_step = control_scan_center_step_for_index(
                (uint8_t) route->param.transport.mode,
                TRANSPORT_MODE_COUNT
            );
            k2_pickup_window = control_scan_bucket_half_width(TRANSPORT_MODE_COUNT);
            break;
        case CV_OUT_CLOCK:
            k2_target_step = control_scan_center_step_for_index(
                (uint8_t) route->param.clock.ppq,
                CLOCK_PPQ_COUNT
            );
            k2_pickup_window = control_scan_bucket_half_width(CLOCK_PPQ_COUNT);
            break;
        case CV_OUT_GATE:
        default:
            k2_target_step = scan->knobs[1].initialized ? scan->knobs[1].stable_step : 0;
            k2_pickup_window = 0u;
            break;
    }

    control_scan_sync_binding(
        scan,
        &scan->k1_binding,
        &scan->knobs[0],
        0u,
        (uint16_t) (0x100u + selected_cv),
        (int16_t) route->type,
        0u
    );
    control_scan_sync_binding(
        scan,
        &scan->k2_param_binding,
        &scan->knobs[1],
        1u,
        (uint16_t) (0x200u + (selected_cv * 8u) + (uint16_t) route->type),
        k2_target_step,
        k2_pickup_window
    );
    control_scan_sync_binding(
        scan,
        &scan->k2_b2_binding,
        &scan->knobs[1],
        1u,
        (uint16_t) (0x400u + selected_cv),
        channel_target_step,
        control_scan_bucket_half_width(16u)
    );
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
        knob_binding_state_t *binding = NULL;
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
                binding = control_scan_activate_binding(scan, 0u, &scan->k1_binding, state);
                if (!binding->picked_up) {
                    if (control_scan_in_pickup_window(step, binding->target_step, binding->pickup_window)) {
                        binding->picked_up = true;
                    }
                    continue;
                }
                control_scan_push_event(scan, UI_EVT_K1_SET, (int8_t) step);
            } else if (scan->buttons[1].stable_pressed) {
                binding = control_scan_activate_binding(scan, 1u, &scan->k2_b2_binding, state);
                if (!binding->picked_up) {
                    if (control_scan_in_pickup_window(step, binding->target_step, binding->pickup_window)) {
                        binding->picked_up = true;
                    }
                    continue;
                }
                scan->buttons[1].gesture_used = true;
                control_scan_push_event(scan, UI_EVT_K2_WITH_B2_SET, (int8_t) step);
            } else if (scan->buttons[0].stable_pressed) {
                scan->buttons[0].gesture_used = true;
                control_scan_push_event(scan, UI_EVT_K2_WITH_B1_STEP, (int8_t) delta);
            } else {
                binding = control_scan_activate_binding(scan, 1u, &scan->k2_param_binding, state);
                if (!binding->picked_up) {
                    if (control_scan_in_pickup_window(step, binding->target_step, binding->pickup_window)) {
                        binding->picked_up = true;
                    }
                    continue;
                }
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
