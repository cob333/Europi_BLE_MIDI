#ifndef BLE_MIDI_TYPES_H
#define BLE_MIDI_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BLE_MIDI_CV_COUNT 6u
#define BLE_MIDI_CHANNEL_COUNT 16u
#define BLE_MIDI_MAX_VOICES 6u
#define BLE_MIDI_GATE_HIGH_MV 5000u
#define BLE_MIDI_MAX_CV_MV 10000u
#define BLE_MIDI_DEFAULT_TRIGGER_US 5000u
#define BLE_MIDI_STORAGE_VERSION 2u
#define BLE_MIDI_CALIBRATION_POINTS 11u

typedef enum {
    CV_OUT_GATE = 0,
    CV_OUT_NOTE,
    CV_OUT_CC,
    CV_OUT_TRANSPORT,
    CV_OUT_CLOCK,
    CV_OUT_COUNT
} cv_output_type_t;

typedef enum {
    GATE_SRC_NOTE = 0,
    GATE_SRC_VELOCITY,
    GATE_SRC_COUNT
} gate_source_t;

typedef enum {
    TRANSPORT_RUN_GATE = 0,
    TRANSPORT_START_TRIGGER,
    TRANSPORT_STOP_TRIGGER,
    TRANSPORT_MODE_COUNT
} transport_mode_t;

typedef enum {
    CLOCK_PPQ_2 = 0,
    CLOCK_PPQ_4,
    CLOCK_PPQ_COUNT
} clock_ppq_t;

typedef enum {
    MIDI_EVT_NONE = 0,
    MIDI_EVT_NOTE_ON,
    MIDI_EVT_NOTE_OFF,
    MIDI_EVT_CC,
    MIDI_EVT_START,
    MIDI_EVT_STOP,
    MIDI_EVT_CONTINUE,
    MIDI_EVT_CLOCK
} midi_event_type_t;

typedef enum {
    UI_EVT_NONE = 0,
    UI_EVT_B1_TAP,
    UI_EVT_B2_TAP,
    UI_EVT_BOTH_HOLD_SAVE,
    UI_EVT_BOTH_HOLD_CALIBRATE,
    UI_EVT_K1_SET,
    UI_EVT_K2_SET,
    UI_EVT_K2_WITH_B1_STEP,
    UI_EVT_K2_WITH_B2_SET
} ui_input_event_type_t;

typedef struct {
    cv_output_type_t type;
    uint8_t midi_channel;

    union {
        struct {
            gate_source_t source;
            uint8_t velocity_threshold;
        } gate;

        struct {
            int8_t octave_shift;
        } note;

        struct {
            uint8_t cc_number;
        } cc;

        struct {
            transport_mode_t mode;
        } transport;

        struct {
            clock_ppq_t ppq;
        } clock;
    } param;
} cv_route_config_t;

typedef struct {
    uint8_t selected_cv;
    uint32_t trigger_us;
    uint8_t velocity_gate_default_threshold;
    uint8_t storage_version;
    cv_route_config_t routes[BLE_MIDI_CV_COUNT];
} ble_midi_config_t;

typedef struct {
    midi_event_type_t type;
    uint8_t channel;
    uint8_t data1;
    uint8_t data2;
    uint16_t timestamp;
} midi_event_t;

typedef struct {
    uint8_t active;
    uint8_t note_number;
    uint8_t velocity;
    uint8_t channel;
    uint32_t allocation_order;
} active_voice_t;

typedef struct {
    active_voice_t voices[BLE_MIDI_MAX_VOICES];
    uint8_t note_head[128];
    uint8_t voice_prev[BLE_MIDI_MAX_VOICES];
    uint8_t voice_next[BLE_MIDI_MAX_VOICES];
    uint8_t usable_voice_count;
    uint32_t next_order;
} channel_voice_pool_t;

typedef struct {
    channel_voice_pool_t channels[BLE_MIDI_CHANNEL_COUNT];
} voice_allocator_t;

typedef struct {
    ui_input_event_type_t type;
    int8_t delta;
} ui_input_event_t;

typedef struct {
    bool ble_connected;
    uint8_t selected_cv;
    uint8_t selected_voice_index;
    cv_route_config_t route;
} ble_midi_ui_snapshot_t;

const char *ble_midi_type_label(cv_output_type_t type);
const char *ble_midi_gate_source_label(gate_source_t source);
const char *ble_midi_transport_label(transport_mode_t mode);
const char *ble_midi_clock_label(clock_ppq_t ppq);
uint32_t ble_midi_clock_ppq_value(clock_ppq_t ppq);
uint8_t ble_midi_clamp_channel(int value);
uint8_t ble_midi_wrap_index(int value, uint8_t limit);
int8_t ble_midi_clamp_octave_shift(int value);

#endif
