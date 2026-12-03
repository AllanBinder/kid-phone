#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    MODE_A_WIDEBAND_LOOPBACK = 0,
    MODE_B_TELEPHONE_LOOPBACK,
    MODE_C_DIAL_TONE,
    MODE_D_SILENCE,
    MODE_TEST_COUNT,            /* A-D are the audio test modes (BOOT short press) */
    MODE_CALL = MODE_TEST_COUNT, /* SIP call: mic -> RTP, RTP -> earpiece */
    MODE_RINGBACK,              /* remote is ringing, no early media: local US ringback */
    MODE_SETUP_NEEDED,          /* WiFi up, Twilio not set up: US reorder (fast busy) */
    MODE_BUSY,                  /* a call just failed: US busy for APP_BUSY_TONE_MS */
    MODE_NO_WIFI,               /* no WiFi: slow quiet beep */
    MODE_PROMPT,                /* a spoken prompt (prompts.h), then the idle sound again */
    MODE_BEEP,                  /* secret message: one short beep (start, or time's up), then silence */
    MODE_SECRET,                /* secret message: recording the mic, earpiece silent (secret.h) */
    MODE_EMERGENCY,             /* emergency override reached: rising notes, then the call */
    MODE_RING,                  /* an incoming call rings: the ringer's warble, softly, in the earpiece */
    MODE_COUNT
} app_mode_t;

/* Effective audio mode, derived by main.c from the call state, WiFi state
 * and the test mode selection. Read by the audio task every block. */
app_mode_t app_mode_get(void);
const char *app_mode_name(app_mode_t m);
/* Short label for logs: "A".."D", "CALL", "RING", "SETUP", "BUSY", "NOWIFI", "PROMPT", "BEEP", "SECRET", "EMERG",
 * "INRING". */
const char *app_mode_short(app_mode_t m);

/* Last emergency override since boot (main.c, RAM only): false if none,
 * else the button's slot and how long ago it fired. Any task. */
bool app_emergency_last(int *slot, int64_t *ago_ms);

/* May an incoming call ring now (main.c, called by the SIP task)? 0 = yes;
 * otherwise the SIP status to refuse it with, and *why (for the log):
 * always 486 Busy Here (the call program then says "can't take a call right
 * now"; 480 would read as no answer): at bedtime (the same evaluation as
 * presses), while a bedtime is set but the clock has not synced (presses
 * fail open then, incoming calls fail closed), with no handset, or while a
 * prompt, a secret message, a test mode or the emergency call has the
 * phone. Any task. */
int app_incoming_check(const char **why);

/* Factory reset (main.c): stop any call, erase the config (NVS namespace and
 * the WiFi driver's copy), reboot into setup. Does not return. source is for
 * the log. Used by the setup page; the BOOT button has its own path that
 * waits for the button to be released before rebooting. */
void app_factory_reset(const char *source);
