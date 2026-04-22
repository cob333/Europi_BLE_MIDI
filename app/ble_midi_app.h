#ifndef BLE_MIDI_APP_H
#define BLE_MIDI_APP_H

#include <stdbool.h>
#include <stdint.h>

#include "app/clock_engine.h"
#include "app/voice_allocator.h"
#include "ble_midi_types.h"
#include "output/cv_output.h"

typedef struct {
    ble_midi_config_t config;
    voice_allocator_t gate_allocator;
    voice_allocator_t note_allocator;
    clock_engine_t clock_engine;
    uint8_t cc_values[BLE_MIDI_CHANNEL_COUNT][128];
    uint8_t route_voice_slot[BLE_MIDI_CV_COUNT];
    uint8_t gate_route_mask[BLE_MIDI_CHANNEL_COUNT];
    uint8_t note_route_mask[BLE_MIDI_CHANNEL_COUNT];
    uint8_t gate_route_slot_mask[BLE_MIDI_CHANNEL_COUNT][BLE_MIDI_MAX_VOICES];
    uint8_t note_route_slot_mask[BLE_MIDI_CHANNEL_COUNT][BLE_MIDI_MAX_VOICES];
    uint8_t cc_route_mask[BLE_MIDI_CHANNEL_COUNT][128];
    uint8_t transport_run_mask;
    uint8_t transport_start_mask;
    uint8_t transport_stop_mask;
    uint8_t clock_route_mask[CLOCK_PPQ_COUNT];
    uint8_t clock_tick_mask[24];
    bool transport_running;
    bool ble_connected;
    bool ui_dirty;
    bool config_dirty;
    uint16_t note_to_mv[128];
    uint16_t cc_to_mv[128];
} ble_midi_app_t;

void ble_midi_app_make_default_config(ble_midi_config_t *config);
void ble_midi_app_init(ble_midi_app_t *app, const ble_midi_config_t *config, cv_output_t *output);
void ble_midi_app_set_ble_connected(ble_midi_app_t *app, bool connected);
void ble_midi_app_handle_midi_event(ble_midi_app_t *app, const midi_event_t *event, cv_output_t *output, uint32_t now_us);
void ble_midi_app_handle_ui_event(ble_midi_app_t *app, const ui_input_event_t *event, cv_output_t *output);
void ble_midi_app_build_ui_snapshot(const ble_midi_app_t *app, ble_midi_ui_snapshot_t *snapshot);

#endif
