/*
 * node_app.cpp — comandos, respostas e telemetria do protocolo ADAILSILVA_V1.
 * Veja node_app.h e doc/PROTOCOLO_ADAILSILVA_V1.md.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "esp_system.h"
#include "esp_timer.h"

#include "node_build.h"
#include "node_config.h"
#include "node_state.h"
#include "node_relay.h"
#include "node_pzem.h"
#include "node_app.h"

#define REPLY_QUEUE     4
#define PZEM_CMD_MAX_MS 5000        /* rede de segurança: pedido PZEM sem fim */

static uint32_t millis(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static uint8_t   bootReason;
static bool      bootPending = true;    /* BOOT na primeira telemetria */
static bool      sendNow;

/* fila de respostas */
static AppReply  q[REPLY_QUEUE];
static uint8_t   qHead, qLen;

/* deduplicação: último seq != 0 e a resposta dada */
static uint8_t   lastSeq;
static bool      lastValid;
static AppReply  lastReply;

/* comando PZEM em andamento */
static bool      pend;
static uint8_t   pendSeq, pendOp, pendCh;
static uint32_t  pendSince;

static AppLastCmd lastCmd;

/* ------------------------------------------------------------------ */
const char *appOpName(uint8_t op)
{
    switch (op) {
    case OP_STATUS:               return "STATUS";
    case OP_INTERVALO:            return "INTERVALO";
    case OP_ENVIAR_AGORA:         return "ENVIAR_AGORA";
    case OP_CONFIRMADO:           return "CONFIRMADO";
    case OP_CLASSE:               return "CLASSE";
    case OP_REINICIAR:            return "REINICIAR";
    case OP_RELE_DEFINIR:         return "RELE_DEFINIR";
    case OP_RELE_PULSO:           return "RELE_PULSO";
    case OP_RELE_MASCARA:         return "RELE_MASCARA";
    case OP_RELE_LER:             return "RELE_LER";
    case OP_PZEM_LER:             return "PZEM_LER";
    case OP_PZEM_ZERAR_ENERGIA:   return "PZEM_ZERAR_ENERGIA";
    case OP_PZEM_LIMITE_POTENCIA: return "PZEM_LIMITE_POTENCIA";
    default:                      return "?";
    }
}

const char *appStatusName(uint8_t st)
{
    switch (st) {
    case ST_OK:                  return "OK";
    case ST_OPCODE_DESCONHECIDO: return "OPCODE_DESCONHECIDO";
    case ST_PARAMETRO_INVALIDO:  return "PARAMETRO_INVALIDO";
    case ST_PERIFERICO_AUSENTE:  return "PERIFERICO_AUSENTE";
    case ST_FALHA_PERIFERICO:    return "FALHA_PERIFERICO";
    case ST_OCUPADO:             return "OCUPADO";
    default:                     return "?";
    }
}

static uint8_t mapResetReason(esp_reset_reason_t r)
{
    switch (r) {
    case ESP_RST_POWERON:  return BOOT_ENERGIZACAO;
    case ESP_RST_SW:       return BOOT_SOFTWARE;
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:      return BOOT_WATCHDOG;
    case ESP_RST_BROWNOUT: return BOOT_BROWNOUT;
    case ESP_RST_EXT:      return BOOT_PINO_RESET;
    default:               return BOOT_DESCONHECIDO;   /* pânico, deep sleep, ... */
    }
}

void appInit(void)
{
    bootReason = mapResetReason(esp_reset_reason());
    printf("[APP] Protocolo ADAILSILVA_V1: comandos na porta %u, respostas na %u, telemetria na %u. "
           "Motivo do boot: %u.\r\n", PROTO_PORT_CMD, PROTO_PORT_RESP, PROTO_PORT_TELEM, bootReason);
}

uint8_t appBootReason(void) { return bootReason; }

/* ------------------------------------------------------------------ */
static void saveCfg(void)
{
    nodeConfigSave(&cfg);
    nodeCfgSetShared(&cfg);
}

static void push(const AppReply *r)
{
    if (qLen == REPLY_QUEUE) {                    /* fila cheia: descarta a mais velha */
        qHead = (qHead + 1) % REPLY_QUEUE;
        qLen--;
    }
    q[(qHead + qLen) % REPLY_QUEUE] = *r;
    qLen++;
}

static void note(uint8_t seq, uint8_t op, uint8_t st, bool dup)
{
    lastCmd.valid  = true;
    lastCmd.seq    = seq;
    lastCmd.op     = op;
    lastCmd.status = st;
    lastCmd.dup    = dup;
    lastCmd.atMs   = millis();
}

/* Monta, guarda para a deduplicação e enfileira a resposta. */
static void reply(uint8_t seq, uint8_t op, uint8_t st, const uint8_t *data, uint8_t n, int32_t rebootMs = -1)
{
    AppReply r;
    r.b[0] = seq;
    r.b[1] = op;
    r.b[2] = st;
    if (n > sizeof(r.b) - PROTO_RESP_HDR) n = sizeof(r.b) - PROTO_RESP_HDR;
    if (n) memcpy(r.b + PROTO_RESP_HDR, data, n);
    r.len = (uint8_t)(PROTO_RESP_HDR + n);
    r.rebootMs = rebootMs;
    /* OCUPADO não entra na deduplicação: o servidor repete o mesmo seq e
     * o comando precisa ser executado quando o nó estiver livre */
    if (seq && st != ST_OCUPADO) {
        lastSeq = seq;
        lastReply = r;
        lastValid = true;
    }
    push(&r);
    note(seq, op, st, false);
    printf("[CMD] seq %u %s -> %s\r\n", seq, appOpName(op), appStatusName(st));
}

static uint8_t relayData(uint8_t *d)
{
    d[0] = relayCount();
    protoPut16(d + 1, relayMap());
    return 3;
}

static void statusData(uint8_t *d)
{
    ProtoStatus s;
    protoParseVersion(NODE_FW_VERSION, &s.fwMaior, &s.fwMenor, &s.fwCorrecao);
    s.uptime_s    = (uint32_t)(esp_timer_get_time() / 1000000);
    s.intervalo_s = cfg.txInterval;
    s.classe      = nodeClassCurrent();
    s.confirmado  = cfg.confirmed;
    s.qtdReles    = relayCount();
    s.mapaReles   = relayMap();
    s.qtdPzem     = pzemCount();
    s.motivoBoot  = bootReason;
    protoPutStatus(d, &s);
}

/* ------------------------------------------------------------------ */
void appCommand(const uint8_t *d, uint8_t len)
{
    if (!len) return;
    uint8_t seq = d[0];

    /* mesmo seq: não executa de novo, só reenvia a resposta guardada */
    if (seq && seq == lastSeq) {
        if (pend && pendSeq == seq) {
            printf("[CMD] seq %u repetido: comando ainda em execução, a resposta sai ao terminar.\r\n", seq);
            return;
        }
        if (lastValid) {
            printf("[CMD] seq %u repetido: reenviando a resposta (%s), sem executar de novo.\r\n",
                   seq, appStatusName(lastReply.b[2]));
            AppReply r = lastReply;
            r.rebootMs = -1;                      /* um REINICIAR repetido não reinicia outra vez */
            push(&r);
            note(seq, lastReply.b[1], lastReply.b[2], true);
            return;
        }
    }
    if (len < 2) { reply(seq, 0, ST_PARAMETRO_INVALIDO, NULL, 0); return; }

    uint8_t op = d[1];
    const uint8_t *p = d + 2;
    uint8_t n = len - 2;
    uint8_t out[PROTO_RESP_MAX];
    bool known = (op >= OP_STATUS && op <= OP_REINICIAR) || (op >= OP_RELE_DEFINIR && op <= OP_RELE_LER) ||
                 (op >= OP_PZEM_LER && op <= OP_PZEM_LIMITE_POTENCIA);

    if (!known) { reply(seq, op, ST_OPCODE_DESCONHECIDO, NULL, 0); return; }
    if (pend)   { reply(seq, op, ST_OCUPADO, NULL, 0); return; }

#define NEED(k) do { if (n < (k)) { reply(seq, op, ST_PARAMETRO_INVALIDO, NULL, 0); return; } } while (0)
    switch (op) {
    case OP_STATUS:
        statusData(out);
        reply(seq, op, ST_OK, out, PROTO_STATUS_LEN);
        return;

    case OP_INTERVALO: {
        NEED(4);
        uint32_t s = protoGet32(p);
        if (s < PROTO_INTERVALO_MIN || s > PROTO_INTERVALO_MAX) { reply(seq, op, ST_PARAMETRO_INVALIDO, NULL, 0); return; }
        if (cfg.txInterval != s) {
            cfg.txInterval = s;
            saveCfg();
            nodeIntervalChanged();
        }
        protoPut32(out, s);
        reply(seq, op, ST_OK, out, 4);
        return;
    }

    case OP_ENVIAR_AGORA:
        sendNow = true;                           /* a telemetria sai logo depois da resposta */
        reply(seq, op, ST_OK, NULL, 0);
        return;

    case OP_CONFIRMADO:
        NEED(1);
        if (p[0] > 1) { reply(seq, op, ST_PARAMETRO_INVALIDO, NULL, 0); return; }
        if (cfg.confirmed != p[0]) { cfg.confirmed = p[0]; saveCfg(); }
        reply(seq, op, ST_OK, NULL, 0);
        return;

    case OP_CLASSE:
        NEED(1);
        if ((p[0] != 'A' && p[0] != 'C') || !nodeClassSupported(p[0])) {
            reply(seq, op, ST_PARAMETRO_INVALIDO, NULL, 0);
            return;
        }
        if (cfg.lwClass != p[0]) { cfg.lwClass = p[0]; saveCfg(); }
        nodeClassApply(p[0]);
        reply(seq, op, ST_OK, NULL, 0);
        return;

    case OP_REINICIAR: {
        NEED(2);
        uint16_t ms = protoGet16(p);
        if (ms > PROTO_REINICIAR_MAX_MS) { reply(seq, op, ST_PARAMETRO_INVALIDO, NULL, 0); return; }
        reply(seq, op, ST_OK, NULL, 0, ms);       /* a resposta sai antes de reiniciar */
        return;
    }

    case OP_RELE_DEFINIR:
        NEED(2);
        if (p[1] > RELAY_TOGGLE) { reply(seq, op, ST_PARAMETRO_INVALIDO, NULL, 0); return; }
        if (!relaySet(p[0], p[1], false)) { reply(seq, op, ST_PERIFERICO_AUSENTE, NULL, 0); return; }
        reply(seq, op, ST_OK, out, relayData(out));
        return;

    case OP_RELE_PULSO: {
        NEED(6);
        uint32_t ms = protoGet32(p + 2);
        if (p[1] > 1 || ms < PROTO_PULSO_MIN_MS || ms > PROTO_PULSO_MAX_MS) {
            reply(seq, op, ST_PARAMETRO_INVALIDO, NULL, 0);
            return;
        }
        if (!relayPulse(p[0], p[1], ms)) { reply(seq, op, ST_PERIFERICO_AUSENTE, NULL, 0); return; }
        reply(seq, op, ST_OK, out, relayData(out));
        return;
    }

    case OP_RELE_MASCARA:
        NEED(4);
        if (!relayApplyMask(protoGet16(p), protoGet16(p + 2), false)) {
            reply(seq, op, ST_PERIFERICO_AUSENTE, NULL, 0);
            return;
        }
        reply(seq, op, ST_OK, out, relayData(out));
        return;

    case OP_RELE_LER:
        reply(seq, op, ST_OK, out, relayData(out));
        return;

    case OP_PZEM_LER:
    case OP_PZEM_ZERAR_ENERGIA:
    case OP_PZEM_LIMITE_POTENCIA: {
        NEED(op == OP_PZEM_LIMITE_POTENCIA ? 3 : 1);
        uint16_t w = op == OP_PZEM_LIMITE_POTENCIA ? protoGet16(p + 1) : 0;
        if (w > PROTO_PZEM_W_MAX) { reply(seq, op, ST_PARAMETRO_INVALIDO, NULL, 0); return; }
        if (p[0] >= pzemCount()) { reply(seq, op, ST_PERIFERICO_AUSENTE, NULL, 0); return; }
        uint8_t kind = op == OP_PZEM_LER ? PZEM_REQ_READ : op == OP_PZEM_ZERAR_ENERGIA ? PZEM_REQ_RESET_ENERGY
                                                                                      : PZEM_REQ_POWER_LIMIT;
        if (!pzemRequest(kind, p[0], w)) { reply(seq, op, ST_OCUPADO, NULL, 0); return; }
        pend = true;                              /* a resposta sai em appPoll() */
        pendSeq = seq;
        pendOp = op;
        pendCh = p[0];
        pendSince = millis();
        if (seq) { lastSeq = seq; lastValid = false; }
        note(seq, op, ST_OK, false);
        printf("[CMD] seq %u %s medidor %u: consultando o PZEM...\r\n", seq, appOpName(op), p[0]);
        return;
    }
    }
#undef NEED
}

void appPoll(void)
{
    if (!pend) return;
    PzemLeitura l;
    int r = pzemResult(&l);
    if (r == PZEM_RES_BUSY && millis() - pendSince < PZEM_CMD_MAX_MS) return;
    if (r == PZEM_RES_NONE && millis() - pendSince < PZEM_CMD_MAX_MS) return;
    pend = false;
    if (r == PZEM_RES_OK) {
        uint8_t out[1 + PROTO_PZEM_LEN];
        uint8_t n = 0;
        if (pendOp == OP_PZEM_LER) {
            out[0] = pendCh;
            protoPutPzem(out + 1, &l);
            n = sizeof(out);
        }
        reply(pendSeq, pendOp, ST_OK, out, n);
    } else {
        reply(pendSeq, pendOp, ST_FALHA_PERIFERICO, NULL, 0);
    }
}

bool appReplyPending(void) { return qLen != 0; }

bool appTakeReply(AppReply *r, size_t max)
{
    if (!qLen) return false;
    *r = q[qHead];
    qHead = (qHead + 1) % REPLY_QUEUE;
    qLen--;
    if (r->len > max) {                           /* não cabe no DR atual */
        printf("[CMD] Resposta de %u bytes não cabe no DR atual (máx. %u): vai só seq|opcode|status.\r\n",
               r->len, (unsigned)max);
        r->len = PROTO_RESP_HDR;
    }
    return true;
}

bool appTakeSendNow(void)
{
    bool v = sendNow;
    sendNow = false;
    return v;
}

/* ------------------------------------------------------------------ */
size_t appBuildTelemetry(uint8_t *buf, size_t cap)
{
    uint8_t v[PROTO_PZEM_LEN];
    size_t n = 0, t;

    relayData(v);                                 /* relés: sempre (qtd 0 se não houver) */
    if ((t = protoTlvAdd(buf, n, cap, TLV_RELES, 0, v, 3))) n = t;

    for (uint8_t ch = 0; ch < pzemCount(); ch++) {
        PzemState s;
        pzemGet(ch, &s);
        /* leitura velha (medidor parou de responder) também vira PZEM_FALHA */
        bool fresh = s.valid && s.ok && s.ageMs <= (uint32_t)cfg.pzemPoll * 3000UL + 2000UL;
        if (fresh) {
            protoPutPzem(v, &s.l);
            t = protoTlvAdd(buf, n, cap, TLV_PZEM, ch, v, PROTO_PZEM_LEN);
        } else {
            t = protoTlvAdd(buf, n, cap, TLV_PZEM_FALHA, ch, NULL, 0);
        }
        if (t) n = t;
    }

    if (bootPending) {
        v[0] = bootReason;
        if ((t = protoTlvAdd(buf, n, cap, TLV_BOOT, 0, v, 1))) n = t;
    }
    return n;
}

void appTelemetrySent(void) { bootPending = false; }

void appLastCmd(AppLastCmd *out) { *out = lastCmd; }

/* ------------------------------------------------------------------ */
/* Console serial                                                     */
/* ------------------------------------------------------------------ */
void appConsoleHelp(void)
{
    printf("Atuadores/sensores: io | rele <canal|todos> <0|1|2> | reles <gpio,gpio,...|nenhum> [baixo=<hex>] |\r\n"
           "  pzem <qtd> [uart rx tx] | pzem_end <canal> <hex> | uplink <v1|fixo>   (config. vale após reboot)\r\n");
}

static void printIo(void)
{
    uint16_t m = relayMap(), pm = relayPulseMask();
    printf("Relés: %u", relayCount());
    for (uint8_t i = 0; i < relayCount(); i++)
        printf("  R%u(GPIO %d)=%s%s", i, relayPin(i), (m >> i) & 1 ? "LIG" : "desl", (pm >> i) & 1 ? "*pulso" : "");
    printf("\r\n");
    for (uint8_t ch = 0; ch < pzemCount(); ch++) {
        PzemState s;
        pzemGet(ch, &s);
        if (!s.valid) {
            printf("PZEM %u (0x%02X): sem leitura (%lu falha(s))\r\n", ch, pzemAddr(ch), (unsigned long)s.fails);
            continue;
        }
        printf("PZEM %u (0x%02X): %u.%u V  %lu.%03lu A  %lu.%lu W  %lu Wh  %u.%u Hz  FP 0.%02u%s  (há %lu s%s)\r\n",
               ch, pzemAddr(ch), s.l.tensao_dV / 10, s.l.tensao_dV % 10,
               (unsigned long)(s.l.corrente_mA / 1000), (unsigned long)(s.l.corrente_mA % 1000),
               (unsigned long)(s.l.potencia_dW / 10), (unsigned long)(s.l.potencia_dW % 10),
               (unsigned long)s.l.energia_Wh, s.l.frequencia_dHz / 10, s.l.frequencia_dHz % 10,
               s.l.fp_centesimos, s.l.alarme ? "  ALARME" : "", (unsigned long)(s.ageMs / 1000),
               s.ok ? "" : ", última tentativa sem resposta");
    }
    printf("Uplink: %s · classe %c · confirmado %u · intervalo %lu s\r\n",
           cfg.upMode == NODE_UP_FIXED ? "payload fixo" : "telemetria ADAILSILVA_V1 (porta 20)",
           nodeClassCurrent(), cfg.confirmed, (unsigned long)cfg.txInterval);
}

bool appConsole(const char *line)
{
    if (!strcmp(line, "io")) {
        printIo();
        return true;
    }
    if (!strncmp(line, "rele ", 5)) {
        char ch[8] = "";
        unsigned a = 9;
        if (sscanf(line + 5, "%7s %u", ch, &a) != 2 || a > 2) { printf("Uso: rele <canal|todos> <0|1|2>\r\n"); return true; }
        uint8_t c = !strcmp(ch, "todos") ? 0xFF : (uint8_t)atoi(ch);
        if (!relaySet(c, (uint8_t)a, true)) printf("Relé inexistente (configurados: %u).\r\n", relayCount());
        else printf("Relés: 0x%04X\r\n", relayMap());
        return true;
    }
    if (!strncmp(line, "reles ", 6)) {
        NodeConfig n = cfg;
        const char *p = line + 6;
        n.relayCount = 0;
        for (int i = 0; i < RELAY_MAX; i++) n.relayPin[i] = -1;
        if (strncmp(p, "nenhum", 6)) {
            while (*p && *p != ' ' && n.relayCount < RELAY_MAX) {
                char *e;
                long g = strtol(p, &e, 10);
                if (e == p || g < 0 || g > 48) { printf("GPIO inválido.\r\n"); return true; }
                n.relayPin[n.relayCount++] = (int8_t)g;
                p = (*e == ',') ? e + 1 : e;
            }
        }
        const char *b = strstr(line, "baixo=");
        if (b) n.relayActiveLow = (uint8_t)strtoul(b + 6, NULL, 16);
        nodeConfigSanitize(&n);
        cfg = n;
        nodeConfigSave(&cfg);
        nodeCfgSetShared(&cfg);
        printf("%u relé(s) salvos; nível baixo 0x%02X. Reinicie (reboot) para valer.\r\n", n.relayCount, n.relayActiveLow);
        return true;
    }
    if (!strncmp(line, "pzem ", 5)) {
        unsigned q = 99, u = 0;
        int rx = -2, tx = -2;
        int k = sscanf(line + 5, "%u %u %d %d", &q, &u, &rx, &tx);
        if (k < 1 || q > PZEM_MAX || (k > 1 && k != 4)) { printf("Uso: pzem <0..%u> [uart(1|2) rx tx]\r\n", PZEM_MAX); return true; }
        NodeConfig n = cfg;
        n.pzemCount = (uint8_t)q;
        if (k == 4) { n.pzemUart = (uint8_t)u; n.pzemRx = (int8_t)rx; n.pzemTx = (int8_t)tx; }
        nodeConfigSanitize(&n);
        cfg = n;
        nodeConfigSave(&cfg);
        nodeCfgSetShared(&cfg);
        printf("PZEM: %u medidor(es), UART%u RX %d TX %d. Reinicie (reboot) para valer.\r\n",
               n.pzemCount, n.pzemUart, n.pzemRx, n.pzemTx);
        return true;
    }
    if (!strncmp(line, "pzem_end ", 9)) {
        unsigned c = 99, a = 0;
        if (sscanf(line + 9, "%u %x", &c, &a) != 2 || c >= PZEM_MAX || a < 1 || a > 0xF8) {
            printf("Uso: pzem_end <canal 0..%u> <endereço hex 01..F8>\r\n", PZEM_MAX - 1);
            return true;
        }
        cfg.pzemAddr[c] = (uint8_t)a;
        nodeConfigSave(&cfg);
        nodeCfgSetShared(&cfg);
        printf("Medidor %u: endereço 0x%02X. Reinicie (reboot) para valer.\r\n", c, a);
        return true;
    }
    if (!strncmp(line, "uplink ", 7)) {
        const char *m = line + 7;
        if (strcmp(m, "v1") && strcmp(m, "fixo")) { printf("Uso: uplink <v1|fixo>\r\n"); return true; }
        cfg.upMode = !strcmp(m, "fixo") ? NODE_UP_FIXED : NODE_UP_TELEMETRY;
        nodeConfigSave(&cfg);
        nodeCfgSetShared(&cfg);
        printf("Uplink periódico: %s (já vale).\r\n", cfg.upMode == NODE_UP_FIXED ? "payload fixo" : "telemetria ADAILSILVA_V1");
        return true;
    }
    return false;
}
