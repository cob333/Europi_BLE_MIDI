#ifndef BLE_MIDI_PARSER_H
#define BLE_MIDI_PARSER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ble_midi_types.h"

typedef struct {
    uint8_t running_status;
} midi_parser_t;

typedef void (*midi_event_emit_cb_t)(void *user, const midi_event_t *event);

void midi_parser_init(midi_parser_t *parser);
size_t midi_parser_parse_ble_packet_to_callback(
    midi_parser_t *parser,
    const uint8_t *data,
    uint8_t len,
    midi_event_emit_cb_t emit_cb,
    void *user
);

#endif
