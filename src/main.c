/*
 * Toddler phone: the button places a real phone call over SIP.
 *
 * ESP32-S3 is USB host (native port, GPIO 19/20) to a USB-C telephone
 * handset, and a SIP client over WiFi to a Twilio SIP Domain. Setup needs no
 * toolchain: WiFi over Improv Serial (browser flasher), then Twilio from the
 * phone's own web page (http://kidphone.local/). Up to CFG_MAX_CONTACTS contact
 * buttons, each with an optional LED, on pins the parent picks on the setup
 * page (pins.h; with none saved, buttons on GPIO 4-7 and lights on 15-18):
 *   idle, press i             call contact i (a spoken prompt, then a short
 *                             busy tone, if it is bedtime, the slot is empty
 *                             or the contact is outside their available hours)
 *   in a call, press any      hang up (CANCEL while ringing, BYE when answered)
 *   an incoming call rings    only the caller's own button answers (a number
 *                             from the extra incoming list has no button: any
 *                             button answers); the other buttons do nothing.
 *                             Presses within APP_ANSWER_GUARD_MS of the answer
 *                             are ignored, then any press hangs up as above.
 *   while a prompt plays, and APP_PRESS_COOLDOWN_MS after a call ends or
 *   fails, presses are ignored (button mashing)
 * A contact button acts once, on the press edge. Holding it does nothing
 * more and never repeats; the next action needs a release and a new press.
 * Secret messages (secret.h) change that per button, as the parent picks:
 *   long press                idle: a press shorter than APP_SECRET_HOLD_MS
 *                             calls on the release; holding it that long
 *                             starts a secret for that contact
 *   dedicated                 idle: a press starts a secret (no number)
 *   while recording           a press of the same button stops it
 * In a call every button still hangs up on the press edge.
 * Emergency override (off unless the parent sets a count, config_emergency_taps):
 *   the same button pressed that many times, each press within
 *   APP_EMERGENCY_GAP_MS of the last, calls that person even at bedtime or
 *   outside their hours: the emergency tone first, then the call. A run of
 *   presses hears its "can't call" prompt once, and the call a run starts
 *   is not hung up by the rest of that run.
 * The board's BOOT button (APP_BOOT_GPIO, out of a child's reach):
 *   idle, short press         cycle the stage 1 audio test modes A-D
 *   hold 10 s                 factory reset (erase config, reboot into setup);
 *                             the status LED warns from APP_BUTTON_LONG_MS on
 * The setup page can also factory reset (POST /api/factory_reset).
 * Console is UART0 (the board's COM port), shared with Improv Serial.
 */
#include <stdatomic.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_config.h"
#include "audio_engine.h"
#include "config_store.h"
#include "improv.h"
#include "contact_leds.h"
#include "modes.h"
#include "pins.h"
#include "prompts.h"
#include "ringer.h"
#include "rtp.h"
#include "schedule.h"
#include "secret.h"
#include "setup_server.h"
#include "sip.h"
#include "status_led.h"
#include "usb_audio.h"
#include "wifi.h"

static const char *TAG = "main";

/* Test mode chosen with BOOT short presses while idle, or -1 for the normal idle
 * sound (the status tone, see app_mode_get). */
static _Atomic int s_test_mode = -1;

/* Busy tone until then: after a failed call (APP_BUSY_TONE_MS) or a button
 * that cannot call (APP_SHORT_BUSY_MS), counted from the end of the prompt
 * that explains it. */
static _Atomic int64_t s_busy_until_ms;

/* Contact button presses are ignored until then (APP_PRESS_COOLDOWN_MS after a call
 * ends or fails). */
static _Atomic int64_t s_cooldown_until_ms;

/* Emergency tone until then (APP_EMERGENCY_TONE_MS once the override is
 * reached); the button task places the call when it ends. */
static _Atomic int64_t s_em_tone_until_ms;
/* Last override since boot, for the setup page: slot (-1 = none) and when. */
static _Atomic int s_em_last_slot = -1;
static _Atomic int64_t s_em_last_ms;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

bool app_emergency_last(int *slot, int64_t *ago_ms)
{
    const int s = atomic_load(&s_em_last_slot);
    if (s < 0) {
        return false;
    }
    *slot = s;
    *ago_ms = now_ms() - atomic_load(&s_em_last_ms);
    return true;
}

app_mode_t app_mode_get(void)
{
    call_state_t cs = sip_call_state();
    if (cs == CALL_INCOMING) {
        /* Ringing: a soft ring in the earpiece (the speaker ringer has its
         * own task). Answered and waiting for the ACK: already the call. */
        return sip_incoming_ringing() ? MODE_RING : MODE_CALL;
    }
    if (cs == CALL_RINGING && !rtp_media_received()) {
        return MODE_RINGBACK; /* Twilio sends 180 with no media: ring locally */
    }
    if (cs != CALL_IDLE) {
        return MODE_CALL;
    }
    /* Before the prompt: the tone cuts off a "can't call" prompt still
     * playing (the audio task drops it). */
    if (now_ms() < atomic_load(&s_em_tone_until_ms)) {
        return MODE_EMERGENCY;
    }
    if (prompt_active()) {
        return MODE_PROMPT;
    }
    const int sm = secret_audio_mode();
    if (sm >= 0) {
        return (app_mode_t)sm;
    }
    int t = atomic_load(&s_test_mode);
    if (t >= 0) {
        return (app_mode_t)t;
    }
#if APP_IDLE_DIAL_TONE
    /* Idle: the handset tells the status. Dial tone only when really ready. */
    if (!wifi_is_connected()) {
        return MODE_NO_WIFI;
    }
    if (now_ms() < atomic_load(&s_busy_until_ms)) {
        return MODE_BUSY;
    }
    if (!config_is_provisioned()) {
        return MODE_SETUP_NEEDED;
    }
    return MODE_C_DIAL_TONE;
#else
    /* Idle: silent (no hook switch yet). Only the busy tone that follows a
     * press or a failed call; the contact lights show the status. */
    if (now_ms() < atomic_load(&s_busy_until_ms)) {
        return MODE_BUSY;
    }
    return MODE_D_SILENCE;
#endif
}

const char *app_mode_name(app_mode_t m)
{
    switch (m) {
    case MODE_A_WIDEBAND_LOOPBACK: return "wideband loopback (mic -> earpiece)";
    case MODE_B_TELEPHONE_LOOPBACK: return "telephone loopback (8 kHz + G.711 mu-law)";
    case MODE_C_DIAL_TONE: return "US dial tone (350 + 440 Hz)";
    case MODE_D_SILENCE: return "silence";
    case MODE_CALL: return "call (mic -> RTP, RTP -> earpiece)";
    case MODE_RINGBACK: return "US ringback (440 + 480 Hz, 2 s on / 4 s off)";
    case MODE_SETUP_NEEDED: return "setup needed (reorder, 480 + 620 Hz, 250/250 ms)";
    case MODE_BUSY: return "busy (480 + 620 Hz, 500/500 ms)";
    case MODE_NO_WIFI: return "no WiFi (slow beep)";
    case MODE_PROMPT: return "spoken prompt";
    case MODE_BEEP: return "secret message beep";
    case MODE_SECRET: return "secret message recording (mic -> PSRAM)";
    case MODE_EMERGENCY: return "emergency tone (C5 E5 G5 C6, twice)";
    case MODE_RING: return "incoming call ring (soft warble, 2 s on / 4 s off)";
    default: return "?";
    }
}

const char *app_mode_short(app_mode_t m)
{
    static const char *k[] = {"A", "B", "C", "D", "CALL", "RING", "SETUP", "BUSY", "NOWIFI", "PROMPT", "BEEP", "SECRET", "EMERG", "INRING"};
    _Static_assert(sizeof(k) / sizeof(k[0]) == MODE_COUNT, "mode names out of sync");
    return (unsigned)m < MODE_COUNT ? k[m] : "?";
}

/* BOOT short press while idle: auto -> A -> B -> C -> D -> auto. */
static void cycle_test_mode(void)
{
    int t = atomic_load(&s_test_mode) + 1;
    if (t >= MODE_TEST_COUNT) {
        t = -1;
    }
    atomic_store(&s_test_mode, t);
    if (t < 0) {
        ESP_LOGI(TAG, "BOOT: test mode off, idle sound = %s", app_mode_name(app_mode_get()));
    } else {
        ESP_LOGI(TAG, "BOOT: test mode %s, %s", app_mode_short((app_mode_t)t), app_mode_name((app_mode_t)t));
    }
}

/* Tell the child what happened: a spoken prompt, then (busy_ms > 0) the
 * busy tone for busy_ms, then the normal idle sound (silence, or the status
 * tone with APP_IDLE_DIAL_TONE). */
static void feedback(prompt_id_t p, int busy_ms)
{
    atomic_store(&s_test_mode, -1);
    atomic_store(&s_busy_until_ms, busy_ms > 0 ? now_ms() + prompt_duration_ms(p) + busy_ms : 0);
    prompt_play(p);
}

/* What the phone says after a call attempt, from sip.c's classification
 * (sip_result_t kind). "" = the call went fine: nothing to say. */
static prompt_id_t prompt_for_result(const sip_result_t *r)
{
    static const struct {
        const char *kind;
        prompt_id_t prompt;
    } map[] = {
        {"timeup", PROMPT_TIME_UP},       {"busy", PROMPT_NO_ANSWER},       {"noanswer", PROMPT_NO_ANSWER},
        {"network", PROMPT_NO_WIFI},      {"setup", PROMPT_NOT_READY},      {"login", PROMPT_CANT_CALL},
        {"domain", PROMPT_CANT_CALL},     {"unreachable", PROMPT_CANT_CALL}, {"other", PROMPT_CANT_CALL},
    };
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (strcmp(r->kind, map[i].kind) == 0) {
            return map[i].prompt;
        }
    }
    return PROMPT_NONE;
}

/* Called from the button task: a new call result (button or setup page
 * call) starts the press cooldown and the prompt. A failed call is followed
 * by the busy tone as before. */
static void check_call_result(uint32_t *seen)
{
    uint32_t seq = sip_result_seq();
    if (seq == *seen) {
        return;
    }
    *seen = seq;
    sip_result_t r;
    sip_last_result(&r);
    atomic_store(&s_cooldown_until_ms, now_ms() + APP_PRESS_COOLDOWN_MS);
    prompt_id_t p = prompt_for_result(&r);
    /* An incoming call is never the phone failing to call: no busy tone,
     * and the only prompt is "Time's up" at the call length limit (sip.c
     * gives incoming calls no other kind that maps to a prompt). */
    bool busy = !r.incoming && (r.failed || strcmp(r.kind, "unreachable") == 0);
    if (p != PROMPT_NONE || busy) {
        ESP_LOGI(TAG, "call result \"%s\": prompt %s%s", r.kind, prompt_name(p), busy ? ", then busy tone" : "");
        feedback(p, busy ? APP_BUSY_TONE_MS : 0);
    }
}

/* Presses ignored while a prompt plays and during the cooldown (calls and
 * secrets alike). */
static bool press_blocked(int idx)
{
    if (prompt_active()) {
        ESP_LOGI(TAG, "BUTTON %d: ignored, prompt playing", idx);
        return true;
    }
    if (now_ms() < atomic_load(&s_cooldown_until_ms)) {
        ESP_LOGI(TAG, "BUTTON %d: ignored, cooldown after the last call or secret", idx);
        return true;
    }
    return false;
}

/*
 * Runs of presses (button task only). Every contact press edge outside a
 * secret goes through run_press() first. A press of the same button within
 * APP_EMERGENCY_GAP_MS of the one before continues the run; anything else
 * starts a new one. A run:
 *   - hears why it cannot call once (bedtime, outside their hours, ...);
 *     the rest of its presses are counted quietly, so a child pressing on
 *     never piles up prompts;
 *   - with the override on, reaching config_emergency_taps() presses calls
 *     past bedtime and the schedule (emergency_fire);
 *   - with the override on, a call it started (emergency or normal) is not
 *     hung up by the rest of the run, on any button: the child was told to
 *     keep pressing. A pause longer than the gap, then a press, hangs up.
 */
typedef enum {
    RUN_COUNTING = 0,
    RUN_CALLING, /* this run started a call: its later presses are ignored while it lasts */
    RUN_SPENT,   /* reached the count but could not call (no WiFi, not set up): quiet */
} run_state_t;

typedef struct {
    int slot;        /* button of the run, -1 = none */
    int count;       /* presses so far */
    int64_t last_ms; /* the last press of the run */
    int64_t call_ms; /* when the run asked for its call (RUN_CALLING) */
    bool told;       /* the run already heard its "can't call" prompt */
    run_state_t state;
} press_run_t;

static press_run_t s_run = {.slot = -1};
/* Slot to call once the emergency tone ends, -1 = none. Atomic: the SIP
 * task reads it too (app_incoming_check). It stays set after the call is
 * queued, until the SIP state leaves IDLE (or the start visibly failed), so
 * an incoming INVITE can never slip in between the request and the call. */
static _Atomic int s_em_call = -1;
/* When emergency_poll queued that call (0 = not yet), and the result seq
 * then: a new result with the phone still idle means the start failed. */
static int64_t s_em_sent_ms;
static uint32_t s_em_sent_seq;

/* Contact buttons live now (button task), for "any button answers". */
static int s_nbtn;
/* When a press answered an incoming call (APP_ANSWER_GUARD_MS). */
static int64_t s_answer_press_ms = -1000000;

/* Starts a call for the current run's slot: the run's presses that follow
 * are then ignored while the call lasts (override on only). */
static void run_calling(int idx)
{
    if (config_emergency_taps() > 0 && s_run.slot == idx) {
        s_run.state = RUN_CALLING;
        s_run.call_ms = now_ms();
    }
}

/* True if this press is part of a run that already started a call or is
 * spent, and must do nothing. Otherwise it is counted (or starts a run). */
static bool run_press(int idx)
{
    const int64_t now = now_ms();
    const bool quick = s_run.slot >= 0 && now - s_run.last_ms <= APP_EMERGENCY_GAP_MS;
    if (s_em_call >= 0) {
        s_run.last_ms = now; /* the tone is playing: nothing interrupts it */
        return true;
    }
    if (quick && s_run.state == RUN_CALLING) {
        /* The SIP task takes a moment to leave IDLE after the request. */
        const bool live = sip_call_state() != CALL_IDLE || now - s_run.call_ms < 1000;
        if (live) {
            s_run.last_ms = now;
            ESP_LOGI(TAG, "BUTTON %d: ignored, the call this run started is going", idx);
            return true;
        }
    }
    if (quick && s_run.state == RUN_SPENT && idx == s_run.slot) {
        s_run.last_ms = now;
        return true;
    }
    if (quick && idx == s_run.slot && s_run.state == RUN_COUNTING) {
        s_run.count++;
    } else {
        s_run = (press_run_t){.slot = idx, .count = 1};
    }
    s_run.last_ms = now;
    return false;
}

/* The run reached the override count. Only bedtime and the contact's hours
 * are overridden: with nothing to override this returns false and the press
 * goes the usual way (a call, or ignored during the cooldown). No WiFi or
 * Twilio not set up still fail with their prompt, once. */
static bool emergency_fire(int idx)
{
    cfg_contact_t c;
    if (!config_get_contact(idx, &c)) {
        return false; /* empty slot or secret button: nobody to call */
    }
    cfg_bedtime_t bed;
    bedtime_state_t bst;
    config_get_bedtime(&bed);
    schedule_bedtime_eval(&bed, &bst);
    sched_state_t st;
    schedule_eval(&c.sched, &st);
    if (!bst.active && st.available) {
        return false;
    }
    if (!wifi_is_connected() || !config_is_provisioned()) {
        ESP_LOGW(TAG, "BUTTON %d: emergency override after %d presses, but the phone cannot call", idx, s_run.count);
        s_run.state = RUN_SPENT;
        feedback(wifi_is_connected() ? PROMPT_NOT_READY : PROMPT_NO_WIFI, 0);
        return true;
    }
    ESP_LOGW(TAG, "BUTTON %d: EMERGENCY override after %d quick presses (%s): tone, then call %s", idx, s_run.count,
             bst.active ? "bedtime" : "outside their hours", c.name);
    atomic_store(&s_test_mode, -1);
    atomic_store(&s_busy_until_ms, 0);
    atomic_store(&s_em_tone_until_ms, now_ms() + APP_EMERGENCY_TONE_MS);
    atomic_store(&s_em_last_ms, now_ms());
    atomic_store(&s_em_last_slot, idx);
    s_em_call = idx;
    run_calling(idx);
    return true;
}

/* The tone has ended: place the emergency call (unless something else, a
 * test call from the setup page, got there first). */
static void emergency_poll(void)
{
    if (s_em_call < 0) {
        return;
    }
    const int64_t now = now_ms();
    if (s_em_sent_ms) {
        /* Queued: done once the SIP task has taken it (state left IDLE), or
         * the start failed (a new result, still idle; no WiFi, DNS), or as a
         * backstop after a few seconds. */
        if (sip_call_state() != CALL_IDLE || sip_result_seq() != s_em_sent_seq || now - s_em_sent_ms > 5000) {
            s_em_call = -1;
            s_em_sent_ms = 0;
        }
        return;
    }
    if (now < atomic_load(&s_em_tone_until_ms)) {
        return;
    }
    const int idx = s_em_call;
    if (sip_call_state() != CALL_IDLE || secret_active()) {
        ESP_LOGW(TAG, "BUTTON %d: emergency call not placed, the phone is busy", idx);
        s_em_call = -1;
        return;
    }
    s_run.call_ms = now;
    s_em_sent_seq = sip_result_seq();
    s_em_sent_ms = now;
    sip_call_contact(idx);
}

/* Every refusal is 486 Busy Here: the call program tells the caller "The
 * kid phone can't take a call right now" for busy, while 480 would read as
 * no-answer ("Nobody answered"), which is only true of a ring timeout. */
int app_incoming_check(const char **why)
{
    cfg_bedtime_t bed;
    bedtime_state_t bst;
    config_get_bedtime(&bed);
    schedule_bedtime_eval(&bed, &bst);
    if (bst.active) {
        *why = "bedtime";
        return 486;
    }
    /* Presses fail open before the clock syncs (a child must be able to
     * call out); an incoming call fails closed: it might be the middle of
     * the night, and the caller can try again. */
    if (bst.scheduled && !schedule_time_synced()) {
        *why = "bedtime set, clock not synced yet";
        return 486;
    }
    if (!usb_audio_handset_connected()) {
        *why = "no handset";
        return 486;
    }
    if (atomic_load(&s_test_mode) >= 0) {
        *why = "test mode";
        return 486;
    }
    if (prompt_active()) {
        *why = "prompt playing";
        return 486;
    }
    if (secret_active()) {
        *why = "secret message";
        return 486;
    }
    if (now_ms() < atomic_load(&s_em_tone_until_ms) || atomic_load(&s_em_call) >= 0) {
        *why = "emergency call starting";
        return 486;
    }
    return 0;
}

/* A press while an incoming call rings: the caller's own button answers
 * (any button for an extra number, or a slot with no button now); the
 * others do nothing. Not part of any run, so the answering press never
 * counts toward an emergency override, and a long-press button is not
 * armed by it. */
static void on_press_incoming(int idx)
{
    s_run.slot = -1;
    int slot = -1;
    char name[32] = "";
    if (!sip_incoming_ringing() || !sip_incoming_caller(&slot, name, sizeof(name))) {
        return; /* already answered (waiting for the ACK): nothing to do */
    }
    const bool any = slot < 0 || slot >= s_nbtn;
    if (!any && idx != slot) {
        ESP_LOGI(TAG, "BUTTON %d: ignored, %s is calling on button %d", idx, name, slot);
        return;
    }
    ESP_LOGI(TAG, "BUTTON %d: answer %s", idx, name);
    s_answer_press_ms = now_ms();
    atomic_store(&s_test_mode, -1);
    atomic_store(&s_busy_until_ms, 0);
    sip_call_answer();
}

/* A refusal: the prompt once per run, then quiet (see press_run_t). */
static void refuse(int idx, prompt_id_t p, int busy_ms)
{
    if (s_run.slot == idx) {
        s_run.told = true;
    }
    feedback(p, busy_ms);
}

static void on_press_idle(int idx)
{
    const bool run = s_run.slot == idx && s_run.state == RUN_COUNTING;
    const int need = config_emergency_taps();
    if (need > 0 && run && s_run.count >= need && emergency_fire(idx)) {
        return;
    }
    if (run && s_run.told) {
        ESP_LOGI(TAG, "BUTTON %d: press %d of a run, already told why not", idx, s_run.count);
        return;
    }
    if (press_blocked(idx)) {
        return;
    }
    /* Bedtime first: whatever else is wrong, the child only needs to hear
     * that it is sleep time. Off until the clock has synced. */
    cfg_bedtime_t bed;
    bedtime_state_t bst;
    config_get_bedtime(&bed);
    schedule_bedtime_eval(&bed, &bst);
    if (bst.active) {
        ESP_LOGI(TAG, "BUTTON %d: bedtime, busy tone", idx);
        refuse(idx, PROMPT_SLEEP_TIME, APP_SHORT_BUSY_MS);
        return;
    }
    if (!wifi_is_connected()) {
        ESP_LOGW(TAG, "BUTTON %d: no WiFi yet, cannot call", idx);
        refuse(idx, PROMPT_NO_WIFI, 0);
        return;
    }
    if (!config_is_provisioned()) {
        ESP_LOGW(TAG, "BUTTON %d: not set up yet, open http://%s.local/", idx, APP_HOSTNAME);
        refuse(idx, PROMPT_NOT_READY, 0);
        return;
    }
    cfg_contact_t c;
    if (!config_get_contact(idx, &c)) {
        ESP_LOGW(TAG, "BUTTON %d: no contact in this slot, busy tone", idx);
        refuse(idx, PROMPT_NOT_READY, APP_SHORT_BUSY_MS);
        return;
    }
    sched_state_t st;
    schedule_eval(&c.sched, &st);
    if (!st.available) {
        ESP_LOGI(TAG, "BUTTON %d: %s is outside their available hours, busy tone", idx, c.name);
        refuse(idx, PROMPT_UNAVAILABLE, APP_SHORT_BUSY_MS);
        return;
    }
    if (st.scheduled && !schedule_time_synced()) {
        ESP_LOGW(TAG, "BUTTON %d: clock not synced, calling without checking the schedule", idx);
    }
    ESP_LOGI(TAG, "BUTTON %d: call %s", idx, c.name);
    atomic_store(&s_test_mode, -1); /* back to the normal idle sound after the call */
    atomic_store(&s_busy_until_ms, 0);
    run_calling(idx);
    sip_call_contact(idx);
}

/* Start a secret message on slot idx (a dedicated button's press, or a
 * long-press button held long enough). Bedtime first, as for calls, unless
 * the parent allows secrets then. */
static void on_secret_idle(int idx)
{
    if (press_blocked(idx)) {
        return;
    }
    cfg_secret_opts_t o;
    config_secret_opts(&o);
    if (!o.bed_ok) {
        cfg_bedtime_t bed;
        bedtime_state_t bst;
        config_get_bedtime(&bed);
        schedule_bedtime_eval(&bed, &bst);
        if (bst.active) {
            ESP_LOGI(TAG, "BUTTON %d: secret at bedtime, busy tone", idx);
            feedback(PROMPT_SLEEP_TIME, APP_SHORT_BUSY_MS);
            return;
        }
    }
    atomic_store(&s_test_mode, -1);
    atomic_store(&s_busy_until_ms, 0);
    const secret_begin_t r = secret_begin(idx);
    switch (r) {
    case SECRET_STARTED:
        ESP_LOGI(TAG, "BUTTON %d: secret message", idx);
        break;
    case SECRET_NO_WIFI:
        ESP_LOGW(TAG, "BUTTON %d: no WiFi, no secret", idx);
        feedback(PROMPT_NO_WIFI, 0);
        break;
    case SECRET_NOT_SET_UP:
        ESP_LOGW(TAG, "BUTTON %d: secret messages not set up (email), open http://%s.local/", idx, APP_HOSTNAME);
        feedback(PROMPT_NOT_READY, APP_SHORT_BUSY_MS);
        break;
    default:
        /* Over the hourly cap, one still waiting to be sent, no handset, no
         * memory: the busy tone only. */
        ESP_LOGI(TAG, "BUTTON %d: no secret now (%d), busy tone", idx, (int)r);
        feedback(PROMPT_NONE, APP_SHORT_BUSY_MS);
        break;
    }
}

/* Stop any call and erase the config (NVS namespace plus the WiFi driver's
 * own copy). The caller reboots. */
static void factory_reset_erase(const char *source)
{
    ESP_LOGW(TAG, "FACTORY RESET (%s)", source);
    sip_call_hangup();
    config_factory_reset();
    esp_wifi_restore(); /* the WiFi driver keeps its own copy in NVS */
}

void app_factory_reset(const char *source)
{
    factory_reset_erase(source);
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
}

/* Debounced active-low input, polled every APP_BUTTON_POLL_MS. Returns +1 on
 * the press edge, -1 on the release edge, 0 otherwise. The level must be
 * stable for APP_BUTTON_DEBOUNCE_MS before it counts. */
typedef struct {
    int gpio;
    int stable;   /* debounced level, 1 = released */
    int last_raw;
    int same_ms;
    int held_ms;  /* since the press edge; kept after release = press length */
} button_t;

static int button_debounce(button_t *b)
{
    int raw = gpio_get_level(b->gpio);
    if (raw == b->last_raw) {
        if (b->same_ms < APP_BUTTON_DEBOUNCE_MS) {
            b->same_ms += APP_BUTTON_POLL_MS;
        }
    } else {
        b->same_ms = 0;
        b->last_raw = raw;
    }
    int edge = 0;
    if (b->same_ms >= APP_BUTTON_DEBOUNCE_MS && raw != b->stable) {
        b->stable = raw;
        edge = raw == 0 ? 1 : -1;
        if (edge == 1) {
            b->held_ms = 0;
        }
    }
    if (b->stable == 0) {
        b->held_ms += APP_BUTTON_POLL_MS;
    }
    return edge;
}

/*
 * Contact buttons. Secret mode off (the default, and every phone before
 * 0.6.0): one action per press, on the press edge. Idle: call that contact
 * (subject to the prompt / cooldown / schedule rules). In a call: hang up.
 * Holding does nothing more, and a held button never repeats: the next
 * action needs a release and a new press.
 *
 * Secret mode dedicated: idle, a press starts a secret. Long press: idle,
 * the press only arms the button; released before APP_SECRET_HOLD_MS it
 * calls, held that long it starts a secret (and the release then does
 * nothing). In every mode a press during a call hangs up, and a press while
 * a secret is going goes to secret_press() (stops the recording on its own
 * button, ignored on the others). Outside a secret every press edge is
 * counted in a run first (run_press), which may swallow it.
 */
static void contact_button_poll(int idx, button_t *b, uint8_t mode, bool *armed)
{
    const int edge = button_debounce(b);
    if (edge == -1) {
        if (*armed) {
            *armed = false;
            if (sip_call_state() == CALL_IDLE && !secret_active()) {
                on_press_idle(idx); /* long-press button, short press: call */
            }
        }
        return;
    }
    if (edge != 1) {
        if (*armed && b->stable == 0 && b->held_ms >= APP_SECRET_HOLD_MS) {
            *armed = false;
            s_run.slot = -1; /* a hold is not a quick press: the run is over */
            if (sip_call_state() == CALL_IDLE && !secret_active()) {
                on_secret_idle(idx);
            }
        }
        return;
    }
    *armed = false;
    /* One look at the call state for the whole press: read twice, an
     * INVITE arriving in between could turn "not ringing" into "a call to
     * hang up" and the press would decline the new call. */
    const call_state_t st = sip_call_state();
    if (st == CALL_INCOMING && sip_incoming_ringing()) {
        on_press_incoming(idx);
        return;
    }
    if (st != CALL_IDLE && now_ms() - s_answer_press_ms < APP_ANSWER_GUARD_MS) {
        s_run.slot = -1;
        ESP_LOGI(TAG, "BUTTON %d: ignored, the call was just answered", idx);
        return;
    }
    if (secret_active()) {
        s_run.slot = -1;
    } else if (run_press(idx)) {
        return; /* part of a run that started a call, or is spent */
    }
    if (st != CALL_IDLE) {
        ESP_LOGI(TAG, "BUTTON %d: hang up (state %s)", idx, sip_call_state_name(st));
        sip_call_hangup_press(); /* never declines a call that started ringing since */
    } else if (secret_active()) {
        secret_press(idx);
    } else if (mode == CFG_SECRET_DEDICATED) {
        on_secret_idle(idx);
    } else if (mode == CFG_SECRET_HOLD) {
        *armed = true; /* decided on the release or at the hold time */
    } else {
        on_press_idle(idx);
    }
}

/*
 * BOOT button (GPIO 0): parent-only, on the board. A short press (released
 * before APP_BUTTON_LONG_MS) while idle cycles the test modes. From
 * APP_BUTTON_LONG_MS on the status LED warns; at APP_FACTORY_RESET_MS the
 * config is erased, and the reboot waits for the release (a strapping pin
 * held low through a reset could start the ROM downloader).
 */
static void boot_button_poll(button_t *b)
{
    int edge = button_debounce(b);
    if (edge == -1) {
        status_led_reset_warning(false);
        if (b->held_ms < APP_BUTTON_LONG_MS && sip_call_state() == CALL_IDLE) {
            cycle_test_mode();
        }
        return;
    }
    if (b->stable != 0) {
        return;
    }
    status_led_reset_warning(b->held_ms >= APP_BUTTON_LONG_MS);
    if (b->held_ms < APP_FACTORY_RESET_MS) {
        return;
    }
    factory_reset_erase("BOOT button held");
    int waited = 0, released_ms = 0;
    while (released_ms < APP_BUTTON_DEBOUNCE_MS && waited < APP_BOOT_RELEASE_WAIT_MS) {
        released_ms = gpio_get_level(b->gpio) ? released_ms + APP_BUTTON_POLL_MS : 0;
        waited += APP_BUTTON_POLL_MS;
        vTaskDelay(pdMS_TO_TICKS(APP_BUTTON_POLL_MS));
    }
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
}

/* Contact buttons from the pins pins_apply() made live; slots whose button
 * pin changed (bit i of changed) start over. At boot they start released, as
 * before 0.5.0. A pin changed live starts from the level it reads now, so a
 * new pin that reads low (a button already held, a wiring mistake) needs a
 * release and a new press before it calls. */
static void load_buttons(button_t *btn, int *count, uint32_t changed, bool live)
{
    cfg_pins_t p;
    pins_applied(&p);
    for (int i = 0; i < CFG_MAX_CONTACTS; i++) {
        if (i >= p.count) {
            btn[i] = (button_t){.gpio = -1, .stable = 1, .last_raw = 1};
        } else if ((changed >> i) & 1) {
            const int level = live ? (gpio_get_level(p.button[i]) ? 1 : 0) : 1;
            btn[i] = (button_t){.gpio = p.button[i], .stable = level, .last_raw = level};
        }
    }
    *count = p.count;
}

static void button_task(void *arg)
{
    (void)arg;
    /* Slots up to CFG_MAX_CONTACTS: static, not on this small stack. */
    static button_t btn[CFG_MAX_CONTACTS];
    /* Secret mode per slot (config_slot_secret, reread on every config
     * change) and whether a long-press button is waiting for its release. */
    static uint8_t sec_mode[CFG_MAX_CONTACTS];
    static bool armed[CFG_MAX_CONTACTS];
    int nbtn = 0;
    load_buttons(btn, &nbtn, UINT32_MAX, false);
    s_nbtn = nbtn;
    for (int i = 0; i < CFG_MAX_CONTACTS; i++) {
        sec_mode[i] = config_slot_secret(i, NULL, 0);
    }
    uint32_t pins_gen = config_generation();
    int gen_poll = 0;
    /* BOOT: input only, never driven. The board has its own pull-up; the
     * internal one is the same direction and harmless. */
    const gpio_config_t boot_cfg = {
        .pin_bit_mask = 1ULL << APP_BOOT_GPIO,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&boot_cfg));
    button_t boot = {.gpio = APP_BOOT_GPIO, .stable = 1, .last_raw = 1};
    uint32_t result_seen = sip_result_seq();
    while (1) {
        check_call_result(&result_seen);
        /* Pins saved on the setup page: apply them live, every 100 ms at most. */
        if (++gen_poll >= 100 / APP_BUTTON_POLL_MS) {
            gen_poll = 0;
            const uint32_t g = config_generation();
            if (g != pins_gen) {
                pins_gen = g;
                cfg_pins_t want, live;
                config_get_pins(&want);
                pins_applied(&live);
                if (memcmp(&want, &live, sizeof(want)) != 0) {
                    ESP_LOGI(TAG, "pins changed on the setup page: applying");
                    const uint32_t changed = pins_apply(&want);
                    load_buttons(btn, &nbtn, changed, true);
                    s_nbtn = nbtn;
                    for (int i = 0; i < CFG_MAX_CONTACTS; i++) {
                        if ((changed >> i) & 1) {
                            armed[i] = false; /* that button starts over */
                        }
                    }
                }
                for (int i = 0; i < CFG_MAX_CONTACTS; i++) {
                    const uint8_t m = config_slot_secret(i, NULL, 0);
                    if (m != sec_mode[i]) {
                        sec_mode[i] = m;
                        armed[i] = false; /* a mode change mid-press: that press does nothing */
                    }
                }
            }
        }
        emergency_poll();
        if (secret_poll()) {
            atomic_store(&s_cooldown_until_ms, now_ms() + APP_PRESS_COOLDOWN_MS);
        }
        for (int i = 0; i < nbtn; i++) {
            contact_button_poll(i, &btn[i], sec_mode[i], &armed[i]);
        }
        boot_button_poll(&boot);
        vTaskDelay(pdMS_TO_TICKS(APP_BUTTON_POLL_MS));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "kid_phone: button i calls contact i");
    ESP_LOGI(TAG, "Buttons (to GND): press = call / hang up, holding does nothing (secret message buttons: "
                  "hold %d ms or press a dedicated one = record, press again = stop)", APP_SECRET_HOLD_MS);
    ESP_LOGI(TAG, "BOOT (GPIO %d): short press while idle = cycle test modes A-D, hold %d ms = factory reset",
             APP_BOOT_GPIO, APP_FACTORY_RESET_MS);

    config_store_init();
    /* Prompt language before anything can speak or call (sip.c sends it). */
    prompt_set_lang((prompt_lang_t)config_lang());
    /* Buttons and lights as saved (or the default wiring), before any task
     * reads them. Later changes are applied by the button task. */
    cfg_pins_t pins;
    config_get_pins(&pins);
    pins_apply(&pins);
    wifi_start();
    /* Before the setup page and the lights, which both ask it for state. */
    secret_start();
    improv_start();
    setup_server_start();
    status_led_start();
    schedule_start();
    contact_leds_start();
    sip_start();
    /* After sip_start: it follows sip_incoming_ringing(). */
    ringer_start();
    usb_audio_start();
    audio_engine_start();
    /* 4 KB: the secret steps (secret_begin, the queueing) run on it too. */
    xTaskCreatePinnedToCore(button_task, "button", 4096, NULL, 3, NULL, 0);
}
