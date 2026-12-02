/*
 * node_proto.h — protocolo de aplicação ADAILSILVA_V1 (doc/PROTOCOLO_ADAILSILVA_V1.md).
 *
 * Só codificação e decodificação de bytes: sem ESP-IDF, sem LMiC, sem FreeRTOS.
 * Assim o mesmo código roda no ESP32 e num teste no PC (g++), que confere os
 * vetores de teste da seção 6 do protocolo.
 *
 *   porta 10  downlink   comando   seq | opcode | parâmetros
 *   porta 11  uplink     resposta  seq | opcode | status | dados
 *   porta 20  uplink     telemetria em blocos TLV  tipo | canal | tamanho | valor
 *
 * Inteiros big-endian. O PZEM-004T v3 (Modbus RTU) entrega corrente, potência e
 * energia com a palavra BAIXA primeiro: pzemParseRead() já converte.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef NODE_PROTO_H
#define NODE_PROTO_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define PROTO_VERSION           1

/* ------------------------------ portas ------------------------------ */
#define PROTO_PORT_CMD          10      /* downlink: comando                */
#define PROTO_PORT_RESP         11      /* uplink: resposta a um comando    */
#define PROTO_PORT_TELEM        20      /* uplink: telemetria TLV           */

/* ------------------------------ opcodes ----------------------------- */
enum {
    OP_STATUS               = 0x01,
    OP_INTERVALO            = 0x02,
    OP_ENVIAR_AGORA         = 0x03,
    OP_CONFIRMADO           = 0x04,
    OP_CLASSE               = 0x05,
    OP_REINICIAR            = 0x06,
    OP_RELE_DEFINIR         = 0x20,
    OP_RELE_PULSO           = 0x21,
    OP_RELE_MASCARA         = 0x22,
    OP_RELE_LER             = 0x23,
    OP_PZEM_LER             = 0x30,
    OP_PZEM_ZERAR_ENERGIA   = 0x31,
    OP_PZEM_LIMITE_POTENCIA = 0x32,
};

/* ------------------------------ status ------------------------------ */
enum {
    ST_OK                   = 0x00,
    ST_OPCODE_DESCONHECIDO  = 0x01,
    ST_PARAMETRO_INVALIDO   = 0x02,
    ST_PERIFERICO_AUSENTE   = 0x03,
    ST_FALHA_PERIFERICO     = 0x04,
    ST_OCUPADO              = 0x05,
};

/* --------------------------- tipos de TLV --------------------------- */
enum {
    TLV_RELES               = 0x01,     /* qtd u8, mapa u16                */
    TLV_ENTRADAS            = 0x02,     /* reservado                       */
    TLV_PZEM                = 0x10,     /* bloco PZEM (18 bytes)           */
    TLV_PZEM_FALHA          = 0x11,     /* sem valor                       */
    TLV_ALIMENTACAO         = 0x30,     /* mV u16                          */
    TLV_BOOT                = 0x31,     /* motivo u8                       */
};

/* -------------------------- motivo do boot -------------------------- */
enum {
    BOOT_DESCONHECIDO = 0,
    BOOT_ENERGIZACAO  = 1,
    BOOT_SOFTWARE     = 2,
    BOOT_WATCHDOG     = 3,
    BOOT_BROWNOUT     = 4,
    BOOT_PINO_RESET   = 5,
};

/* --------------------------- limites ------------------------------- */
#define PROTO_INTERVALO_MIN     5u
#define PROTO_INTERVALO_MAX     86400u
#define PROTO_PULSO_MIN_MS      100u
#define PROTO_PULSO_MAX_MS      86400000u
#define PROTO_REINICIAR_MAX_MS  60000u
#define PROTO_PZEM_W_MAX        23000u
#define PROTO_RELE_TODOS        0xFF

#define PROTO_STATUS_LEN        19
#define PROTO_PZEM_LEN          18
#define PROTO_TLV_HDR           3
#define PROTO_RESP_HDR          3       /* seq | opcode | status           */
#define PROTO_RESP_MAX          (PROTO_RESP_HDR + PROTO_STATUS_LEN)

/* ------------------------------ PZEM -------------------------------- */
/* Uma leitura do PZEM-004T v3 já nas unidades do protocolo (seção 5.2). */
typedef struct {
    uint16_t tensao_dV;         /* 0,1 V                                */
    uint32_t corrente_mA;       /* 0,001 A                              */
    uint32_t potencia_dW;       /* 0,1 W                                */
    uint32_t energia_Wh;        /* 1 Wh                                 */
    uint16_t frequencia_dHz;    /* 0,1 Hz                               */
    uint8_t  fp_centesimos;     /* 0,01                                 */
    uint8_t  alarme;            /* 0 / 1                                */
} PzemLeitura;

#define PZEM_ADDR_GENERICO      0xF8
#define PZEM_READ_REQ_LEN       8
#define PZEM_READ_RESP_LEN      25
#define PZEM_RESET_LEN          4
#define PZEM_WRITE_LEN          8

uint16_t modbusCrc16(const uint8_t *p, size_t n);
/* Quadros prontos (com CRC). Devolvem o tamanho. */
size_t pzemBuildRead(uint8_t addr, uint8_t out[PZEM_READ_REQ_LEN]);
size_t pzemBuildResetEnergy(uint8_t addr, uint8_t out[PZEM_RESET_LEN]);
size_t pzemBuildPowerAlarm(uint8_t addr, uint16_t watts, uint8_t out[PZEM_WRITE_LEN]);
/* Confere endereço, função, tamanho e CRC da resposta de 25 bytes. */
bool   pzemParseRead(uint8_t addr, const uint8_t *in, size_t n, PzemLeitura *out);
/* Resposta do zerar energia (eco de 4 bytes) e da escrita (eco de 8 bytes). */
bool   pzemCheckEcho(const uint8_t *req, size_t reqLen, const uint8_t *in, size_t n);

/* Bloco PZEM (18 bytes) big-endian. */
void   protoPutPzem(uint8_t out[PROTO_PZEM_LEN], const PzemLeitura *l);

/* -------------------------- escrita / leitura ----------------------- */
void     protoPut16(uint8_t *p, uint16_t v);
void     protoPut32(uint8_t *p, uint32_t v);
uint16_t protoGet16(const uint8_t *p);
uint32_t protoGet32(const uint8_t *p);

/* Acrescenta um bloco TLV em buf (cap = espaço total). Devolve o novo
 * tamanho, ou 0 se não coube. */
size_t protoTlvAdd(uint8_t *buf, size_t len, size_t cap, uint8_t tipo, uint8_t canal,
                   const uint8_t *valor, uint8_t tam);

/* Quantos bytes do começo de tlv (sequência de blocos inteiros, total n)
 * cabem em max bytes sem cortar bloco. 0 = nem o primeiro bloco cabe. */
size_t protoTlvFit(const uint8_t *tlv, size_t n, size_t max);

/* Dados de STATUS (seção 4.1). */
typedef struct {
    uint8_t  fwMaior, fwMenor, fwCorrecao;
    uint32_t uptime_s;
    uint32_t intervalo_s;
    uint8_t  classe;            /* 'A' / 'C'                            */
    uint8_t  confirmado;
    uint8_t  qtdReles;
    uint16_t mapaReles;
    uint8_t  qtdPzem;
    uint8_t  motivoBoot;
} ProtoStatus;

void protoPutStatus(uint8_t out[PROTO_STATUS_LEN], const ProtoStatus *s);

/* "1.2.3", "0.1.0-dirty", "0.1.0-3-gabc" -> 1,2,3 (o que faltar vira 0). */
void protoParseVersion(const char *v, uint8_t *maior, uint8_t *menor, uint8_t *correcao);

#endif
