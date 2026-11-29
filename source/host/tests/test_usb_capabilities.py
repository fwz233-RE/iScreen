import struct
import threading
import unittest
from unittest.mock import patch

import device_usb as usb


class CapabilityTests(unittest.TestCase):
    def test_missing_card_capability_expires_pending_delivery_explicitly(self):
        with patch.object(usb, 'monotonic', return_value=0):
            hub = usb.UsbCommandHub()
            event = hub.enqueue_card(6)
        with patch.object(usb, 'monotonic', return_value=usb.CARD_TTL_S + 1):
            self.assertEqual(hub.pop_outgoing_frames(), [])
            self.assertEqual(hub.pop_delivery_failures(), [event])
            self.assertEqual(hub.pop_delivery_failures(), [])

    def test_custom_card_falls_back_when_custom_routes_are_rejected(self):
        with patch.object(usb, 'monotonic', return_value=0):
            hub = usb.UsbCommandHub()
            custom = {'total_routes': 1, 'hold_ms': 4400, 'source_color': 0xFD68,
                      'inks': (1, 2, 3), 'packed_bytes': b'\\x00' * 12}
            event = hub.enqueue_card(7, accent_rgb565=0xFD68, custom_morph=custom)
        with patch.object(usb, 'monotonic', return_value=0):
            hub.on_caps_reply(2, usb.CAP_CARDS | usb.CAP_CUSTOM_ROUTES)
            frames = hub.pop_outgoing_frames()
        self.assertEqual([frame[0] for frame in frames], [usb.CARD_CUSTOM_BEGIN, usb.CARD_CUSTOM_CHUNK, usb.CARD_CUSTOM_COMMIT])
        with patch.object(usb, 'monotonic', return_value=0):
            hub.notify_card_ack(event, 'dropped')
            hub.on_caps_reply(2, usb.CAP_CARDS)
            fallback = hub.pop_outgoing_frames()
        self.assertEqual(len(fallback), 1)
        self.assertEqual(fallback[0][0], usb.CARD_PUSH)
        self.assertEqual(fallback[0][1], event)

    def test_lost_capability_reply_is_retried_and_stale_session_ignored(self):
        stop = threading.Event()
        received = []
        clock = [0.0]

        class Port:
            in_waiting = 0
            incoming = bytearray()
            queries = 0

            def write(self, packet):
                kind, session, payload = list(usb.Frames().feed(packet))[0]
                if kind == usb.HELLO:
                    self.incoming.extend(usb.encode(usb.READY, session))
                elif kind == usb.CAPS_QUERY:
                    self.queries += 1
                    if self.queries == 1:
                        self.incoming.extend(usb.encode(usb.CAPS_REPLY, session ^ 1,
                                                       struct.pack('<BBH', 2, usb.CAP_CARDS, 0)))
                    else:
                        self.incoming.extend(usb.encode(usb.CAPS_REPLY, session,
                                                       struct.pack('<BBH', 2, usb.CAP_CARDS, 0)))
                return len(packet)

            def read(self, count):
                clock[0] += 0.1
                data = bytes(self.incoming)
                self.incoming.clear()
                if clock[0] > 5:
                    stop.set()
                return data

        def caps(proto, flags):
            received.append((proto, flags))
            stop.set()

        port = Port()
        with patch.object(usb, 'monotonic', side_effect=lambda: clock[0]):
            usb.usb_session(port, 'fixture', None, None, stop, lambda *_: None,
                            lambda *_: None, lambda *_: None, usb.UsbCommandHub(), None,
                            on_caps_ready=caps)
        self.assertEqual(port.queries, 2)
        self.assertEqual(received, [(2, usb.CAP_CARDS)])


if __name__ == '__main__':
    unittest.main()
