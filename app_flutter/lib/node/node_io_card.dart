// Cartão "Relés e medidores" da aba Status: estado dos relés (com Ligar /
// Desligar), última leitura de cada PZEM-004T e o último comando do protocolo
// ADAILSILVA_V1. Lê o objeto "io" do GET /status; aciona com
// POST /action a=relay&ch=<n>&v=<0|1|2>.
import 'package:flutter/material.dart';

import '../core/format.dart';
import '../ui/theme.dart';
import '../ui/widgets.dart';

/// Número do JSON (o firmware manda 230.0 / 0.500 como número).
String _num(dynamic v, int casas) {
  final x = v is num ? v.toDouble() : double.tryParse('$v');
  return x == null ? '-' : dec(x, casas);
}

class NodeIoCard extends StatelessWidget {
  const NodeIoCard({super.key, required this.io, required this.busy, required this.onRelay});

  final Map io;
  final bool busy;
  final void Function(int ch, int action) onRelay;

  @override
  Widget build(BuildContext context) {
    final cs = Theme.of(context).colorScheme;
    final relays = io['relays'] is Map ? io['relays'] as Map : const {};
    final n = (relays['n'] as num?)?.toInt() ?? 0;
    final map = (relays['map'] as num?)?.toInt() ?? 0;
    final pulse = (relays['pulse'] as num?)?.toInt() ?? 0;
    final pins = relays['pins'] is List ? relays['pins'] as List : const [];
    final pzem = io['pzem'] is List ? io['pzem'] as List : const [];
    final cmd = io['cmd'] is Map ? io['cmd'] as Map : null;
    final upMode = io['up_mode'] == 'fixo' ? 'payload fixo' : 'telemetria V1 (porta 20)';

    final children = <Widget>[];
    if (n == 0) {
      children.add(const Hint('Nenhum relé configurado (Configuração → Atuadores e sensores).', top: 0));
    } else {
      children.add(LayoutBuilder(builder: (context, c) {
        final cols = c.maxWidth >= 560 ? 3 : 2;
        const gap = 8.0;
        final w = (c.maxWidth - gap * (cols - 1)) / cols;
        return Wrap(spacing: gap, runSpacing: gap, children: [
          for (var i = 0; i < n; i++)
            Container(
              width: w,
              padding: const EdgeInsets.fromLTRB(10, 8, 10, 8),
              decoration: BoxDecoration(
                color: cs.surfaceContainerHighest.withAlpha(90),
                borderRadius: BorderRadius.circular(10),
                border: Border.all(color: cs.outlineVariant),
              ),
              child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                Row(children: [
                  Icon(Icons.circle, size: 10, color: (map >> i) & 1 == 1 ? AppColors.okOf(context) : cs.outlineVariant),
                  const SizedBox(width: 6),
                  Expanded(
                    child: Text('Relé $i · ${(map >> i) & 1 == 1 ? 'ligado' : 'desligado'}',
                        style: const TextStyle(fontSize: 13.5, fontWeight: FontWeight.w600)),
                  ),
                ]),
                const SizedBox(height: 2),
                Text(
                    'GPIO ${i < pins.length && (pins[i] as num) >= 0 ? pins[i] : 'inválido'}'
                    '${(pulse >> i) & 1 == 1 ? ' · em pulso' : ''}',
                    style: TextStyle(fontSize: 11.5, color: cs.onSurfaceVariant)),
                const SizedBox(height: 6),
                Wrap(spacing: 6, runSpacing: 6, children: [
                  FilledButton.tonal(
                    onPressed: busy ? null : () => onRelay(i, 1),
                    style: FilledButton.styleFrom(visualDensity: VisualDensity.compact),
                    child: const Text('Ligar'),
                  ),
                  OutlinedButton(
                    onPressed: busy ? null : () => onRelay(i, 0),
                    style: OutlinedButton.styleFrom(visualDensity: VisualDensity.compact),
                    child: const Text('Desligar'),
                  ),
                ]),
              ]),
            ),
        ]);
      }));
    }

    if (pzem.isEmpty) {
      children.add(const Hint('Nenhum PZEM-004T configurado.'));
    }
    for (final p in pzem.whereType<Map>()) {
      final valid = p['valid'] == true, ok = p['ok'] == true;
      final age = (p['age'] as num?) ?? 0;
      final head = 'PZEM ${p['ch']} · endereço ${p['addr']} · '
          '${valid ? (ok ? 'leitura há ${dur(age)}' : 'sem resposta agora · última leitura há ${dur(age)}') : 'sem leitura (${p['fails'] ?? 0} tentativa(s) sem resposta)'}'
          '${p['alarm'] == true ? ' · ALARME de potência' : ''}';
      children.add(Padding(
        padding: const EdgeInsets.only(top: 12, bottom: 6),
        child: Text(head,
            style: TextStyle(
                fontSize: 13,
                fontWeight: FontWeight.w600,
                color: p['alarm'] == true ? cs.error : (ok ? null : AppColors.warnOf(context)))),
      ));
      if (valid) {
        children.add(KvGrid([
          KvItem('Tensão', '${_num(p['v'], 1)} V'),
          KvItem('Corrente', '${_num(p['i'], 3)} A'),
          KvItem('Potência', '${_num(p['p'], 1)} W'),
          KvItem('Energia', '${nf(p['e'])} Wh'),
          KvItem('Frequência', '${_num(p['f'], 1)} Hz'),
          KvItem('Fator de potência', _num(p['pf'], 2)),
        ]));
      }
    }

    if (cmd != null) {
      children.add(Hint('Último comando (porta 10): seq ${cmd['seq']} · ${cmd['op_name']} → ${cmd['st_name']}'
          '${cmd['dup'] == true ? ' (repetido: resposta reenviada)' : ''} · há ${dur((cmd['age'] as num?) ?? 0)}'));
    }

    return SectionCard(
      title: 'Relés e medidores',
      subtitle: 'Classe ${io['class'] ?? 'A'} · uplink $upMode. Ligar/Desligar vale na hora e manda uma telemetria.',
      children: children,
    );
  }
}
