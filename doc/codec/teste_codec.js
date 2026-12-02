/*
 * Teste do codec ADAILSILVA_V1 com os vetores da seção 6 do protocolo
 * (doc/PROTOCOLO_ADAILSILVA_V1.md) e o objeto da seção 7.
 *
 *   node doc/codec/teste_codec.js
 *
 * Sai com código 1 se algum caso falhar.
 * SPDX-License-Identifier: MIT
 */
"use strict";
const assert = require("assert");
const path = require("path");
const v4 = require(path.join(__dirname, "codec_adailsilva_v1_chirpstack_v4.js"));
const v3 = require(path.join(__dirname, "codec_adailsilva_v1_chirpstack_v3.js"));

const hex = (s) => s.split(/\s+/).filter(Boolean).map((x) => parseInt(x, 16));
const b64 = (a) => Buffer.from(a).toString("base64");

let ok = 0, falhas = 0;
function caso(nome, fn) {
  try { fn(); ok++; console.log("OK    " + nome); }
  catch (e) { falhas++; console.log("FALHA " + nome + "\n      " + e.message); }
}

/* ---------------- seção 6: downlinks (encodeDownlink) ---------------- */
const DL = [
  ["DL seq 7, RELE_DEFINIR relé 0 ligar", { seq: 7, comando: "RELE_DEFINIR", canal: 0, acao: "LIGAR" },
    "07 20 00 01", "ByAAAQ=="],
  ["DL seq 8, RELE_PULSO relé 1 ligado por 5000 ms", { seq: 8, comando: "RELE_PULSO", canal: 1, estado: 1, duracao: 5000 },
    "08 21 01 01 00 00 13 88", "CCEBAQAAE4g="],
  ["DL seq 9, RELE_MASCARA máscara 0x0003, valores 0x0001", { seq: 9, comando: "RELE_MASCARA", mascara: 3, valores: 1 },
    "09 22 00 03 00 01", "CSIAAwAB"],
  ["DL seq 10, PZEM_LER medidor 0", { seq: 10, comando: "PZEM_LER", canal: 0 }, "0A 30 00", "CjAA"],
  ["DL seq 11, INTERVALO 300 s", { seq: 11, comando: "INTERVALO", segundos: 300 }, "0B 02 00 00 01 2C", "CwIAAAEs"],
];
for (const [nome, data, h, b] of DL) {
  caso(nome, () => {
    const r = v4.encodeDownlink({ data });
    assert.ok(!r.errors, JSON.stringify(r.errors));
    assert.deepStrictEqual(r.bytes, hex(h));
    assert.strictEqual(b64(r.bytes), b);
    assert.deepStrictEqual(v3.Encode(10, data), hex(h), "v3 Encode");
  });
}

/* ---------------- seção 6: uplinks (decodeUplink) ---------------- */
caso("UL resposta seq 7: OK, 2 relés, mapa 0x0001 (porta 11, seção 7)", () => {
  const bytes = hex("07 20 00 02 00 01");
  assert.strictEqual(b64(bytes), "ByAAAgAB");
  const r = v4.decodeUplink({ fPort: 11, bytes });
  assert.deepStrictEqual(r.data, {
    resposta: { seq: 7, opcode: 32, opcodeNome: "RELE_DEFINIR", status: 0, statusNome: "OK",
                reles: { quantidade: 2, estados: [true, false] } },
  });
  assert.deepStrictEqual(v3.Decode(11, bytes), r.data, "v3 Decode");
});

caso("UL telemetria: relés + PZEM 0 + BOOT energização (porta 20, seção 7)", () => {
  const bytes = hex("01 00 03 02 00 01 10 00 12 08 FC 00 00 01 F4 00 00 04 B0 00 00 30 39 02 58 5F 00 31 00 01 01");
  assert.strictEqual(b64(bytes), "AQADAgABEAASCPwAAAH0AAAEsAAAMDkCWF8AMQABAQ==");
  const r = v4.decodeUplink({ fPort: 20, bytes });
  assert.deepStrictEqual(r.data, {
    reles: { quantidade: 2, estados: [true, false] },
    pzem: [{ canal: 0, tensao: 230.0, corrente: 0.5, potencia: 120.0, energia: 12345,
             frequencia: 60.0, fp: 0.95, alarme: false }],
    boot: { motivo: 1, motivoNome: "ENERGIZACAO" },
  });
  assert.deepStrictEqual(v3.Decode(20, bytes), r.data, "v3 Decode");
});

/* ---------------- casos extras ---------------- */
caso("TLV desconhecido é pulado; PZEM_FALHA vira { falha: true }", () => {
  const r = v4.decodeUplink({ fPort: 20, bytes: hex("7F 00 02 AA BB 11 01 00 01 00 03 01 00 00") });
  assert.deepStrictEqual(r.data, { pzem: [{ canal: 1, falha: true }], reles: { quantidade: 1, estados: [false] } });
});

caso("resposta truncada (só seq|opcode|status) e status de erro", () => {
  assert.deepStrictEqual(v4.decodeUplink({ fPort: 11, bytes: hex("0A 30 00") }).data.resposta.statusNome, "OK");
  assert.deepStrictEqual(v4.decodeUplink({ fPort: 11, bytes: hex("0C 05 02") }).data.resposta,
    { seq: 12, opcode: 5, opcodeNome: "CLASSE", status: 2, statusNome: "PARAMETRO_INVALIDO" });
});

caso("STATUS (19 bytes)", () => {
  const r = v4.decodeUplink({ fPort: 11, bytes: hex("01 01 00 01 00 01 00 00 00 0E 10 00 00 01 2C 41 00 02 00 01 01 01") });
  assert.deepStrictEqual(r.data.resposta.estado, {
    protocolo: 1, firmware: "0.1.0", uptime: 3600, intervalo: 300, classe: "A", confirmado: false,
    reles: { quantidade: 2, estados: [true, false] }, quantidadePzem: 1,
    boot: { motivo: 1, motivoNome: "ENERGIZACAO" },
  });
});

caso("PZEM_LER resposta com bloco", () => {
  const r = v4.decodeUplink({ fPort: 11, bytes: hex("0A 30 00 00 08 FC 00 00 01 F4 00 00 04 B0 00 00 30 39 02 58 5F 01") });
  assert.strictEqual(r.data.resposta.pzem.tensao, 230);
  assert.strictEqual(r.data.resposta.pzem.alarme, true);
});

caso("outros comandos", () => {
  const e = (d) => v4.encodeDownlink({ data: d }).bytes;
  assert.deepStrictEqual(e({ seq: 1, comando: "STATUS" }), [1, 1]);
  assert.deepStrictEqual(e({ seq: 2, comando: "ENVIAR_AGORA" }), [2, 3]);
  assert.deepStrictEqual(e({ seq: 3, comando: "CONFIRMADO", confirmado: true }), [3, 4, 1]);
  assert.deepStrictEqual(e({ seq: 4, comando: "CLASSE", classe: "C" }), [4, 5, 0x43]);
  assert.deepStrictEqual(e({ seq: 5, comando: "REINICIAR", atraso: 2000 }), [5, 6, 0x07, 0xD0]);
  assert.deepStrictEqual(e({ seq: 6, comando: "RELE_DEFINIR", canal: "TODOS", acao: "DESLIGAR" }), [6, 0x20, 0xFF, 0]);
  assert.deepStrictEqual(e({ seq: 7, comando: "RELE_LER" }), [7, 0x23]);
  assert.deepStrictEqual(e({ seq: 8, comando: "PZEM_ZERAR_ENERGIA", canal: 0 }), [8, 0x31, 0]);
  assert.deepStrictEqual(e({ seq: 9, comando: "PZEM_LIMITE_POTENCIA", canal: 0, watts: 2300 }), [9, 0x32, 0, 0x08, 0xFC]);
  assert.ok(v4.encodeDownlink({ data: { seq: 1, comando: "NAO_EXISTE" } }).errors);
});

console.log("\n" + ok + " caso(s) OK, " + falhas + " falha(s)");
process.exit(falhas ? 1 : 0);
