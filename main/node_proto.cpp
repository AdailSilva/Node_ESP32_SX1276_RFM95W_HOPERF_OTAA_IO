/*
 * node_proto.cpp — codificação do protocolo ADAILSILVA_V1 e quadros Modbus do
 * PZEM-004T v3. Código puro (sem ESP-IDF): veja node_proto.h.
 *
 * SPDX-License-Identifier: MIT
 */
#include <string.h>
#include <stdlib.h>
#include "node_proto.h"

void protoPut16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

void protoPut32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

uint16_t protoGet16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }

uint32_t protoGet32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

/* ------------------------------ Modbus ------------------------------ */
/* CRC-16 Modbus: polinômio 0xA001 (refletido), início 0xFFFF; vai no
 * quadro com o byte baixo primeiro. */
uint16_t modbusCrc16(const uint8_t *p, size_t n)
{
    uint16_t crc = 0xFFFF;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++)
            crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1);
    }
    return crc;
}

static size_t addCrc(uint8_t *f, size_t n)
{
    uint16_t c = modbusCrc16(f, n);
    f[n]     = (uint8_t)c;
    f[n + 1] = (uint8_t)(c >> 8);
    return n + 2;
}

static bool crcOk(const uint8_t *f, size_t n)
{
    if (n < 4) return false;
    uint16_t c = modbusCrc16(f, n - 2);
    return f[n - 2] == (uint8_t)c && f[n - 1] == (uint8_t)(c >> 8);
}

/* Lê os 10 registradores de entrada (função 0x04) a partir do 0x0000. */
size_t pzemBuildRead(uint8_t addr, uint8_t out[PZEM_READ_REQ_LEN])
{
    out[0] = addr;
    out[1] = 0x04;
    protoPut16(out + 2, 0x0000);
    protoPut16(out + 4, 10);
    return addCrc(out, 6);
}

/* Zerar energia: função 0x42, sem dados. */
size_t pzemBuildResetEnergy(uint8_t addr, uint8_t out[PZEM_RESET_LEN])
{
    out[0] = addr;
    out[1] = 0x42;
    return addCrc(out, 2);
}

/* Limite do alarme de potência: escreve o registrador 0x0001 (função 0x06), em W. */
size_t pzemBuildPowerAlarm(uint8_t addr, uint16_t watts, uint8_t out[PZEM_WRITE_LEN])
{
    out[0] = addr;
    out[1] = 0x06;
    protoPut16(out + 2, 0x0001);
    protoPut16(out + 4, watts);
    return addCrc(out, 6);
}

bool pzemParseRead(uint8_t addr, const uint8_t *in, size_t n, PzemLeitura *out)
{
    if (n != PZEM_READ_RESP_LEN || in[1] != 0x04 || in[2] != 20 || !crcOk(in, n))
        return false;
    /* o endereço genérico 0xF8 é respondido com o endereço real do medidor */
    if (addr != PZEM_ADDR_GENERICO && in[0] != addr)
        return false;
    const uint8_t *r = in + 3;                      /* registrador k em r + 2k */
#define REG(k) protoGet16(r + 2 * (k))
    out->tensao_dV      = REG(0);
    out->corrente_mA    = (uint32_t)REG(2) << 16 | REG(1);     /* baixa, alta */
    out->potencia_dW    = (uint32_t)REG(4) << 16 | REG(3);
    out->energia_Wh     = (uint32_t)REG(6) << 16 | REG(5);
    out->frequencia_dHz = REG(7);
    uint16_t fp         = REG(8);
    out->fp_centesimos  = (uint8_t)(fp > 255 ? 255 : fp);
    out->alarme         = REG(9) ? 1 : 0;                      /* 0xFFFF = alarme */
#undef REG
    return true;
}

bool pzemCheckEcho(const uint8_t *req, size_t reqLen, const uint8_t *in, size_t n)
{
    if (n != reqLen || !crcOk(in, n))
        return false;
    /* endereço genérico: o medidor responde com o seu endereço */
    if (req[0] != PZEM_ADDR_GENERICO && in[0] != req[0])
        return false;
    return memcmp(req + 1, in + 1, reqLen - 3) == 0;
}

/* --------------------------- protocolo ------------------------------ */
void protoPutPzem(uint8_t out[PROTO_PZEM_LEN], const PzemLeitura *l)
{
    protoPut16(out + 0,  l->tensao_dV);
    protoPut32(out + 2,  l->corrente_mA);
    protoPut32(out + 6,  l->potencia_dW);
    protoPut32(out + 10, l->energia_Wh);
    protoPut16(out + 14, l->frequencia_dHz);
    out[16] = l->fp_centesimos;
    out[17] = l->alarme ? 1 : 0;
}

size_t protoTlvAdd(uint8_t *buf, size_t len, size_t cap, uint8_t tipo, uint8_t canal,
                   const uint8_t *valor, uint8_t tam)
{
    if (len + PROTO_TLV_HDR + tam > cap)
        return 0;
    buf[len++] = tipo;
    buf[len++] = canal;
    buf[len++] = tam;
    if (tam) memcpy(buf + len, valor, tam);
    return len + tam;
}

size_t protoTlvFit(const uint8_t *tlv, size_t n, size_t max)
{
    size_t used = 0;
    while (used + PROTO_TLV_HDR <= n) {
        size_t blk = PROTO_TLV_HDR + tlv[used + 2];
        if (used + blk > n || used + blk > max)
            break;
        used += blk;
    }
    return used;
}

void protoPutStatus(uint8_t out[PROTO_STATUS_LEN], const ProtoStatus *s)
{
    out[0] = PROTO_VERSION;
    out[1] = s->fwMaior;
    out[2] = s->fwMenor;
    out[3] = s->fwCorrecao;
    protoPut32(out + 4, s->uptime_s);
    protoPut32(out + 8, s->intervalo_s);
    out[12] = s->classe;
    out[13] = s->confirmado ? 1 : 0;
    out[14] = s->qtdReles;
    protoPut16(out + 15, s->mapaReles);
    out[17] = s->qtdPzem;
    out[18] = s->motivoBoot;
}

void protoParseVersion(const char *v, uint8_t *maior, uint8_t *menor, uint8_t *correcao)
{
    uint8_t *dst[3] = { maior, menor, correcao };
    for (int i = 0; i < 3; i++) *dst[i] = 0;
    if (!v) return;
    if (*v == 'v') v++;
    for (int i = 0; i < 3; i++) {
        if (*v < '0' || *v > '9') return;
        char *e;
        unsigned long x = strtoul(v, &e, 10);
        *dst[i] = (uint8_t)(x > 255 ? 255 : x);
        if (*e != '.') return;
        v = e + 1;
    }
}
