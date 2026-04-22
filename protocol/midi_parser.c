#include "protocol/midi_parser.h"

#include "pico.h"

static inline uint8_t midi_data_length(uint8_t status) {
    uint8_t command;

    if (status >= 0xF8u) {
        return 0u;
    }
    if (status >= 0xF0u) {
        return 0xFFu;
    }
    command = (uint8_t) (status & 0xF0u);
    if (command == 0xC0u || command == 0xD0u) {
        return 1u;
    }
    return 2u;
}

static inline bool looks_like_channel_status_without_timestamp(const uint8_t *data, uint8_t len, uint8_t index) {
    uint8_t status = data[index];
    uint8_t expected;
    uint8_t next_index;

    if (status < 0x80u || status >= 0xF0u) {
        return false;
    }

    expected = midi_data_length(status);
    if (expected != 1u && expected != 2u) {
        return false;
    }

    next_index = (uint8_t) (index + 1u);
    if (next_index >= len || (data[next_index] & 0x80u) != 0u) {
        return false;
    }
    if (expected == 2u) {
        uint8_t second_index = (uint8_t) (next_index + 1u);
        if (second_index >= len || (data[second_index] & 0x80u) != 0u) {
            return false;
        }
    }

    return true;
}

static bool __time_critical_func(midi_event_from_fields)(
    uint8_t status,
    uint8_t data1,
    uint8_t data2,
    uint16_t timestamp,
    midi_event_t *event
) {
    uint8_t command = (uint8_t) (status & 0xF0u);

    event->type = MIDI_EVT_NONE;
    event->channel = 0u;
    event->data1 = data1;
    event->data2 = data2;
    event->timestamp = timestamp;

    if (status >= 0xF8u) {
        switch (status) {
            case 0xF8u:
                event->type = MIDI_EVT_CLOCK;
                return true;
            case 0xFAu:
                event->type = MIDI_EVT_START;
                return true;
            case 0xFBu:
                event->type = MIDI_EVT_CONTINUE;
                return true;
            case 0xFCu:
                event->type = MIDI_EVT_STOP;
                return true;
            default:
                return false;
        }
    }

    if (status >= 0xF0u) {
        return false;
    }

    event->channel = (uint8_t) ((status & 0x0Fu) + 1u);
    switch (command) {
        case 0x80u:
            event->type = MIDI_EVT_NOTE_OFF;
            return true;
        case 0x90u:
            event->type = (data2 == 0u) ? MIDI_EVT_NOTE_OFF : MIDI_EVT_NOTE_ON;
            return true;
        case 0xB0u:
            event->type = MIDI_EVT_CC;
            return true;
        default:
            return false;
    }
}

void midi_parser_init(midi_parser_t *parser) {
    parser->running_status = 0u;
}

static size_t __time_critical_func(midi_parser_parse_ble_packet_internal)(
    midi_parser_t *parser,
    const uint8_t *data,
    uint8_t len,
    midi_event_emit_cb_t emit_cb,
    void *user
) {
    uint8_t index = 0u;
    uint16_t timestamp = 0u;
    size_t emitted = 0u;

    if (len < 1u || (data[0] & 0x80u) == 0u) {
        return 0u;
    }

    timestamp = (uint16_t) ((data[0] & 0x3Fu) << 7u);
    index = 1u;

    while (index < len) {
        uint8_t status = data[index];
        uint8_t data1 = 0u;
        uint8_t data2 = 0u;
        uint8_t data_len;
        bool first_data_consumed = false;
        midi_event_t event;

        if ((status & 0x80u) != 0u && !looks_like_channel_status_without_timestamp(data, len, index)) {
            timestamp = (uint16_t) (((timestamp & 0x1F80u) | (uint16_t) (status & 0x7Fu)) & 0x1FFFu);
            ++index;
            if (index >= len) {
                break;
            }
            status = data[index];
        }

        if ((status & 0x80u) != 0u) {
            ++index;
            if (status < 0xF0u) {
                parser->running_status = status;
            } else if (status >= 0xF8u) {
                parser->running_status = 0u;
            } else {
                parser->running_status = 0u;
                continue;
            }
        } else {
            if (parser->running_status == 0u) {
                ++index;
                continue;
            }
            data1 = status;
            status = parser->running_status;
            first_data_consumed = true;
            ++index;
        }

        data_len = midi_data_length(status);
        if (data_len == 0xFFu) {
            parser->running_status = 0u;
            continue;
        }

        if (data_len >= 1u && !first_data_consumed) {
            if (index >= len) {
                break;
            }
            data1 = data[index++];
        }
        if (data_len >= 2u) {
            if (index >= len) {
                break;
            }
            data2 = data[index++];
        }

        if (midi_event_from_fields(status, data1, data2, timestamp, &event)) {
            if (emit_cb != NULL) {
                emit_cb(user, &event);
                emitted++;
            }
        }
    }

    return emitted;
}

size_t __time_critical_func(midi_parser_parse_ble_packet_to_callback)(
    midi_parser_t *parser,
    const uint8_t *data,
    uint8_t len,
    midi_event_emit_cb_t emit_cb,
    void *user
) {
    return midi_parser_parse_ble_packet_internal(parser, data, len, emit_cb, user);
}
