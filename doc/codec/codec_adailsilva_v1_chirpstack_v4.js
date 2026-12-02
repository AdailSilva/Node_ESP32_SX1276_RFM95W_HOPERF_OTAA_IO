/*
 * Codec do protocolo ADAILSILVA_V1 para o ChirpStack v4
 * (Device profile -> Codec -> JavaScript functions).
 *
 * Contrato: doc/PROTOCOLO_ADAILSILVA_V1.md
 *   porta 10  downlink  comando    seq | opcode | parâmetros
 *   porta 11  uplink    resposta   seq | opcode | status | dados
 *   porta 20  uplink    telemetria blocos TLV  tipo | canal | tamanho | valor
 *
 * decodeUplink(input)   input = { bytes, fPort, ... }  -> { data } ou { errors }
 * encodeDownlink(input) input = { data: { seq, comando, ... } } -> { bytes } ou { errors }
 *   Enfileire o downlink na porta 10 (o ChirpStack v4 não usa fPort devolvido pelo codec).
 *
 * Exemplos de encodeDownlink (campo data):
 *   { "seq": 7,  "comando": "RELE_DEFINIR", "canal": 0, "acao": "LIGAR" }      -> 07 20 00 01
 *   { "seq": 8,  "comando": "RELE_PULSO", "canal": 1, "estado": 1, "duracao": 5000 }
 *   { "seq": 9,  "comando": "RELE_MASCARA", "mascara": 3, "valores": 1 }
 *   { "seq": 10, "comando": "PZEM_LER", "canal": 0 }
 *   { "seq": 11, "comando": "INTERVALO", "segundos": 300 }
 *   { "seq": 12, "comando": "CLASSE", "classe": "C" }
 *   { "seq": 13, "comando": "REINICIAR", "atraso": 2000 }
 *   { "seq": 14, "comando": "PZEM_LIMITE_POTENCIA", "canal": 0, "watts": 2300 }
 *
 * Sem dependências: roda no ChirpStack v4 (QuickJS) e no Node.js.
 * SPDX-License-Identifier: MIT
 */

var OPCODES = {
  STATUS: 0x01, INTERVALO: 0x02, ENVIAR_AGORA: 0x03, CONFIRMADO: 0x04, CLASSE: 0x05, REINICIAR: 0x06,
  RELE_DEFINIR: 0x20, RELE_PULSO: 0x21, RELE_MASCARA: 0x22, RELE_LER: 0x23,
  PZEM_LER: 0x30, PZEM_ZERAR_ENERGIA: 0x31, PZEM_LIMITE_POTENCIA: 0x32
};
var STATUS_NOMES = ["OK", "OPCODE_DESCONHECIDO", "PARAMETRO_INVALIDO", "PERIFERICO_AUSENTE",
                    "FALHA_PERIFERICO", "OCUPADO"];
var BOOT_NOMES = ["DESCONHECIDO", "ENERGIZACAO", "SOFTWARE", "WATCHDOG", "BROWNOUT", "PINO_RESET"];
var ACOES = { DESLIGAR: 0, LIGAR: 1, ALTERNAR: 2 };

function opcodeNome(op) {
  for (var k in OPCODES) if (OPCODES[k] === op) return k;
  return "DESCONHECIDO_0x" + ("0" + op.toString(16).toUpperCase()).slice(-2);
}

function u16(b, i) { return ((b[i] << 8) | b[i + 1]) >>> 0; }
function u32(b, i) { return ((b[i] << 24) >>> 0) + (b[i + 1] << 16) + (b[i + 2] << 8) + b[i + 3]; }
function r(v, casas) { var m = Math.pow(10, casas); return Math.round(v * m) / m; }

function reles(qtd, mapa) {
  var e = [];
  for (var i = 0; i < qtd; i++) e.push(((mapa >> i) & 1) === 1);
  return { quantidade: qtd, estados: e };
}

function pzem(canal, b, i) {
  return {
    canal: canal,
    tensao: r(u16(b, i) / 10, 1),
    corrente: r(u32(b, i + 2) / 1000, 3),
    potencia: r(u32(b, i + 6) / 10, 1),
    energia: u32(b, i + 10),
    frequencia: r(u16(b, i + 14) / 10, 1),
    fp: r(b[i + 16] / 100, 2),
    alarme: b[i + 17] !== 0
  };
}

function boot(m) { return { motivo: m, motivoNome: BOOT_NOMES[m] || "DESCONHECIDO" }; }

/* -------------------------------- telemetria (porta 20) -------------------------------- */
function decodeTelemetria(b) {
  var d = {}, i = 0, avisos = [];
  while (i + 3 <= b.length) {
    var tipo = b[i], canal = b[i + 1], tam = b[i + 2], v = i + 3;
    if (v + tam > b.length) { avisos.push("bloco TLV 0x" + tipo.toString(16) + " truncado"); break; }
    if (tipo === 0x01 && tam >= 3) d.reles = reles(b[v], u16(b, v + 1));
    else if (tipo === 0x02 && tam >= 3) d.entradas = reles(b[v], u16(b, v + 1));
    else if (tipo === 0x10 && tam >= 18) (d.pzem = d.pzem || []).push(pzem(canal, b, v));
    else if (tipo === 0x11) (d.pzem = d.pzem || []).push({ canal: canal, falha: true });
    else if (tipo === 0x30 && tam >= 2) d.alimentacao = { mV: u16(b, v), volts: r(u16(b, v) / 1000, 3) };
    else if (tipo === 0x31 && tam >= 1) d.boot = boot(b[v]);
    /* tipo desconhecido: pulado pelo tamanho (sensores novos não quebram este codec) */
    i = v + tam;
  }
  return { data: d, warnings: avisos };
}

/* -------------------------------- resposta (porta 11) ---------------------------------- */
function decodeResposta(b) {
  if (b.length < 3) return { errors: ["resposta curta: " + b.length + " byte(s)"] };
  var op = b[1], st = b[2], x = b.slice(3);
  var res = { seq: b[0], opcode: op, opcodeNome: opcodeNome(op), status: st,
              statusNome: STATUS_NOMES[st] || "DESCONHECIDO" };
  if (st === 0 && x.length) {
    if (op >= 0x20 && op <= 0x23 && x.length >= 3) res.reles = reles(x[0], u16(x, 1));
    else if (op === 0x02 && x.length >= 4) res.intervalo = u32(x, 0);
    else if (op === 0x30 && x.length >= 19) res.pzem = pzem(x[0], x, 1);
    else if (op === 0x01 && x.length >= 19) {
      res.estado = {
        protocolo: x[0],
        firmware: x[1] + "." + x[2] + "." + x[3],
        uptime: u32(x, 4),
        intervalo: u32(x, 8),
        classe: String.fromCharCode(x[12]),
        confirmado: x[13] === 1,
        reles: reles(x[14], u16(x, 15)),
        quantidadePzem: x[17],
        boot: boot(x[18])
      };
    }
  }
  return { data: { resposta: res } };
}

function decodeUplink(input) {
  var b = input.bytes || [];
  if (input.fPort === 20) return decodeTelemetria(b);
  if (input.fPort === 11) return decodeResposta(b);
  return { data: { porta: input.fPort, bytes: b.length } };
}

/* -------------------------------- comandos (porta 10) ---------------------------------- */
function p16(v) { return [(v >> 8) & 0xFF, v & 0xFF]; }
function p32(v) { return [(v >>> 24) & 0xFF, (v >>> 16) & 0xFF, (v >>> 8) & 0xFF, v & 0xFF]; }

function num(d, nomes, padrao) {
  for (var i = 0; i < nomes.length; i++) if (d[nomes[i]] !== undefined && d[nomes[i]] !== null) return Number(d[nomes[i]]);
  if (padrao === undefined) throw new Error("falta o campo '" + nomes[0] + "'");
  return padrao;
}

function canalDe(d, todosPermitido) {
  var c = d.canal;
  if (todosPermitido && (c === "TODOS" || c === "todos" || c === 255)) return 0xFF;
  c = num(d, ["canal"]);
  if (c < 0 || c > 254) throw new Error("canal fora da faixa");
  return c;
}

function encodeComando(d) {
  var nome = String(d.comando || d.opcode || "").toUpperCase();
  var op = typeof d.opcode === "number" ? d.opcode : OPCODES[nome];
  if (op === undefined) throw new Error("comando desconhecido: " + nome);
  var seq = num(d, ["seq"], 0);
  if (seq < 0 || seq > 255) throw new Error("seq de 0 a 255");
  var p = [];
  switch (op) {
    case 0x02: p = p32(num(d, ["segundos", "intervalo"])); break;
    case 0x04: p = [d.confirmado === true || Number(d.confirmado) === 1 ? 1 : 0]; break;
    case 0x05: p = [String(d.classe || "A").toUpperCase().charCodeAt(0)]; break;
    case 0x06: p = p16(num(d, ["atraso"], 0)); break;
    case 0x20: {
      var a = d.acao;
      a = typeof a === "string" ? ACOES[a.toUpperCase()] : Number(a);
      if (a === undefined || isNaN(a)) throw new Error("acao: LIGAR, DESLIGAR ou ALTERNAR");
      p = [canalDe(d, true), a];
      break;
    }
    case 0x21: p = [canalDe(d, false), num(d, ["estado"], 1) ? 1 : 0].concat(p32(num(d, ["duracao", "ms"]))); break;
    case 0x22: p = p16(num(d, ["mascara"])).concat(p16(num(d, ["valores"]))); break;
    case 0x30:
    case 0x31: p = [canalDe(d, false)]; break;
    case 0x32: p = [canalDe(d, false)].concat(p16(num(d, ["watts"]))); break;
    default: p = [];
  }
  return [seq & 0xFF, op].concat(p);
}

function encodeDownlink(input) {
  var d = input && input.data !== undefined ? input.data : input;
  try {
    return { bytes: encodeComando(d || {}) };
  } catch (e) {
    return { errors: [e.message] };
  }
}

/* Node.js (teste_codec.js); no ChirpStack "module" não existe. */
if (typeof module !== "undefined" && module.exports) {
  module.exports = { decodeUplink: decodeUplink, encodeDownlink: encodeDownlink };
}
