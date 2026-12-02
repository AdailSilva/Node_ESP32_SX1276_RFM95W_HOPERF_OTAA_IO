/*
 * node_relay.cpp — relés: GPIO, NVS e pulsos por esp_timer. Veja node_relay.h.
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "nvs.h"
#include "node_relay.h"

static portMUX_TYPE   mux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t        count;
static int8_t         pins[RELAY_MAX];
static uint8_t        activeLow;
static uint16_t       state;            /* estado atual (lógico)                  */
static uint16_t       pulseMask;        /* canais em pulso                        */
static uint16_t       prePulse;         /* estado de cada canal antes do pulso    */
static uint16_t       saved;            /* último mapa gravado na NVS             */
static volatile bool  changed;          /* pede telemetria                        */
static esp_timer_handle_t timers[RELAY_MAX];

/* Estado que vai para a NVS: durante um pulso, o de antes dele. */
static uint16_t stableMap(void)
{
    return (uint16_t)((state & ~pulseMask) | (prePulse & pulseMask));
}

static void drive(uint8_t ch, bool on)
{
    if (pins[ch] < 0) return;
    bool level = (activeLow >> ch) & 1 ? !on : on;
    gpio_set_level((gpio_num_t)pins[ch], level ? 1 : 0);
}

static void pulseEnd(void *arg)
{
    uint8_t ch = (uint8_t)(uintptr_t)arg;
    portENTER_CRITICAL(&mux);
    if (pulseMask & (1u << ch)) {
        pulseMask &= ~(1u << ch);
        state = (uint16_t)((state & ~(1u << ch)) | (prePulse & (1u << ch)));
        drive(ch, (state >> ch) & 1);
        changed = true;
    }
    portEXIT_CRITICAL(&mux);
}

static uint16_t loadSaved(void)
{
    nvs_handle_t h;
    uint16_t v = 0;
    if (nvs_open("nodeio", NVS_READONLY, &h) == ESP_OK) {
        nvs_get_u16(h, "relays", &v);
        nvs_close(h);
    }
    return v;
}

/* GPIO já usado pelo rádio, pelo botão do Soft AP ou pelo PZEM. */
static bool pinBusy(const NodeConfig *c, int p)
{
    const int8_t used[] = { c->pinSclk, c->pinMiso, c->pinMosi, c->pinNss, c->pinRst,
                            c->pinDio0, c->pinDio1, c->pinDio2, c->bootPin };
    for (size_t i = 0; i < sizeof(used); i++)
        if (used[i] == p) return true;
    if (c->pzemCount && (c->pzemRx == p || c->pzemTx == p)) return true;
    return false;
}

void relayInit(const NodeConfig *c)
{
    count     = c->relayCount > RELAY_MAX ? RELAY_MAX : c->relayCount;
    activeLow = c->relayActiveLow;
    saved     = loadSaved();
    state     = (uint16_t)(saved & ((1u << count) - 1));
    pulseMask = prePulse = 0;

    for (uint8_t ch = 0; ch < RELAY_MAX; ch++) {
        pins[ch] = -1;
        if (ch >= count) continue;
        int p = c->relayPin[ch];
        bool dup = false;
        for (uint8_t k = 0; k < ch; k++) dup |= (pins[k] == p);
        if (p < 0 || !GPIO_IS_VALID_OUTPUT_GPIO(p) || pinBusy(c, p) || dup) {
            printf("[RELÉ] Relé %u: GPIO %d inválido ou já usado — canal sem saída.\r\n", ch, p);
            continue;
        }
        pins[ch] = (int8_t)p;
        gpio_reset_pin((gpio_num_t)p);
        drive(ch, (state >> ch) & 1);                 /* nível certo antes de virar saída */
        gpio_set_direction((gpio_num_t)p, GPIO_MODE_OUTPUT);
        drive(ch, (state >> ch) & 1);

        esp_timer_create_args_t a = {};
        a.callback = pulseEnd;
        a.arg = (void *)(uintptr_t)ch;
        a.dispatch_method = ESP_TIMER_TASK;
        a.name = "rele";
        esp_timer_create(&a, &timers[ch]);
    }
    if (count)
        printf("[RELÉ] %u relé(s), estados restaurados da NVS: 0x%04X\r\n", count, state);
}

uint8_t  relayCount(void) { return count; }
int8_t   relayPin(uint8_t ch) { return ch < count ? pins[ch] : -1; }

uint16_t relayMap(void)
{
    portENTER_CRITICAL(&mux);
    uint16_t v = state;
    portEXIT_CRITICAL(&mux);
    return v;
}

uint16_t relayPulseMask(void)
{
    portENTER_CRITICAL(&mux);
    uint16_t v = pulseMask;
    portEXIT_CRITICAL(&mux);
    return v;
}

/* Muda um canal (dentro do spinlock). */
static void setOne(uint8_t ch, uint8_t action)
{
    bool on = action == RELAY_TOGGLE ? !((state >> ch) & 1) : action == RELAY_ON;
    if (pulseMask & (1u << ch)) {                     /* comando novo cancela o pulso */
        pulseMask &= ~(1u << ch);
        if (timers[ch]) esp_timer_stop(timers[ch]);
    }
    state = on ? (uint16_t)(state | (1u << ch)) : (uint16_t)(state & ~(1u << ch));
    drive(ch, on);
}

bool relaySet(uint8_t ch, uint8_t action, bool notify)
{
    if (action > RELAY_TOGGLE || !count) return false;
    if (ch != 0xFF && ch >= count) return false;
    portENTER_CRITICAL(&mux);
    for (uint8_t i = 0; i < count; i++)
        if (ch == 0xFF || ch == i) setOne(i, action);
    if (notify) changed = true;
    portEXIT_CRITICAL(&mux);
    return true;
}

bool relayApplyMask(uint16_t mask, uint16_t values, bool notify)
{
    if (mask & ~((1u << count) - 1)) return false;
    portENTER_CRITICAL(&mux);
    for (uint8_t i = 0; i < count; i++)
        if (mask & (1u << i)) setOne(i, (values >> i) & 1 ? RELAY_ON : RELAY_OFF);
    if (notify && mask) changed = true;
    portEXIT_CRITICAL(&mux);
    return true;
}

bool relayPulse(uint8_t ch, bool on, uint32_t ms)
{
    if (ch >= count) return false;
    portENTER_CRITICAL(&mux);
    if (!(pulseMask & (1u << ch)))                    /* pulso sobre pulso: guarda o original */
        prePulse = (uint16_t)((prePulse & ~(1u << ch)) | (state & (1u << ch)));
    if (timers[ch]) esp_timer_stop(timers[ch]);
    pulseMask |= (uint16_t)(1u << ch);
    state = on ? (uint16_t)(state | (1u << ch)) : (uint16_t)(state & ~(1u << ch));
    drive(ch, on);
    portEXIT_CRITICAL(&mux);
    if (timers[ch])
        esp_timer_start_once(timers[ch], (uint64_t)ms * 1000ULL);
    else
        pulseEnd((void *)(uintptr_t)ch);              /* canal sem GPIO: termina na hora */
    return true;
}

void relayService(void)
{
    portENTER_CRITICAL(&mux);
    uint16_t v = stableMap();
    portEXIT_CRITICAL(&mux);
    if (v == saved) return;
    nvs_handle_t h;
    if (nvs_open("nodeio", NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_set_u16(h, "relays", v) == ESP_OK && nvs_commit(h) == ESP_OK)
            saved = v;
        nvs_close(h);
    }
}

bool relayTakeChanged(void)
{
    portENTER_CRITICAL(&mux);
    bool c = changed;
    changed = false;
    portEXIT_CRITICAL(&mux);
    return c;
}
