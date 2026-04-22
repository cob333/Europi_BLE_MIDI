#ifndef BLE_MIDI_CALIBRATION_MODE_H
#define BLE_MIDI_CALIBRATION_MODE_H

#include <stdbool.h>

#include "ble_midi_types.h"
#include "storage/ble_midi_storage.h"

bool ble_midi_calibration_run(ble_midi_storage_t *storage, const ble_midi_config_t *config);

#endif
