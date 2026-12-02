/*
 * node_pzem.cpp — barramento Modbus RTU dos PZEM-004T v3. Veja node_pzem.h.
 *
 * Por que uma tarefa separada: uma leitura leva ~35 ms no fio (8 bytes de ida,
 * 25 de volta a 9600 bps) e, com o medidor desligado, até PZEM_TIMEOUT_MS x
 * PZEM_TRIES. O laço do LMiC precisa abrir RX1/RX2 com precisão de poucos ms;
 * por isso ele nunca toca na UART: só lê o último resultado (pzemGet) e pede
 * operações assíncronas (pzemRequest / pzemResult).
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "node_pzem.h"

static uint32_t millis(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static uint8_t      count, addrs[PZEM_MAX];
static uart_port_t  port;
static uint16_t     pollS;
static bool         busOk;
static TaskHandle_t task;

static struct {
    bool        valid, ok, failLogged;
    uint32_t    atMs, fails;
    PzemLeitura l;
} meters[PZEM_MAX];

/* pedido assíncrono */
static volatile uint8_t  reqKind, reqCh;
static volatile uint16_t reqArg;
static volatile int      res = PZEM_RES_NONE;
static PzemLeitura       resL;

uint8_t pzemCount(void) { return count; }
uint8_t pzemAddr(uint8_t ch) { return ch < count ? addrs[ch] : 0; }

/* Uma transação: manda req e espera want bytes. Devolve os bytes lidos. */
static int xfer(const uint8_t *req, size_t n, uint8_t *in, size_t want)
{
    uart_flush_input(port);
    uart_write_bytes(port, req, n);
    uart_wait_tx_done(port, pdMS_TO_TICKS(50));
    int got = uart_read_bytes(port, in, want, pdMS_TO_TICKS(PZEM_TIMEOUT_MS));
    vTaskDelay(pdMS_TO_TICKS(5));                 /* silêncio entre quadros (> 3,5 caracteres) */
    return got < 0 ? 0 : got;
}

static bool readMeter(uint8_t ch, PzemLeitura *l)
{
    uint8_t req[PZEM_READ_REQ_LEN], in[PZEM_READ_RESP_LEN];
    pzemBuildRead(addrs[ch], req);
    for (int t = 0; t < PZEM_TRIES; t++) {
        int got = xfer(req, sizeof(req), in, sizeof(in));
        if (pzemParseRead(addrs[ch], in, got, l))
            return true;
    }
    return false;
}

static void store(uint8_t ch, bool ok, const PzemLeitura *l)
{
    bool logOk = false, logFail = false;
    portENTER_CRITICAL(&mux);
    meters[ch].ok = ok;
    if (ok) {
        meters[ch].l = *l;
        meters[ch].valid = true;
        meters[ch].atMs = millis();
        logOk = meters[ch].failLogged;
        meters[ch].failLogged = false;
    } else {
        meters[ch].fails++;
        logFail = !meters[ch].failLogged;
        meters[ch].failLogged = true;
    }
    portEXIT_CRITICAL(&mux);
    /* só as mudanças vão para o log (sem medidor ligado não enche a tela) */
    if (logFail)
        printf("[PZEM] Medidor %u (endereço 0x%02X) não responde — confira fios, 5 V e endereço.\r\n", ch, addrs[ch]);
    if (logOk)
        printf("[PZEM] Medidor %u (endereço 0x%02X) voltou a responder.\r\n", ch, addrs[ch]);
}

static bool doCommand(uint8_t kind, uint8_t ch, uint16_t arg, PzemLeitura *l)
{
    if (kind == PZEM_REQ_READ) {
        bool ok = readMeter(ch, l);
        store(ch, ok, l);
        return ok;
    }
    uint8_t req[PZEM_WRITE_LEN], in[PZEM_WRITE_LEN];
    size_t n = kind == PZEM_REQ_RESET_ENERGY ? pzemBuildResetEnergy(addrs[ch], req)
                                             : pzemBuildPowerAlarm(addrs[ch], arg, req);
    for (int t = 0; t < PZEM_TRIES; t++)
        if (pzemCheckEcho(req, n, in, xfer(req, n, in, n)))
            return true;
    return false;
}

static void pzemTask(void *)
{
    uint32_t lastPoll = 0;
    bool first = true;
    for (;;) {
        if (res == PZEM_RES_BUSY) {
            PzemLeitura l = {};
            bool ok = doCommand(reqKind, reqCh, reqArg, &l);
            portENTER_CRITICAL(&mux);
            resL = l;
            res = ok ? PZEM_RES_OK : PZEM_RES_FAIL;
            portEXIT_CRITICAL(&mux);
        } else if (first || millis() - lastPoll >= pollS * 1000UL) {
            first = false;
            lastPoll = millis();
            for (uint8_t ch = 0; ch < count; ch++) {
                PzemLeitura l;
                bool ok = readMeter(ch, &l);
                store(ch, ok, &l);
                if (res == PZEM_RES_BUSY) break;      /* pedido do protocolo passa na frente */
            }
        }
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
    }
}

void pzemInit(const NodeConfig *c)
{
    count = c->pzemCount > PZEM_MAX ? PZEM_MAX : c->pzemCount;
    memcpy(addrs, c->pzemAddr, sizeof(addrs));
    pollS = c->pzemPoll ? c->pzemPoll : 5;
    port  = c->pzemUart == 1 ? UART_NUM_1 : UART_NUM_2;
    if (!count) return;

    int rx = c->pzemRx, tx = c->pzemTx;
    if (rx < 0 || tx < 0 || rx == tx || !GPIO_IS_VALID_GPIO(rx) || !GPIO_IS_VALID_OUTPUT_GPIO(tx)) {
        printf("[PZEM] Pinos inválidos (RX %d, TX %d): medidores sem leitura.\r\n", rx, tx);
        return;
    }
    uart_config_t u = {};
    u.baud_rate  = 9600;
    u.data_bits  = UART_DATA_8_BITS;
    u.parity     = UART_PARITY_DISABLE;
    u.stop_bits  = UART_STOP_BITS_1;
    u.flow_ctrl  = UART_HW_FLOWCTRL_DISABLE;
    u.source_clk = UART_SCLK_DEFAULT;
    if (uart_driver_install(port, 256, 0, 0, NULL, 0) != ESP_OK ||
        uart_param_config(port, &u) != ESP_OK ||
        uart_set_pin(port, tx, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
        printf("[PZEM] Falha ao abrir a UART%d.\r\n", (int)port);
        return;
    }
    busOk = true;
    printf("[PZEM] %u medidor(es) na UART%d (RX %d, TX %d), leitura a cada %u s.\r\n",
           count, (int)port, rx, tx, pollS);
    xTaskCreatePinnedToCore(pzemTask, "pzem", 3072, NULL, 3, &task, 0);
}

bool pzemGet(uint8_t ch, PzemState *out)
{
    if (ch >= count) return false;
    portENTER_CRITICAL(&mux);
    out->valid = meters[ch].valid;
    out->ok    = meters[ch].ok;
    out->fails = meters[ch].fails;
    out->l     = meters[ch].l;
    uint32_t at = meters[ch].atMs;
    portEXIT_CRITICAL(&mux);
    out->ageMs = out->valid ? millis() - at : 0;
    return true;
}

bool pzemRequest(uint8_t kind, uint8_t ch, uint16_t arg)
{
    if (ch >= count) return false;
    portENTER_CRITICAL(&mux);
    bool busy = res == PZEM_RES_BUSY;
    if (!busy) {
        reqKind = kind;
        reqCh   = ch;
        reqArg  = arg;
        res     = busOk ? PZEM_RES_BUSY : PZEM_RES_FAIL;   /* sem UART: falha na hora */
    }
    portEXIT_CRITICAL(&mux);
    if (!busy && task) xTaskNotifyGive(task);
    return !busy;
}

int pzemResult(PzemLeitura *l)
{
    portENTER_CRITICAL(&mux);
    int r = res;
    if (r == PZEM_RES_OK || r == PZEM_RES_FAIL) {
        if (l) *l = resL;
        res = PZEM_RES_NONE;
    }
    portEXIT_CRITICAL(&mux);
    return r;
}
