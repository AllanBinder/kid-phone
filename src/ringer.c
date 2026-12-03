#include "ringer.h"

#include <stdatomic.h>

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "app_config.h"
#include "config_store.h"
#include "pins.h"
#include "sip.h"

static const char *TAG = "ringer";

#define RING_MODE     LEDC_LOW_SPEED_MODE /* the only LEDC speed mode on the ESP32-S3 */
#define RING_TIMER    LEDC_TIMER_0        /* nothing else in the firmware uses LEDC */
#define RING_CHANNEL  LEDC_CHANNEL_0
#define RING_RES      LEDC_TIMER_10_BIT
#define RING_DUTY_MAX 512                 /* 50% of 1024: a square wave is loudest there */
#define RING_POLL_MS  10                  /* a quarter of APP_RING_WARBLE_MS */

static _Atomic int64_t s_test_until_ms;
static _Atomic bool s_sounding;

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

void ringer_test(uint32_t ms)
{
    ESP_LOGI(TAG, "test ring: %u ms", (unsigned)ms);
    atomic_store(&s_test_until_ms, ms ? now_ms() + ms : 0);
}

bool ringer_sounding(void)
{
    return atomic_load(&s_sounding);
}

/* Volume 0..100 to duty. The fundamental of a square wave grows like
 * sin(pi * duty), so the square keeps the low end of the slider usable
 * (25 -> about 6% duty, 50 -> 25%, 100 -> 50%). */
static uint32_t volume_duty(uint8_t vol)
{
    if (vol == 0) {
        return 0;
    }
    if (vol > 100) {
        vol = 100;
    }
    uint32_t d = (uint32_t)RING_DUTY_MAX * vol * vol / 10000;
    return d ? d : 1;
}

/* A button or light pin in the live set (pins_apply owns those). */
static bool pin_is(const cfg_pins_t *p, int gpio, bool lamps)
{
    for (int i = 0; i < p->count && i < CFG_MAX_CONTACTS; i++) {
        if (p->button[i] == gpio || (lamps && p->lamp[i] == gpio)) {
            return true;
        }
    }
    return false;
}

/* The ringer pin pins_apply() made live, -1 = none. The ringer follows this,
 * not the saved config: pins_apply sets a new ringer pin up as a plain GPIO
 * output, which takes LEDC off it, so attaching before pins_apply has run
 * would leave the ringer silent. Before the first apply (count 0) there is
 * none. */
static int live_ringer(void)
{
    cfg_pins_t p;
    pins_applied(&p);
    return p.count ? p.ringer : -1;
}

/* Plain GPIO output, LOW: the transistor off. Level first, so the pin never
 * comes up high on the way. Also detaches LEDC from the pin. */
static void pin_low(int gpio)
{
    gpio_set_level(gpio, 0);
    const gpio_config_t c = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&c);
    gpio_set_level(gpio, 0);
}

/* Put the ringer on gpio, silent (LOW). False if there is no usable pin. */
static bool ring_attach(int gpio)
{
    if (gpio < 0) {
        return false;
    }
    if (!GPIO_IS_VALID_OUTPUT_GPIO(gpio)) {
        ESP_LOGE(TAG, "GPIO %d cannot drive the ringer", gpio);
        return false;
    }
    cfg_pins_t live;
    pins_applied(&live);
    if (pin_is(&live, gpio, true)) {
        ESP_LOGE(TAG, "GPIO %d is a button or light pin, no ringer", gpio);
        return false;
    }
    pin_low(gpio);
    const ledc_timer_config_t t = {
        .speed_mode = RING_MODE,
        .duty_resolution = RING_RES,
        .timer_num = RING_TIMER,
        .freq_hz = APP_RING_F1_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    esp_err_t err = ledc_timer_config(&t);
    if (err == ESP_OK) {
        const ledc_channel_config_t c = {
            .gpio_num = gpio,
            .speed_mode = RING_MODE,
            .channel = RING_CHANNEL,
            .intr_type = LEDC_INTR_DISABLE,
            .timer_sel = RING_TIMER,
            .duty = 0,
            .hpoint = 0,
        };
        err = ledc_channel_config(&c);
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "LEDC setup on GPIO %d failed: %s", gpio, esp_err_to_name(err));
        pin_low(gpio);
        return false;
    }
    ledc_stop(RING_MODE, RING_CHANNEL, 0); /* idle level LOW */
    ESP_LOGI(TAG, "ringer on GPIO %d", gpio);
    return true;
}

/* Take the ringer off gpio. A pin that is now a button belongs to
 * pins_apply (an input, already set up). Any other, a light included, is
 * made a plain output LOW: that takes LEDC off the pin (a light the ringer
 * pin moved to would otherwise stay under LEDC and never light), and the
 * light task drives it from there. */
static void ring_detach(int gpio)
{
    ledc_stop(RING_MODE, RING_CHANNEL, 0);
    cfg_pins_t live;
    pins_applied(&live);
    if (!pin_is(&live, gpio, false)) {
        pin_low(gpio);
    }
    ESP_LOGI(TAG, "ringer off GPIO %d", gpio);
}

static void ringer_task(void *arg)
{
    (void)arg;
    int gpio = -1;           /* pin the ringer is on, -1 = none */
    int want_seen = -1;      /* live_ringer() last time round */
    uint32_t gen = config_generation() - 1; /* differs: read the config first time round */
    uint32_t duty = 0;
    uint32_t freq = 0;       /* LEDC timer frequency now, 0 = not set since attach */
    bool sounding = false;   /* PWM running (else the pin idles LOW) */
    bool was_ringing = false;
    int64_t ring_start = 0;
    while (1) {
        const int64_t now = now_ms();
        const uint32_t g = config_generation();
        if (g != gen) {
            gen = g;
            duty = volume_duty(config_ring_volume());
        }
        /* Every pass (a spinlock copy, cheap): pins_apply publishes "no
         * ringer" while it rearranges pins, then the new set, so a re-apply
         * that touched the ringer pin always shows up here as a change and
         * the ringer attaches again on top of what pins_apply configured. */
        const int want = live_ringer();
        if (want != want_seen) {
            want_seen = want;
            if (gpio >= 0) {
                ring_detach(gpio);
            }
            gpio = ring_attach(want) ? want : -1;
            sounding = false;
            freq = 0;
        }

        int64_t test_until = atomic_load(&s_test_until_ms);
        const bool test = test_until != 0 && now < test_until;
        if (test_until != 0 && !test) {
            atomic_compare_exchange_strong(&s_test_until_ms, &test_until, 0);
        }
        const bool ringing = test || sip_incoming_ringing();
        if (ringing && !was_ringing) {
            ring_start = now; /* every ring starts at the top of a burst */
        }
        was_ringing = ringing;

        bool on = false;
        uint32_t f = APP_RING_F1_HZ;
        if (ringing) {
            const int64_t pos = (now - ring_start) % (APP_RING_ON_MS + APP_RING_OFF_MS);
            on = pos < APP_RING_ON_MS && duty > 0;
            f = (pos / APP_RING_WARBLE_MS) % 2 ? APP_RING_F2_HZ : APP_RING_F1_HZ;
        }

        if (gpio >= 0) {
            if (on) {
                if (f != freq) {
                    ledc_set_freq(RING_MODE, RING_TIMER, f);
                    freq = f;
                }
                if (!sounding || ledc_get_duty(RING_MODE, RING_CHANNEL) != duty) {
                    /* update_duty also restarts the output after ledc_stop */
                    ledc_set_duty(RING_MODE, RING_CHANNEL, duty);
                    ledc_update_duty(RING_MODE, RING_CHANNEL);
                }
                sounding = true;
            } else if (sounding) {
                ledc_stop(RING_MODE, RING_CHANNEL, 0); /* pin LOW: no DC through the speaker */
                sounding = false;
            }
        }
        atomic_store(&s_sounding, sounding);
        vTaskDelay(pdMS_TO_TICKS(RING_POLL_MS));
    }
}

void ringer_start(void)
{
    xTaskCreatePinnedToCore(ringer_task, "ringer", 3072, NULL, 2, NULL, 0);
}
