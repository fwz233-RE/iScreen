import plistlib
import subprocess
import unittest
from unittest.mock import patch

from macos_usb import CH342_PID, CH342_VID, macos_board_ports


def usb_interface(number, port, vendor=CH342_VID, product=CH342_PID):
    return {
        'idVendor': vendor,
        'idProduct': product,
        'bInterfaceNumber': number,
        'IORegistryEntryChildren': [
            {'IORegistryEntryChildren': [{'IOCalloutDevice': port}]},
        ],
    }


class MacOSBoardPortsTest(unittest.TestCase):
    @patch('macos_usb.subprocess.check_output')
    def test_only_callout_ports_on_ch342_uart_a(self, check_output):
        check_output.return_value = plistlib.dumps([
            usb_interface(3, '/dev/cu.usbmodem1'),  # UART B, despite sorting first
            usb_interface(1, '/dev/cu.usbmodem2'),
            usb_interface(1, '/dev/cu.usbmodem3', vendor=0x1234),
            usb_interface(1, '/dev/cu.usbmodem4', product=0x1234),
            usb_interface(1, '/dev/tty.usbmodem5'),
            usb_interface(1, '/dev/cu.usbmodem6'),
            usb_interface(1, '/dev/cu.usbmodem2'),
        ])
        self.assertEqual(macos_board_ports(), ['/dev/cu.usbmodem2', '/dev/cu.usbmodem6'])

    @patch('macos_usb.subprocess.check_output', side_effect=subprocess.TimeoutExpired('ioreg', 2))
    def test_registry_failure_does_not_fall_back_to_log_port(self, _):
        self.assertEqual(macos_board_ports(), [])

    @patch('macos_usb.subprocess.check_output', return_value=b'not a plist')
    def test_invalid_registry(self, _):
        self.assertEqual(macos_board_ports(), [])
