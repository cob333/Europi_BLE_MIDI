#include "protocol/ble_midi_transport.h"

#include <string.h>

#include "hardware/irq.h"
#include "hardware/sync.h"
#include "hardware/timer.h"
#include "pico.h"

#define BLE_MIDI_TRANSPORT_SMOOTHING_US 45000u
#define BLE_MIDI_TRANSPORT_MIN_GUARD_US 1000u
#define BLE_MIDI_TRANSPORT_MIN_EVENT_SPACING_US 400u
#define BLE_MIDI_TRANSPORT_QUEUE_MASK (BLE_MIDI_TRANSPORT_QUEUE_CAPACITY - 1u)
#define BLE_MIDI_TRANSPORT_BASE_ADJUST_US 250u
#define BLE_MIDI_TRANSPORT_BASE_RESET_US (BLE_MIDI_TRANSPORT_SMOOTHING_US * 4u)
#define BLE_MIDI_TRANSPORT_MAX_EVENTS_PER_IRQ 8u

typedef struct {
    ble_midi_transport_t *transport;
    uint32_t arrival_us;
} ble_midi_transport_parse_context_t;

static ble_midi_transport_t *g_ble_midi_transport_alarm_owner = NULL;

static inline uint8_t ble_midi_transport_queue_next(uint8_t index) {
    return (uint8_t) ((index + 1u) & BLE_MIDI_TRANSPORT_QUEUE_MASK);
}

static inline uint8_t ble_midi_transport_queue_prev(uint8_t index) {
    return (uint8_t) ((index - 1u) & BLE_MIDI_TRANSPORT_QUEUE_MASK);
}

static inline uint32_t ble_midi_transport_smoothing_us(const ble_midi_transport_t *transport) {
    return transport->smoothing_us != 0u ? transport->smoothing_us : BLE_MIDI_TRANSPORT_SMOOTHING_US;
}

static void __time_critical_func(ble_midi_transport_arm_alarm_locked)(
    ble_midi_transport_t *transport,
    uint32_t now_us
);

static uint32_t ble_midi_transport_extend_timestamp_ms(ble_midi_transport_t *transport, uint16_t raw_timestamp) {
    if (!transport->ble_time_valid) {
        transport->ble_time_valid = true;
        transport->last_ble_timestamp_raw = raw_timestamp;
        transport->last_ble_timestamp_ms = raw_timestamp;
        return transport->last_ble_timestamp_ms;
    }

    {
        int32_t delta = (int32_t) raw_timestamp - (int32_t) transport->last_ble_timestamp_raw;

        if (delta < -4096) {
            delta += 8192;
        } else if (delta > 4096) {
            delta -= 8192;
        }

        transport->last_ble_timestamp_raw = raw_timestamp;
        transport->last_ble_timestamp_ms = (uint32_t) ((int32_t) transport->last_ble_timestamp_ms + delta);
    }

    return transport->last_ble_timestamp_ms;
}

static bool ble_midi_transport_enqueue_event(
    ble_midi_transport_t *transport,
    const midi_event_t *event,
    uint32_t arrival_us
) {
    int32_t base_error_us;
    uint32_t desired_base_us;
    uint32_t schedule_us;
    uint32_t min_dispatch_us = arrival_us + BLE_MIDI_TRANSPORT_MIN_GUARD_US;
    uint32_t irq_state = save_and_disable_interrupts();

    if (transport->queue_count >= BLE_MIDI_TRANSPORT_QUEUE_CAPACITY) {
        restore_interrupts(irq_state);
        transport->events_dropped++;
        return false;
    }

    schedule_us = ble_midi_transport_extend_timestamp_ms(transport, event->timestamp);
    desired_base_us = arrival_us + ble_midi_transport_smoothing_us(transport) - (schedule_us * 1000u);
    if (!transport->dispatch_time_base_valid) {
        transport->dispatch_time_base_us = desired_base_us;
        transport->dispatch_time_base_valid = true;
    } else if (transport->queue_count == 0u && !transport->dispatch_alarm_armed) {
        base_error_us = (int32_t) (desired_base_us - transport->dispatch_time_base_us);
        if (base_error_us > (int32_t) BLE_MIDI_TRANSPORT_BASE_RESET_US ||
            base_error_us < -(int32_t) BLE_MIDI_TRANSPORT_BASE_RESET_US) {
            transport->dispatch_time_base_us = desired_base_us;
        } else if (base_error_us > (int32_t) BLE_MIDI_TRANSPORT_BASE_ADJUST_US) {
            transport->dispatch_time_base_us += BLE_MIDI_TRANSPORT_BASE_ADJUST_US;
        } else if (base_error_us < -(int32_t) BLE_MIDI_TRANSPORT_BASE_ADJUST_US) {
            transport->dispatch_time_base_us -= BLE_MIDI_TRANSPORT_BASE_ADJUST_US;
        }
    }
    schedule_us = transport->dispatch_time_base_us + (schedule_us * 1000u);
    if ((int32_t) (schedule_us - min_dispatch_us) < 0) {
        schedule_us = min_dispatch_us;
    }
    if (transport->queue_count > 0u) {
        uint8_t tail_index = ble_midi_transport_queue_prev(transport->queue_tail);
        uint32_t prev_dispatch_us = transport->queue[tail_index].dispatch_us;
        uint32_t min_spacing_dispatch_us = prev_dispatch_us + BLE_MIDI_TRANSPORT_MIN_EVENT_SPACING_US;

        if ((int32_t) (schedule_us - min_spacing_dispatch_us) < 0) {
            schedule_us = min_spacing_dispatch_us;
        }
    }

    transport->queue[transport->queue_tail].event = *event;
    transport->queue[transport->queue_tail].dispatch_us = schedule_us;
    transport->queue_tail = ble_midi_transport_queue_next(transport->queue_tail);
    transport->queue_count++;
    ble_midi_transport_arm_alarm_locked(transport, arrival_us);
    restore_interrupts(irq_state);
    return true;
}

static void ble_midi_transport_parser_emit(void *user, const midi_event_t *event) {
    ble_midi_transport_parse_context_t *context = (ble_midi_transport_parse_context_t *) user;
    (void) ble_midi_transport_enqueue_event(context->transport, event, context->arrival_us);
}

static void __time_critical_func(ble_midi_transport_dispatch_alarm_callback)(uint alarm_num) {
    ble_midi_transport_t *transport = g_ble_midi_transport_alarm_owner;
    uint8_t processed = 0u;

    if (transport == NULL || transport->dispatch_alarm_num != (int8_t) alarm_num) {
        return;
    }
    if (transport->paused) {
        uint32_t irq_state = save_and_disable_interrupts();

        transport->queue_head = 0u;
        transport->queue_tail = 0u;
        transport->queue_count = 0u;
        transport->dispatch_alarm_armed = false;
        transport->dispatch_alarm_deadline_us = 0u;
        restore_interrupts(irq_state);
        return;
    }

    while (processed < BLE_MIDI_TRANSPORT_MAX_EVENTS_PER_IRQ) {
        midi_event_t event;
        bool have_event = false;
        uint32_t now_us = time_us_32();
        uint32_t irq_state = save_and_disable_interrupts();

        transport->dispatch_alarm_armed = false;
        transport->dispatch_alarm_deadline_us = 0u;
        if (transport->queue_count > 0u) {
            uint32_t head_dispatch_us = transport->queue[transport->queue_head].dispatch_us;

            if ((int32_t) (now_us - head_dispatch_us) >= 0) {
                event = transport->queue[transport->queue_head].event;
                transport->queue_head = ble_midi_transport_queue_next(transport->queue_head);
                transport->queue_count--;
                have_event = true;
            } else {
                ble_midi_transport_arm_alarm_locked(transport, now_us);
            }
        }
        restore_interrupts(irq_state);

        if (!have_event) {
            return;
        }
        if (transport->realtime_event_cb != NULL) {
            transport->realtime_event_cb(transport->realtime_user, &event);
            transport->events_emitted++;
        } else {
            transport->events_dropped++;
        }
        processed++;
    }

    {
        uint32_t now_us = time_us_32();
        uint32_t irq_state = save_and_disable_interrupts();

        if (transport->queue_count > 0u) {
            ble_midi_transport_arm_alarm_locked(transport, now_us);
        }

        restore_interrupts(irq_state);
    }
}

static void __time_critical_func(ble_midi_transport_arm_alarm_locked)(
    ble_midi_transport_t *transport,
    uint32_t now_us
) {
    uint32_t deadline_us;
    absolute_time_t target_time;

    if (transport->dispatch_alarm_num < 0) {
        return;
    }
    if (transport->queue_count == 0u) {
        if (transport->dispatch_alarm_armed) {
            hardware_alarm_cancel((uint) transport->dispatch_alarm_num);
            transport->dispatch_alarm_armed = false;
            transport->dispatch_alarm_deadline_us = 0u;
        }
        return;
    }

    deadline_us = transport->queue[transport->queue_head].dispatch_us;
    if (transport->dispatch_alarm_armed &&
        (int32_t) (deadline_us - transport->dispatch_alarm_deadline_us) >= 0) {
        return;
    }

    if (transport->dispatch_alarm_armed) {
        hardware_alarm_cancel((uint) transport->dispatch_alarm_num);
        transport->dispatch_alarm_armed = false;
    }

    transport->dispatch_alarm_armed = true;
    transport->dispatch_alarm_deadline_us = deadline_us;
    update_us_since_boot(&target_time, deadline_us);
    if (hardware_alarm_set_target((uint) transport->dispatch_alarm_num, target_time)) {
        hardware_alarm_force_irq((uint) transport->dispatch_alarm_num);
    }
    if ((int32_t) (deadline_us - now_us) <= 0) {
        hardware_alarm_force_irq((uint) transport->dispatch_alarm_num);
    }
}

void ble_midi_transport_init(ble_midi_transport_t *transport) {
    int alarm_num;

    memset(transport, 0, sizeof(*transport));
    midi_parser_init(&transport->parser);
    transport->realtime_event_cb = NULL;
    transport->realtime_user = NULL;
    transport->dispatch_alarm_num = -1;
    transport->dispatch_time_base_valid = false;
    transport->smoothing_us = BLE_MIDI_TRANSPORT_SMOOTHING_US;
    transport->packets_received = 0u;
    transport->events_emitted = 0u;
    transport->events_dropped = 0u;
    transport->paused = false;

    alarm_num = hardware_alarm_claim_unused(false);
    if (alarm_num >= 0) {
        transport->dispatch_alarm_num = (int8_t) alarm_num;
        g_ble_midi_transport_alarm_owner = transport;
        hardware_alarm_set_callback((uint) transport->dispatch_alarm_num, ble_midi_transport_dispatch_alarm_callback);
        irq_set_priority(
            hardware_alarm_get_irq_num((uint) transport->dispatch_alarm_num),
            (uint8_t) (PICO_DEFAULT_IRQ_PRIORITY - 0x10u)
        );
    }
}

void ble_midi_transport_set_realtime_callback(
    ble_midi_transport_t *transport,
    ble_midi_transport_event_cb_t event_cb,
    void *user
) {
    transport->realtime_event_cb = event_cb;
    transport->realtime_user = user;
}

void ble_midi_transport_set_conn_interval_units(ble_midi_transport_t *transport, uint16_t conn_interval_units) {
    uint32_t interval_us = (uint32_t) conn_interval_units * 1250u;
    uint32_t smoothing_us = BLE_MIDI_TRANSPORT_SMOOTHING_US;

    if (interval_us != 0u) {
        uint32_t adaptive_us = (interval_us * 3u) + 8000u;

        if (adaptive_us > smoothing_us) {
            smoothing_us = adaptive_us;
        }
    }

    transport->smoothing_us = smoothing_us;
}

void ble_midi_transport_reset_timing(ble_midi_transport_t *transport, bool clear_queue) {
    uint32_t irq_state = save_and_disable_interrupts();

    transport->ble_time_valid = false;
    transport->last_ble_timestamp_raw = 0u;
    transport->last_ble_timestamp_ms = 0u;
    transport->dispatch_time_base_valid = false;
    transport->dispatch_time_base_us = 0u;
    if (clear_queue) {
        transport->queue_head = 0u;
        transport->queue_tail = 0u;
        transport->queue_count = 0u;
        if (transport->dispatch_alarm_armed && transport->dispatch_alarm_num >= 0) {
            hardware_alarm_cancel((uint) transport->dispatch_alarm_num);
            transport->dispatch_alarm_armed = false;
            transport->dispatch_alarm_deadline_us = 0u;
        }
    }

    restore_interrupts(irq_state);
}

void ble_midi_transport_set_paused(ble_midi_transport_t *transport, bool paused) {
    uint32_t irq_state = save_and_disable_interrupts();

    transport->paused = paused;
    restore_interrupts(irq_state);
}

bool __time_critical_func(ble_midi_transport_receive_packet)(
    ble_midi_transport_t *transport,
    const uint8_t *data,
    uint8_t len
) {
    ble_midi_transport_parse_context_t context;

    if (transport->paused) {
        return false;
    }
    if (transport->realtime_event_cb == NULL) {
        transport->events_dropped++;
        return false;
    }

    transport->packets_received++;
    context.transport = transport;
    context.arrival_us = time_us_32();
    (void) midi_parser_parse_ble_packet_to_callback(
        &transport->parser,
        data,
        len,
        ble_midi_transport_parser_emit,
        &context
    );
    return true;
}
