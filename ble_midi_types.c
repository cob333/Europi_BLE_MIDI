#include "ble_midi_types.h"

static const char *const TYPE_LABELS[CV_OUT_COUNT] = {
    "Gate",
    "Note",
    "CC",
    "Trans",
    "Clock",
};

static const char *const GATE_SOURCE_LABELS[GATE_SRC_COUNT] = {
    "Note",
    "Vel",
};

static const char *const TRANSPORT_LABELS[TRANSPORT_MODE_COUNT] = {
    "Run",
    "Start",
    "Stop",
};

static const char *const CLOCK_LABELS[CLOCK_PPQ_COUNT] = {
    "2ppq",
    "4ppq",
};

static const uint32_t CLOCK_PPQ_VALUES[CLOCK_PPQ_COUNT] = {
    2u,
    4u,
};

const char *ble_midi_type_label(cv_output_type_t type) {
    if ((unsigned) type >= CV_OUT_COUNT) {
        return "?";
    }
    return TYPE_LABELS[type];
}

const char *ble_midi_gate_source_label(gate_source_t source) {
    if ((unsigned) source >= GATE_SRC_COUNT) {
        return "?";
    }
    return GATE_SOURCE_LABELS[source];
}

const char *ble_midi_transport_label(transport_mode_t mode) {
    if ((unsigned) mode >= TRANSPORT_MODE_COUNT) {
        return "?";
    }
    return TRANSPORT_LABELS[mode];
}

const char *ble_midi_clock_label(clock_ppq_t ppq) {
    if ((unsigned) ppq >= CLOCK_PPQ_COUNT) {
        return "?";
    }
    return CLOCK_LABELS[ppq];
}

uint32_t ble_midi_clock_ppq_value(clock_ppq_t ppq) {
    if ((unsigned) ppq >= CLOCK_PPQ_COUNT) {
        return 4u;
    }
    return CLOCK_PPQ_VALUES[ppq];
}

uint8_t ble_midi_clamp_channel(int value) {
    if (value < 1) {
        return 1u;
    }
    if (value > 16) {
        return 16u;
    }
    return (uint8_t) value;
}

uint8_t ble_midi_wrap_index(int value, uint8_t limit) {
    while (value < 0) {
        value += (int) limit;
    }
    while (value >= (int) limit) {
        value -= (int) limit;
    }
    return (uint8_t) value;
}

int8_t ble_midi_clamp_octave_shift(int value) {
    if (value < -8) {
        return -8;
    }
    if (value > 8) {
        return 8;
    }
    return (int8_t) value;
}
