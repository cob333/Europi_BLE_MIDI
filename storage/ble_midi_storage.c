#include "storage/ble_midi_storage.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hardware/flash.h"
#include "pico/flash.h"
#include "pico/stdlib.h"

#ifndef BLE_MIDI_CONFIG_FLASH_OFFSET
#define BLE_MIDI_CONFIG_FLASH_OFFSET (PICO_FLASH_SIZE_BYTES - FLASH_SECTOR_SIZE)
#endif

#ifndef BLE_MIDI_CONFIG_FLASH_SIZE
#define BLE_MIDI_CONFIG_FLASH_SIZE FLASH_SECTOR_SIZE
#endif

typedef struct {
    uint8_t data[BLE_MIDI_CONFIG_FLASH_SIZE];
} flash_blob_t;

static char *trim(char *text);

static bool parse_calibration_key(const char *key, unsigned *cv_index) {
    if (strncmp(key, "cal", 3) != 0 || !isdigit((unsigned char) key[3]) || key[4] != '\0') {
        return false;
    }
    *cv_index = (unsigned) (key[3] - '0');
    return *cv_index < BLE_MIDI_CV_COUNT;
}

static bool parse_calibration_values(char *value, uint16_t *out_values) {
    unsigned point = 0u;
    char *cursor = value;

    while (point < BLE_MIDI_CALIBRATION_POINTS) {
        char *next = strchr(cursor, ',');
        long parsed;

        if (next != NULL) {
            *next = '\0';
        }
        parsed = strtol(trim(cursor), NULL, 10);
        if (parsed < 0) {
            parsed = 0;
        } else if (parsed > 65535) {
            parsed = 65535;
        }
        out_values[point++] = (uint16_t) parsed;
        if (next == NULL) {
            break;
        }
        cursor = next + 1;
    }

    return point == BLE_MIDI_CALIBRATION_POINTS;
}

static cv_output_type_t parse_route_type(const char *value) {
    if (strcmp(value, "gate") == 0) return CV_OUT_GATE;
    if (strcmp(value, "note") == 0 || strcmp(value, "v_oct") == 0) return CV_OUT_NOTE;
    if (strcmp(value, "cc") == 0) return CV_OUT_CC;
    if (strcmp(value, "transport") == 0) return CV_OUT_TRANSPORT;
    if (strcmp(value, "clock") == 0) return CV_OUT_CLOCK;
    return CV_OUT_GATE;
}

static transport_mode_t parse_transport_mode(const char *value) {
    if (strcmp(value, "start") == 0) return TRANSPORT_START_TRIGGER;
    if (strcmp(value, "stop") == 0) return TRANSPORT_STOP_TRIGGER;
    return TRANSPORT_RUN_GATE;
}

static clock_ppq_t parse_clock_ppq(const char *value) {
    int number = atoi(value);
    if (number == 2) return CLOCK_PPQ_2;
    return CLOCK_PPQ_4;
}

static const char *route_type_string(cv_output_type_t type) {
    switch (type) {
        case CV_OUT_GATE: return "gate";
        case CV_OUT_NOTE: return "note";
        case CV_OUT_CC: return "cc";
        case CV_OUT_TRANSPORT: return "transport";
        case CV_OUT_CLOCK: return "clock";
        default: return "gate";
    }
}

static const char *transport_mode_string(transport_mode_t mode) {
    switch (mode) {
        case TRANSPORT_START_TRIGGER: return "start";
        case TRANSPORT_STOP_TRIGGER: return "stop";
        case TRANSPORT_RUN_GATE:
        default: return "run";
    }
}

static int clock_ppq_number(clock_ppq_t ppq) {
    switch (ppq) {
        case CLOCK_PPQ_2: return 2;
        case CLOCK_PPQ_4: return 4;
        default: return 4;
    }
}

static char *trim(char *text) {
    char *end;
    while (*text != '\0' && isspace((unsigned char) *text)) {
        ++text;
    }
    if (*text == '\0') {
        return text;
    }
    end = text + strlen(text) - 1;
    while (end >= text && isspace((unsigned char) *end)) {
        *end-- = '\0';
    }
    return text;
}

static bool parse_route_key(const char *key, unsigned *route_index, const char **field) {
    if (strncmp(key, "route", 5) != 0 || !isdigit((unsigned char) key[5])) {
        return false;
    }
    *route_index = (unsigned) (key[5] - '0');
    if (*route_index >= BLE_MIDI_CV_COUNT || key[6] != '.') {
        return false;
    }
    *field = key + 7;
    return true;
}

static const char *storage_flash_ptr(void) {
    return (const char *) (XIP_BASE + BLE_MIDI_CONFIG_FLASH_OFFSET);
}

static void storage_flash_write_operation(void *param) {
    const flash_blob_t *blob = (const flash_blob_t *) param;
    flash_range_erase(BLE_MIDI_CONFIG_FLASH_OFFSET, BLE_MIDI_CONFIG_FLASH_SIZE);
    flash_range_program(BLE_MIDI_CONFIG_FLASH_OFFSET, blob->data, BLE_MIDI_CONFIG_FLASH_SIZE);
}

static bool ble_midi_storage_encode_blob(
    const ble_midi_storage_t *storage,
    const ble_midi_config_t *config,
    flash_blob_t *blob
) {
    char *cursor = (char *) blob->data;
    size_t remaining = sizeof(blob->data);
    uint8_t route_index;
    uint8_t cv_index;

    memset(blob, 0xFF, sizeof(*blob));

    cursor += snprintf(cursor, remaining, "version=%u\n", config->storage_version);
    remaining = sizeof(blob->data) - (size_t) (cursor - (char *) blob->data);
    cursor += snprintf(cursor, remaining, "selected_cv=%u\n", config->selected_cv);
    remaining = sizeof(blob->data) - (size_t) (cursor - (char *) blob->data);
    cursor += snprintf(cursor, remaining, "trigger_us=%lu\n", (unsigned long) config->trigger_us);
    remaining = sizeof(blob->data) - (size_t) (cursor - (char *) blob->data);

    for (route_index = 0u; route_index < BLE_MIDI_CV_COUNT; ++route_index) {
        const cv_route_config_t *route = &config->routes[route_index];
        int written = snprintf(
            cursor,
            remaining,
            "route%u.type=%s\nroute%u.ch=%u\n",
            route_index,
            route_type_string(route->type),
            route_index,
            route->midi_channel
        );

        if (written <= 0 || (size_t) written >= remaining) {
            return false;
        }
        cursor += written;
        remaining -= (size_t) written;

        switch (route->type) {
            case CV_OUT_GATE:
                written = 0;
                break;
            case CV_OUT_NOTE:
                written = snprintf(cursor, remaining, "route%u.oct=%d\n", route_index, route->param.note.octave_shift);
                break;
            case CV_OUT_CC:
                written = snprintf(cursor, remaining, "route%u.cc=%u\n", route_index, route->param.cc.cc_number);
                break;
            case CV_OUT_TRANSPORT:
                written = snprintf(
                    cursor,
                    remaining,
                    "route%u.transport=%s\n",
                    route_index,
                    transport_mode_string(route->param.transport.mode)
                );
                break;
            case CV_OUT_CLOCK:
                written = snprintf(cursor, remaining, "route%u.ppq=%d\n", route_index, clock_ppq_number(route->param.clock.ppq));
                break;
            default:
                written = 0;
                break;
        }

        if (written < 0 || (size_t) written >= remaining) {
            return false;
        }
        cursor += written;
        remaining -= (size_t) written;
    }

    if (storage != NULL && storage->output_calibration_valid) {
        for (cv_index = 0u; cv_index < BLE_MIDI_CV_COUNT; ++cv_index) {
            int written = snprintf(
                cursor,
                remaining,
                "cal%u=%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
                cv_index,
                storage->output_calibration[cv_index][0],
                storage->output_calibration[cv_index][1],
                storage->output_calibration[cv_index][2],
                storage->output_calibration[cv_index][3],
                storage->output_calibration[cv_index][4],
                storage->output_calibration[cv_index][5],
                storage->output_calibration[cv_index][6],
                storage->output_calibration[cv_index][7],
                storage->output_calibration[cv_index][8],
                storage->output_calibration[cv_index][9],
                storage->output_calibration[cv_index][10]
            );

            if (written <= 0 || (size_t) written >= remaining) {
                return false;
            }
            cursor += written;
            remaining -= (size_t) written;
        }
    }

    return true;
}

void ble_midi_storage_init(ble_midi_storage_t *storage) {
    memset(storage, 0, sizeof(*storage));
    storage->initialized = 1u;
}

bool ble_midi_storage_load(ble_midi_storage_t *storage, ble_midi_config_t *config) {
    const char *flash_data = storage_flash_ptr();
    const char *cursor;

    if ((uint8_t) flash_data[0] == 0xFFu || flash_data[0] == '\0') {
        return false;
    }

    cursor = flash_data;
    while (*cursor != '\0' && (uint8_t) *cursor != 0xFFu) {
        char line[128];
        size_t len = 0u;
        char *key;
        char *value;
        unsigned route_index;
        unsigned cv_index;
        const char *field;

        while (cursor[len] != '\0' && (uint8_t) cursor[len] != 0xFFu && cursor[len] != '\n' && len < sizeof(line) - 1u) {
            line[len] = cursor[len];
            ++len;
        }
        line[len] = '\0';
        cursor += len;
        if (*cursor == '\n') {
            ++cursor;
        }

        key = trim(line);
        if (*key == '\0' || *key == '#') {
            continue;
        }
        value = strchr(key, '=');
        if (value == NULL) {
            continue;
        }
        *value++ = '\0';
        key = trim(key);
        value = trim(value);

        if (strcmp(key, "version") == 0) {
            config->storage_version = (uint8_t) atoi(value);
            continue;
        }
        if (strcmp(key, "selected_cv") == 0) {
            config->selected_cv = ble_midi_wrap_index(atoi(value), BLE_MIDI_CV_COUNT);
            continue;
        }
        if (strcmp(key, "trigger_us") == 0) {
            config->trigger_us = (uint32_t) strtoul(value, NULL, 10);
            continue;
        }
        if (parse_calibration_key(key, &cv_index)) {
            if (parse_calibration_values(value, storage->output_calibration[cv_index])) {
                storage->output_calibration_valid = true;
            }
            continue;
        }
        if (!parse_route_key(key, &route_index, &field)) {
            continue;
        }

        if (strcmp(field, "type") == 0) {
            config->routes[route_index].type = parse_route_type(value);
        } else if (strcmp(field, "ch") == 0) {
            config->routes[route_index].midi_channel = ble_midi_clamp_channel(atoi(value));
        } else if (strcmp(field, "gate_src") == 0) {
            config->routes[route_index].param.gate.source = GATE_SRC_NOTE;
        } else if (strcmp(field, "vel_th") == 0) {
            config->routes[route_index].param.gate.velocity_threshold = (uint8_t) atoi(value);
        } else if (strcmp(field, "oct") == 0) {
            config->routes[route_index].param.note.octave_shift = ble_midi_clamp_octave_shift(atoi(value));
        } else if (strcmp(field, "cc") == 0) {
            config->routes[route_index].param.cc.cc_number = (uint8_t) atoi(value);
        } else if (strcmp(field, "transport") == 0) {
            config->routes[route_index].param.transport.mode = parse_transport_mode(value);
        } else if (strcmp(field, "ppq") == 0) {
            config->routes[route_index].param.clock.ppq = parse_clock_ppq(value);
        }
    }

    return true;
}

bool ble_midi_storage_save(ble_midi_storage_t *storage, const ble_midi_config_t *config) {
    flash_blob_t blob;

    if (!ble_midi_storage_encode_blob(storage, config, &blob)) {
        return false;
    }

    flash_safe_execute(storage_flash_write_operation, &blob, UINT32_MAX);
    return true;
}

void ble_midi_storage_set_output_calibration(
    ble_midi_storage_t *storage,
    const uint16_t calibration[BLE_MIDI_CV_COUNT][BLE_MIDI_CALIBRATION_POINTS]
) {
    memcpy(storage->output_calibration, calibration, sizeof(storage->output_calibration));
    storage->output_calibration_valid = true;
}

bool ble_midi_storage_get_output_calibration(
    const ble_midi_storage_t *storage,
    uint16_t calibration[BLE_MIDI_CV_COUNT][BLE_MIDI_CALIBRATION_POINTS]
) {
    if (!storage->output_calibration_valid) {
        return false;
    }
    memcpy(calibration, storage->output_calibration, sizeof(storage->output_calibration));
    return true;
}
