/*
 * node_app.h — aplicação do nó: comandos do protocolo ADAILSILVA_V1 (porta 10),
 * respostas (porta 11) e telemetria TLV (porta 20).
 *
 * Roda inteira no laço LoRaWAN (núcleo 1), o mesmo que chama o LMiC; não
 * chama o LMiC: node_main.cpp tira daqui as respostas e a telemetria e faz
 * o envio (fila de uplinks), e fornece os ganchos abaixo (classe, intervalo).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef NODE_APP_H
#define NODE_APP_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "node_proto.h"

/* Resposta pronta para a porta 11. */
typedef struct {
    uint8_t  b[PROTO_RESP_MAX];
    uint8_t  len;
    int32_t  rebootMs;          /* REINICIAR: reinicia rebootMs depois de enviar; -1 = não */
} AppReply;

/* Último comando recebido (página / app). */
typedef struct {
    bool     valid;
    uint8_t  seq, op, status;
    bool     dup;               /* repetido (mesmo seq): resposta reenviada */
    uint32_t atMs;
} AppLastCmd;

void    appInit(void);                      /* depois de relayInit / pzemInit */
uint8_t appBootReason(void);                /* motivo do boot (tabela 5.4)    */

/* Downlink na porta 10 (chamado no laço LoRaWAN). */
void    appCommand(const uint8_t *d, uint8_t len);
/* Termina comandos assíncronos (PZEM). Chamar a cada volta do laço. */
void    appPoll(void);

/* Próxima resposta da fila; max = maior payload do DR atual (se a resposta
 * não couber, vai só seq|opcode|status). false = fila vazia. */
bool    appTakeReply(AppReply *r, size_t max);
bool    appReplyPending(void);
/* ENVIAR_AGORA pediu telemetria (true uma vez). */
bool    appTakeSendNow(void);

/* Telemetria completa (todos os blocos TLV): relés, cada PZEM, BOOT (só na
 * primeira depois de ligar). Devolve o tamanho. */
size_t  appBuildTelemetry(uint8_t *buf, size_t cap);
void    appTelemetrySent(void);             /* a telemetria com BOOT saiu */

void    appLastCmd(AppLastCmd *out);
const char *appOpName(uint8_t op);
const char *appStatusName(uint8_t st);

/* Console serial: comandos de relés, PZEM e formato do uplink.
 * true = a linha era um destes comandos. */
bool    appConsole(const char *line);
void    appConsoleHelp(void);

/* ---- ganchos implementados em node_main.cpp (diferem ABP / OTAA) ---- */
bool    nodeClassSupported(uint8_t cls);    /* 'A' / 'C'                      */
uint8_t nodeClassCurrent(void);
void    nodeClassApply(uint8_t cls);        /* troca a classe no LMiC         */
void    nodeIntervalChanged(void);          /* reagenda o uplink periódico    */

#endif
