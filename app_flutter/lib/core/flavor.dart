// O que muda entre os apps (gateways SX1301 e SX1302; nós ABP e OTAA, base ou
// com atuadores e sensores). Este arquivo é o mesmo nos seis apps ESP32: o que
// é de cada um vem do AppFlavor criado no main.dart.
enum DeviceKind { gateway, nodeAbp, nodeOtaa }

class AppFlavor {
  const AppFlavor({
    required this.kind,
    required this.appTitle,
    required this.deviceNoun,
    required this.defaultApSsid,
    required this.apHint,
    this.gatewayType = '',
    this.io = false,
  });

  final DeviceKind kind;
  final String appTitle;

  /// "gateway" / "nó" (usado nos textos).
  final String deviceNoun;

  /// Nome padrão do Soft AP do firmware.
  final String defaultApSsid;
  final String apHint;

  /// Só nos apps de gateway: "esp32_sx1301" ou "esp32_sx1302", o mesmo
  /// "_type" que o firmware grava no config.json.
  final String gatewayType;

  /// Só nos apps de nó: true no firmware com atuadores e sensores (relés,
  /// PZEM-004T v3, protocolo ADAILSILVA_V1).
  final bool io;

  /// Endereço do dispositivo no próprio Soft AP (igual em todos os firmwares).
  static const String apIp = '192.168.101.101';
  static const String defaultUser = 'admin';
  static const String defaultPassword = 'lorawan101';

  /// Trecho do NODE_FW_NAME dos firmwares com atuadores e sensores.
  static const String ioFirmwareTag = 'Atuadores e Sensores';

  bool get isGateway => kind == DeviceKind.gateway;
  bool get isNode => !isGateway;

  /// "abp" / "otaa" (nós).
  String get nodeMode => kind == DeviceKind.nodeAbp ? 'abp' : 'otaa';

  String get deviceNounCap =>
      deviceNoun.isEmpty ? '' : deviceNoun[0].toUpperCase() + deviceNoun.substring(1);

  /// "o gateway" / "o nó"
  String get theDevice => isGateway ? 'o gateway' : 'o nó';

  /// Para quem é este app: "o gateway ESP32_SX1301", "nós ABP",
  /// "nós OTAA com atuadores e sensores".
  String get targetDescription {
    if (isGateway) {
      final n = gatewayName(gatewayType);
      return n == null ? 'o gateway' : 'o gateway $n';
    }
    return 'nós ${nodeMode.toUpperCase()}${io ? ' com atuadores e sensores' : ''}';
  }

  // ------------------------------------------------------------------ helpers

  /// "esp32_sx1301" -> "ESP32_SX1301"; null se não for um tipo de gateway.
  static String? gatewayName(Object? type) {
    final t = '${type ?? ''}';
    return RegExp(r'^esp32_sx13\d\d$').hasMatch(t) ? t.toUpperCase() : null;
  }

  /// Tipo do gateway pelo "fw" do GET /info ("Gateway ESP32 with SX1301"
  /// -> "esp32_sx1301"); null se não der para saber.
  static String? gatewayTypeOfInfo(Map<String, dynamic> info) {
    final m = RegExp(r'SX13\d\d', caseSensitive: false).firstMatch('${info['fw'] ?? ''}');
    return m == null ? null : 'esp32_${m.group(0)!.toLowerCase()}';
  }

  /// O firmware do nó é o com atuadores e sensores? null se não informou.
  static bool? isIoFirmware(Object? fw) {
    if (fw is! String || fw.isEmpty) return null;
    return fw.contains(ioFirmwareTag);
  }

  /// Nome do app de nó para o modo e a variante ("LoRaWAN Node OTAA AS").
  static String nodeAppName(String mode, bool io) =>
      'LoRaWAN Node ${mode.toUpperCase()}${io ? ' AS' : ''}';

  // ------------------------------------------------------------------- checks

  /// O GET /info pertence a este app?
  bool acceptsInfo(Map<String, dynamic> info) {
    if (isGateway) {
      if (info['type'] != 'gateway') return false;
      final t = gatewayTypeOfInfo(info);
      return gatewayType.isEmpty || t == null || t == gatewayType;
    }
    if (info['type'] != 'node' || info['mode'] != nodeMode) return false;
    final fwIo = isIoFirmware(info['fw']);
    return fwIo == null || fwIo == io;
  }

  /// Descreve o /info de outro dispositivo ("um nó LoRaWAN OTAA",
  /// "um gateway ESP32_SX1301").
  static String describeInfo(Map<String, dynamic> info) {
    if (info['type'] == 'gateway') {
      final n = gatewayName(gatewayTypeOfInfo(info));
      return n == null ? 'um gateway' : 'um gateway $n';
    }
    if (info['type'] == 'node') {
      final fwIo = isIoFirmware(info['fw']) ?? false;
      return 'um nó LoRaWAN ${'${info['mode'] ?? ''}'.toUpperCase()}'
          '${fwIo ? ' com atuadores e sensores' : ''}';
    }
    return 'outro tipo de dispositivo';
  }

  /// O config.json pertence a este app? null = sim; senão, a mensagem de erro.
  String? checkConfig(Map<String, dynamic> cfg) {
    final gwName = gatewayName(cfg['_type']);
    if (isGateway) {
      final mine = gatewayName(gatewayType);
      if (cfg['_type'] == gatewayType || (gatewayType.isEmpty && gwName != null)) return null;
      if (gwName != null) {
        return 'Este endereço é do gateway $gwName; este app é para o gateway $mine. '
            'Use o app do gateway $gwName.';
      }
      if (cfg['_mode'] != null) {
        return 'Este endereço é de um nó LoRaWAN ${'${cfg['_mode']}'.toUpperCase()}, '
            'não de um gateway. Use o app do nó.';
      }
      return 'O dispositivo respondeu, mas não parece ser um gateway${mine == null ? '' : ' $mine'}.';
    }
    if (gwName != null) {
      return 'Este endereço é do gateway $gwName. Use o app do gateway.';
    }
    final m = cfg['_mode'];
    final fwIo = isIoFirmware(cfg['_fw']);
    if (m == nodeMode) {
      if (fwIo == null || fwIo == io) return null;
      return 'Este nó tem o firmware ${fwIo ? 'com atuadores e sensores' : 'base (sem atuadores e sensores)'}; '
          'este app é para $targetDescription. Use o app ${nodeAppName(nodeMode, fwIo)}.';
    }
    if (m is String) {
      final otherIo = fwIo ?? io;
      return 'Este nó tem firmware ${m.toUpperCase()}; este app é para '
          '$targetDescription. Use o app ${nodeAppName(m, otherIo)}.';
    }
    return 'O dispositivo respondeu, mas não parece ser um nó LoRaWAN.';
  }
}
