#ifndef BLE_MIDI_VOICE_ALLOCATOR_H
#define BLE_MIDI_VOICE_ALLOCATOR_H

#include "ble_midi_types.h"

typedef struct {
    int8_t slot;
    bool stole_active_voice;
} voice_note_on_result_t;

void voice_allocator_init(voice_allocator_t *allocator);
void voice_allocator_rebuild(voice_allocator_t *allocator, const ble_midi_config_t *config);
void voice_allocator_rebuild_for_type(
    voice_allocator_t *allocator,
    const ble_midi_config_t *config,
    cv_output_type_t route_type
);
voice_note_on_result_t voice_allocator_note_on(
    voice_allocator_t *allocator,
    uint8_t channel,
    uint8_t note_number,
    uint8_t velocity
);
int8_t voice_allocator_note_off(
    voice_allocator_t *allocator,
    uint8_t channel,
    uint8_t note_number
);
const active_voice_t *voice_allocator_get_voice(
    const voice_allocator_t *allocator,
    uint8_t channel,
    uint8_t voice_index
);

#endif
