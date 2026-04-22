#ifndef BLE_MIDI_CLOCK_ENGINE_H
#define BLE_MIDI_CLOCK_ENGINE_H

#include "ble_midi_types.h"

typedef struct {
    uint8_t tick_mod_24;
} clock_engine_t;

void clock_engine_init(clock_engine_t *engine);
void clock_engine_reset(clock_engine_t *engine);
uint8_t clock_engine_advance(clock_engine_t *engine);
bool clock_engine_should_pulse(uint8_t tick_index, clock_ppq_t ppq);

#endif
