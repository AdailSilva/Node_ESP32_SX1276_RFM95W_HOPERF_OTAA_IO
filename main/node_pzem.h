/*
 * node_pzem.h — medidores de energia PZEM-004T v3 (Modbus RTU, 9600 8N1),
 * de 0 a PZEM_MAX no mesmo barramento (UART configurável).
 *
 * A UART fica com uma tarefa própria do FreeRTOS ("pzem", núcleo 0): ela lê
 * todos os medidores a cada cfg.pzemPoll segundos e atende os pedidos do
 * protocolo (ler agora, zerar energia, limite de potência). Cada transação
 * espera a resposta por no máximo PZEM_TIMEOUT_MS. Nada disso roda no laço
 * do LMiC (núcleo 1): as janelas RX1/RX2 e o fim do TX nunca esperam o PZEM.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef NODE_PZEM_H
#define NODE_PZEM_H

#include <stdint.h>
#include <stdbool.h>
#include "node_config.h"
#include "node_proto.h"

#define PZEM_TIMEOUT_MS     300     /* resposta de 25 bytes a 9600 bps ≈ 26 ms */
#define PZEM_TRIES          2       /* tentativas por transação                */

typedef struct {
    bool        valid;              /* já houve uma leitura boa                */
    bool        ok;                 /* a última tentativa respondeu            */
    uint32_t    ageMs;              /* desde a última leitura boa              */
    uint32_t    fails;              /* leituras sem resposta desde o boot      */
    PzemLeitura l;                  /* última leitura boa                      */
} PzemState;

enum { PZEM_REQ_READ = 1, PZEM_REQ_RESET_ENERGY = 2, PZEM_REQ_POWER_LIMIT = 3 };
enum { PZEM_RES_NONE = 0, PZEM_RES_BUSY, PZEM_RES_OK, PZEM_RES_FAIL };

void    pzemInit(const NodeConfig *c);
uint8_t pzemCount(void);
uint8_t pzemAddr(uint8_t ch);
/* Cópia do estado do medidor ch (para a telemetria, /status e o app). */
bool    pzemGet(uint8_t ch, PzemState *out);

/* Pedido assíncrono (um por vez). false = já há um pedido em andamento. */
bool    pzemRequest(uint8_t kind, uint8_t ch, uint16_t arg);
/* PZEM_RES_BUSY enquanto roda; OK/FAIL uma vez (depois volta a NONE).
 * Em PZEM_REQ_READ com OK, *l recebe a leitura. */
int     pzemResult(PzemLeitura *l);

#endif
