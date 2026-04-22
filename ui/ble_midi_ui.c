#include "ui/ble_midi_ui.h"

#include <stdio.h>

#include "board/europi_board.h"

void ble_midi_ui_render(const ble_midi_ui_snapshot_t *snapshot) {
    char line0[17];
    char line1[17];
    char line2[17];

    snprintf(
        line0,
        sizeof(line0),
        "BLE:%s CV:%u",
        snapshot->ble_connected ? "CONN" : "ADV",
        (unsigned) (snapshot->selected_cv + 1u)
    );

    if (snapshot->route.type == CV_OUT_GATE || snapshot->route.type == CV_OUT_NOTE) {
        snprintf(
            line1,
            sizeof(line1),
            "%s CH:%u V:%u",
            ble_midi_type_label(snapshot->route.type),
            (unsigned) snapshot->route.midi_channel,
            (unsigned) snapshot->selected_voice_index
        );
    } else {
        snprintf(
            line1,
            sizeof(line1),
            "%s CH:%u",
            ble_midi_type_label(snapshot->route.type),
            (unsigned) snapshot->route.midi_channel
        );
    }

    switch (snapshot->route.type) {
        case CV_OUT_GATE:
            snprintf(line2, sizeof(line2), "MODE:Note");
            break;

        case CV_OUT_NOTE:
            snprintf(line2, sizeof(line2), "OCT:%+d", snapshot->route.param.note.octave_shift);
            break;

        case CV_OUT_CC:
            snprintf(line2, sizeof(line2), "CC:%03u", (unsigned) snapshot->route.param.cc.cc_number);
            break;

        case CV_OUT_TRANSPORT:
            snprintf(line2, sizeof(line2), "MODE:%s", ble_midi_transport_label(snapshot->route.param.transport.mode));
            break;

        case CV_OUT_CLOCK:
            snprintf(line2, sizeof(line2), "PPQ:%s", ble_midi_clock_label(snapshot->route.param.clock.ppq));
            break;

        default:
            snprintf(line2, sizeof(line2), "TYPE:?");
            break;
    }

    europi_board_oled_draw_three_lines_spread(line0, line1, line2);
}
