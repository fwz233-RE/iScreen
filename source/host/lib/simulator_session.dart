import 'dart:async';

import 'package:bao_link/bao_link.dart';

/// Projects the current greeting onto the simulator's private line protocol.
class SimulatorSession {
  SimulatorSession({required this.bot, required this.call, required this.display});

  final String bot;
  final Future<Object?> Function(String, Map<String, Object?>) call;
  final void Function(String, String) display;
  final List<Object?> _items = [];
  String? _session;
  bool _active = false;
  bool _ownsLiveTurn = false;
  bool _stopping = false;
  String _prompt = '';
  int _counter = 0;
  Completer<String?>? _voiceResult;
  void Function(String)? _onVoiceUpdate;
  String _lastVoiceUpdate = '';

  Future<String?> voice(String text, {void Function(String)? onUpdate}) {
    if (_active) return Future.value(null);
    final result = Completer<String?>();
    _voiceResult = result;
    _onVoiceUpdate = onUpdate;
    _lastVoiceUpdate = '';
    unawaited(_start(text));
    return result.future;
  }

  Future<void> command(String command) async {
    if (command == 'cancel') {
      final session = _session;
      if (!_active || _stopping || session == null) return;
      if (!_ownsLiveTurn) {
        display('B', 'Waiting for BaoCode to start this turn');
        return;
      }
      _stopping = true;
      display('B', 'Stopping the BaoCode conversation...');
      try {
        await call(LinkMethods.stop, {'session': session});
        if (_active) _finish('R', 'Stop requested in BaoCode');
      } on Object {
        if (_active) display('W', 'BaoCode did not confirm the stop');
      } finally {
        _stopping = false;
      }
      return;
    }
    if (command == 'start' && !_active) await _start();
  }

  Future<void> _start([String? spoken]) async {
    _active = true;
    _ownsLiveTurn = false;
    _session = null;
    _items.clear();
    final id = '${DateTime.now().microsecondsSinceEpoch}-${++_counter}';
    _prompt = spoken == null
        ? 'Reply with a short hello. Do not use any tools. (iScreen test $id)'
        : '$spoken\n\n[iScreen $id]';
    display('B', spoken == null ? 'Sending a test greeting...' : 'Waiting for BaoCode...');
    try {
      final result = await call(LinkMethods.send, {
        'bot': bot,
        'text': _prompt,
        'id': 'iscreen-$id',
      });
      if (!_active) return;
      if (result case {'session': final String session} when session.isNotEmpty) {
        _session = session;
        await _open(session);
      } else {
        throw const FormatException('Missing session');
      }
    } on Object {
      if (_active) _finish('E', 'BaoCode did not confirm the request');
    }
  }

  Future<void> event(LinkEvent event) async {
    if (event.name == LinkEvents.unpaired) {
      offline('iScreen was unpaired in BaoCode');
      return;
    }
    if (!_active || _session == null) return;
    if (event.data case final Map<String, Object?> data
        when data['session'] == _session) {
      switch (event.name) {
        case LinkEvents.session:
          _update(LinkSessionUpdate.fromJson(data));
        case LinkEvents.resync:
          try {
            _items.clear();
            _ownsLiveTurn = false;
            await _open(_session!);
          } on Object {
            if (_active) _finish('E', 'Could not refresh this conversation');
          }
      }
    }
  }

  Future<void> _open(String session) async {
    // LinkPeer with a LinkSessionMirror emits the open result as a session event.
    await call(LinkMethods.open, {'session': session, 'window': 16});
  }

  void _update(LinkSessionUpdate update) {
    if (update.start < 0 || update.start > _items.length) {
      _finish('E', 'Could not read the BaoCode conversation');
      return;
    }
    _items.replaceRange(update.start, _items.length, update.items);
    final userIndex = _items.lastIndexWhere((item) => item is Map && item['t'] == 'user');
    if (userIndex < 0 || (_items[userIndex] as Map)['text'] != _prompt) {
      if (_ownsLiveTurn) _finish('E', 'Conversation changed in BaoCode');
      return;
    }
    final user = _items[userIndex] as Map;
    if (user['queued'] == true) {
      _ownsLiveTurn = false;
      display('B', 'Waiting for the BaoCode bot...');
      return;
    }
    _ownsLiveTurn = update.live;
    if (_stopping) return;
    final replies = _items.skip(userIndex + 1).whereType<Map>().where(
      (item) => item['t'] == 'text',
    ).map((item) => item['text']).whereType<String>().join('\n');
    final speech = RegExp(r'<bot_say\b[^>]*>([^<]*)').allMatches(replies);
    final reply = speech.isNotEmpty
        ? speech.map((hit) => hit[1]!.trim()).join(' ')
        : replies.contains('<bot_') ? '' : replies.trim();
    if (update.interaction != null) {
      display('W', 'Check BaoCode for a question or confirmation');
    } else if (update.live) {
      display('W', reply.isEmpty ? 'BaoCode is replying...' : reply);
      final onUpdate = _onVoiceUpdate;
      if (onUpdate != null && reply.isNotEmpty) {
        final snapshot = String.fromCharCodes(reply.runes.take(900));
        if (snapshot != _lastVoiceUpdate) {
          _lastVoiceUpdate = snapshot;
          onUpdate(snapshot);
        }
      }
    } else {
      _finish('R', reply.isEmpty ? 'BaoCode ended the turn' : reply,
          spokenReply: reply.isEmpty ? null : reply);
    }
  }

  void offline(String text) => _finish('O', text);

  void _finish(String status, String text, {String? spokenReply}) {
    _active = false;
    final voice = _voiceResult;
    _voiceResult = null;
    _onVoiceUpdate = null;
    _lastVoiceUpdate = '';
    voice?.complete(spokenReply == null ? null : String.fromCharCodes(spokenReply.runes.take(900)));
    display(status, text);
  }
}
