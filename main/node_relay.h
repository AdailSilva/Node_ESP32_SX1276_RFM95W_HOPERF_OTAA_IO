/*
 * node_relay.h — relés (0 a RELAY_MAX canais) com GPIO e nível ativo
 * configuráveis na página (NodeConfig).
 *
 * - Estado lógico: bit n do mapa = relé n LIGADO (independe do nível ativo).
 * - Os estados ficam na NVS (namespace "nodeio", chave "relays") e voltam ao
 *   ligar. Um PULSO em andamento não é gravado: depois de um reinício o relé
 *   volta ao estado anterior ao pulso.
 * - O fim do pulso é marcado por um esp_timer (não bloqueia o laço do LMiC):
 *   o relé volta ao estado anterior e relayTakeChanged() avisa o laço, que
 *   manda uma telemetria com o TLV de relés.
 * - Pode ser chamado do laço LoRaWAN, da tarefa da página e do esp_timer:
 *   o estado é protegido por um spinlock; a gravação na NVS é feita só pelo
 *   laço LoRaWAN, em relayService().
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef NODE_RELAY_H
#define NODE_RELAY_H

#include <stdint.h>
#include <stdbool.h>
#include "node_config.h"

enum { RELAY_OFF = 0, RELAY_ON = 1, RELAY_TOGGLE = 2 };

/* Configura os GPIOs de c (chamada uma vez, no boot) e restaura os estados. */
void     relayInit(const NodeConfig *c);
uint8_t  relayCount(void);
uint16_t relayMap(void);            /* estados atuais (durante um pulso, o do pulso) */
uint16_t relayPulseMask(void);      /* canais com pulso em andamento */
int8_t   relayPin(uint8_t ch);      /* -1 = canal sem GPIO válido */

/* ch 0..n-1 ou 0xFF (todos). Cancela um pulso em andamento no canal.
 * notify = mudança que não veio de um comando LoRaWAN (página, app):
 * gera telemetria. false = canal inexistente. */
bool relaySet(uint8_t ch, uint8_t action, bool notify);
/* Aplica values só nos bits de mask. false = mask cita canal inexistente. */
bool relayApplyMask(uint16_t mask, uint16_t values, bool notify);
/* Pulso: estado durante ms milissegundos, depois volta ao anterior. */
bool relayPulse(uint8_t ch, bool state, uint32_t ms);

/* Laço LoRaWAN: grava na NVS o que mudou. */
void relayService(void);
/* true uma vez depois de uma mudança que precisa de telemetria (fim de pulso,
 * comando da página ou do app). */
bool relayTakeChanged(void);

#endif
