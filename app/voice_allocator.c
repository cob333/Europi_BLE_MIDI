#include "app/voice_allocator.h"

#include <string.h>

static void voice_pool_unlink_slot(channel_voice_pool_t *pool, uint8_t slot) {
    active_voice_t *voice = &pool->voices[slot];
    uint8_t note = voice->note_number;
    uint8_t prev = pool->voice_prev[slot];
    uint8_t next = pool->voice_next[slot];

    if (prev != 0u) {
        pool->voice_next[(uint8_t) (prev - 1u)] = next;
    } else {
        pool->note_head[note] = next;
    }
    if (next != 0u) {
        pool->voice_prev[(uint8_t) (next - 1u)] = prev;
    }

    pool->voice_prev[slot] = 0u;
    pool->voice_next[slot] = 0u;
}

static void voice_pool_link_slot_head(channel_voice_pool_t *pool, uint8_t slot, uint8_t note_number) {
    uint8_t old_head = pool->note_head[note_number];
    uint8_t node = (uint8_t) (slot + 1u);

    pool->voice_prev[slot] = 0u;
    pool->voice_next[slot] = old_head;
    if (old_head != 0u) {
        pool->voice_prev[(uint8_t) (old_head - 1u)] = node;
    }
    pool->note_head[note_number] = node;
}

static channel_voice_pool_t *voice_allocator_pool(voice_allocator_t *allocator, uint8_t channel) {
    if (channel < 1u || channel > BLE_MIDI_CHANNEL_COUNT) {
        return NULL;
    }
    return &allocator->channels[channel - 1u];
}

static const channel_voice_pool_t *voice_allocator_pool_const(const voice_allocator_t *allocator, uint8_t channel) {
    if (channel < 1u || channel > BLE_MIDI_CHANNEL_COUNT) {
        return NULL;
    }
    return &allocator->channels[channel - 1u];
}

void voice_allocator_init(voice_allocator_t *allocator) {
    memset(allocator, 0, sizeof(*allocator));
}

void voice_allocator_rebuild_for_type(
    voice_allocator_t *allocator,
    const ble_midi_config_t *config,
    cv_output_type_t route_type
) {
    uint8_t channel;
    uint8_t route_index;
    uint8_t route_counts[BLE_MIDI_CHANNEL_COUNT];

    memset(route_counts, 0, sizeof(route_counts));

    for (channel = 0u; channel < BLE_MIDI_CHANNEL_COUNT; ++channel) {
        memset(&allocator->channels[channel], 0, sizeof(allocator->channels[channel]));
        allocator->channels[channel].usable_voice_count = 0u;
        allocator->channels[channel].next_order = 0u;
    }

    for (route_index = 0u; route_index < BLE_MIDI_CV_COUNT; ++route_index) {
        const cv_route_config_t *route = &config->routes[route_index];

        if (route->midi_channel < 1u || route->midi_channel > BLE_MIDI_CHANNEL_COUNT) {
            continue;
        }
        if (route->type == route_type) {
            route_counts[route->midi_channel - 1u]++;
        }
    }

    for (channel = 0u; channel < BLE_MIDI_CHANNEL_COUNT; ++channel) {
        channel_voice_pool_t *pool = &allocator->channels[channel];
        uint8_t count = route_counts[channel];

        if (count > BLE_MIDI_MAX_VOICES) {
            count = BLE_MIDI_MAX_VOICES;
        }
        pool->usable_voice_count = count;
    }
}

void voice_allocator_rebuild(voice_allocator_t *allocator, const ble_midi_config_t *config) {
    uint8_t channel;
    uint8_t route_index;
    uint8_t gate_counts[BLE_MIDI_CHANNEL_COUNT];
    uint8_t note_counts[BLE_MIDI_CHANNEL_COUNT];

    memset(gate_counts, 0, sizeof(gate_counts));
    memset(note_counts, 0, sizeof(note_counts));

    for (channel = 0u; channel < BLE_MIDI_CHANNEL_COUNT; ++channel) {
        memset(&allocator->channels[channel], 0, sizeof(allocator->channels[channel]));
        allocator->channels[channel].usable_voice_count = 0u;
        allocator->channels[channel].next_order = 0u;
    }

    for (route_index = 0u; route_index < BLE_MIDI_CV_COUNT; ++route_index) {
        const cv_route_config_t *route = &config->routes[route_index];

        if (route->midi_channel < 1u || route->midi_channel > BLE_MIDI_CHANNEL_COUNT) {
            continue;
        }
        if (route->type == CV_OUT_GATE) {
            gate_counts[route->midi_channel - 1u]++;
        } else if (route->type == CV_OUT_NOTE) {
            note_counts[route->midi_channel - 1u]++;
        }
    }

    for (channel = 0u; channel < BLE_MIDI_CHANNEL_COUNT; ++channel) {
        channel_voice_pool_t *pool = &allocator->channels[channel];
        uint8_t count = gate_counts[channel] > note_counts[channel] ? gate_counts[channel] : note_counts[channel];

        if (count > BLE_MIDI_MAX_VOICES) {
            count = BLE_MIDI_MAX_VOICES;
        }
        pool->usable_voice_count = count;
    }
}

voice_note_on_result_t voice_allocator_note_on(
    voice_allocator_t *allocator,
    uint8_t channel,
    uint8_t note_number,
    uint8_t velocity
) {
    voice_note_on_result_t result;
    channel_voice_pool_t *pool;
    int8_t slot = -1;
    uint8_t index;
    uint32_t oldest_order = 0u;
    int8_t oldest_slot = -1;

    result.slot = -1;
    result.stole_active_voice = false;

    pool = voice_allocator_pool(allocator, channel);
    if (pool == NULL || pool->usable_voice_count == 0u) {
        return result;
    }

    for (index = 0u; index < BLE_MIDI_MAX_VOICES; ++index) {
        if (index >= pool->usable_voice_count) {
            break;
        }
        if (!pool->voices[index].active) {
            slot = (int8_t) index;
            break;
        }
        if (oldest_slot < 0 || pool->voices[index].allocation_order < oldest_order) {
            oldest_order = pool->voices[index].allocation_order;
            oldest_slot = (int8_t) index;
        }
    }

    if (slot < 0) {
        slot = oldest_slot;
        result.stole_active_voice = true;
    }

    if (slot >= 0) {
        uint8_t slot_u8 = (uint8_t) slot;
        active_voice_t *voice = &pool->voices[slot_u8];

        if (voice->active) {
            voice_pool_unlink_slot(pool, slot_u8);
        }
        voice->active = 1u;
        voice->note_number = note_number;
        voice->velocity = velocity;
        voice->channel = channel;
        voice->allocation_order = pool->next_order++;
        voice_pool_link_slot_head(pool, slot_u8, note_number);
        result.slot = slot;
    }

    return result;
}

int8_t voice_allocator_note_off(
    voice_allocator_t *allocator,
    uint8_t channel,
    uint8_t note_number
) {
    channel_voice_pool_t *pool;
    uint8_t node;
    uint8_t slot;

    pool = voice_allocator_pool(allocator, channel);
    if (pool == NULL || pool->usable_voice_count == 0u) {
        return -1;
    }

    node = pool->note_head[note_number];
    if (node == 0u) {
        return -1;
    }

    slot = (uint8_t) (node - 1u);
    voice_pool_unlink_slot(pool, slot);
    memset(&pool->voices[slot], 0, sizeof(pool->voices[slot]));

    return (int8_t) slot;
}

const active_voice_t *voice_allocator_get_voice(
    const voice_allocator_t *allocator,
    uint8_t channel,
    uint8_t voice_index
) {
    const channel_voice_pool_t *pool = voice_allocator_pool_const(allocator, channel);

    if (pool == NULL || voice_index >= pool->usable_voice_count) {
        return NULL;
    }
    return &pool->voices[voice_index];
}
