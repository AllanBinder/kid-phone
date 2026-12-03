#include "sip.h"

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"
#include "mbedtls/md5.h"

#include "app_config.h"
#include "config_store.h"
#include "modes.h"
#include "prompts.h"
#include "rtp.h"
#include "wifi.h"

static const char *TAG = "sip";

#define RX_BUF_BYTES    3072
#define MAX_HDRS        48
#define MAX_ROUTES      4
#define URI_MAX         256
#define ALLOW_METHODS   "INVITE, ACK, CANCEL, BYE, OPTIONS"

/* ---------------------------------------------------------------------------
 * Small string helpers
 * ------------------------------------------------------------------------- */

typedef struct {
    char *b;
    size_t cap;
    size_t len;
    bool overflow;
} sb_t;

static void sb_init(sb_t *s, char *buf, size_t cap)
{
    s->b = buf;
    s->cap = cap;
    s->len = 0;
    s->overflow = false;
    buf[0] = '\0';
}

static void sb_printf(sb_t *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void sb_printf(sb_t *s, const char *fmt, ...)
{
    if (s->overflow) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(s->b + s->len, s->cap - s->len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= s->cap - s->len) {
        s->overflow = true;
        s->b[s->len] = '\0';
        return;
    }
    s->len += (size_t)n;
}

/* Bounded copy of n bytes (or up to NUL) into out, always terminated. */
static void copy_n(char *out, size_t out_len, const char *src, size_t n)
{
    if (out_len == 0) {
        return;
    }
    size_t i = 0;
    for (; i < n && i + 1 < out_len && src[i]; i++) {
        out[i] = src[i];
    }
    out[i] = '\0';
}

static void rand_hex(char *out, size_t nbytes)
{
    static const char hx[] = "0123456789abcdef";
    for (size_t i = 0; i < nbytes; i++) {
        uint8_t v = (uint8_t)esp_random();
        out[2 * i] = hx[v >> 4];
        out[2 * i + 1] = hx[v & 15];
    }
    out[2 * nbytes] = '\0';
}

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

/* ---------------------------------------------------------------------------
 * Logging: first line always at INFO, full message at INFO or DEBUG.
 * Authorization values and the phone key are redacted, the destination
 * number is masked.
 * ------------------------------------------------------------------------- */

/* SIP account and destination of the current call, copied from
 * config_store at call start (provisioning may change them at runtime). */
static char s_domain[96];
static char s_user[33];
static char s_pass[65];
static char s_dest[20];

static void mask_line(char *line)
{
    const char *d = s_dest;
    if (d[0] == '+') {
        d++;
    }
    size_t dl = strlen(d);
    if (dl <= 4) {
        return;
    }
    char *p = line;
    while ((p = strstr(p, d)) != NULL) {
        memset(p, '*', dl - 4);
        p += dl;
    }
}

static void redact_line(char *line)
{
    static const char *k_secret_hdrs[] = {"Authorization:", "Proxy-Authorization:", APP_SIP_KEY_HEADER ":"};
    for (size_t i = 0; i < sizeof(k_secret_hdrs) / sizeof(k_secret_hdrs[0]); i++) {
        size_t n = strlen(k_secret_hdrs[i]);
        if (strncasecmp(line, k_secret_hdrs[i], n) == 0) {
            strcpy(line + n, " <redacted>");
            return;
        }
    }
    /* The key as a URI header parameter (X-Kidphone-Key=...), should Twilio
     * ever echo the <Sip> URI in a header: the value is starred out. */
    static const char k_key_param[] = APP_SIP_KEY_HEADER "=";
    const size_t kn = sizeof(k_key_param) - 1;
    for (char *p = line; *p; p++) {
        if (strncasecmp(p, k_key_param, kn) == 0) {
            p += kn;
            while (*p && !strchr(";&>, ", *p)) {
                *p++ = '*';
            }
            if (!*p) {
                break;
            }
        }
    }
}

static void log_msg(const char *dir, const char *buf, size_t len, bool dump, const char *note)
{
    char line[320];
    size_t pos = 0;
    bool first = true;
    while (pos < len) {
        size_t e = pos;
        while (e < len && buf[e] != '\n') {
            e++;
        }
        size_t l = e - pos;
        if (l > 0 && buf[pos + l - 1] == '\r') {
            l--;
        }
        copy_n(line, sizeof(line), buf + pos, l);
        if (l >= sizeof(line)) {
            strcpy(line + sizeof(line) - 4, "...");
        }
        redact_line(line);
        mask_line(line);
        if (first) {
            ESP_LOGI(TAG, "SIP %s %s%s", dir, line, note ? note : "");
            first = false;
            if (!dump) {
                return;
            }
        } else if (APP_SIP_LOG_FULL) {
            ESP_LOGI(TAG, "    %s", line);
        } else {
            ESP_LOGD(TAG, "    %s", line);
        }
        pos = e + 1;
    }
}

/* ---------------------------------------------------------------------------
 * Message parsing (destructive, in place)
 * ------------------------------------------------------------------------- */

typedef struct {
    const char *name;
    const char *value;
} hdr_t;

typedef struct {
    bool is_req;
    const char *method; /* request */
    const char *ruri;
    int code;           /* response */
    const char *reason;
    hdr_t h[MAX_HDRS];
    int nh;
    const char *body;
    size_t body_len;
} msg_t;

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') {
        s++;
    }
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) {
        *--e = '\0';
    }
    return s;
}

/* Find header #idx by full name or single-letter compact form (0 for none). */
static const char *hdr_get(const msg_t *m, const char *name, char compact, int idx)
{
    for (int i = 0; i < m->nh; i++) {
        const char *n = m->h[i].name;
        bool match = strcasecmp(n, name) == 0 ||
                     (compact && n[0] && !n[1] && tolower((unsigned char)n[0]) == compact);
        if (match && idx-- == 0) {
            return m->h[i].value;
        }
    }
    return NULL;
}

static bool parse_msg(char *buf, size_t len, msg_t *m)
{
    memset(m, 0, sizeof(*m));
    buf[len] = '\0';

    char *hend = strstr(buf, "\r\n\r\n");
    size_t sep = 4;
    if (!hend) {
        hend = strstr(buf, "\n\n");
        sep = 2;
    }
    char *body = NULL;
    if (hend) {
        *hend = '\0';
        body = hend + sep;
    }

    char *save = NULL;
    char *line = strtok_r(buf, "\n", &save);
    if (!line) {
        return false;
    }
    line = trim(line);
    if (strncmp(line, "SIP/2.0 ", 8) == 0) {
        m->is_req = false;
        m->code = atoi(line + 8);
        char *r = strchr(line + 8, ' ');
        m->reason = r ? r + 1 : "";
        if (m->code < 100 || m->code > 699) {
            return false;
        }
    } else {
        m->is_req = true;
        char *sp = strchr(line, ' ');
        if (!sp) {
            return false;
        }
        *sp = '\0';
        m->method = line;
        m->ruri = sp + 1;
        char *sp2 = strchr(sp + 1, ' ');
        if (sp2) {
            *sp2 = '\0';
        }
    }

    while ((line = strtok_r(NULL, "\n", &save)) != NULL && m->nh < MAX_HDRS) {
        if (line[0] == ' ' || line[0] == '\t') {
            continue; /* folded continuation line: not supported, skipped */
        }
        char *colon = strchr(line, ':');
        if (!colon) {
            continue;
        }
        *colon = '\0';
        m->h[m->nh].name = trim(line);
        m->h[m->nh].value = trim(colon + 1);
        m->nh++;
    }

    if (body) {
        size_t avail = len - (size_t)(body - buf);
        const char *cl = hdr_get(m, "Content-Length", 'l', 0);
        size_t want = cl ? (size_t)atoi(cl) : avail;
        m->body = body;
        m->body_len = want < avail ? want : avail;
    }
    return true;
}

/* Length of the first element of a comma-joined header value. */
static size_t elem_len(const char *v)
{
    size_t n = 0;
    bool in_q = false, in_a = false;
    while (v[n]) {
        char c = v[n];
        if (c == '"') {
            in_q = !in_q;
        } else if (!in_q && c == '<') {
            in_a = true;
        } else if (!in_q && c == '>') {
            in_a = false;
        } else if (!in_q && !in_a && c == ',') {
            break;
        }
        n++;
    }
    return n;
}

/* First element of a possibly comma-joined header value (e.g. the top Via). */
static void first_elem(const char *v, char *out, size_t out_len)
{
    copy_n(out, out_len, v, elem_len(v));
}

/*
 * ;name=value parameter of a header (outside any <...>). Returns true if the
 * parameter is present (out gets "" for a flag parameter like ;lr).
 */
static bool param_get(const char *v, const char *name, char *out, size_t out_len)
{
    const char *gt = strchr(v, '>');
    const char *p = gt ? gt : v;
    size_t nl = strlen(name);
    while ((p = strchr(p, ';')) != NULL) {
        p++;
        while (*p == ' ') {
            p++;
        }
        if (strncasecmp(p, name, nl) == 0 && (p[nl] == '=' || p[nl] == ';' || p[nl] == '\0' ||
                                              p[nl] == ',' || p[nl] == ' ')) {
            size_t n = 0;
            if (p[nl] == '=') {
                const char *s = p + nl + 1;
                if (*s == '"') {
                    s++;
                    while (s[n] && s[n] != '"') {
                        n++;
                    }
                } else {
                    while (s[n] && s[n] != ';' && s[n] != ',' && s[n] != ' ' && s[n] != '>') {
                        n++;
                    }
                }
                copy_n(out, out_len, s, n);
            } else if (out_len) {
                out[0] = '\0';
            }
            return true;
        }
    }
    return false;
}

/* URI of a name-addr ("<sip:...>;params") or addr-spec ("sip:...;params"). */
static void uri_of(const char *v, char *out, size_t out_len)
{
    const char *lt = strchr(v, '<');
    if (lt) {
        const char *gt = strchr(lt, '>');
        copy_n(out, out_len, lt + 1, gt ? (size_t)(gt - lt - 1) : strlen(lt + 1));
        return;
    }
    size_t n = 0;
    while (v[n] && v[n] != ';' && v[n] != ' ' && v[n] != ',') {
        n++;
    }
    copy_n(out, out_len, v, n);
}

/* key="value" or key=token inside a Digest challenge. */
static bool auth_param(const char *v, const char *key, char *out, size_t out_len)
{
    const char *p = v;
    if (strncasecmp(p, "Digest", 6) == 0) {
        p += 6;
    }
    size_t kl = strlen(key);
    while (*p) {
        while (*p == ' ' || *p == ',' || *p == '\t') {
            p++;
        }
        const char *k = p;
        while (*p && *p != '=' && *p != ',') {
            p++;
        }
        size_t this_kl = (size_t)(p - k);
        while (this_kl && k[this_kl - 1] == ' ') {
            this_kl--;
        }
        if (*p != '=') {
            continue;
        }
        p++;
        while (*p == ' ') {
            p++;
        }
        const char *val;
        size_t vl = 0;
        if (*p == '"') {
            val = ++p;
            while (p[vl] && p[vl] != '"') {
                vl++;
            }
            p += vl;
            if (*p == '"') {
                p++;
            }
        } else {
            val = p;
            while (p[vl] && p[vl] != ',' && p[vl] != ' ') {
                vl++;
            }
            p += vl;
        }
        if (this_kl == kl && strncasecmp(k, key, kl) == 0) {
            copy_n(out, out_len, val, vl);
            return true;
        }
    }
    return false;
}

/* ---------------------------------------------------------------------------
 * State
 * ------------------------------------------------------------------------- */

/* Calls the phone ends on its own timers (anything else: END_NORMAL).
 * END_NETWORK: the WiFi went away or the phone moved to another network
 * (new local IP), so the call's addresses are dead. */
typedef enum { END_NORMAL = 0, END_TIME_LIMIT, END_RING_TIMEOUT, END_NETWORK } end_kind_t;

/* CMD_START + n = call contact n (0..CFG_MAX_CONTACTS-1). CMD_HANGUP may
 * decline a ringing incoming call (setup page, factory reset); CMD_PRESS_HANGUP
 * (a button) never does: a press queued while the last call was ending must
 * not refuse a new call that came in meanwhile, and a child never declines. */
typedef enum { CMD_HANGUP = 0, CMD_ANSWER = 1, CMD_PRESS_HANGUP = 2, CMD_START = 3 } cmd_t;

typedef struct {
    bool valid;
    bool proxy;          /* 407 (Proxy-Authorization) vs 401 (Authorization) */
    char realm[96];
    char nonce[160];
    char opaque[160];
    bool qop_auth;
    uint32_t nc;
} auth_t;

typedef struct {
    bool active;
    bool uas;                 /* an incoming call: the far end sent the INVITE */
    char call_id[128];
    char local_tag[12];
    char from_hdr[256];       /* our side with local_tag: <sip:user@domain>;tag=..., or the incoming INVITE's To + tag */
    char to_hdr[160];         /* <sip:number@domain>, no tag */
    char ruri[128];
    auth_t auth;
    int auth_tries;
    int bye_auth_tries;
    bool hangup_pending;      /* user hung up: CANCEL or BYE as soon as possible */
    char sdp_sess[16];
    int64_t call_start_ms;

    /* INVITE client transaction */
    uint32_t cseq;
    char inv_branch[40];
    char inv_msg[2048];
    int inv_len;
    int64_t inv_start_ms, inv_next_ms;
    uint32_t inv_interval;
    bool inv_provisional;
    int inv_final;            /* 0 until a final response */
    char ack_msg[1024];       /* last ACK, resent on a retransmitted final */
    int ack_len;

    /* dialog */
    char dlg_to_hdr[256];     /* far side with its tag: To of the 200 OK, or From of the incoming INVITE */
    char remote_target[URI_MAX];
    char route[MAX_ROUTES][URI_MAX];
    int n_route;
    uint32_t local_cseq;
    int64_t keepalive_ms;
    int64_t ending_deadline_ms;

    /* non-INVITE client transaction (BYE or CANCEL) */
    bool nit_active;
    char nit_method[8];
    char nit_branch[40];
    uint32_t nit_cseq;
    char nit_msg[1536];
    int nit_len;
    int64_t nit_start_ms, nit_next_ms;
    uint32_t nit_interval;

    /* outcome, recorded by end_call() */
    end_kind_t end_kind;      /* the phone itself ended it on a limit */
    bool failed;              /* never connected: error final, Timer B */
    int fail_code;            /* SIP status of the failing final, 0 if none */
    bool remote_bye;
    int64_t answer_ms;        /* 0 until answered */
    int64_t max_call_ms;      /* hang up this long after the answer */

    /* network watch */
    int64_t net_check_ms;     /* next check */
    int64_t net_down_ms;      /* WiFi down since, 0 = up */

    /* incoming call: INVITE server transaction. Responses are rebuilt from
     * these copies of the INVITE (the 200 comes later, from a button). */
    char uas_via[768];        /* every Via line of the INVITE, "Via: ...\r\n" each, in order */
    uint32_t uas_cseq;        /* CSeq number of the INVITE */
    char uas_msg[2048];       /* the last 180 or 200, resent on an INVITE retransmission */
    int uas_len;
    bool uas_answered;        /* 200 sent */
    bool uas_acked;           /* ACK for the 200 received */
    int64_t uas_ok_start_ms, uas_ok_next_ms; /* 200 retransmission (Timer G style), until the ACK */
    uint32_t uas_ok_interval;
    char offer_ip[16];        /* media address from the INVITE's SDP offer, "" if none */
    uint16_t offer_port;
} call_t;

/* Non-2xx final we sent to an incoming INVITE (487 after CANCEL, 480 ring
 * timeout, 603 decline). The call itself is over, but the final is resent
 * until the ACK (RFC 3261 Timer G / H) and a retransmitted INVITE of that
 * call gets it again instead of ringing a second time. */
typedef struct {
    bool active;
    char call_id[128];
    char msg[1536];
    int len;
    struct sockaddr_in to;
    int64_t start_ms, next_ms;
    uint32_t interval;
} uas_final_t;

/* Registration (incoming calls): its own non-INVITE client transaction,
 * Call-ID (kept for the whole boot, RFC 3261 10.2.4), CSeq and challenge. */
typedef struct {
    bool busy;                /* a REGISTER transaction is running */
    bool unreg;               /* that transaction is the Expires: 0 one */
    bool bound;               /* Twilio holds our binding (200 to a REGISTER with Expires > 0) */
    char call_id[64];
    char tag[12];
    uint32_t cseq;
    auth_t auth;
    int auth_tries;
    char branch[40];
    char msg[1536];
    int len;
    int64_t start_ms, next_ms;
    uint32_t interval;
    struct sockaddr_in server; /* registrar address, kept for refreshes and keepalives */
    char local_ip[16];        /* local address the binding was made from */
    char contact_ip[16];      /* public address and port in the Contact we registered */
    uint16_t contact_port;
    /* A Contact registered earlier that is wrong now (the private address
     * the first REGISTER carried before the NAT address was known): listed
     * with ;expires=0 in the next REGISTER, so Twilio drops it instead of
     * keeping it beside the right one until it expires. "" = none. */
    char stale_ip[16];
    uint16_t stale_port;
    bool stale_sent;          /* the REGISTER in flight lists it */
    char domain[96], user[33]; /* the account it was made for */
    uint32_t expires_req;     /* what we ask for (raised by a 423's Min-Expires) */
    int64_t refresh_ms;       /* next refresh (registered), or next retry (failed) */
    uint32_t backoff_ms;
    int64_t keepalive_ms;
    int64_t check_ms;         /* next look at WiFi, IP and config */
    uint32_t cfg_gen;
} reg_t;

static call_t C;
static uas_final_t F;
static reg_t R;
static QueueHandle_t s_cmd_q;
static _Atomic int s_state = CALL_IDLE;
static int s_sock = -1;
static struct sockaddr_in s_server;
static char s_local_ip[16];
static char s_pub_ip[16];     /* NAT public address learned from Via received= */
static uint16_t s_pub_port;   /* and rport= */
static char s_nat_local[16];  /* local address s_pub_ip / s_pub_port were learned from, "" = none */
static char s_rx[RX_BUF_BYTES + 1];

/* Result of the last call, read by main (prompt, busy tone) and the setup page. */
static portMUX_TYPE s_res_mux = portMUX_INITIALIZER_UNLOCKED;
static sip_result_t s_result;
static _Atomic uint32_t s_result_seq;

static _Atomic int s_contact = -1;
/* Name of the incoming caller (under s_res_mux). */
static char s_in_name[32];

static _Atomic int s_reg_state = SIP_REG_OFF;
static _Atomic int s_reg_code;
static char s_reg_err[64];    /* under s_res_mux */

/* Map where and how a call failed to a parent-facing explanation. A 403 is
 * only a login problem if it answers an INVITE that carried our credentials:
 * Twilio rejects a wrong password with 403 after digest auth (seen on
 * 2026-10-10 when two credential lists held the same username). Geo
 * permission and trial-account blocks happen behind the Function, which has
 * already answered the SIP leg, so they show up as a very short call. */
static void classify(sip_result_t *r, bool auth_sent, end_kind_t end)
{
    const char *kind = "", *msg = "";
    if (r->incoming) {
        /* Someone called the phone: nothing here is the phone failing to
         * call out, so no "can't call" kinds (main says nothing for these,
         * except "Time's up" at the call length limit). */
        if (end == END_TIME_LIMIT) {
            kind = "timeup";
            msg = "The call reached the time limit, so the phone hung up.";
        } else if (!r->answered) {
            kind = "missed";
            snprintf(r->message, sizeof(r->message), "Missed call from %s.", r->caller[0] ? r->caller : "an allowed number");
            strlcpy(r->kind, kind, sizeof(r->kind));
            return;
        }
        strlcpy(r->kind, kind, sizeof(r->kind));
        strlcpy(r->message, msg, sizeof(r->message));
        return;
    }
    if (end == END_TIME_LIMIT) {
        kind = "timeup";
        msg = "The call reached the time limit, so the phone hung up.";
    } else if (end == END_RING_TIMEOUT && !r->answered) {
        kind = "noanswer";
        msg = "Nobody answered.";
    } else if (end == END_NETWORK) {
        kind = "network";
        msg = "The WiFi connection dropped, so the call ended. Check the WiFi and the internet connection.";
    } else if (r->failed) {
        switch (r->code) {
        case 0:
            if (strstr(r->reason, "not set up")) {
                kind = "setup";
                msg = "The phone is not connected to Twilio yet. Finish setup first.";
            } else if (strstr(r->reason, "no number")) {
                kind = "setup";
                msg = "Nobody is set up on this button.";
            } else {
                kind = "network";
                msg = "The phone could not reach Twilio. Check the WiFi and the internet connection.";
            }
            break;
        case 401:
        case 407:
            kind = "login";
            msg = "Twilio rejected the phone's login. Run setup again.";
            break;
        case 403:
            if (auth_sent) {
                kind = "login";
                msg = "Twilio rejected the phone's login. Run setup again.";
            } else {
                kind = "other";
                msg = "Twilio refused the call.";
            }
            break;
        case 404:
            kind = "domain";
            msg = "Twilio did not find the phone's setup (SIP domain). Run setup again.";
            break;
        case 480:
        case 486:
        case 600:
        case 603:
            kind = "busy";
            msg = "No answer or busy.";
            break;
        default:
            kind = "other";
            msg = "The call did not go through.";
            break;
        }
    } else if (r->answered && r->remote_hangup && r->talk_ms < APP_SHORT_CALL_MS) {
        kind = "unreachable";
        msg = "Twilio could not reach this number. Check Geo permissions for that country, and on a trial "
              "account only verified numbers can be called.";
    }
    strlcpy(r->kind, kind, sizeof(r->kind));
    strlcpy(r->message, msg, sizeof(r->message));
}

static void record_result(bool failed, int code, bool answered, bool remote, uint32_t talk_ms, const char *why,
                          bool auth_sent, end_kind_t end, bool incoming)
{
    sip_result_t r = {0};
    r.failed = failed && !incoming;
    r.code = code;
    r.answered = answered;
    r.remote_hangup = remote;
    r.talk_ms = talk_ms;
    r.contact = atomic_load(&s_contact);
    r.incoming = incoming;
    if (incoming) {
        portENTER_CRITICAL(&s_res_mux);
        strlcpy(r.caller, s_in_name, sizeof(r.caller));
        portEXIT_CRITICAL(&s_res_mux);
    }
    strlcpy(r.reason, why, sizeof(r.reason));
    classify(&r, auth_sent, end);
    if (r.message[0]) {
        ESP_LOGW(TAG, "%s result: %s (%s%s%d)", incoming ? "incoming call" : "call", r.message, why,
                 code ? ", SIP " : ", code ", code);
    }
    portENTER_CRITICAL(&s_res_mux);
    r.seq = s_result.seq + 1;
    s_result = r;
    portEXIT_CRITICAL(&s_res_mux);
    atomic_store(&s_result_seq, r.seq);
}

int sip_call_contact_index(void)
{
    return sip_call_state() == CALL_IDLE ? -1 : atomic_load(&s_contact);
}

/* Set by the SIP task when an incoming call starts and ends. */
static _Atomic bool s_in_call;     /* the current call is incoming */
static _Atomic bool s_in_ringing;  /* ... and rings (not answered yet) */

bool sip_incoming_ringing(void)
{
    return atomic_load(&s_in_ringing) && sip_call_state() == CALL_INCOMING;
}

bool sip_incoming_caller(int *slot, char *name, size_t name_len)
{
    if (!atomic_load(&s_in_call) || sip_call_state() == CALL_IDLE) {
        return false;
    }
    if (slot) {
        *slot = atomic_load(&s_contact);
    }
    if (name && name_len) {
        portENTER_CRITICAL(&s_res_mux);
        strlcpy(name, s_in_name, name_len);
        portEXIT_CRITICAL(&s_res_mux);
    }
    return true;
}

sip_reg_state_t sip_reg_state(void)
{
    return (sip_reg_state_t)atomic_load(&s_reg_state);
}

const char *sip_reg_state_name(sip_reg_state_t s)
{
    switch (s) {
    case SIP_REG_OFF: return "OFF";
    case SIP_REG_REGISTERING: return "REGISTERING";
    case SIP_REG_REGISTERED: return "REGISTERED";
    case SIP_REG_FAILED: return "FAILED";
    default: return "?";
    }
}

int sip_reg_last_code(void)
{
    return atomic_load(&s_reg_code);
}

void sip_reg_last_error(char *out, size_t len)
{
    if (!len) {
        return;
    }
    portENTER_CRITICAL(&s_res_mux);
    strlcpy(out, s_reg_err, len);
    portEXIT_CRITICAL(&s_res_mux);
}

static void set_reg_state(sip_reg_state_t st, int code, const char *err)
{
    const sip_reg_state_t old = sip_reg_state();
    atomic_store(&s_reg_code, code);
    portENTER_CRITICAL(&s_res_mux);
    strlcpy(s_reg_err, err ? err : "", sizeof(s_reg_err));
    portEXIT_CRITICAL(&s_res_mux);
    if (old != st) {
        atomic_store(&s_reg_state, st);
        ESP_LOGI(TAG, "REG STATE %s -> %s%s%s", sip_reg_state_name(old), sip_reg_state_name(st), err && err[0] ? ": " : "",
                 err ? err : "");
    }
}

void sip_last_result(sip_result_t *out)
{
    portENTER_CRITICAL(&s_res_mux);
    *out = s_result;
    portEXIT_CRITICAL(&s_res_mux);
}

uint32_t sip_result_seq(void)
{
    return atomic_load(&s_result_seq);
}

const char *sip_call_state_name(call_state_t s)
{
    switch (s) {
    case CALL_IDLE: return "IDLE";
    case CALL_CALLING: return "CALLING";
    case CALL_RINGING: return "RINGING";
    case CALL_IN_CALL: return "IN_CALL";
    case CALL_ENDING: return "ENDING";
    case CALL_INCOMING: return "INCOMING";
    default: return "?";
    }
}

call_state_t sip_call_state(void)
{
    return (call_state_t)atomic_load(&s_state);
}

static void set_state(call_state_t s, const char *why)
{
    call_state_t old = sip_call_state();
    if (old == s) {
        return;
    }
    atomic_store(&s_state, s);
    ESP_LOGI(TAG, "CALL STATE %s -> %s (%s)", sip_call_state_name(old), sip_call_state_name(s), why);
}

void sip_call_contact(int idx)
{
    if (idx < 0 || idx >= CFG_MAX_CONTACTS) {
        idx = 0;
    }
    cmd_t c = (cmd_t)(CMD_START + idx);
    if (s_cmd_q) {
        xQueueSend(s_cmd_q, &c, 0);
    }
}

void sip_call_hangup(void)
{
    cmd_t c = CMD_HANGUP;
    if (s_cmd_q) {
        xQueueSend(s_cmd_q, &c, 0);
    }
}

void sip_call_hangup_press(void)
{
    cmd_t c = CMD_PRESS_HANGUP;
    if (s_cmd_q) {
        xQueueSend(s_cmd_q, &c, 0);
    }
}

void sip_call_answer(void)
{
    cmd_t c = CMD_ANSWER;
    if (s_cmd_q) {
        xQueueSend(s_cmd_q, &c, 0);
    }
}

/* ---------------------------------------------------------------------------
 * Sending
 * ------------------------------------------------------------------------- */

static void send_to(const char *buf, int len, const struct sockaddr_in *to, bool dump, const char *note)
{
    log_msg(">>", buf, (size_t)len, dump, note);
    if (sendto(s_sock, buf, (size_t)len, 0, (const struct sockaddr *)to, sizeof(*to)) != len) {
        ESP_LOGW(TAG, "sendto failed: errno %d", errno);
    }
}

static void md5_hex(const char *s, char out[33])
{
    static const char hx[] = "0123456789abcdef";
    uint8_t d[16];
    mbedtls_md5((const unsigned char *)s, strlen(s), d);
    for (int i = 0; i < 16; i++) {
        out[2 * i] = hx[d[i] >> 4];
        out[2 * i + 1] = hx[d[i] & 15];
    }
    out[32] = '\0';
}

/* Append an Authorization / Proxy-Authorization line for method + uri,
 * answering challenge a (the call's, or the registration's own) as user
 * (the call's s_user, or the account the registration was made for). */
static void add_auth(sb_t *s, auth_t *a, const char *user, const char *method, const char *uri)
{
    char tmp[512], ha1[33], ha2[33], resp[33], cnonce[17];

    snprintf(tmp, sizeof(tmp), "%s:%s:%s", user, a->realm, s_pass);
    md5_hex(tmp, ha1);
    memset(tmp, 0, sizeof(tmp));
    snprintf(tmp, sizeof(tmp), "%s:%s", method, uri);
    md5_hex(tmp, ha2);
    if (a->qop_auth) {
        a->nc++;
        rand_hex(cnonce, 8);
        snprintf(tmp, sizeof(tmp), "%s:%s:%08" PRIx32 ":%s:auth:%s", ha1, a->nonce, a->nc, cnonce, ha2);
    } else {
        snprintf(tmp, sizeof(tmp), "%s:%s:%s", ha1, a->nonce, ha2);
    }
    md5_hex(tmp, resp);

    sb_printf(s, "%s: Digest username=\"%s\", realm=\"%s\", nonce=\"%s\", uri=\"%s\", response=\"%s\", algorithm=MD5",
              a->proxy ? "Proxy-Authorization" : "Authorization", user, a->realm, a->nonce, uri, resp);
    if (a->opaque[0]) {
        sb_printf(s, ", opaque=\"%s\"", a->opaque);
    }
    if (a->qop_auth) {
        sb_printf(s, ", qop=auth, nc=%08" PRIx32 ", cnonce=\"%s\"", a->nc, cnonce);
    }
    sb_printf(s, "\r\n");
}

/* Parse the challenge of a 401/407 into a. Returns false if unusable. */
static bool take_challenge(const msg_t *m, auth_t *a, bool *stale)
{
    bool proxy = m->code == 407;
    const char *v = hdr_get(m, proxy ? "Proxy-Authenticate" : "WWW-Authenticate", 0, 0);
    *stale = false;
    if (!v || strncasecmp(v, "Digest", 6) != 0) {
        ESP_LOGE(TAG, "%d without a Digest challenge", m->code);
        return false;
    }
    char alg[24] = "", qop[48] = "", st[8] = "", nonce[sizeof(a->nonce)] = "";
    auth_param(v, "algorithm", alg, sizeof(alg));
    if (alg[0] && strcasecmp(alg, "MD5") != 0) {
        ESP_LOGE(TAG, "unsupported digest algorithm %s", alg);
        return false;
    }
    if (!auth_param(v, "nonce", nonce, sizeof(nonce))) {
        ESP_LOGE(TAG, "challenge without nonce");
        return false;
    }
    if (auth_param(v, "stale", st, sizeof(st))) {
        *stale = strcasecmp(st, "true") == 0;
    }
    if (strcmp(nonce, a->nonce) != 0) {
        a->nc = 0;
    }
    strcpy(a->nonce, nonce);
    a->proxy = proxy;
    a->realm[0] = a->opaque[0] = '\0';
    auth_param(v, "realm", a->realm, sizeof(a->realm));
    auth_param(v, "opaque", a->opaque, sizeof(a->opaque));
    a->qop_auth = false;
    if (auth_param(v, "qop", qop, sizeof(qop))) {
        /* qop is a list, e.g. "auth,auth-int": look for the plain "auth" token. */
        char *save = NULL;
        for (char *t = strtok_r(qop, ", ", &save); t; t = strtok_r(NULL, ", ", &save)) {
            if (strcasecmp(t, "auth") == 0) {
                a->qop_auth = true;
            }
        }
        if (!a->qop_auth) {
            ESP_LOGW(TAG, "challenge offers qop without plain auth, trying without qop");
        }
    }
    a->valid = true;
    ESP_LOGI(TAG, "%s challenge: realm \"%s\", qop %s%s", proxy ? "proxy" : "www", a->realm,
             a->qop_auth ? "auth" : "none", *stale ? ", stale nonce" : "");
    return true;
}

static void build_sdp(char *out, size_t cap)
{
    sb_t s;
    sb_init(&s, out, cap);
    sb_printf(&s,
              "v=0\r\n"
              "o=- %s 1 IN IP4 %s\r\n"
              "s=kid_phone\r\n"
              "c=IN IP4 %s\r\n"
              "t=0 0\r\n"
              "m=audio %u RTP/AVP 0 101\r\n"
              "a=rtpmap:0 PCMU/8000\r\n"
              "a=rtpmap:101 telephone-event/8000\r\n"
              "a=fmtp:101 0-15\r\n"
              "a=ptime:20\r\n"
              "a=sendrecv\r\n",
              C.sdp_sess, s_pub_ip, s_pub_ip, rtp_local_port());
}

static void via_line(sb_t *s, const char *branch)
{
    sb_printf(s, "Via: SIP/2.0/UDP %s:%d;branch=%s;rport\r\n", s_local_ip, APP_SIP_LOCAL_PORT, branch);
}

static void contact_line(sb_t *s)
{
    sb_printf(s, "Contact: <sip:%s@%s:%u>\r\n", s_user, s_pub_ip, s_pub_port);
}

/* New INVITE transaction: fresh branch, current CSeq, auth if challenged. */
static void send_invite(void)
{
    char sdp[512];
    build_sdp(sdp, sizeof(sdp));

    char rnd[17];
    rand_hex(rnd, 8);
    snprintf(C.inv_branch, sizeof(C.inv_branch), "z9hG4bK%s", rnd);

    sb_t s;
    sb_init(&s, C.inv_msg, sizeof(C.inv_msg));
    sb_printf(&s, "INVITE %s SIP/2.0\r\n", C.ruri);
    via_line(&s, C.inv_branch);
    sb_printf(&s, "Max-Forwards: 70\r\n");
    sb_printf(&s, "From: %s\r\n", C.from_hdr);
    sb_printf(&s, "To: %s\r\n", C.to_hdr);
    sb_printf(&s, "Call-ID: %s\r\n", C.call_id);
    sb_printf(&s, "CSeq: %" PRIu32 " INVITE\r\n", C.cseq);
    contact_line(&s);
    if (C.auth.valid) {
        add_auth(&s, &C.auth, s_user, "INVITE", C.ruri);
    }
    sb_printf(&s, "Allow: " ALLOW_METHODS "\r\n");
    sb_printf(&s, "User-Agent: " APP_SIP_USER_AGENT "\r\n");
    /* The Twilio Function speaks its no-answer sentence in this language. */
    sb_printf(&s, APP_SIP_LANG_HEADER ": %s\r\n", prompt_lang_code(prompt_lang()));
    /* ...and rings the other phone this many seconds (call program 5+). */
    sb_printf(&s, APP_SIP_RING_HEADER ": %u\r\n", (unsigned)config_ring_seconds());
    sb_printf(&s, "Content-Type: application/sdp\r\n");
    sb_printf(&s, "Content-Length: %u\r\n\r\n%s", (unsigned)strlen(sdp), sdp);
    if (s.overflow) {
        ESP_LOGE(TAG, "INVITE too large for buffer");
    }
    C.inv_len = (int)s.len;
    C.inv_provisional = false;
    C.inv_final = 0;
    C.inv_start_ms = now_ms();
    C.inv_interval = APP_SIP_T1_MS;
    C.inv_next_ms = C.inv_start_ms + C.inv_interval;
    send_to(C.inv_msg, C.inv_len, &s_server, true, NULL);
}

/* ACK for a non-2xx final: same branch as the INVITE, To from the response. */
static void send_ack_non2xx(const msg_t *m)
{
    const char *to = hdr_get(m, "To", 't', 0);
    sb_t s;
    sb_init(&s, C.ack_msg, sizeof(C.ack_msg));
    sb_printf(&s, "ACK %s SIP/2.0\r\n", C.ruri);
    via_line(&s, C.inv_branch);
    sb_printf(&s, "Max-Forwards: 70\r\n");
    sb_printf(&s, "From: %s\r\n", C.from_hdr);
    sb_printf(&s, "To: %s\r\n", to ? to : C.to_hdr);
    sb_printf(&s, "Call-ID: %s\r\n", C.call_id);
    sb_printf(&s, "CSeq: %" PRIu32 " ACK\r\n", C.cseq);
    sb_printf(&s, "User-Agent: " APP_SIP_USER_AGENT "\r\n");
    sb_printf(&s, "Content-Length: 0\r\n\r\n");
    C.ack_len = (int)s.len;
    send_to(C.ack_msg, C.ack_len, &s_server, true, NULL);
}

static void route_lines(sb_t *s)
{
    for (int i = 0; i < C.n_route; i++) {
        sb_printf(s, "Route: %s\r\n", C.route[i]);
    }
}

/* ACK for a 2xx: its own transaction (new branch), to the remote target. */
static void send_ack_2xx(void)
{
    char rnd[17], branch[40];
    rand_hex(rnd, 8);
    snprintf(branch, sizeof(branch), "z9hG4bK%s", rnd);
    sb_t s;
    sb_init(&s, C.ack_msg, sizeof(C.ack_msg));
    sb_printf(&s, "ACK %s SIP/2.0\r\n", C.remote_target);
    via_line(&s, branch);
    sb_printf(&s, "Max-Forwards: 70\r\n");
    route_lines(&s);
    sb_printf(&s, "From: %s\r\n", C.from_hdr);
    sb_printf(&s, "To: %s\r\n", C.dlg_to_hdr);
    sb_printf(&s, "Call-ID: %s\r\n", C.call_id);
    sb_printf(&s, "CSeq: %" PRIu32 " ACK\r\n", C.cseq);
    contact_line(&s);
    sb_printf(&s, "User-Agent: " APP_SIP_USER_AGENT "\r\n");
    sb_printf(&s, "Content-Length: 0\r\n\r\n");
    C.ack_len = (int)s.len;
    send_to(C.ack_msg, C.ack_len, &s_server, true, NULL);
}

static void nit_begin(const char *method)
{
    copy_n(C.nit_method, sizeof(C.nit_method), method, strlen(method));
    C.nit_active = true;
    C.nit_start_ms = now_ms();
    C.nit_interval = APP_SIP_T1_MS;
    C.nit_next_ms = C.nit_start_ms + C.nit_interval;
    send_to(C.nit_msg, C.nit_len, &s_server, true, NULL);
}

/* CANCEL: same branch, Request-URI, From, To and CSeq number as the INVITE. */
static void start_cancel(void)
{
    C.hangup_pending = true;
    copy_n(C.nit_branch, sizeof(C.nit_branch), C.inv_branch, sizeof(C.inv_branch));
    C.nit_cseq = C.cseq;
    sb_t s;
    sb_init(&s, C.nit_msg, sizeof(C.nit_msg));
    sb_printf(&s, "CANCEL %s SIP/2.0\r\n", C.ruri);
    via_line(&s, C.nit_branch);
    sb_printf(&s, "Max-Forwards: 70\r\n");
    sb_printf(&s, "From: %s\r\n", C.from_hdr);
    sb_printf(&s, "To: %s\r\n", C.to_hdr);
    sb_printf(&s, "Call-ID: %s\r\n", C.call_id);
    sb_printf(&s, "CSeq: %" PRIu32 " CANCEL\r\n", C.cseq);
    sb_printf(&s, "User-Agent: " APP_SIP_USER_AGENT "\r\n");
    sb_printf(&s, "Content-Length: 0\r\n\r\n");
    C.nit_len = (int)s.len;
    C.ending_deadline_ms = now_ms() + APP_SIP_TIMEOUT_MS;
    nit_begin("CANCEL");
}

/* BYE: in-dialog, next CSeq, auth only after the BYE itself was challenged. */
static void start_bye(void)
{
    C.hangup_pending = true;
    char rnd[17];
    rand_hex(rnd, 8);
    snprintf(C.nit_branch, sizeof(C.nit_branch), "z9hG4bK%s", rnd);
    C.nit_cseq = ++C.local_cseq;
    sb_t s;
    sb_init(&s, C.nit_msg, sizeof(C.nit_msg));
    sb_printf(&s, "BYE %s SIP/2.0\r\n", C.remote_target);
    via_line(&s, C.nit_branch);
    sb_printf(&s, "Max-Forwards: 70\r\n");
    route_lines(&s);
    sb_printf(&s, "From: %s\r\n", C.from_hdr);
    sb_printf(&s, "To: %s\r\n", C.dlg_to_hdr);
    sb_printf(&s, "Call-ID: %s\r\n", C.call_id);
    sb_printf(&s, "CSeq: %" PRIu32 " BYE\r\n", C.nit_cseq);
    if (C.bye_auth_tries > 0 && C.auth.valid) {
        add_auth(&s, &C.auth, s_user, "BYE", C.remote_target);
    }
    sb_printf(&s, "User-Agent: " APP_SIP_USER_AGENT "\r\n");
    sb_printf(&s, "Content-Length: 0\r\n\r\n");
    C.nit_len = (int)s.len;
    nit_begin("BYE");
}

/* Response to an incoming request: echo Via (all), From, To, Call-ID, CSeq.
 * A To without a tag gets to_tag (the incoming call's own tag, so a 200 to
 * its CANCEL matches the INVITE's responses), or a random one if NULL. */
static void respond_tag(const msg_t *m, int code, const char *reason, const char *extra, const char *body,
                        const struct sockaddr_in *to, const char *to_tag)
{
    char out[2048];
    sb_t s;
    sb_init(&s, out, sizeof(out));
    sb_printf(&s, "SIP/2.0 %d %s\r\n", code, reason);
    const char *v;
    for (int i = 0; (v = hdr_get(m, "Via", 'v', i)) != NULL; i++) {
        sb_printf(&s, "Via: %s\r\n", v);
    }
    if ((v = hdr_get(m, "From", 'f', 0)) != NULL) {
        sb_printf(&s, "From: %s\r\n", v);
    }
    if ((v = hdr_get(m, "To", 't', 0)) != NULL) {
        char tag[64];
        if (param_get(v, "tag", tag, sizeof(tag))) {
            sb_printf(&s, "To: %s\r\n", v);
        } else {
            /* Out-of-dialog request: add a To tag of our own. */
            if (to_tag) {
                strlcpy(tag, to_tag, sizeof(tag));
            } else {
                rand_hex(tag, 4);
            }
            sb_printf(&s, "To: %s;tag=%s\r\n", v, tag);
        }
    }
    if ((v = hdr_get(m, "Call-ID", 'i', 0)) != NULL) {
        sb_printf(&s, "Call-ID: %s\r\n", v);
    }
    if ((v = hdr_get(m, "CSeq", 0, 0)) != NULL) {
        sb_printf(&s, "CSeq: %s\r\n", v);
    }
    if (extra) {
        sb_printf(&s, "%s", extra);
    }
    sb_printf(&s, "User-Agent: " APP_SIP_USER_AGENT "\r\n");
    if (body) {
        sb_printf(&s, "Content-Type: application/sdp\r\nContent-Length: %u\r\n\r\n%s", (unsigned)strlen(body), body);
    } else {
        sb_printf(&s, "Content-Length: 0\r\n\r\n");
    }
    send_to(out, (int)s.len, to, true, NULL);
}

static void respond(const msg_t *m, int code, const char *reason, const char *extra, const char *body,
                    const struct sockaddr_in *to)
{
    respond_tag(m, code, reason, extra, body, to, NULL);
}

/* ---------------------------------------------------------------------------
 * Call control
 * ------------------------------------------------------------------------- */

static void end_call(const char *why)
{
    int64_t now = now_ms();
    record_result(C.failed, C.fail_code, C.answer_ms != 0, C.remote_bye,
                  C.answer_ms ? (uint32_t)(now - C.answer_ms) : 0, why, C.auth_tries > 0, C.end_kind, C.uas);
    rtp_session_end();
    C.active = false;
    C.nit_active = false;
    C.hangup_pending = false;
    atomic_store(&s_in_ringing, false);
    set_state(CALL_IDLE, why);
    atomic_store(&s_in_call, false);
}

/* DNS lookup of s_domain into out (blocks the SIP task for the lookup). */
static bool resolve_server(struct sockaddr_in *out)
{
    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM};
    struct addrinfo *res = NULL;
    char port[8];
    snprintf(port, sizeof(port), "%d", APP_SIP_SERVER_PORT);
    int err = getaddrinfo(s_domain, port, &hints, &res);
    if (err != 0 || !res) {
        ESP_LOGE(TAG, "DNS lookup of %s failed (%d)", s_domain, err);
        if (res) {
            freeaddrinfo(res);
        }
        return false;
    }
    memcpy(out, res->ai_addr, sizeof(*out));
    freeaddrinfo(res);
    char sip_ip[16];
    inet_ntoa_r(out->sin_addr, sip_ip, sizeof(sip_ip));
    ESP_LOGI(TAG, "SIP server %s -> %s:%d, local %s:%d", s_domain, sip_ip, APP_SIP_SERVER_PORT, s_local_ip,
             APP_SIP_LOCAL_PORT);
    return true;
}

/* The NAT address belongs to the local address it was learned from: on any
 * other (new network, new DHCP lease) forget it and use the local one until
 * a response's Via says otherwise. */
static void nat_reset_if_moved(void)
{
    if (strcmp(s_nat_local, s_local_ip) != 0) {
        strcpy(s_pub_ip, s_local_ip);
        s_pub_port = APP_SIP_LOCAL_PORT;
        s_nat_local[0] = '\0';
    }
}

/* A call that could not even start (no WiFi, not set up, DNS). */
static void start_failed(const char *why)
{
    ESP_LOGW(TAG, "%s", why);
    record_result(true, 0, false, false, 0, why, false, END_NORMAL, false);
}

static void start_call(int contact)
{
    /* The whole config is several KB (CFG_MAX_CONTACTS slots): heap, not stack. */
    app_cfg_t *cfg = malloc(sizeof(app_cfg_t));
    if (!cfg) {
        atomic_store(&s_contact, contact);
        start_failed("out of memory, cannot call");
        return;
    }
    config_get(cfg);
    strlcpy(s_domain, cfg->sip_domain, sizeof(s_domain));
    strlcpy(s_user, cfg->sip_user, sizeof(s_user));
    strlcpy(s_pass, cfg->sip_pass, sizeof(s_pass));
    strlcpy(s_dest, cfg->contacts[contact].number, sizeof(s_dest));
    bool ready = cfg->provisioned;
    const unsigned max_min = cfg->max_call_min;
    config_wipe(cfg);
    free(cfg);
    atomic_store(&s_contact, contact);

    if (!ready || !s_dest[0]) {
        start_failed(!ready ? "not set up yet, cannot call" : "no number for this contact");
        return;
    }
    const char *num = s_dest;
    size_t nl = strlen(num);
    if (!wifi_is_connected() || !wifi_get_ip(s_local_ip, sizeof(s_local_ip))) {
        start_failed("no WiFi, cannot call");
        return;
    }
    ESP_LOGI(TAG, "calling ...%s as %s@%s", nl > 4 ? num + nl - 4 : num, s_user, s_domain);

    /* Registered: call through the registrar address, the one the NAT
     * mapping and the keepalives already go to (and no DNS wait). */
    if (R.bound && strcmp(R.domain, s_domain) == 0 && strcmp(R.local_ip, s_local_ip) == 0) {
        s_server = R.server;
        char sip_ip[16];
        inet_ntoa_r(s_server.sin_addr, sip_ip, sizeof(sip_ip));
        ESP_LOGI(TAG, "SIP server %s (registrar) %s:%d, local %s:%d", s_domain, sip_ip, APP_SIP_SERVER_PORT, s_local_ip,
                 APP_SIP_LOCAL_PORT);
    } else if (!resolve_server(&s_server)) {
        start_failed("DNS lookup of the SIP domain failed");
        return;
    }

    memset(&C, 0, sizeof(C));
    atomic_store(&s_in_call, false);
    atomic_store(&s_in_ringing, false);
    char rnd[17];
    rand_hex(rnd, 8);
    snprintf(C.call_id, sizeof(C.call_id), "%s@%s", rnd, s_local_ip);
    rand_hex(C.local_tag, 4);
    snprintf(C.from_hdr, sizeof(C.from_hdr), "<sip:%s@%s>;tag=%s", s_user, s_domain, C.local_tag);
    snprintf(C.ruri, sizeof(C.ruri), "sip:%s@%s", s_dest, s_domain);
    snprintf(C.to_hdr, sizeof(C.to_hdr), "<%s>", C.ruri);
    snprintf(C.sdp_sess, sizeof(C.sdp_sess), "%" PRIu32, esp_random() % 1000000000u);
    C.cseq = 1 + esp_random() % 1000;
    C.active = true;
    C.call_start_ms = now_ms();
    C.max_call_ms = (int64_t)max_min * 60000;

    /* The public address learned on this local address (by the
     * registration or an earlier call) still holds; otherwise assume no NAT
     * until a response tells us otherwise. */
    nat_reset_if_moved();

    rtp_session_begin();
    char why[24];
    snprintf(why, sizeof(why), "contact %d", contact);
    set_state(CALL_CALLING, why);
    send_invite();
}

static void uas_hangup(const char *why);

static void hangup(const char *why)
{
    switch (sip_call_state()) {
    case CALL_INCOMING:
        uas_hangup(why);
        return;
    case CALL_CALLING:
        if (C.inv_provisional) {
            start_cancel();
        } else {
            /* RFC 3261: no CANCEL before a provisional response. Send it when
             * one arrives; Timer B ends the call if nothing ever does. */
            C.hangup_pending = true;
            ESP_LOGI(TAG, "no response yet, CANCEL will follow the first provisional");
        }
        break;
    case CALL_RINGING:
        start_cancel();
        break;
    case CALL_IN_CALL:
        start_bye();
        break;
    default:
        return;
    }
    rtp_session_end();
    set_state(CALL_ENDING, why);
}

/* Media address of an SDP body in m. Returns false (logged) if m has no
 * SDP or no usable c= / m= line. *pcmu: payload type 0 is offered. */
static bool parse_sdp(const msg_t *m, const char *what, char ip[16], uint16_t *port_out, bool *pcmu_out)
{
    const char *ct = hdr_get(m, "Content-Type", 'c', 0);
    if (!m->body || m->body_len == 0 || !ct || strncasecmp(ct, "application/sdp", 15) != 0) {
        return false;
    }
    char body[1024];
    copy_n(body, sizeof(body), m->body, m->body_len);
    ip[0] = '\0';
    unsigned port = 0;
    bool pcmu = false;
    char *save = NULL;
    for (char *l = strtok_r(body, "\r\n", &save); l; l = strtok_r(NULL, "\r\n", &save)) {
        if (strncmp(l, "c=IN IP4 ", 9) == 0) {
            copy_n(ip, 16, l + 9, strcspn(l + 9, " /"));
        } else if (strncmp(l, "m=audio ", 8) == 0) {
            char *p = l + 8;
            port = (unsigned)strtoul(p, &p, 10);
            p = strstr(p, "RTP/AVP");
            if (p) {
                p += 7;
                while (*p) {
                    char *e = NULL;
                    long pt = strtol(p, &e, 10);
                    if (e == p) {
                        break;
                    }
                    p = e;
                    if (pt == 0) {
                        pcmu = true;
                    }
                }
            }
        }
    }
    if (!ip[0] || port == 0 || port > 65535) {
        ESP_LOGW(TAG, "%s: SDP has no usable c=/m= line", what);
        return false;
    }
    ESP_LOGI(TAG, "%s: remote media %s:%u%s", what, ip, port, pcmu ? ", PCMU" : ", WARNING: no PCMU");
    *port_out = (uint16_t)port;
    *pcmu_out = pcmu;
    return true;
}

/* Remote media address from an SDP body, if any. */
static void apply_sdp(const msg_t *m, const char *what)
{
    char ip[16];
    uint16_t port = 0;
    bool pcmu = false;
    if (!parse_sdp(m, what, ip, &port, &pcmu)) {
        if (C.inv_final >= 200 && !(m->body && m->body_len)) {
            ESP_LOGW(TAG, "%s without SDP", what);
        }
        return;
    }
    if (strcmp(ip, "0.0.0.0") == 0) {
        return; /* on hold */
    }
    rtp_set_remote(ip, port);
}

/* Learn our NAT public address from received= / rport= of the top Via. */
static void learn_nat(const msg_t *m)
{
    const char *via = hdr_get(m, "Via", 'v', 0);
    if (!via) {
        return;
    }
    char top[256], rcv[48] = "", rport[8] = "";
    first_elem(via, top, sizeof(top));
    param_get(top, "received", rcv, sizeof(rcv));
    param_get(top, "rport", rport, sizeof(rport));
    if (strlen(rcv) + 1 >= sizeof(rcv)) {
        rcv[0] = '\0'; /* may have been cut short, and a cut address can still parse: ignore it */
    }
    /* inet_aton takes forms like "001.002.003.004" or "1.2.3" that do not fit
     * (or do not belong) in a 16-byte dotted quad: keep the canonical form. */
    struct in_addr tmp;
    char pub[16] = "";
    if (rcv[0] && inet_aton(rcv, &tmp)) {
        inet_ntoa_r(tmp, pub, sizeof(pub));
    }
    bool changed = false;
    if (pub[0] && strcmp(pub, s_pub_ip) != 0) {
        strlcpy(s_pub_ip, pub, sizeof(s_pub_ip));
        changed = true;
    }
    int rp = atoi(rport);
    if (rp > 0 && rp < 65536 && rp != s_pub_port) {
        s_pub_port = (uint16_t)rp;
        changed = true;
    }
    if (pub[0] || rp > 0) {
        strlcpy(s_nat_local, s_local_ip, sizeof(s_nat_local));
    }
    if (changed) {
        ESP_LOGI(TAG, "NAT: public address %s, SIP port %u (local %s:%d); used in Contact and SDP c=",
                 s_pub_ip, s_pub_port, s_local_ip, APP_SIP_LOCAL_PORT);
    }
}

/* Route set of the dialog from the Record-Route entries of m (all headers,
 * comma-joined or not, top first). A UAC uses them reversed (from the 2xx),
 * a UAS in order (from the INVITE), RFC 3261 12.1.1 / 12.1.2. */
static void take_route_set(const msg_t *m, bool reverse)
{
    char rr[MAX_ROUTES][URI_MAX];
    int n = 0;
    const char *v;
    for (int i = 0; (v = hdr_get(m, "Record-Route", 0, i)) != NULL; i++) {
        const char *p = v;
        while (*p) {
            while (*p == ' ' || *p == ',') {
                p++;
            }
            if (!*p) {
                break;
            }
            size_t el = elem_len(p);
            if (n == MAX_ROUTES || el >= URI_MAX) {
                ESP_LOGW(TAG, "Record-Route entry dropped (too many or too long), in-dialog requests may fail");
            } else {
                copy_n(rr[n], sizeof(rr[n]), p, el);
                n++;
            }
            p += el;
        }
    }
    C.n_route = n;
    for (int i = 0; i < n; i++) {
        strcpy(C.route[i], rr[reverse ? n - 1 - i : i]);
    }
}

/* Capture the dialog from a 2xx: remote tag (To), remote target, route set. */
static void take_dialog(const msg_t *m)
{
    const char *to = hdr_get(m, "To", 't', 0);
    copy_n(C.dlg_to_hdr, sizeof(C.dlg_to_hdr), to ? to : C.to_hdr, sizeof(C.dlg_to_hdr));
    const char *ct = hdr_get(m, "Contact", 'm', 0);
    if (ct) {
        uri_of(ct, C.remote_target, sizeof(C.remote_target));
    } else {
        copy_n(C.remote_target, sizeof(C.remote_target), C.ruri, sizeof(C.ruri));
    }

    take_route_set(m, true);
    C.local_cseq = C.cseq;
    ESP_LOGI(TAG, "dialog: remote target %s, %d route(s)", C.remote_target, C.n_route);
}

static void on_invite_response(const msg_t *m)
{
    const int code = m->code;
    if (!C.active) {
        if (code >= 200 && C.ack_len) {
            send_to(C.ack_msg, C.ack_len, &s_server, false, " (re-ACK, retransmitted final)");
        }
        return;
    }

    if (code < 200) {
        C.inv_provisional = true;
        if (code > 100 && sip_call_state() == CALL_CALLING && !C.hangup_pending) {
            set_state(CALL_RINGING, code == 183 ? "183 session progress" : "ringing");
        }
        if (code > 100 && sip_call_state() == CALL_RINGING) {
            apply_sdp(m, "early media");
        }
        if (C.hangup_pending && !C.nit_active) {
            start_cancel();
        }
        return;
    }

    if (code < 300) {
        if (C.inv_final >= 200 && C.inv_final < 300) {
            send_to(C.ack_msg, C.ack_len, &s_server, false, " (re-ACK, retransmitted 200)");
            return;
        }
        C.inv_final = code;
        C.inv_provisional = true;
        take_dialog(m);
        send_ack_2xx();
        if (C.hangup_pending) {
            /* Answered while we were hanging up (200 crossed the CANCEL). */
            C.nit_active = false;
            start_bye();
            set_state(CALL_ENDING, "answered after hang up, BYE");
            return;
        }
        apply_sdp(m, "answer");
        C.answer_ms = now_ms();
        C.keepalive_ms = now_ms() + APP_SIP_KEEPALIVE_MS;
        set_state(CALL_IN_CALL, "200 OK");
        return;
    }

    if (C.inv_final >= 300) {
        send_to(C.ack_msg, C.ack_len, &s_server, false, " (re-ACK, retransmitted final)");
        return;
    }
    C.inv_final = code;
    send_ack_non2xx(m);
    if ((code == 401 || code == 407) && !C.hangup_pending) {
        bool stale = false;
        if (take_challenge(m, &C.auth, &stale) && (C.auth_tries == 0 || (stale && C.auth_tries < 3))) {
            C.auth_tries++;
            C.cseq++;
            send_invite();
            return;
        }
        ESP_LOGE(TAG, "authentication failed: SIP user / password do not match the Twilio credential list (run setup again)");
    } else if (code == 403 && C.auth_tries > 0) {
        ESP_LOGE(TAG, "403 after digest auth: Twilio rejected the login (wrong password, or another credential "
                      "list on the domain holds the same username)");
    }
    char why[80];
    if (C.hangup_pending) {
        snprintf(why, sizeof(why), "cancelled: %d %.40s", code, m->reason);
    } else {
        snprintf(why, sizeof(why), "call failed: %d %.40s", code, m->reason);
        C.failed = true;
        C.fail_code = code;
    }
    end_call(why);
}

static void on_nit_response(const msg_t *m)
{
    const int code = m->code;
    if (code < 200) {
        return;
    }
    C.nit_active = false;
    if (strcmp(C.nit_method, "BYE") == 0) {
        bool stale = false;
        if ((code == 401 || code == 407) && C.bye_auth_tries < 2 && take_challenge(m, &C.auth, &stale)) {
            C.bye_auth_tries++;
            start_bye();
            return;
        }
        char why[48];
        if (code < 300) {
            snprintf(why, sizeof(why), "BYE accepted");
        } else {
            snprintf(why, sizeof(why), "BYE answered %d", code);
        }
        end_call(why);
    } else {
        /* CANCEL: on 200 the INVITE finishes with 487, wait for it. */
        if (code >= 300) {
            ESP_LOGW(TAG, "CANCEL rejected (%d), ending locally", code);
            end_call("CANCEL rejected");
        }
    }
}

/* ---------------------------------------------------------------------------
 * Incoming calls (we are the UAS)
 * ------------------------------------------------------------------------- */

/* Digits of a phone number, for comparing: "+15550100000", "%2B15550100000"
 * (the + escaped in a SIP URI) and "1 555 010 0000" all give
 * "15550100000". */
static void num_digits(const char *in, char *out, size_t len)
{
    size_t o = 0;
    for (const char *p = in; *p && o + 1 < len; p++) {
        if (p[0] == '%' && p[1] && p[2]) {
            p += 2; /* a %XX escape is never a digit of the number */
            continue;
        }
        if (isdigit((unsigned char)*p)) {
            out[o++] = *p;
        }
    }
    out[o] = '\0';
}

/* The caller's number: the Twilio Function's X-Kidphone-From header if
 * present (it holds the caller's E.164 number whatever Twilio does to the
 * From), else the user part of the From URI (<Dial><Sip> passes the
 * caller ID there). */
static void caller_number(const msg_t *m, char *out, size_t len)
{
    out[0] = '\0';
    const char *x = hdr_get(m, APP_SIP_FROM_HEADER, 0, 0);
    if (x && *x) {
        copy_n(out, len, x, strcspn(x, " ;,"));
        return;
    }
    const char *from = hdr_get(m, "From", 'f', 0);
    if (!from) {
        return;
    }
    char uri[URI_MAX];
    uri_of(from, uri, sizeof(uri));
    const char *u = strchr(uri, ':');
    u = u ? u + 1 : uri;
    copy_n(out, len, u, strcspn(u, "@;"));
}

/* The phone's own allow list (the Twilio Function checks it too): contacts
 * with incoming set, then the extra numbers. Returns the contact slot, -1
 * for an extra number, -2 for a number not on the list. */
static int find_caller(const char *number, char *name, size_t name_len)
{
    char want[24], have[24];
    num_digits(number, want, sizeof(want));
    if (strlen(want) < 6) {
        return -2; /* withheld, "anonymous", or not a phone number */
    }
    cfg_contact_t c;
    for (int i = 0; i < CFG_MAX_CONTACTS; i++) {
        if (!config_get_contact(i, &c) || !c.incoming || !c.number[0]) {
            continue;
        }
        num_digits(c.number, have, sizeof(have));
        if (strcmp(want, have) == 0) {
            strlcpy(name, c.name, name_len);
            return i;
        }
    }
    cfg_incoming_extra_t ex[CFG_MAX_INCOMING_EXTRA];
    const int n = config_get_incoming_extra(ex, CFG_MAX_INCOMING_EXTRA);
    for (int i = 0; i < n && i < CFG_MAX_INCOMING_EXTRA; i++) {
        num_digits(ex[i].number, have, sizeof(have));
        if (have[0] && strcmp(want, have) == 0) {
            strlcpy(name, ex[i].name, name_len);
            return -1;
        }
    }
    return -2;
}

/* SIP account (and the call length) from the config into s_domain, s_user,
 * s_pass. Returns false if the phone is not set up (or out of memory). */
static bool load_account(unsigned *max_min)
{
    /* The whole config is several KB (CFG_MAX_CONTACTS slots): heap, not stack. */
    app_cfg_t *cfg = malloc(sizeof(app_cfg_t));
    if (!cfg) {
        ESP_LOGE(TAG, "out of memory reading the SIP account");
        return false;
    }
    config_get(cfg);
    strlcpy(s_domain, cfg->sip_domain, sizeof(s_domain));
    strlcpy(s_user, cfg->sip_user, sizeof(s_user));
    strlcpy(s_pass, cfg->sip_pass, sizeof(s_pass));
    const bool ready = cfg->provisioned;
    if (max_min) {
        *max_min = cfg->max_call_min;
    }
    config_wipe(cfg);
    free(cfg);
    return ready;
}

/* A response to the incoming INVITE, rebuilt from the copies in C (the 200
 * comes long after the INVITE was parsed). Record-Route and Contact only on
 * the dialog-forming 18x and 2xx. Returns the length, or -1 (logged) if it
 * did not fit: a truncated response must never be sent. */
static int uas_build(char *out, size_t cap, int code, const char *reason, const char *sdp)
{
    sb_t s;
    sb_init(&s, out, cap);
    sb_printf(&s, "SIP/2.0 %d %s\r\n", code, reason);
    sb_printf(&s, "%s", C.uas_via);
    const bool dialog = code > 100 && code < 300;
    if (dialog) {
        for (int i = 0; i < C.n_route; i++) {
            sb_printf(&s, "Record-Route: %s\r\n", C.route[i]);
        }
    }
    sb_printf(&s, "From: %s\r\n", C.dlg_to_hdr);
    sb_printf(&s, "To: %s\r\n", C.from_hdr);
    sb_printf(&s, "Call-ID: %s\r\n", C.call_id);
    sb_printf(&s, "CSeq: %" PRIu32 " INVITE\r\n", C.uas_cseq);
    if (dialog) {
        contact_line(&s);
    }
    if (code >= 200 && code < 300) {
        sb_printf(&s, "Allow: " ALLOW_METHODS "\r\n");
    }
    sb_printf(&s, "User-Agent: " APP_SIP_USER_AGENT "\r\n");
    if (sdp) {
        sb_printf(&s, "Content-Type: application/sdp\r\nContent-Length: %u\r\n\r\n%s", (unsigned)strlen(sdp), sdp);
    } else {
        sb_printf(&s, "Content-Length: 0\r\n\r\n");
    }
    if (s.overflow) {
        ESP_LOGE(TAG, "%d response too large for buffer, not sent", code);
        return -1;
    }
    return (int)s.len;
}

/* Send a provisional (kept in C.uas_msg for retransmitted INVITEs when
 * keep, i.e. the 180). False if it did not fit (nothing sent). */
static bool uas_provisional(int code, const char *reason, bool keep)
{
    char tmp[1536];
    char *buf = keep ? C.uas_msg : tmp;
    const size_t cap = keep ? sizeof(C.uas_msg) : sizeof(tmp);
    const int len = uas_build(buf, cap, code, reason, NULL);
    if (len < 0) {
        if (keep) {
            C.uas_len = 0;
        }
        return false;
    }
    if (keep) {
        C.uas_len = len;
    }
    send_to(buf, len, &s_server, true, NULL);
    return true;
}

/* Final error response to the ringing INVITE, then the call is over. The
 * final lives on in F until the ACK. If it does not fit, nothing is sent
 * (Twilio's own timers end its side) and the call is over all the same. */
static void uas_final(int code, const char *reason, const char *why)
{
    memset(&F, 0, sizeof(F));
    F.len = uas_build(F.msg, sizeof(F.msg), code, reason, NULL);
    if (F.len < 0) {
        F.len = 0;
        end_call(why);
        return;
    }
    strlcpy(F.call_id, C.call_id, sizeof(F.call_id));
    F.to = s_server;
    F.active = true;
    F.start_ms = now_ms();
    F.interval = APP_SIP_T1_MS;
    F.next_ms = F.start_ms + F.interval;
    send_to(F.msg, F.len, &F.to, true, NULL);
    end_call(why);
}

/* Timer G / H for F: resend the final (T1 doubling, capped at T2) until the
 * ACK, give up after 64*T1. Runs whether or not a call is active. */
static void uas_final_timers(void)
{
    if (!F.active) {
        return;
    }
    const int64_t now = now_ms();
    if (now - F.start_ms >= APP_SIP_TIMEOUT_MS) {
        ESP_LOGW(TAG, "no ACK for our final to the incoming INVITE, giving up");
        F.active = false;
        return;
    }
    if (now >= F.next_ms) {
        send_to(F.msg, F.len, &F.to, false, " (retransmit)");
        F.interval = F.interval * 2 > APP_SIP_T2_MS ? APP_SIP_T2_MS : F.interval * 2;
        F.next_ms = now + F.interval;
    }
}

/* The INVITE carries the phone key (APP_SIP_KEY_HEADER) the call program
 * adds after its own caller check. False with no key stored at all: a phone
 * set up before the key existed takes no calls until setup runs again. */
static bool invite_key_ok(const msg_t *m, const char **why)
{
    if (!config_has_phone_key()) {
        *why = "no phone key stored (run setup again)";
        return false;
    }
    const char *k = hdr_get(m, APP_SIP_KEY_HEADER, 0, 0);
    if (!k || !*k) {
        *why = "no key in the INVITE";
        return false;
    }
    if (!config_phone_key_matches(k, strcspn(k, " ;,"))) {
        *why = "wrong key in the INVITE";
        return false;
    }
    return true;
}

/* A new INVITE while idle: check the source, the key, the caller and the
 * phone, then ring. */
static void on_incoming_invite(const msg_t *m, const struct sockaddr_in *from)
{
    /* Twilio only sends calls to a registered phone. Anything else is a
     * stranger who found the port: no answer at all, which tells them
     * nothing (cheap insurance beside the key). */
    if (!R.bound) {
        ESP_LOGW(TAG, "incoming INVITE while not registered, dropped");
        return;
    }
    const char *cid = hdr_get(m, "Call-ID", 'i', 0);
    const char *to = hdr_get(m, "To", 't', 0);
    const char *fr = hdr_get(m, "From", 'f', 0);
    const char *cseq = hdr_get(m, "CSeq", 0, 0);
    if (!cid || !to || !fr || !cseq || !hdr_get(m, "Via", 'v', 0)) {
        respond(m, 400, "Bad Request", NULL, NULL, from);
        return;
    }
    char tag[64];
    if (param_get(to, "tag", tag, sizeof(tag))) {
        respond(m, 481, "Call/Transaction Does Not Exist", NULL, NULL, from); /* in-dialog, but not our dialog */
        return;
    }
    const char *bad = NULL;
    if (!invite_key_ok(m, &bad)) {
        ESP_LOGW(TAG, "incoming call refused: %s, 403", bad);
        respond(m, 403, "Forbidden", NULL, NULL, from);
        return;
    }
    /* Copies that would be cut short (Call-ID, our To with its tag, the
     * caller's From, every Via) would never match the later ACK, CANCEL or
     * BYE, or route our responses: refuse the call instead of ringing a call
     * that can't be answered or ended cleanly. */
    size_t via_len = 0;
    const char *v;
    for (int i = 0; (v = hdr_get(m, "Via", 'v', i)) != NULL; i++) {
        via_len += strlen(v) + 7; /* "Via: " + CRLF */
    }
    if (strlen(cid) >= sizeof(C.call_id) || strlen(cid) >= sizeof(F.call_id) ||
        strlen(to) + 5 + sizeof(C.local_tag) > sizeof(C.from_hdr) || strlen(fr) >= sizeof(C.dlg_to_hdr) ||
        via_len >= sizeof(C.uas_via)) {
        ESP_LOGW(TAG, "incoming INVITE: Call-ID, From, To or Via too long for the phone, 400");
        respond(m, 400, "Bad Request", NULL, NULL, from);
        return;
    }

    char number[40], name[32] = "";
    caller_number(m, number, sizeof(number));
    const size_t nl = strlen(number);
    const char *tail = nl > 4 ? number + nl - 4 : number;
    const int slot = find_caller(number, name, sizeof(name));
    if (slot < -1) {
        ESP_LOGW(TAG, "incoming call from ...%s: not on the phone's incoming list, 403", tail);
        respond(m, 403, "Forbidden", NULL, NULL, from);
        return;
    }
    /* Bedtime, no handset, a prompt / secret / test mode / emergency tone:
     * main.c decides with the same rules its buttons use. */
    const char *why = "";
    const int busy = app_incoming_check(&why);
    if (busy) {
        ESP_LOGI(TAG, "incoming call from %s refused (%s): %d", name, why, busy);
        respond(m, busy, busy == 486 ? "Busy Here" : "Temporarily Unavailable", NULL, NULL, from);
        return;
    }
    char ip[16] = "";
    uint16_t port = 0;
    bool pcmu = false;
    const bool offer = parse_sdp(m, "incoming offer", ip, &port, &pcmu);
    if (offer && !pcmu) {
        ESP_LOGW(TAG, "incoming call from %s offers no PCMU, 488", name);
        respond(m, 488, "Not Acceptable Here", NULL, NULL, from);
        return;
    }
    char local_ip[16];
    unsigned max_min = APP_CALL_MAX_MIN_DEFAULT;
    if (!wifi_get_ip(local_ip, sizeof(local_ip)) || !load_account(&max_min)) {
        /* 486, not 480: Twilio reports 480 as no-answer ("Nobody answered"),
         * 486 as busy ("can't take a call right now"), which is the truth. */
        respond(m, 486, "Busy Here", NULL, NULL, from);
        return;
    }
    strlcpy(s_local_ip, local_ip, sizeof(s_local_ip));
    nat_reset_if_moved();

    memset(&C, 0, sizeof(C));
    C.active = true;
    C.uas = true;
    copy_n(C.call_id, sizeof(C.call_id), cid, strlen(cid));
    rand_hex(C.local_tag, 4);
    snprintf(C.from_hdr, sizeof(C.from_hdr), "%s;tag=%s", to, C.local_tag);
    copy_n(C.dlg_to_hdr, sizeof(C.dlg_to_hdr), fr, strlen(fr));
    const char *ct = hdr_get(m, "Contact", 'm', 0);
    uri_of(ct ? ct : fr, C.remote_target, sizeof(C.remote_target));
    take_route_set(m, false);
    sb_t vs;
    sb_init(&vs, C.uas_via, sizeof(C.uas_via));
    for (int i = 0; (v = hdr_get(m, "Via", 'v', i)) != NULL; i++) {
        sb_printf(&vs, "Via: %s\r\n", v); /* fits: checked above */
    }
    C.uas_cseq = (uint32_t)strtoul(cseq, NULL, 10);
    C.local_cseq = 1 + esp_random() % 1000;
    snprintf(C.sdp_sess, sizeof(C.sdp_sess), "%" PRIu32, esp_random() % 1000000000u);
    if (offer) {
        strlcpy(C.offer_ip, ip, sizeof(C.offer_ip));
        C.offer_port = port;
    }
    C.call_start_ms = now_ms();
    C.max_call_ms = (int64_t)max_min * 60000;
    /* Responses and our in-dialog requests go back where the INVITE came
     * from: the Twilio edge that holds our NAT mapping. */
    s_server = *from;
    strlcpy(s_dest, number, sizeof(s_dest)); /* masked in the log like an outbound number */

    atomic_store(&s_contact, slot);
    portENTER_CRITICAL(&s_res_mux);
    strlcpy(s_in_name, name, sizeof(s_in_name));
    portEXIT_CRITICAL(&s_res_mux);
    atomic_store(&s_in_call, true);
    atomic_store(&s_in_ringing, true);

    char st[72];
    snprintf(st, sizeof(st), "%s calling, %s", name[0] ? name : "?", slot >= 0 ? "contact" : "extra number");
    set_state(CALL_INCOMING, st);
    if (!uas_provisional(100, "Trying", false) || !uas_provisional(180, "Ringing", true)) {
        /* Record-Route and Contact did not fit in the 180: a bodyless final
         * is smaller, try that. */
        uas_final(500, "Server Internal Error", "ringing response too large");
    }
}

/* Answer the ringing call: 200 with our SDP, resent until the ACK. RTP
 * starts now, toward the offer, so our packets open the NAT for Twilio's. */
static void uas_answer(void)
{
    if (sip_call_state() != CALL_INCOMING || !C.uas || C.uas_answered) {
        ESP_LOGW(TAG, "answer ignored, state %s", sip_call_state_name(sip_call_state()));
        return;
    }
    char sdp[512];
    build_sdp(sdp, sizeof(sdp));
    rtp_session_begin();
    if (C.offer_ip[0] && strcmp(C.offer_ip, "0.0.0.0") != 0) {
        rtp_set_remote(C.offer_ip, C.offer_port);
    }
    const int len = uas_build(C.uas_msg, sizeof(C.uas_msg), 200, "OK", sdp);
    if (len < 0) {
        /* The 180 fitted but the 200 (with SDP) does not: refuse with a
         * bodyless 500 rather than send half an answer. */
        rtp_session_end();
        uas_final(500, "Server Internal Error", "200 OK too large to send");
        return;
    }
    C.uas_len = len;
    send_to(C.uas_msg, C.uas_len, &s_server, true, NULL);
    const int64_t now = now_ms();
    C.uas_answered = true;
    C.answer_ms = now;
    C.keepalive_ms = now + APP_SIP_KEEPALIVE_MS;
    C.uas_ok_start_ms = now;
    C.uas_ok_interval = APP_SIP_T1_MS;
    C.uas_ok_next_ms = now + C.uas_ok_interval;
    atomic_store(&s_in_ringing, false);
    ESP_LOGI(TAG, "incoming call answered, waiting for the ACK");
}

/* The ACK for our 200: the dialog is confirmed. */
static void uas_on_ack(const msg_t *m)
{
    if (!C.uas_answered || C.uas_acked) {
        return;
    }
    C.uas_acked = true;
    if (!C.offer_ip[0]) {
        apply_sdp(m, "answer in ACK"); /* INVITE without an offer: our 200 offered, the ACK answers */
    }
    if (C.hangup_pending) {
        /* Hung up between our 200 and the ACK: BYE only now (RFC 3261 15). */
        start_bye();
        set_state(CALL_ENDING, "hung up before the ACK, BYE");
        return;
    }
    set_state(CALL_IN_CALL, "ACK");
}

/* CANCEL of the ringing INVITE: 200 to the CANCEL, 487 to the INVITE. Once
 * our 200 went out the CANCEL changes nothing (the caller will BYE). */
static void uas_on_cancel(const msg_t *m, const struct sockaddr_in *from)
{
    respond_tag(m, 200, "OK", NULL, NULL, from, C.local_tag);
    if (C.uas_answered) {
        return;
    }
    C.remote_bye = true;
    uas_final(487, "Request Terminated", "caller hung up while ringing");
}

/* hangup() for CALL_INCOMING: decline while ringing (the setup page; the
 * buttons never decline), or BYE once the 200 is ACKed. */
static void uas_hangup(const char *why)
{
    if (!C.uas_answered) {
        uas_final(603, "Decline", why);
        return;
    }
    C.hangup_pending = true; /* the BYE follows the ACK (or its timeout) */
    rtp_session_end();
    set_state(CALL_ENDING, why);
}

/* 200 retransmission until the ACK; without one after 64*T1 the session
 * ends with a BYE (RFC 3261 13.3.1.4). */
static void uas_ok_timers(int64_t now)
{
    if (!C.uas || !C.uas_answered || C.uas_acked) {
        return;
    }
    if (now - C.uas_ok_start_ms >= APP_SIP_TIMEOUT_MS) {
        ESP_LOGW(TAG, "no ACK for our 200, ending the call with a BYE");
        C.uas_acked = true;
        rtp_session_end();
        start_bye();
        set_state(CALL_ENDING, "no ACK, BYE");
        return;
    }
    if (now >= C.uas_ok_next_ms) {
        send_to(C.uas_msg, C.uas_len, &s_server, false, " (retransmit)");
        C.uas_ok_interval = C.uas_ok_interval * 2 > APP_SIP_T2_MS ? APP_SIP_T2_MS : C.uas_ok_interval * 2;
        C.uas_ok_next_ms = now + C.uas_ok_interval;
    }
}

/* ---------------------------------------------------------------------------
 * Registration (incoming calls)
 * ------------------------------------------------------------------------- */

/* REGISTER (refresh, or Expires: 0 to remove the binding): new branch, next
 * CSeq, the same Call-ID, auth from the last challenge. */
static void reg_send(uint32_t expires)
{
    char rnd[17];
    rand_hex(rnd, 8);
    snprintf(R.branch, sizeof(R.branch), "z9hG4bK%s", rnd);
    R.cseq++;
    char ruri[128];
    snprintf(ruri, sizeof(ruri), "sip:%s", R.domain);
    sb_t s;
    sb_init(&s, R.msg, sizeof(R.msg));
    sb_printf(&s, "REGISTER %s SIP/2.0\r\n", ruri);
    via_line(&s, R.branch);
    sb_printf(&s, "Max-Forwards: 70\r\n");
    sb_printf(&s, "From: <sip:%s@%s>;tag=%s\r\n", R.user, R.domain, R.tag);
    sb_printf(&s, "To: <sip:%s@%s>\r\n", R.user, R.domain);
    sb_printf(&s, "Call-ID: %s\r\n", R.call_id);
    sb_printf(&s, "CSeq: %" PRIu32 " REGISTER\r\n", R.cseq);
    sb_printf(&s, "Contact: <sip:%s@%s:%u>\r\n", R.user, s_pub_ip, s_pub_port);
    R.stale_sent = R.stale_ip[0] && (strcmp(R.stale_ip, s_pub_ip) != 0 || R.stale_port != s_pub_port);
    if (R.stale_sent) {
        sb_printf(&s, "Contact: <sip:%s@%s:%u>;expires=0\r\n", R.user, R.stale_ip, R.stale_port);
    }
    sb_printf(&s, "Expires: %" PRIu32 "\r\n", expires);
    if (R.auth.valid) {
        add_auth(&s, &R.auth, R.user, "REGISTER", ruri);
    }
    sb_printf(&s, "Allow: " ALLOW_METHODS "\r\n");
    sb_printf(&s, "User-Agent: " APP_SIP_USER_AGENT "\r\n");
    sb_printf(&s, "Content-Length: 0\r\n\r\n");
    if (s.overflow) {
        ESP_LOGE(TAG, "REGISTER too large for buffer");
    }
    R.len = (int)s.len;
    R.busy = true;
    R.unreg = expires == 0;
    strlcpy(R.contact_ip, s_pub_ip, sizeof(R.contact_ip));
    R.contact_port = s_pub_port;
    R.start_ms = now_ms();
    R.interval = APP_SIP_T1_MS;
    R.next_ms = R.start_ms + R.interval;
    send_to(R.msg, R.len, &R.server, true, NULL);
}

/* The attempt failed: retry after the back-off (doubling, capped). */
static void reg_fail(int code, const char *why)
{
    R.busy = false;
    R.bound = false;
    R.backoff_ms = R.backoff_ms ? R.backoff_ms * 2 : APP_SIP_REG_RETRY_MIN_MS;
    if (R.backoff_ms > APP_SIP_REG_RETRY_MAX_MS) {
        R.backoff_ms = APP_SIP_REG_RETRY_MAX_MS;
    }
    R.refresh_ms = now_ms() + R.backoff_ms;
    ESP_LOGW(TAG, "registration failed (%s, SIP %d), retry in %" PRIu32 " s", why, code, R.backoff_ms / 1000);
    set_reg_state(SIP_REG_FAILED, code, why);
}

/* A fresh registration: current local address, account and registrar
 * address (DNS). Only while no call owns s_local_ip. */
static void reg_begin(const char *ip)
{
    strlcpy(s_local_ip, ip, sizeof(s_local_ip));
    if (!load_account(NULL)) {
        set_reg_state(SIP_REG_OFF, 0, "not set up");
        return;
    }
    set_reg_state(SIP_REG_REGISTERING, sip_reg_last_code(), "");
    R.bound = false;
    if (!resolve_server(&R.server)) {
        reg_fail(0, "DNS lookup of the SIP domain failed");
        return;
    }
    if (!R.call_id[0] || strcmp(R.domain, s_domain) != 0 || strcmp(R.user, s_user) != 0) {
        char rnd[17];
        rand_hex(rnd, 8);
        snprintf(R.call_id, sizeof(R.call_id), "reg-%s@%s", rnd, s_local_ip);
        rand_hex(R.tag, 4);
        R.stale_ip[0] = '\0'; /* another account: the old binding is not ours to remove */
        R.cseq = esp_random() % 1000;
        strlcpy(R.domain, s_domain, sizeof(R.domain));
        strlcpy(R.user, s_user, sizeof(R.user));
    }
    memset(&R.auth, 0, sizeof(R.auth)); /* the password may have changed: answer a fresh challenge */
    R.auth_tries = 0;
    if (R.expires_req < APP_SIP_REG_EXPIRES_S) {
        R.expires_req = APP_SIP_REG_EXPIRES_S;
    }
    strlcpy(R.local_ip, s_local_ip, sizeof(R.local_ip));
    nat_reset_if_moved();
    ESP_LOGI(TAG, "registering %s@%s (incoming calls)", R.user, R.domain);
    reg_send(R.expires_req);
}

/* Expiry Twilio granted for our binding: ;expires= of our own Contact in
 * the 200, else its Expires header, else what we asked for. */
static uint32_t reg_granted(const msg_t *m)
{
    char mine[40];
    snprintf(mine, sizeof(mine), "@%s:%u", R.contact_ip, R.contact_port);
    const char *v;
    for (int i = 0; (v = hdr_get(m, "Contact", 'm', i)) != NULL; i++) {
        const char *p = v;
        while (*p) {
            while (*p == ' ' || *p == ',') {
                p++;
            }
            if (!*p) {
                break;
            }
            const size_t el = elem_len(p);
            char one[URI_MAX], uri[URI_MAX], exp[16];
            copy_n(one, sizeof(one), p, el);
            uri_of(one, uri, sizeof(uri));
            if (strstr(uri, mine) && param_get(one, "expires", exp, sizeof(exp))) {
                return (uint32_t)strtoul(exp, NULL, 10);
            }
            p += el;
        }
    }
    const char *e = hdr_get(m, "Expires", 0, 0);
    return e ? (uint32_t)strtoul(e, NULL, 10) : R.expires_req;
}

static void on_reg_response(const msg_t *m, const char *branch, const char *method)
{
    if (!R.busy || strcmp(branch, R.branch) != 0 || strcasecmp(method, "REGISTER") != 0) {
        ESP_LOGD(TAG, "stray REGISTER response, ignored");
        return;
    }
    const int code = m->code;
    if (code < 200) {
        return;
    }
    R.busy = false;
    learn_nat(m);
    bool stale = false;
    if ((code == 401 || code == 407) && take_challenge(m, &R.auth, &stale) &&
        (R.auth_tries == 0 || (stale && R.auth_tries < 3))) {
        R.auth_tries++;
        reg_send(R.unreg ? 0 : R.expires_req);
        return;
    }
    if (R.unreg) {
        R.bound = false;
        if (code < 300 && R.stale_sent) {
            R.stale_ip[0] = '\0';
        }
        ESP_LOGI(TAG, "unregistered (%d)", code);
        set_reg_state(SIP_REG_OFF, code, "");
        return;
    }
    if (code == 401 || code == 407) {
        reg_fail(code, "Twilio rejected the phone's login");
        return;
    }
    if (code == 423) {
        const char *me = hdr_get(m, "Min-Expires", 0, 0);
        const uint32_t want = me ? (uint32_t)strtoul(me, NULL, 10) : 0;
        if (want > R.expires_req && want <= 3600) {
            ESP_LOGI(TAG, "423: registrar wants at least %" PRIu32 " s", want);
            R.expires_req = want;
            reg_send(R.expires_req);
            return;
        }
        reg_fail(code, "423 Interval Too Brief");
        return;
    }
    if (code >= 300) {
        reg_fail(code, code == 403   ? "403: login refused, or SIP Registration is off on the SIP Domain"
                       : code == 404 ? "404: SIP domain not found"
                                     : "REGISTER refused");
        return;
    }
    const uint32_t granted = reg_granted(m);
    if (granted == 0) {
        reg_fail(code, "registrar kept no binding");
        return;
    }
    const int64_t now = now_ms();
    R.auth_tries = 0;
    R.backoff_ms = 0;
    R.bound = true;
    R.refresh_ms = now + (int64_t)granted * 1000 / 2;
    R.keepalive_ms = now + APP_SIP_REG_KEEPALIVE_MS;
    if (R.stale_sent) {
        R.stale_ip[0] = '\0'; /* this 200 removed it */
        R.stale_sent = false;
    }
    if (strcmp(R.contact_ip, s_pub_ip) != 0 || R.contact_port != s_pub_port) {
        /* The Contact we registered was not the public address this
         * response revealed: register the right one at once, and take the
         * wrong one away in the same REGISTER. */
        ESP_LOGI(TAG, "registered Contact was not the public address, registering again");
        strlcpy(R.stale_ip, R.contact_ip, sizeof(R.stale_ip));
        R.stale_port = R.contact_port;
        R.refresh_ms = now;
    }
    ESP_LOGI(TAG, "registered %s@%s for %" PRIu32 " s, Contact %s:%u", R.user, R.domain, granted, R.contact_ip,
             R.contact_port);
    set_reg_state(SIP_REG_REGISTERED, code, "");
}

/* Once a second: is registration wanted, and is it due (first, refresh,
 * retry, after a WiFi loss or a new local address, after a config change)? */
static void reg_check(int64_t now)
{
    char ip[16];
    const bool up = wifi_get_ip(ip, sizeof(ip));
    const bool want = up && config_is_provisioned() && config_incoming_enabled();
    const uint32_t gen = config_generation();
    const bool cfg_changed = gen != R.cfg_gen;
    if (R.busy) {
        return; /* let the transaction finish or time out first (the change is seen after it) */
    }
    R.cfg_gen = gen;

    if (!want) {
        if (R.bound && up && strcmp(ip, R.local_ip) == 0 && !config_incoming_enabled()) {
            /* Incoming calls turned off: take the binding away, so Twilio
             * stops ringing this phone (no retries if this one is lost). */
            ESP_LOGI(TAG, "incoming calls off, unregistering");
            R.bound = false;
            reg_send(0);
            return;
        }
        R.bound = false;
        R.backoff_ms = 0;
        if (sip_reg_state() != SIP_REG_OFF) {
            set_reg_state(SIP_REG_OFF, sip_reg_last_code(), up ? "" : "no WiFi");
        }
        return;
    }

    const bool moved = strcmp(ip, R.local_ip) != 0;
    if (C.active || sip_call_state() != CALL_IDLE) {
        /* A call owns s_local_ip: refresh in place only, anything fresh
         * waits until the phone is idle. */
        if (R.bound && !moved && now >= R.refresh_ms) {
            reg_send(R.expires_req);
        }
        return;
    }
    switch (sip_reg_state()) {
    case SIP_REG_REGISTERED:
        if (moved || cfg_changed || !R.bound) {
            if (moved) {
                ESP_LOGI(TAG, "local address changed (%s -> %s), registering again", R.local_ip, ip);
            }
            reg_begin(ip);
        } else if (now >= R.refresh_ms) {
            reg_send(R.expires_req);
        }
        break;
    case SIP_REG_FAILED:
        if (cfg_changed || moved || now >= R.refresh_ms) {
            reg_begin(ip);
        }
        break;
    default:
        reg_begin(ip);
        break;
    }
}

/* Every pass of the SIP task: REGISTER retransmission and timeout, the
 * once-a-second check, and the NAT keepalive. */
static void reg_poll(void)
{
    const int64_t now = now_ms();
    if (R.busy) {
        if (now - R.start_ms >= APP_SIP_TIMEOUT_MS) {
            if (R.unreg) {
                R.busy = false;
                set_reg_state(SIP_REG_OFF, 0, "");
            } else {
                reg_fail(0, "no response to REGISTER");
            }
        } else if (now >= R.next_ms) {
            send_to(R.msg, R.len, &R.server, false, " (retransmit)");
            R.interval = R.interval * 2 > APP_SIP_T2_MS ? APP_SIP_T2_MS : R.interval * 2;
            R.next_ms = now + R.interval;
        }
    }
    if (now >= R.check_ms) {
        R.check_ms = now + 1000;
        reg_check(now);
    }
    if (R.bound && !R.busy && !C.active && now >= R.keepalive_ms) {
        R.keepalive_ms = now + APP_SIP_REG_KEEPALIVE_MS;
        static const char crlf[] = "\r\n\r\n";
        sendto(s_sock, crlf, 4, 0, (const struct sockaddr *)&R.server, sizeof(R.server));
        ESP_LOGD(TAG, "CRLF keepalive (registration)");
    }
}

static void on_response(const msg_t *m)
{
    const char *via = hdr_get(m, "Via", 'v', 0);
    const char *cid = hdr_get(m, "Call-ID", 'i', 0);
    const char *cseq = hdr_get(m, "CSeq", 0, 0);
    if (!via || !cid || !cseq) {
        ESP_LOGW(TAG, "response without Via, Call-ID or CSeq, ignored");
        return;
    }
    char top[256], branch[64] = "";
    first_elem(via, top, sizeof(top));
    param_get(top, "branch", branch, sizeof(branch));
    const char *method = strchr(cseq, ' ');
    method = method ? method + 1 : "";
    while (*method == ' ') {
        method++;
    }
    if (R.call_id[0] && strcmp(cid, R.call_id) == 0) {
        on_reg_response(m, branch, method);
        return;
    }
    if (strcmp(cid, C.call_id) != 0) {
        ESP_LOGW(TAG, "response for an unknown call, ignored");
        return;
    }

    if (C.active) {
        learn_nat(m);
    }
    if (strcmp(branch, C.inv_branch) == 0 && strcasecmp(method, "INVITE") == 0) {
        on_invite_response(m);
    } else if (C.nit_active && strcmp(branch, C.nit_branch) == 0 && strcasecmp(method, C.nit_method) == 0) {
        on_nit_response(m);
    } else {
        ESP_LOGD(TAG, "stray response (%s), ignored", method);
    }
}

static void on_request(const msg_t *m, const struct sockaddr_in *from)
{
    const char *cid = hdr_get(m, "Call-ID", 'i', 0);
    bool ours = C.active && cid && strcmp(cid, C.call_id) == 0;
    const call_state_t st = sip_call_state();
    const char *cs = hdr_get(m, "CSeq", 0, 0);
    const uint32_t cseq = cs ? (uint32_t)strtoul(cs, NULL, 10) : 0;
    /* The incoming INVITE we sent our final to (F) is still in its
     * transaction: retransmissions and its ACK belong to it. */
    const bool lingering = F.active && cid && strcmp(cid, F.call_id) == 0;
    /* Same CSeq as the incoming INVITE: its retransmission, CANCEL or ACK. */
    const bool uas_txn = ours && C.uas && cseq == C.uas_cseq;

    if (strcmp(m->method, "ACK") == 0) {
        if (uas_txn) {
            uas_on_ack(m);
        } else if (lingering) {
            F.active = false;
        }
        return;
    }
    if (strcmp(m->method, "OPTIONS") == 0) {
        respond(m, 200, "OK", "Allow: " ALLOW_METHODS "\r\nAccept: application/sdp\r\n", NULL, from);
    } else if (strcmp(m->method, "BYE") == 0) {
        if (ours) {
            respond(m, 200, "OK", NULL, NULL, from);
            C.remote_bye = true;
            end_call(st == CALL_IN_CALL ? "remote hung up" : "remote BYE");
        } else {
            respond(m, 481, "Call/Transaction Does Not Exist", NULL, NULL, from);
        }
    } else if (strcmp(m->method, "INVITE") == 0) {
        if (uas_txn) {
            /* Retransmitted INVITE: our last 180 or 200 again. */
            if (C.uas_len > 0) {
                send_to(C.uas_msg, C.uas_len, &s_server, false, " (INVITE retransmitted)");
            }
        } else if (lingering && F.len > 0) {
            send_to(F.msg, F.len, &F.to, false, " (INVITE retransmitted)");
        } else if (ours && st == CALL_IN_CALL) {
            /* Re-INVITE (session refresh or media change): answer with our SDP. */
            apply_sdp(m, "re-INVITE");
            char sdp[512], extra[160];
            build_sdp(sdp, sizeof(sdp));
            sb_t s;
            sb_init(&s, extra, sizeof(extra));
            contact_line(&s);
            sb_printf(&s, "Allow: " ALLOW_METHODS "\r\n");
            respond(m, 200, "OK", extra, sdp, from);
        } else if (C.active || st != CALL_IDLE) {
            respond(m, 486, "Busy Here", NULL, NULL, from);
        } else {
            on_incoming_invite(m, from);
        }
    } else if (strcmp(m->method, "CANCEL") == 0) {
        if (uas_txn) {
            uas_on_cancel(m, from);
        } else if (lingering) {
            respond(m, 200, "OK", NULL, NULL, from); /* our final already ended it */
        } else {
            respond(m, 481, "Call/Transaction Does Not Exist", NULL, NULL, from);
        }
    } else {
        respond(m, 501, "Not Implemented", "Allow: " ALLOW_METHODS "\r\n", NULL, from);
    }
}

/* The call's Via, Contact and SDP carry s_local_ip (and the NAT address
 * learned on that network). After a WiFi loss longer than
 * APP_SIP_NET_LOSS_MS, or on a different local IP (the phone joined another
 * saved network), nothing can reach the call any more: end it locally so
 * the phone is free for the next press, which picks up the new address. */
static bool check_network(int64_t now, call_state_t st)
{
    if (st == CALL_ENDING || st == CALL_IDLE || now < C.net_check_ms) {
        return false;
    }
    C.net_check_ms = now + 500;
    char ip[16];
    const char *why = NULL;
    if (wifi_get_ip(ip, sizeof(ip))) {
        C.net_down_ms = 0;
        if (strcmp(ip, s_local_ip) != 0) {
            ESP_LOGW(TAG, "local IP changed (%s -> %s) during the call", s_local_ip, ip);
            why = "network changed during the call";
        }
    } else if (!C.net_down_ms) {
        C.net_down_ms = now;
    } else if (now - C.net_down_ms >= APP_SIP_NET_LOSS_MS) {
        why = "WiFi lost during the call";
    }
    if (!why) {
        return false;
    }
    C.end_kind = END_NETWORK;
    C.failed = C.answer_ms == 0;
    end_call(why);
    return true;
}

static void run_timers(void)
{
    if (!C.active) {
        return;
    }
    const int64_t now = now_ms();
    const call_state_t st = sip_call_state();

    if (check_network(now, st)) {
        return;
    }

    /* Incoming call: 200 until the ACK, and the local ring limit (Twilio's
     * <Dial timeout> normally CANCELs before it). */
    uas_ok_timers(now);
    if (st == CALL_INCOMING && C.uas && !C.uas_answered && now - C.call_start_ms >= APP_SIP_INCOMING_RING_MS) {
        C.end_kind = END_RING_TIMEOUT;
        uas_final(480, "Temporarily Unavailable", "nobody answered, ring timeout");
        return;
    }

    /* INVITE: Timer A retransmits until any response, Timer B gives up. */
    if (!C.uas && !C.inv_provisional && C.inv_final == 0) {
        if (now - C.inv_start_ms >= APP_SIP_TIMEOUT_MS) {
            C.failed = true;
            end_call("no response to INVITE (Timer B)");
            return;
        }
        if (now >= C.inv_next_ms) {
            send_to(C.inv_msg, C.inv_len, &s_server, false, " (retransmit)");
            C.inv_interval *= 2;
            C.inv_next_ms = now + C.inv_interval;
        }
    }

    if ((st == CALL_CALLING || st == CALL_RINGING) && now - C.call_start_ms >= APP_SIP_RING_TIMEOUT_MS) {
        C.end_kind = END_RING_TIMEOUT;
        hangup("no answer, ring timeout");
        return;
    }

    /* Call length limit: a clean BYE, then main says "Time's up". */
    if (st == CALL_IN_CALL && C.answer_ms && now - C.answer_ms >= C.max_call_ms) {
        ESP_LOGI(TAG, "call reached the %" PRId64 " min limit, hanging up", C.max_call_ms / 60000);
        C.end_kind = END_TIME_LIMIT;
        hangup("call time limit");
        return;
    }

    /* BYE / CANCEL: Timer E retransmits (capped at T2), Timer F gives up. */
    if (C.nit_active) {
        if (now - C.nit_start_ms >= APP_SIP_TIMEOUT_MS) {
            ESP_LOGW(TAG, "no final response to %s", C.nit_method);
            end_call("transaction timeout");
            return;
        }
        if (now >= C.nit_next_ms) {
            send_to(C.nit_msg, C.nit_len, &s_server, false, " (retransmit)");
            C.nit_interval = C.nit_interval * 2 > APP_SIP_T2_MS ? APP_SIP_T2_MS : C.nit_interval * 2;
            C.nit_next_ms = now + C.nit_interval;
        }
    }

    if (st == CALL_ENDING && C.ending_deadline_ms && now >= C.ending_deadline_ms) {
        end_call("no final response after CANCEL");
        return;
    }

    if (st == CALL_IN_CALL && now >= C.keepalive_ms) {
        C.keepalive_ms = now + APP_SIP_KEEPALIVE_MS;
        static const char crlf[] = "\r\n\r\n";
        sendto(s_sock, crlf, 4, 0, (const struct sockaddr *)&s_server, sizeof(s_server));
        ESP_LOGD(TAG, "CRLF keepalive");
    }
}

/* Run the queued commands. Called right after the receive returns and
 * before its packet is handled: a call start queued just before an INVITE
 * arrived wins (the INVITE then gets 486), so an emergency call is never
 * lost to an incoming one; and a hangup queued for the call that just ended
 * runs while the phone is still idle instead of hitting the new call. */
static void run_commands(void)
{
    cmd_t cmd;
    while (xQueueReceive(s_cmd_q, &cmd, 0) == pdTRUE) {
        if (cmd >= CMD_START) {
            if (sip_call_state() == CALL_IDLE) {
                start_call((int)(cmd - CMD_START));
            } else {
                ESP_LOGW(TAG, "call start ignored, state %s", sip_call_state_name(sip_call_state()));
            }
        } else if (cmd == CMD_ANSWER) {
            uas_answer();
        } else if (cmd == CMD_PRESS_HANGUP && sip_call_state() == CALL_INCOMING && C.uas && !C.uas_answered) {
            ESP_LOGI(TAG, "button hangup ignored: an incoming call rings (only the setup page declines)");
        } else {
            hangup(cmd == CMD_HANGUP ? "hang up (setup page)" : "button");
        }
    }
}

static void sip_task(void *arg)
{
    (void)arg;
    while (1) {
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int n = recvfrom(s_sock, s_rx, RX_BUF_BYTES, 0, (struct sockaddr *)&from, &fl);
        run_commands();
        if (n > 0) {
            bool blank = true;
            for (int i = 0; i < n && blank; i++) {
                blank = s_rx[i] == '\r' || s_rx[i] == '\n' || s_rx[i] == ' ';
            }
            if (!blank) {
                log_msg("<<", s_rx, (size_t)n, true, NULL);
                msg_t m;
                if (!parse_msg(s_rx, (size_t)n, &m)) {
                    ESP_LOGW(TAG, "unparseable SIP message (%d bytes), ignored", n);
                } else if (m.is_req) {
                    on_request(&m, &from);
                } else {
                    on_response(&m);
                }
            }
        }

        run_timers();
        uas_final_timers();
        reg_poll();
    }
}

void sip_start(void)
{
    s_cmd_q = xQueueCreate(4, sizeof(cmd_t));
    assert(s_cmd_q);

    s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_sock < 0) {
        ESP_LOGE(TAG, "socket failed: errno %d", errno);
        return;
    }
    struct sockaddr_in local = {0};
    local.sin_family = AF_INET;
    local.sin_port = htons(APP_SIP_LOCAL_PORT);
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s_sock, (struct sockaddr *)&local, sizeof(local)) != 0) {
        ESP_LOGE(TAG, "bind to port %d failed: errno %d", APP_SIP_LOCAL_PORT, errno);
        close(s_sock);
        s_sock = -1;
        return;
    }
    /* Short receive timeout: the same loop also runs commands and timers. */
    struct timeval tv = {.tv_sec = 0, .tv_usec = 20000};
    setsockopt(s_sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    if (!rtp_start()) {
        ESP_LOGE(TAG, "RTP init failed, calls will have no audio");
    }
    xTaskCreatePinnedToCore(sip_task, "sip", 10240, NULL, 5, NULL, 0);
    ESP_LOGI(TAG, "SIP UA ready: UDP port %d (account read from config at each call; registers only while "
                  "incoming calls are on)", APP_SIP_LOCAL_PORT);
}
