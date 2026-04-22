#include <stdio.h>

#include "pico.h"
#include "app/ble_midi_app.h"
#include "app/calibration_mode.h"
#include "board/europi_board.h"
#include "hardware/sync.h"
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#include "input/control_scan.h"
#include "output/cv_output.h"
#include "pico/cyw43_arch.h"
#include "pico/critical_section.h"
#include "protocol/ble_midi_btstack.h"
#include "protocol/ble_midi_transport.h"
#include "storage/ble_midi_storage.h"
#include "ui/ble_midi_ui.h"

#define INPUT_SCAN_MS 4u
#define KNOB_SCAN_MS 12u
#define BLE_UI_POLL_MS 100u
#define IDLE_SLEEP_US 20u
#define SAVE_FEEDBACK_MS 1000u
#define STARTUP_SPLASH_BOOT_MS 1200u
#define STARTUP_SPLASH_READY_MS 1200u
#define OVERCLOCK_DELAY_MS 500u
#define OVERCLOCK_TARGET_KHZ 250000u
#define OVERCLOCK_VREG VREG_VOLTAGE_1_25

typedef struct {
    ble_midi_app_t *app;
    cv_output_t *output;
} midi_rt_context_t;

static bool rt_lock_try_enter(critical_section_t *lock, uint32_t *save_out) {
    uint32_t save = save_and_disable_interrupts();

    if (!spin_try_lock_unsafe(lock->spin_lock)) {
        restore_interrupts(save);
        return false;
    }

    *save_out = save;
    return true;
}

static void rt_lock_try_exit(critical_section_t *lock, uint32_t save) {
    spin_unlock(lock->spin_lock, save);
}

static void __time_critical_func(midi_dispatch_event)(void *user, const midi_event_t *event) {
    midi_rt_context_t *context = (midi_rt_context_t *) user;
    uint32_t now_us = europi_board_micros();

    ble_midi_app_handle_midi_event(context->app, event, context->output, now_us);
}

static bool ble_midi_enable_overclock_250mhz(void) {
    vreg_set_voltage(OVERCLOCK_VREG);
    sleep_ms(10);
    return set_sys_clock_khz(OVERCLOCK_TARGET_KHZ, false);
}

int main(void) {
    ble_midi_config_t config;
    ble_midi_storage_t storage;
    ble_midi_transport_t transport;
    ble_midi_btstack_t ble;
    control_scan_t controls;
    cv_output_t output;
    ble_midi_app_t app;
    uint32_t boot_ms;
    uint32_t last_input_scan_ms;
    uint32_t last_knob_scan_ms;
    uint32_t last_ble_ui_poll_ms;
    bool last_ble_connected;
    bool have_deferred_ui_event;
    bool save_feedback_active;
    uint32_t save_feedback_until_ms;
    ui_input_event_t deferred_ui_event;
    critical_section_t rt_lock;
    midi_rt_context_t midi_rt;

    europi_board_init();
    sleep_ms(STARTUP_SPLASH_BOOT_MS);

    if (cyw43_arch_init() != 0) {
        europi_board_oled_draw_lines("EuroPi BLE MIDI", "CYW43 INIT ERR", "Check Pico 2 W", "USB power / fw");
        while (true) {
            sleep_ms(250);
        }
    }

    ble_midi_app_make_default_config(&config);
    ble_midi_storage_init(&storage);
    (void) ble_midi_storage_load(&storage, &config);
    if (storage.output_calibration_valid) {
        europi_board_set_output_calibration_all(storage.output_calibration);
    }

    cv_output_init(&output, config.trigger_us);
    ble_midi_app_init(&app, &config, &output);
    ble_midi_transport_init(&transport);
    critical_section_init(&rt_lock);
    midi_rt.app = &app;
    midi_rt.output = &output;
    ble_midi_transport_set_realtime_callback(&transport, midi_dispatch_event, &midi_rt);
    ble_midi_btstack_init(&ble, &transport);
    control_scan_init(&controls);
    control_scan_sync_from_app(&controls, &app);
    europi_board_oled_draw_lines("EuroPi BLE MIDI", "BLE MIDI READY", "Waiting advert", "Rendering UI...");
    sleep_ms(STARTUP_SPLASH_READY_MS);
    printf("[SYS] clk_sys boot=%luHz\n", (unsigned long) clock_get_hz(clk_sys));
    sleep_ms(OVERCLOCK_DELAY_MS);
    if (ble_midi_enable_overclock_250mhz()) {
        printf("[SYS] clk_sys boosted=%luHz\n", (unsigned long) clock_get_hz(clk_sys));
    } else {
        printf("[SYS] clk_sys overclock failed, staying at %luHz\n", (unsigned long) clock_get_hz(clk_sys));
    }
    boot_ms = europi_board_millis();
    last_input_scan_ms = boot_ms;
    last_knob_scan_ms = boot_ms;
    last_ble_ui_poll_ms = boot_ms;
    last_ble_connected = ble_midi_btstack_is_connected(&ble);
    have_deferred_ui_event = false;
    save_feedback_active = false;
    save_feedback_until_ms = 0u;

    while (true) {
        ui_input_event_t ui_event;
        uint32_t now_ms = europi_board_millis();
        ble_midi_ui_snapshot_t snapshot;
        bool idle;
        if ((uint32_t) (now_ms - last_ble_ui_poll_ms) >= BLE_UI_POLL_MS) {
            bool ble_connected = ble_midi_btstack_is_connected(&ble);

            if (ble_connected != last_ble_connected) {
                uint32_t save;

                if (rt_lock_try_enter(&rt_lock, &save)) {
                    ble_midi_app_set_ble_connected(&app, ble_connected);
                    rt_lock_try_exit(&rt_lock, save);
                    last_ble_connected = ble_connected;
                }
            }
            last_ble_ui_poll_ms = now_ms;
        }

        if (save_feedback_active && (int32_t) (now_ms - save_feedback_until_ms) >= 0) {
            save_feedback_active = false;
            app.ui_dirty = true;
        }

        if ((uint32_t) (now_ms - last_input_scan_ms) >= INPUT_SCAN_MS) {
            bool scan_knobs = (uint32_t) (now_ms - last_knob_scan_ms) >= KNOB_SCAN_MS;

            control_scan_service(&controls, scan_knobs);
            last_input_scan_ms = now_ms;
            if (scan_knobs) {
                last_knob_scan_ms = now_ms;
            }
        }

        if (have_deferred_ui_event) {
            ui_event = deferred_ui_event;
        } else if (!control_scan_pop_event(&controls, &ui_event)) {
            ui_event.type = UI_EVT_NONE;
        }

        while (ui_event.type != UI_EVT_NONE) {
            if (ui_event.type == UI_EVT_BOTH_HOLD_SAVE) {
                uint32_t save;

                if (!rt_lock_try_enter(&rt_lock, &save)) {
                    deferred_ui_event = ui_event;
                    have_deferred_ui_event = true;
                    break;
                }
                if (ble_midi_storage_save(&storage, &app.config)) {
                    app.config_dirty = false;
                    save_feedback_active = true;
                    save_feedback_until_ms = now_ms + SAVE_FEEDBACK_MS;
                    europi_board_oled_draw_lines("", "saved", "", "");
                }
                rt_lock_try_exit(&rt_lock, save);
                have_deferred_ui_event = false;
            } else if (ui_event.type == UI_EVT_BOTH_HOLD_CALIBRATE) {
                uint32_t save;

                save_feedback_active = false;
                ble_midi_transport_set_paused(&transport, true);
                ble_midi_transport_reset_timing(&transport, true);
                cv_output_all_off(&output);
                (void) ble_midi_calibration_run(&storage, &app.config);
                ble_midi_app_init(&app, &app.config, &output);
                ble_midi_app_set_ble_connected(&app, ble_midi_btstack_is_connected(&ble));
                control_scan_sync_from_app(&controls, &app);
                ble_midi_transport_set_paused(&transport, false);
                have_deferred_ui_event = false;
                if (!save_feedback_active && app.ui_dirty) {
                    if (rt_lock_try_enter(&rt_lock, &save)) {
                        ble_midi_app_build_ui_snapshot(&app, &snapshot);
                        app.ui_dirty = false;
                        rt_lock_try_exit(&rt_lock, save);
                        ble_midi_ui_render(&snapshot);
                    }
                }
            } else {
                uint32_t save;

                if (!rt_lock_try_enter(&rt_lock, &save)) {
                    deferred_ui_event = ui_event;
                    have_deferred_ui_event = true;
                    break;
                }
                ble_midi_app_handle_ui_event(&app, &ui_event, &output);
                control_scan_sync_from_app(&controls, &app);
                if (!save_feedback_active && app.ui_dirty) {
                    ble_midi_app_build_ui_snapshot(&app, &snapshot);
                    app.ui_dirty = false;
                    rt_lock_try_exit(&rt_lock, save);
                    ble_midi_ui_render(&snapshot);
                } else {
                    rt_lock_try_exit(&rt_lock, save);
                }
                have_deferred_ui_event = false;
            }

            if (!control_scan_pop_event(&controls, &ui_event)) {
                ui_event.type = UI_EVT_NONE;
            }
        }

        if (!save_feedback_active && app.ui_dirty) {
            uint32_t save;

            if (rt_lock_try_enter(&rt_lock, &save)) {
                ble_midi_app_build_ui_snapshot(&app, &snapshot);
                rt_lock_try_exit(&rt_lock, save);
                ble_midi_ui_render(&snapshot);
                app.ui_dirty = false;
            }
        }

        idle = (controls.events.count == 0u) &&
               !app.ui_dirty &&
               !cv_output_has_active_pulses(&output);
        if (idle) {
            busy_wait_us_32(IDLE_SLEEP_US);
        } else {
            tight_loop_contents();
        }
    }
}
