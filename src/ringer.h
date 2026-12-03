/*
 * Ringer for incoming calls: a bare speaker switched by an NPN transistor
 * from one GPIO (config_ringer_gpio, -1 = none), a square wave from LEDC.
 *
 *   GPIO -> 1k -> NPN base, 10k from the base to GND; speaker (8 ohm,
 *   small) from 5 V to the collector, emitter to GND, a flyback diode
 *   across the speaker.
 *
 * The 10k keeps the transistor off while the pin floats (boot, flashing,
 * a reset): the firmware only drives the pin LOW once it runs, and without
 * the resistor the speaker can buzz or sit at DC until then.
 *
 * A classic electronic warble (APP_RING_F1_HZ / APP_RING_F2_HZ) in the US
 * cadence, 2 s on / 4 s off, while sip_incoming_ringing(). Loudness from
 * config_ring_volume() (0..100) through the duty cycle. Whenever it is
 * silent the pin is held LOW, so the transistor is off and no DC flows
 * through the speaker. The pin is the one pins_apply() made live
 * (pins_applied().ringer), followed every pass, so a pin moved on the setup
 * page rings without a restart.
 *
 * The earpiece rings too (audio mode MODE_RING, main.c), so a phone without
 * a speaker still rings.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Start the ringer task. Call after config_store_init() and sip_start(). */
void ringer_start(void);

/* Ring the speaker for ms (from the top of a burst) whatever the call
 * state, for a setup page test button. 0 stops a test early. Any task. */
void ringer_test(uint32_t ms);

/* True while the speaker sounds (a burst of an incoming call or a test). */
bool ringer_sounding(void);
