import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:ffi';

import 'package:bao_link/bao_link_io.dart';

import '../lib/simulator_session.dart';

const _usage = '''
Usage:
  dart run bin/iscreen_bao_bridge.dart --pairing-file <path>  # first pairing
  dart run bin/iscreen_bao_bridge.dart                      # reconnect

The bridge reads newline-delimited JSON commands from stdin and writes
newline-delimited JSON responses/events to stdout.

Commands:
  {"type":"send","text":"...","bot":"optional-id","id":"stable-id"}
  {"type":"open","session":"session-id","window":20}
  {"type":"stop","session":"session-id"}
  {"type":"state"}

Options:
  --simulator <path> --bot <id>  Run SDL2 in test-greeting mode.
  --voice-pipe                  Serve voice turns on stdin without SDL2.
''';

Future<void> main(List<String> arguments) async {
  try {
    await _run(arguments);
  } on FormatException catch (error) {
    _write({'type': 'error', 'code': 'invalid_setup', 'message': error.message});
    exitCode = 64;
  } on FileSystemException {
    _write({'type': 'error', 'code': 'state_io', 'message': 'Could not access the local pairing file'});
    exitCode = 1;
  }
  // The standalone transport keeps its native callback alive until process exit.
  await _output;
  await stdout.flush();
  exit(exitCode);
}

Future<void> _run(List<String> arguments) async {
  if (arguments.contains('--self-check')) {
    // Validate that the compiled bundle contains its native transport without
    // opening an endpoint, reading credentials, or contacting the network.
    final library = File.fromUri(Platform.script.resolve('../lib/libbao_iroh.dylib'));
    DynamicLibrary.open(library.path).lookup<NativeFunction<Int32 Function(Pointer<Void>)>>('bi_init');
    _write({'type': 'bridge-self-check', 'ok': true});
    return;
  }
  final simulator = _argument(arguments, '--simulator');
  final voicePipe = arguments.contains('--voice-pipe');
  if (voicePipe && simulator != null) {
    throw const FormatException('--voice-pipe cannot be combined with --simulator');
  }
  final bot = _argument(arguments, '--bot');
  final pairingCode = await _pairingCode(arguments);
  final statePath = _statePath(arguments);
  final state = await _loadBridgeState(pairingCode, statePath);
  if (state == null) {
    stderr.write(_usage);
    exitCode = 64;
    return;
  }

  final node = await IrohLinkNode.bind(
    identity: state.identity,
    relays: state.address.relays,
    port: 0,
    accept: false,
  );

  LinkPeer? peer;
  try {
    final connection = await node.connect(state.address);
    peer = await LinkPeer.connect(
      connection,
      mirror: simulator != null || voicePipe ? LinkSessionMirror() : null,
    );
    if (simulator == null && !voicePipe) _listenForEvents(peer);

    final helloParams = <String, Object?>{
      'name': Platform.localHostname,
      'system': '${Platform.operatingSystem} iScreen bridge',
    };
    if (state.token case final token?) helloParams['token'] = encodeKey(token);

    final hello = await peer.call(LinkMethods.hello, helloParams);
    final helloMap = _asMap(hello);
    _write({
      'type': 'connected',
      'remote': peer.remote,
      'device': helloMap['device'],
      'pairing': helloMap['pairing'] == true,
      'fingerprint': state.identity.fingerprint,
    });

    final pairing = helloMap['pairing'] == true;
    var device = _asMap(helloMap['device']);
    if (pairing) {
      final confirmed = _asMap(await peer.call(LinkMethods.confirm));
      if (confirmed['device'] is Map<String, Object?>) {
        device = _asMap(confirmed['device']);
      }
    }
    final details = DeviceInfo.fromJson(device);
    final address = state.address.copyWith(
      relays: details.direct ? const [] : details.relays.isEmpty ? null : details.relays,
      addrs: details.addrs.isEmpty ? null : details.addrs,
    );
    if (pairing || state.token != null || address != state.address) {
      await _saveBridgeState(statePath, state.identity, address);
    }
    if (pairing) _write({'type': 'paired', 'remote': peer.remote});

    if (simulator == null && !voicePipe) {
      await _serveCommands(peer);
    } else {
      final selectedBot = bot ?? await _firstBot(peer);
      if (selectedBot == null) {
        _write({'type': 'error', 'code': 'no_bot', 'message': 'No BaoCode bot is configured'});
        exitCode = 1;
        return;
      }
      if (voicePipe) {
        await _serveVoiceCommands(selectedBot, peer);
      } else {
        await _runSimulator(simulator!, selectedBot, peer);
      }
    }
  } on Object catch (error, stack) {
    _write({
      'type': 'error',
      'code': 'bridge_failed',
      'message': '$error',
    });
    stderr.writeln(stack);
    exitCode = 1;
  } finally {
    peer?.connection.close();
    await node.close();
  }
}

Future<String?> _firstBot(LinkPeer peer) async {
  final result = await peer.call(LinkMethods.state);
  if (result case {'bots': final List bots}) {
    for (final item in bots) {
      if (item is Map && item['id'] is String) return item['id'] as String;
    }
  }
  return null;
}

Future<void> _runSimulator(String executable, String bot, LinkPeer peer) async {
  final child = await Process.start(
    File(executable).absolute.path,
    const [],
    environment: {'ISCREEN_SIM_BRIDGE': '1'},
  );
  var running = true;
  void display(String status, String text) {
    if (!running) return;
    final clean = text.replaceAll(RegExp(r'[\x00-\x1f\x7f]+'), ' ').trim();
    final short = String.fromCharCodes(clean.runes.take(160));
    child.stdin.writeln('$status\t$short');
  }

  // The simulator may exit while a reply is still streaming.
  unawaited(child.stdin.done.then<void>((_) {}, onError: (Object _) {}));
  final session = SimulatorSession(bot: bot, call: peer.call, display: display);
  final events = peer.events.listen((event) => unawaited(session.event(event)));
  unawaited(peer.done.then((_) => session.offline('BaoCode disconnected')));
  final commands = child.stdout
      .transform(utf8.decoder)
      .transform(const LineSplitter())
      .listen((command) => unawaited(session.command(command)));
  final diagnostics = child.stderr.listen(stderr.add);
  display('I', 'Click to send a test greeting');
  try {
    exitCode = await child.exitCode;
  } finally {
    running = false;
    await commands.cancel();
    await diagnostics.cancel();
    await events.cancel();
    try {
      await child.stdin.close();
    } on IOException {
      // The child closed its input pipe on exit.
    }
  }
}

Future<void> _serveVoiceCommands(String bot, LinkPeer peer) async {
  final session = SimulatorSession(bot: bot, call: peer.call, display: (_, _) {});
  final events = peer.events.listen((event) => unawaited(session.event(event)));
  _write({'type': 'voice-ready'});
  final input = stdin.transform(utf8.decoder).transform(const LineSplitter());
  Future<void> serve() async {
    await for (final line in input) {
      await _handleVoiceLine(session, line);
    }
  }
  try {
    await Future.any<void>([serve(), peer.done.then<void>((_) {})]);
  } finally {
    await events.cancel();
    session.offline('BaoCode 已断开');
  }
}

Future<void> _handleVoiceLine(SimulatorSession session, String line) async {
  final Object? request;
  try {
    request = jsonDecode(line);
  } on FormatException {
    return;
  }
  if (request case {'id': final String id, 'text': final String text}
      when text.trim().isNotEmpty) {
    final reply = await session.voice(text.trim(), onUpdate: (snapshot) {
      _writeVoice({'id': id, 'text': snapshot, 'done': false});
    });
    _writeVoice({'id': id, 'text': reply, 'done': true});
    await _output;
  }
}

Future<void> _serveCommands(LinkPeer peer) async {
  await for (final line in stdin.transform(utf8.decoder).transform(const LineSplitter())) {
    if (line.trim().isEmpty) continue;

    final Object? decoded;
    try {
      decoded = jsonDecode(line);
    } on FormatException catch (error) {
      _write({'type': 'error', 'code': 'bad_json', 'message': '$error'});
      continue;
    }

    if (decoded is! Map<String, Object?>) {
      _write({'type': 'error', 'code': 'bad_command', 'message': 'Expected a JSON object'});
      continue;
    }

    try {
      final result = await _handleCommand(peer, decoded);
      _write({'type': 'response', 'command': decoded['type'], 'result': result});
    } on Object catch (error) {
      _write({
        'type': 'error',
        'code': 'command_failed',
        'command': decoded['type'],
        'message': '$error',
      });
    }
  }
}

Future<Object?> _handleCommand(LinkPeer peer, Map<String, Object?> command) {
  switch (command['type']) {
    case 'send':
      final text = command['text'];
      if (text is! String || text.trim().isEmpty) {
        throw const FormatException('send.text must be a non-empty string');
      }
      return peer.call(LinkMethods.send, {
        'text': text,
        if (command['bot'] is String) 'bot': command['bot'],
        if (command['session'] is String) 'session': command['session'],
        if (command['id'] is String) 'id': command['id'],
        if (command['now'] == true) 'now': true,
      });
    case 'open':
      final session = command['session'];
      if (session is! String || session.isEmpty) {
        throw const FormatException('open.session must be a non-empty string');
      }
      return peer.call(LinkMethods.open, {
        'session': session,
        if (command['window'] is int) 'window': command['window'],
      });
    case 'stop':
      final session = command['session'];
      if (session is! String || session.isEmpty) {
        throw const FormatException('stop.session must be a non-empty string');
      }
      return peer.call(LinkMethods.stop, {'session': session});
    case 'state':
      return peer.call(LinkMethods.state);
    default:
      throw FormatException('Unknown command type: ${command['type']}');
  }
}

void _listenForEvents(LinkPeer peer) {
  peer.events.listen((event) {
    _write({
      'type': 'event',
      'name': event.name,
      'payload': event.data,
    });
  });
}

Map<String, Object?> _asMap(Object? value) =>
    value is Map<String, Object?> ? value : const {};

class _BridgeState {
  const _BridgeState(this.identity, this.address, {this.token});

  final LinkIdentity identity;
  final LinkAddress address;
  final List<int>? token;
}

String _statePath(List<String> arguments) {
  final override = _argument(arguments, '--state-file');
  if (override != null && override.isNotEmpty) return override;
  final env = Platform.environment;
  final directory = Platform.isWindows
      ? env['LOCALAPPDATA']
      : env['XDG_CONFIG_HOME'] ?? (env['HOME'] == null ? null : '${env['HOME']}/.config');
  if (directory == null || directory.isEmpty) {
    throw const FormatException('Set a private path with --state-file');
  }
  return '$directory/iscreen/baocode-pairing.json';
}

Future<_BridgeState?> _loadBridgeState(String? code, String path) async {
  final file = File(path);
  _BridgeState? stored;
  if (await file.exists()) {
    try {
      final json = _asMap(jsonDecode(await file.readAsString()));
      final identity = LinkIdentity.fromJson(_asMap(json['identity']));
      final address = LinkAddress.fromJson(json['address']);
      if (identity == null || address == null || json['version'] != 1) {
        throw const FormatException();
      }
      stored = _BridgeState(identity, address);
    } on FormatException {
      throw const FormatException('Invalid saved pairing. Use a separate --state-file to pair again.');
    }
  }
  if (code == null) return stored;

  final PairingOffer offer;
  try {
    offer = PairingOffer.parse(code);
  } on Object {
    throw const FormatException('Invalid BaoCode pairing link');
  }
  if (offer.expiredAt(DateTime.now())) {
    if (stored != null && stored.address.id == offer.id) return stored;
    throw const FormatException('The BaoCode pairing link has expired');
  }
  return _BridgeState(stored?.identity ?? LinkIdentity.generate(), offer.address, token: offer.token);
}

Future<void> _saveBridgeState(String path, LinkIdentity identity, LinkAddress address) async {
  final file = File(path);
  await file.parent.create(recursive: true);
  final staging = await file.parent.createTemp('.iscreen-');
  final draft = File('${staging.path}/pairing.json');
  try {
    await draft.create();
    if (!Platform.isWindows) {
      final result = await Process.run('chmod', ['600', draft.path]);
      if (result.exitCode != 0) throw const FileSystemException('Could not protect the pairing file');
    }
    await draft.writeAsString(jsonEncode({
      'version': 1,
      'identity': identity.toJson(),
      'address': address.toJson(),
    }), flush: true);
    await draft.rename(file.path);
  } finally {
    if (await draft.exists()) await draft.delete();
    await staging.delete();
  }
}

Future<String?> _pairingCode(List<String> arguments) async {
  final inline = _argument(arguments, '--pairing-code');
  if (inline != null && inline.isNotEmpty) return inline;

  final path = _argument(arguments, '--pairing-file');
  if (path == null || path.isEmpty) return null;
  try {
    return (await File(path).readAsString()).trim();
  } on Object {
    return null;
  }
}

String? _argument(List<String> arguments, String name) {
  final index = arguments.indexOf(name);
  if (index == -1 || index + 1 >= arguments.length) return null;
  return arguments[index + 1];
}

Future<void> _output = Future.value();

void _write(Map<String, Object?> message) => _writeLine(jsonEncode(message));

void _writeVoice(Map<String, Object?> message) => _writeLine('ISCREEN_VOICE\t${jsonEncode(message)}');

void _writeLine(String line) {
  // Serialize flushes: concurrent unawaited flush() calls bind stdout twice.
  _output = _output.then((_) async {
    stdout.writeln(line);
    await stdout.flush();
  });
}
