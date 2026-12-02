// Testes de AppFlavor: cada app reconhece o próprio dispositivo e descreve os
// outros (gateways SX1301 e SX1302; nós ABP e OTAA, base e com atuadores e sensores).
import 'package:flutter_test/flutter_test.dart';
import 'package:lorawan_node_otaa_as_app/core/flavor.dart';

AppFlavor gw(String type) => AppFlavor(
    kind: DeviceKind.gateway, appTitle: 't', deviceNoun: 'gateway',
    defaultApSsid: 's', apHint: 'h', gatewayType: type);

AppFlavor node(DeviceKind k, {bool io = false}) => AppFlavor(
    kind: k, appTitle: 't', deviceNoun: 'nó', defaultApSsid: 's', apHint: 'h', io: io);

const gw1301 = {'type': 'gateway', 'fw': 'Gateway ESP32 with SX1301'};
const gw1302 = {'type': 'gateway', 'fw': 'Gateway ESP32 with SX1302'};
const abp = {'type': 'node', 'mode': 'abp', 'fw': 'LoRaWAN Node ABP'};
const abpIo = {'type': 'node', 'mode': 'abp', 'fw': 'LoRaWAN Node ABP Atuadores e Sensores'};
const otaa = {'type': 'node', 'mode': 'otaa', 'fw': 'LoRaWAN Node OTAA'};

void main() {
  test('gateway aceita só o próprio chip', () {
    expect(gw('esp32_sx1301').acceptsInfo(gw1301), isTrue);
    expect(gw('esp32_sx1301').acceptsInfo(gw1302), isFalse);
    expect(gw('esp32_sx1302').acceptsInfo(gw1302), isTrue);
    expect(gw('esp32_sx1302').acceptsInfo({'type': 'gateway'}), isTrue); // sem "fw"
    expect(gw('esp32_sx1302').acceptsInfo(abp), isFalse);
  });

  test('nó separa modo e variante base / IO', () {
    expect(node(DeviceKind.nodeAbp).acceptsInfo(abp), isTrue);
    expect(node(DeviceKind.nodeAbp).acceptsInfo(abpIo), isFalse);
    expect(node(DeviceKind.nodeAbp, io: true).acceptsInfo(abpIo), isTrue);
    expect(node(DeviceKind.nodeAbp, io: true).acceptsInfo(abp), isFalse);
    expect(node(DeviceKind.nodeAbp).acceptsInfo(otaa), isFalse);
    expect(node(DeviceKind.nodeAbp).acceptsInfo(gw1301), isFalse);
  });

  test('describeInfo nomeia o dispositivo certo', () {
    expect(AppFlavor.describeInfo(gw1301), 'um gateway ESP32_SX1301');
    expect(AppFlavor.describeInfo(gw1302), 'um gateway ESP32_SX1302');
    expect(AppFlavor.describeInfo({'type': 'gateway'}), 'um gateway');
    expect(AppFlavor.describeInfo(abpIo), 'um nó LoRaWAN ABP com atuadores e sensores');
    expect(AppFlavor.describeInfo(otaa), 'um nó LoRaWAN OTAA');
  });

  test('checkConfig', () {
    expect(gw('esp32_sx1301').checkConfig({'_type': 'esp32_sx1301'}), isNull);
    expect(gw('esp32_sx1301').checkConfig({'_type': 'esp32_sx1302'}), contains('ESP32_SX1302'));
    expect(node(DeviceKind.nodeOtaa).checkConfig({'_type': 'esp32_sx1301'}),
        'Este endereço é do gateway ESP32_SX1301. Use o app do gateway.');
    expect(node(DeviceKind.nodeOtaa).checkConfig({'_mode': 'otaa', '_fw': 'LoRaWAN Node OTAA 0.0.1'}), isNull);
    expect(node(DeviceKind.nodeOtaa, io: true).checkConfig({'_mode': 'otaa', '_fw': 'LoRaWAN Node OTAA 0.0.1'}),
        contains('LoRaWAN Node OTAA.'));
    expect(node(DeviceKind.nodeOtaa).checkConfig({'_mode': 'otaa', '_fw': 'LoRaWAN Node OTAA Atuadores e Sensores 0.0.1'}),
        contains('LoRaWAN Node OTAA AS'));
    expect(node(DeviceKind.nodeAbp).checkConfig({'_mode': 'otaa'}), contains('LoRaWAN Node OTAA'));
  });
}
