// O cartão "Relés e medidores" não pode estourar a largura de um celular
// (8 relés, 4 PZEM, alarme, medidor sem resposta e último comando).
import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:lorawan_node_otaa_as_app/node/node_io_card.dart';

Map<String, dynamic> _io() => {
      'class': 'A',
      'up_mode': 'v1',
      'relays': {'n': 8, 'map': 0x55, 'pulse': 0x02, 'pins': [25, 26, 27, 32, 33, 13, 4, -1]},
      'pzem': [
        {'ch': 0, 'addr': 'F8', 'ok': true, 'valid': true, 'fails': 0, 'age': 3, 'v': 230.0, 'i': 0.5,
         'p': 120.0, 'e': 12345, 'f': 60.0, 'pf': 0.95, 'alarm': false},
        {'ch': 1, 'addr': '02', 'ok': false, 'valid': true, 'fails': 7, 'age': 95, 'v': 127.3, 'i': 21.456,
         'p': 2730.1, 'e': 4294967295, 'f': 59.9, 'pf': 1.0, 'alarm': true},
        {'ch': 2, 'addr': '03', 'ok': false, 'valid': false, 'fails': 120},
        {'ch': 3, 'addr': '04', 'ok': false, 'valid': false, 'fails': 1},
      ],
      'cmd': {'seq': 7, 'op': 32, 'op_name': 'RELE_DEFINIR', 'st': 0, 'st_name': 'OK', 'dup': true, 'age': 12},
    };

void main() {
  for (final width in [320.0, 412.0, 800.0]) {
    testWidgets('cartão de relés e PZEM em $width px sem estouro', (tester) async {
      tester.view.physicalSize = Size(width, 2400);
      tester.view.devicePixelRatio = 1;
      addTearDown(tester.view.reset);
      final pressed = <String>[];
      await tester.pumpWidget(MaterialApp(
        home: Scaffold(
          body: SingleChildScrollView(
            padding: const EdgeInsets.all(12),
            child: NodeIoCard(io: _io(), busy: false, onRelay: (c, v) => pressed.add('$c:$v')),
          ),
        ),
      ));
      expect(tester.takeException(), isNull);
      expect(find.text('Relé 0 · ligado'), findsOneWidget);
      expect(find.text('Relé 1 · desligado'), findsOneWidget);
      expect(find.textContaining('ALARME'), findsOneWidget);
      await tester.tap(find.text('Ligar').first);
      expect(pressed, ['0:1']);
    });
  }
}
