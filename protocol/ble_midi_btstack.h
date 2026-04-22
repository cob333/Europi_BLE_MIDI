#ifndef BLE_MIDI_BTSTACK_H
#define BLE_MIDI_BTSTACK_H

#include <stdbool.h>
#include <stdint.h>

#include "protocol/ble_midi_transport.h"

typedef struct {
    ble_midi_transport_t *transport;
    bool stack_ready;
    bool advertising;
    bool connected;
    uint16_t conn_handle;
} ble_midi_btstack_t;

void ble_midi_btstack_init(ble_midi_btstack_t *ble, ble_midi_transport_t *transport);
bool ble_midi_btstack_is_connected(const ble_midi_btstack_t *ble);

#endif
