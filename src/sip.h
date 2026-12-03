/*
 * Minimal SIP user agent over UDP: outbound calls, and incoming calls from
 * the parent's allowed list through a registration with the Twilio SIP
 * Domain.
 *
 * One task (core 0) owns the SIP socket, the call state machine, the
 * registration and all timers. Other tasks talk to it through
 * sip_call_contact() / sip_call_answer() / sip_call_hangup() (queued
 * commands) and read the state with sip_call_state().
 *
 *   IDLE --start--> CALLING --1xx--> RINGING --200--> IN_CALL
 *     ^                |                |                |
 *     |              4xx-6xx,         hangup:          hangup: BYE,
 *     |              timeout          CANCEL           or remote BYE
 *     |                |                |                |
 *     +----------------+---- ENDING <---+----------------+
 *
 * Incoming (we are the UAS):
 *
 *   IDLE --INVITE--> INCOMING (100, 180) --answer: 200, ACK--> IN_CALL
 *                       |
 *                    CANCEL (487), ring timeout (480), hangup (603): IDLE
 *
 * A new INVITE is only considered while registered (otherwise dropped
 * unanswered) and must carry the phone key in X-Kidphone-Key (403
 * otherwise, and always with no key stored): only the call program, which
 * has already checked the caller, knows it. A phone that can't take a call
 * now answers 486, so the caller hears "can't take a call right now".
 *
 * Registration runs beside the call state, on the same socket, so the NAT
 * mapping Twilio sends the INVITE through is the one the REGISTER opened.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    CALL_IDLE = 0,
    CALL_CALLING,  /* INVITE sent, no provisional response yet */
    CALL_RINGING,  /* 180/183 received (early media plays if the 183 had SDP) */
    CALL_IN_CALL,  /* 200 OK received and ACKed */
    CALL_ENDING,   /* CANCEL or BYE sent, waiting for the transaction to finish */
    CALL_INCOMING, /* an allowed caller's INVITE: ringing here (180 sent), or answered and waiting for the ACK */
} call_state_t;

/* Bind the SIP socket and start the SIP task. Call after wifi_start(). */
void sip_start(void);

/* Queue a call to contact idx (0..CFG_MAX_CONTACTS-1). Ignored unless idle. */
void sip_call_contact(int idx);

/* Queue a hang up: CANCEL while ringing, BYE in a call, 603 Decline for an
 * incoming call still ringing. For the setup page and factory reset. */
void sip_call_hangup(void);

/* Queue a hang up from a button press: the same, except that it never
 * declines an incoming call still ringing (ignored then). A press seen just
 * as one call ended must not refuse the next call that came in. */
void sip_call_hangup_press(void);

/* Queue answering the incoming call (200 OK). Ignored unless an incoming
 * call is ringing. */
void sip_call_answer(void);

call_state_t sip_call_state(void);

/* Contact index of the current call attempt, -1 when idle (and during an
 * incoming call from an "extra" caller, who has no button). */
int sip_call_contact_index(void);

/* True while an incoming call rings here (CALL_INCOMING, not answered yet):
 * the ringer, the earpiece ring and the ringing lights follow it. */
bool sip_incoming_ringing(void);

/* The caller of the current incoming call (ringing or talking). Returns
 * false when there is none. *slot gets the contact slot whose number called
 * (only that button answers), or -1 for a number from the extra incoming
 * list (no button: any button answers). name (may be NULL) gets the name the
 * parent gave that number. */
bool sip_incoming_caller(int *slot, char *name, size_t name_len);

/* Registration with the Twilio SIP Domain (for incoming calls). */
typedef enum {
    SIP_REG_OFF = 0,     /* not wanted: no WiFi, not set up, or no incoming caller allowed */
    SIP_REG_REGISTERING, /* REGISTER sent (first one, refresh or retry) */
    SIP_REG_REGISTERED,  /* binding live at Twilio, refreshed before it expires */
    SIP_REG_FAILED,      /* the last attempt failed, retrying after a back-off */
} sip_reg_state_t;

sip_reg_state_t sip_reg_state(void);
const char *sip_reg_state_name(sip_reg_state_t s);

/* Last registration outcome for the setup page: SIP status of the last
 * final response to a REGISTER (0 = none yet or no response), and a short
 * technical reason ("" while registered). Any task. */
int sip_reg_last_code(void);
void sip_reg_last_error(char *out, size_t len);

/* Outcome of the most recent call attempt (seq bumps on every new result). */
typedef struct {
    uint32_t seq;
    bool failed;          /* never connected: SIP error final, no response, DNS, no WiFi, not set up */
    int code;             /* SIP status of the failing final response, 0 if none */
    bool answered;
    bool remote_hangup;   /* the far end (or Twilio) sent the BYE */
    uint32_t talk_ms;     /* answer to hang up */
    int contact;          /* contact index of the call (-1: an incoming call from an extra number) */
    bool incoming;        /* someone called the phone (never "failed", never a "can't call" prompt) */
    char caller[32];      /* incoming: the caller's name, "" for outbound calls */
    char reason[64];      /* technical, for logs */
    /* Plain-language explanation for the setup page, "" if the call went fine:
     *   kind "login"       403 after we sent credentials, or 401/407 twice
     *   kind "domain"      404 (SIP domain unknown)
     *   kind "unreachable" Twilio answered, then hung up within APP_SHORT_CALL_MS
     *   kind "busy"        480 / 486 / 600 / 603
     *   kind "network"     DNS, no WiFi, no response
     *   kind "setup"       not set up, or no number on that button
     *   kind "timeup"      the phone hung up at the call length limit
     *   kind "noanswer"    the phone gave up ringing (APP_SIP_RING_TIMEOUT_MS)
     *   kind "other"       any other failure
     * Incoming calls only use:
     *   kind "timeup"      the phone hung up at the call length limit
     *   kind "missed"      the caller gave up, or nobody answered in time
     *   ""                 answered, ended by either side */
    char kind[12];
    char message[160];
} sip_result_t;

void sip_last_result(sip_result_t *out);

/* seq of the latest result (cheap to poll; main reacts to a change). */
uint32_t sip_result_seq(void);
const char *sip_call_state_name(call_state_t s);
