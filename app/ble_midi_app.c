#include "app/ble_midi_app.h"

#include <stdio.h>
#include <string.h>

#include "pico.h"

#define BLE_MIDI_GATE_RETRIGGER_LOW_US 1000u

static inline uint8_t pop_lowest_set_bit_index_u8(uint8_t *mask) {
    uint8_t index = (uint8_t) __builtin_ctz((unsigned) *mask);
    *mask = (uint8_t) (*mask & (uint8_t) (*mask - 1u));
    return index;
}

static uint16_t clamp_mv(int value) {
    if (value < 0) {
        return 0u;
    }
    if (value > (int) BLE_MIDI_MAX_CV_MV) {
        return BLE_MIDI_MAX_CV_MV;
    }
    return (uint16_t) value;
}

static uint8_t map_absolute_index(uint8_t position, uint8_t count) {
    uint16_t scaled;
    uint8_t index;

    if (count <= 1u) {
        return 0u;
    }

    scaled = (uint16_t) position * count;
    index = (uint8_t) (scaled / 128u);
    if (index >= count) {
        index = (uint8_t) (count - 1u);
    }
    return index;
}

static void ble_midi_app_rebuild_runtime_maps(ble_midi_app_t *app) {
    uint8_t gate_slots[BLE_MIDI_CHANNEL_COUNT];
    uint8_t note_slots[BLE_MIDI_CHANNEL_COUNT];
    uint8_t cv_index;

    memset(gate_slots, 0, sizeof(gate_slots));
    memset(note_slots, 0, sizeof(note_slots));
    memset(app->route_voice_slot, 0, sizeof(app->route_voice_slot));
    memset(app->gate_route_mask, 0, sizeof(app->gate_route_mask));
    memset(app->note_route_mask, 0, sizeof(app->note_route_mask));
    memset(app->gate_route_slot_mask, 0, sizeof(app->gate_route_slot_mask));
    memset(app->note_route_slot_mask, 0, sizeof(app->note_route_slot_mask));
    memset(app->cc_route_mask, 0, sizeof(app->cc_route_mask));
    app->transport_run_mask = 0u;
    app->transport_start_mask = 0u;
    app->transport_stop_mask = 0u;
    memset(app->clock_route_mask, 0, sizeof(app->clock_route_mask));
    memset(app->clock_tick_mask, 0, sizeof(app->clock_tick_mask));

    for (cv_index = 0u; cv_index < BLE_MIDI_CV_COUNT; ++cv_index) {
        const cv_route_config_t *route = &app->config.routes[cv_index];
        uint8_t channel_index;
        uint8_t bit = (uint8_t) (1u << cv_index);

        if (route->midi_channel < 1u || route->midi_channel > BLE_MIDI_CHANNEL_COUNT) {
            continue;
        }
        channel_index = (uint8_t) (route->midi_channel - 1u);

        switch (route->type) {
            case CV_OUT_GATE:
                app->route_voice_slot[cv_index] = gate_slots[channel_index];
                if (gate_slots[channel_index] < BLE_MIDI_MAX_VOICES) {
                    app->gate_route_slot_mask[channel_index][gate_slots[channel_index]] |= bit;
                    gate_slots[channel_index]++;
                }
                app->gate_route_mask[channel_index] |= bit;
                break;
            case CV_OUT_NOTE:
                app->route_voice_slot[cv_index] = note_slots[channel_index];
                if (note_slots[channel_index] < BLE_MIDI_MAX_VOICES) {
                    app->note_route_slot_mask[channel_index][note_slots[channel_index]] |= bit;
                    note_slots[channel_index]++;
                }
                app->note_route_mask[channel_index] |= bit;
                break;
            case CV_OUT_CC:
                app->cc_route_mask[channel_index][route->param.cc.cc_number] |= bit;
                break;
            case CV_OUT_TRANSPORT:
                if (route->param.transport.mode == TRANSPORT_RUN_GATE) {
                    app->transport_run_mask |= bit;
                } else if (route->param.transport.mode == TRANSPORT_START_TRIGGER) {
                    app->transport_start_mask |= bit;
                } else if (route->param.transport.mode == TRANSPORT_STOP_TRIGGER) {
                    app->transport_stop_mask |= bit;
                }
                break;
            case CV_OUT_CLOCK:
                app->clock_route_mask[route->param.clock.ppq] |= bit;
                break;
            default:
                break;
        }
    }

    {
        uint8_t tick;

        for (tick = 0u; tick < 24u; ++tick) {
            uint8_t mask = 0u;

            if ((tick % 6u) == 0u) {
                mask |= app->clock_route_mask[CLOCK_PPQ_4];
            }
            if ((tick % 12u) == 0u) {
                mask |= app->clock_route_mask[CLOCK_PPQ_2];
            }
            app->clock_tick_mask[tick] = mask;
        }
    }
}

static void ble_midi_app_build_lookup_tables(ble_midi_app_t *app) {
    int note;
    int cc;

    for (note = 0; note < 128; ++note) {
        int semitone_mv = (note * 1000) / 12;
        app->note_to_mv[note] = clamp_mv(semitone_mv);
    }

    for (cc = 0; cc < 128; ++cc) {
        app->cc_to_mv[cc] = (uint16_t) ((cc * (int) BLE_MIDI_MAX_CV_MV) / 127);
    }
}

static void __time_critical_func(ble_midi_app_update_route)(
    const ble_midi_app_t *app,
    cv_output_t *output,
    uint8_t cv_index
) {
    const cv_route_config_t *route = &app->config.routes[cv_index];
    const voice_allocator_t *allocator = NULL;

    switch (route->type) {
        case CV_OUT_GATE: {
            allocator = &app->gate_allocator;
            const active_voice_t *voice = voice_allocator_get_voice(
                allocator,
                route->midi_channel,
                app->route_voice_slot[cv_index]
            );
            cv_output_set_gate(output, cv_index, voice != NULL && voice->active);
            break;
        }

        case CV_OUT_NOTE: {
            allocator = &app->note_allocator;
            const active_voice_t *voice = voice_allocator_get_voice(
                allocator,
                route->midi_channel,
                app->route_voice_slot[cv_index]
            );

            if (voice != NULL && voice->active) {
                int mv = (int) app->note_to_mv[voice->note_number] + (route->param.note.octave_shift * 1000);
                cv_output_set_voltage_mv(output, cv_index, clamp_mv(mv));
            }
            break;
        }

        case CV_OUT_CC: {
            uint8_t value = app->cc_values[route->midi_channel - 1u][route->param.cc.cc_number];
            cv_output_set_voltage_mv(output, cv_index, app->cc_to_mv[value]);
            break;
        }

        case CV_OUT_TRANSPORT:
            if (route->param.transport.mode == TRANSPORT_RUN_GATE) {
                cv_output_set_gate(output, cv_index, app->transport_running);
            } else if (!cv_output_is_pulse_active(output, cv_index)) {
                cv_output_set_gate(output, cv_index, false);
            }
            break;

        case CV_OUT_CLOCK:
            if (!cv_output_is_pulse_active(output, cv_index)) {
                cv_output_set_gate(output, cv_index, false);
            }
            break;

        default:
            break;
    }
}

static void __time_critical_func(ble_midi_app_update_mask)(
    const ble_midi_app_t *app,
    cv_output_t *output,
    uint8_t mask
) {
    while (mask != 0u) {
        uint8_t cv_index = pop_lowest_set_bit_index_u8(&mask);
        ble_midi_app_update_route(app, output, cv_index);
    }
}

void ble_midi_app_make_default_config(ble_midi_config_t *config) {
    uint8_t index;

    memset(config, 0, sizeof(*config));
    config->storage_version = BLE_MIDI_STORAGE_VERSION;
    config->selected_cv = 0u;
    config->trigger_us = BLE_MIDI_DEFAULT_TRIGGER_US;
    config->velocity_gate_default_threshold = 100u;

    for (index = 0u; index < BLE_MIDI_CV_COUNT; ++index) {
        config->routes[index].midi_channel = 1u;
        config->routes[index].param.gate.source = GATE_SRC_NOTE;
        config->routes[index].param.gate.velocity_threshold = config->velocity_gate_default_threshold;
        config->routes[index].param.note.octave_shift = 0;
        config->routes[index].param.cc.cc_number = 1u;
        config->routes[index].param.transport.mode = TRANSPORT_RUN_GATE;
        config->routes[index].param.clock.ppq = CLOCK_PPQ_4;
    }

    config->routes[0].type = CV_OUT_NOTE;
    config->routes[1].type = CV_OUT_GATE;
    config->routes[2].type = CV_OUT_CC;
    config->routes[2].param.cc.cc_number = 1u;
    config->routes[3].type = CV_OUT_TRANSPORT;
    config->routes[3].param.transport.mode = TRANSPORT_START_TRIGGER;
    config->routes[4].type = CV_OUT_TRANSPORT;
    config->routes[4].param.transport.mode = TRANSPORT_STOP_TRIGGER;
    config->routes[5].type = CV_OUT_CLOCK;
    config->routes[5].param.clock.ppq = CLOCK_PPQ_4;
}

static void __time_critical_func(ble_midi_app_retrigger_gate_mask)(
    cv_output_t *output,
    uint8_t mask,
    uint32_t now_us
) {
    while (mask != 0u) {
        uint8_t cv_index = pop_lowest_set_bit_index_u8(&mask);
        cv_output_retrigger_gate(output, cv_index, now_us, BLE_MIDI_GATE_RETRIGGER_LOW_US);
    }
}

static void ble_midi_app_refresh_outputs(ble_midi_app_t *app, cv_output_t *output) {
    uint8_t cv_index;

    cv_output_set_pulse_width_us(output, app->config.trigger_us);

    for (cv_index = 0u; cv_index < BLE_MIDI_CV_COUNT; ++cv_index) {
        ble_midi_app_update_route(app, output, cv_index);
    }
}

void ble_midi_app_init(ble_midi_app_t *app, const ble_midi_config_t *config, cv_output_t *output) {
    memset(app, 0, sizeof(*app));
    app->config = *config;
    ble_midi_app_build_lookup_tables(app);
    ble_midi_app_rebuild_runtime_maps(app);
    voice_allocator_init(&app->gate_allocator);
    voice_allocator_init(&app->note_allocator);
    voice_allocator_rebuild_for_type(&app->gate_allocator, &app->config, CV_OUT_GATE);
    voice_allocator_rebuild_for_type(&app->note_allocator, &app->config, CV_OUT_NOTE);
    clock_engine_init(&app->clock_engine);
    app->ui_dirty = true;
    ble_midi_app_refresh_outputs(app, output);
}

void ble_midi_app_set_ble_connected(ble_midi_app_t *app, bool connected) {
    if (app->ble_connected == connected) {
        return;
    }
    app->ble_connected = connected;
    app->ui_dirty = true;
}

static void __time_critical_func(ble_midi_app_trigger_transport_route)(
    const ble_midi_app_t *app,
    cv_output_t *output,
    transport_mode_t mode,
    uint32_t now_us
) {
    uint8_t mask = 0u;

    if (mode == TRANSPORT_START_TRIGGER) {
        mask = app->transport_start_mask;
    } else if (mode == TRANSPORT_STOP_TRIGGER) {
        mask = app->transport_stop_mask;
    }

    while (mask != 0u) {
        uint8_t cv_index = pop_lowest_set_bit_index_u8(&mask);
        cv_output_trigger_pulse(output, cv_index, now_us, app->config.trigger_us);
    }
}

static void __time_critical_func(ble_midi_app_trigger_clock_routes)(
    const ble_midi_app_t *app,
    cv_output_t *output,
    uint8_t tick_index,
    uint32_t now_us
) {
    uint8_t mask = app->clock_tick_mask[tick_index];

    while (mask != 0u) {
        uint8_t cv_index = pop_lowest_set_bit_index_u8(&mask);
        cv_output_trigger_pulse(output, cv_index, now_us, app->config.trigger_us);
    }
}

void __time_critical_func(ble_midi_app_handle_midi_event)(
    ble_midi_app_t *app,
    const midi_event_t *event,
    cv_output_t *output,
    uint32_t now_us
) {
    switch (event->type) {
        case MIDI_EVT_NOTE_ON: {
            voice_note_on_result_t gate_result = voice_allocator_note_on(
                &app->gate_allocator,
                event->channel,
                event->data1,
                event->data2
            );
            voice_note_on_result_t note_result = voice_allocator_note_on(
                &app->note_allocator,
                event->channel,
                event->data1,
                event->data2
            );
            uint8_t retrigger_mask = 0u;
            uint8_t gate_mask = 0u;
            uint8_t note_mask = 0u;

            if (gate_result.slot >= 0) {
                gate_mask = app->gate_route_slot_mask[event->channel - 1u][gate_result.slot];
                retrigger_mask = gate_mask;
            }
            if (note_result.slot >= 0) {
                note_mask = app->note_route_slot_mask[event->channel - 1u][note_result.slot];
            }
            ble_midi_app_update_mask(app, output, (uint8_t) (gate_mask & (uint8_t) ~retrigger_mask));
            ble_midi_app_update_mask(app, output, note_mask);
            if (retrigger_mask != 0u) {
                ble_midi_app_retrigger_gate_mask(output, retrigger_mask, now_us);
            }
            break;
        }

        case MIDI_EVT_NOTE_OFF: {
            int8_t released_gate_slot = voice_allocator_note_off(&app->gate_allocator, event->channel, event->data1);
            int8_t released_note_slot = voice_allocator_note_off(&app->note_allocator, event->channel, event->data1);
            uint8_t gate_mask = 0u;
            uint8_t note_mask = 0u;

            if (released_gate_slot >= 0) {
                gate_mask = app->gate_route_slot_mask[event->channel - 1u][released_gate_slot];
                ble_midi_app_update_mask(app, output, gate_mask);
            }
            if (released_note_slot >= 0) {
                note_mask = app->note_route_slot_mask[event->channel - 1u][released_note_slot];
                ble_midi_app_update_mask(app, output, note_mask);
            }
            break;
        }

        case MIDI_EVT_CC:
            app->cc_values[event->channel - 1u][event->data1] = event->data2;
            ble_midi_app_update_mask(app, output, app->cc_route_mask[event->channel - 1u][event->data1]);
            break;

        case MIDI_EVT_START:
            app->transport_running = true;
            clock_engine_reset(&app->clock_engine);
            ble_midi_app_trigger_transport_route(app, output, TRANSPORT_START_TRIGGER, now_us);
            ble_midi_app_update_mask(app, output, app->transport_run_mask);
            app->ui_dirty = true;
            break;

        case MIDI_EVT_CONTINUE:
            app->transport_running = true;
            ble_midi_app_update_mask(app, output, app->transport_run_mask);
            app->ui_dirty = true;
            break;

        case MIDI_EVT_STOP:
            app->transport_running = false;
            ble_midi_app_trigger_transport_route(app, output, TRANSPORT_STOP_TRIGGER, now_us);
            ble_midi_app_update_mask(app, output, app->transport_run_mask);
            app->ui_dirty = true;
            break;

        case MIDI_EVT_CLOCK: {
            uint8_t tick = clock_engine_advance(&app->clock_engine);
            ble_midi_app_trigger_clock_routes(app, output, tick, now_us);
            break;
        }

        case MIDI_EVT_NONE:
        default:
            break;
    }
}

static void ble_midi_app_mark_config_changed(ble_midi_app_t *app, cv_output_t *output) {
    ble_midi_app_rebuild_runtime_maps(app);
    voice_allocator_rebuild_for_type(&app->gate_allocator, &app->config, CV_OUT_GATE);
    voice_allocator_rebuild_for_type(&app->note_allocator, &app->config, CV_OUT_NOTE);
    ble_midi_app_refresh_outputs(app, output);
    app->config_dirty = true;
    app->ui_dirty = true;
}

void ble_midi_app_handle_ui_event(ble_midi_app_t *app, const ui_input_event_t *event, cv_output_t *output) {
    cv_route_config_t *route = &app->config.routes[app->config.selected_cv];

    switch (event->type) {
        case UI_EVT_B1_TAP:
            app->config.selected_cv = ble_midi_wrap_index((int) app->config.selected_cv - 1, BLE_MIDI_CV_COUNT);
            app->ui_dirty = true;
            return;

        case UI_EVT_B2_TAP:
            app->config.selected_cv = ble_midi_wrap_index((int) app->config.selected_cv + 1, BLE_MIDI_CV_COUNT);
            app->ui_dirty = true;
            return;

        case UI_EVT_K1_SET:
            if ((unsigned) event->delta < CV_OUT_COUNT && route->type != (cv_output_type_t) event->delta) {
                route->type = (cv_output_type_t) event->delta;
                ble_midi_app_mark_config_changed(app, output);
            }
            return;

        case UI_EVT_K2_WITH_B2_SET: {
            uint8_t channel = (uint8_t) (map_absolute_index((uint8_t) event->delta, 16u) + 1u);
            if (route->midi_channel != channel) {
                route->midi_channel = channel;
                ble_midi_app_mark_config_changed(app, output);
            }
            return;
        }

        case UI_EVT_K2_WITH_B1_STEP:
            return;

        case UI_EVT_K2_SET:
            switch (route->type) {
                case CV_OUT_GATE: {
                    break;
                }
                case CV_OUT_NOTE: {
                    int8_t octave_shift = (int8_t) map_absolute_index((uint8_t) event->delta, 17u) - 8;
                    if (route->param.note.octave_shift != octave_shift) {
                        route->param.note.octave_shift = octave_shift;
                        ble_midi_app_mark_config_changed(app, output);
                    }
                    break;
                }
                case CV_OUT_CC: {
                    uint8_t cc_number = (uint8_t) event->delta;
                    if (route->param.cc.cc_number != cc_number) {
                        route->param.cc.cc_number = cc_number;
                        ble_midi_app_mark_config_changed(app, output);
                    }
                    break;
                }
                case CV_OUT_TRANSPORT: {
                    transport_mode_t mode = (transport_mode_t) map_absolute_index(
                        (uint8_t) event->delta,
                        TRANSPORT_MODE_COUNT
                    );
                    if (route->param.transport.mode != mode) {
                        route->param.transport.mode = mode;
                        ble_midi_app_mark_config_changed(app, output);
                    }
                    break;
                }
                case CV_OUT_CLOCK: {
                    clock_ppq_t ppq = (clock_ppq_t) map_absolute_index((uint8_t) event->delta, CLOCK_PPQ_COUNT);
                    if (route->param.clock.ppq != ppq) {
                        route->param.clock.ppq = ppq;
                        ble_midi_app_mark_config_changed(app, output);
                    }
                    break;
                }
                default:
                    break;
            }
            return;

        case UI_EVT_NONE:
        default:
            return;
    }
}

void ble_midi_app_build_ui_snapshot(const ble_midi_app_t *app, ble_midi_ui_snapshot_t *snapshot) {
    const cv_route_config_t *route = &app->config.routes[app->config.selected_cv];

    memset(snapshot, 0, sizeof(*snapshot));
    snapshot->ble_connected = app->ble_connected;
    snapshot->selected_cv = app->config.selected_cv;
    snapshot->selected_voice_index = (uint8_t) (app->route_voice_slot[app->config.selected_cv] + 1u);
    snapshot->route = *route;
}
