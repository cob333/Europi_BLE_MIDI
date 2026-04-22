#include "app/clock_engine.h"

void clock_engine_init(clock_engine_t *engine) {
    engine->tick_mod_24 = 0u;
}

void clock_engine_reset(clock_engine_t *engine) {
    engine->tick_mod_24 = 0u;
}

uint8_t clock_engine_advance(clock_engine_t *engine) {
    uint8_t tick = engine->tick_mod_24;
    engine->tick_mod_24++;
    if (engine->tick_mod_24 >= 24u) {
        engine->tick_mod_24 = 0u;
    }
    return tick;
}

bool clock_engine_should_pulse(uint8_t tick_index, clock_ppq_t ppq) {
    switch (ppq) {
        case CLOCK_PPQ_2:
            return (tick_index % 12u) == 0u;
        case CLOCK_PPQ_4:
            return (tick_index % 6u) == 0u;
        default:
            return false;
    }
}
