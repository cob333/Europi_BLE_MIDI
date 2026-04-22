#ifndef BLE_MIDI_TRANSPORT_H
#define BLE_MIDI_TRANSPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "protocol/midi_parser.h"

#define BLE_MIDI_TRANSPORT_QUEUE_CAPACITY 64u

typedef void (*ble_midi_transport_event_cb_t)(void *user, const midi_event_t *event);

typedef struct {
    midi_event_t event;
    uint32_t dispatch_us;
} ble_midi_scheduled_event_t;

typedef struct {
    midi_parser_t parser;
    ble_midi_transport_event_cb_t realtime_event_cb;
    void *realtime_user;
    ble_midi_scheduled_event_t queue[BLE_MIDI_TRANSPORT_QUEUE_CAPACITY];
    uint8_t queue_head;
    uint8_t queue_tail;
    uint8_t queue_count;
    int8_t dispatch_alarm_num;
    bool dispatch_alarm_armed;
    uint32_t dispatch_alarm_deadline_us;
    bool ble_time_valid;
    uint16_t last_ble_timestamp_raw;
    uint32_t last_ble_timestamp_ms;
    bool dispatch_time_base_valid;
    uint32_t dispatch_time_base_us;
    uint32_t smoothing_us;
    uint32_t packets_received;
    uint32_t events_emitted;
    uint32_t events_dropped;
    bool paused;
} ble_midi_transport_t;

void ble_midi_transport_init(ble_midi_transport_t *transport);
void ble_midi_transport_set_realtime_callback(
    ble_midi_transport_t *transport,
    ble_midi_transport_event_cb_t event_cb,
    void *user
);
void ble_midi_transport_set_conn_interval_units(ble_midi_transport_t *transport, uint16_t conn_interval_units);
void ble_midi_transport_reset_timing(ble_midi_transport_t *transport, bool clear_queue);
void ble_midi_transport_set_paused(ble_midi_transport_t *transport, bool paused);
bool ble_midi_transport_receive_packet(ble_midi_transport_t *transport, const uint8_t *data, uint8_t len);

#endif
