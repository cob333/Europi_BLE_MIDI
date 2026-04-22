#ifndef BLE_MIDI_STORAGE_H
#define BLE_MIDI_STORAGE_H

#include <stdbool.h>
#include <stdint.h>

#include "ble_midi_types.h"

typedef struct {
    uint8_t initialized;
    bool output_calibration_valid;
    uint16_t output_calibration[BLE_MIDI_CV_COUNT][BLE_MIDI_CALIBRATION_POINTS];
} ble_midi_storage_t;

void ble_midi_storage_init(ble_midi_storage_t *storage);
bool ble_midi_storage_load(ble_midi_storage_t *storage, ble_midi_config_t *config);
bool ble_midi_storage_save(ble_midi_storage_t *storage, const ble_midi_config_t *config);
void ble_midi_storage_set_output_calibration(
    ble_midi_storage_t *storage,
    const uint16_t calibration[BLE_MIDI_CV_COUNT][BLE_MIDI_CALIBRATION_POINTS]
);
bool ble_midi_storage_get_output_calibration(
    const ble_midi_storage_t *storage,
    uint16_t calibration[BLE_MIDI_CV_COUNT][BLE_MIDI_CALIBRATION_POINTS]
);

#endif
