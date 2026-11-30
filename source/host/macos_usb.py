"""Resolve the CH342 IS2 callout port from the macOS USB interface tree."""

import plistlib
import subprocess

CH342_VID = 0x1A86
CH342_PID = 0x55D2


def _callout_ports(node):
    port = node.get('IOCalloutDevice')
    if isinstance(port, str) and port.startswith('/dev/cu.'):
        yield port
    for child in node.get('IORegistryEntryChildren', []):
        yield from _callout_ports(child)


def ch342_callout_ports(registry):
    ports = set()
    for interface in registry:
        if (interface.get('idVendor'), interface.get('idProduct')) != (CH342_VID, CH342_PID):
            continue
        # CH342 CDC-ACM data interfaces: 1 = UART A (IS2), 3 = UART B (logs).
        if interface.get('bInterfaceNumber') == 1:
            ports.update(_callout_ports(interface))
    return sorted(ports)


def macos_board_ports():
    try:
        registry = subprocess.check_output(
            ['/usr/sbin/ioreg', '-a', '-l', '-r', '-c', 'IOUSBHostInterface', '-d', '6'],
            stderr=subprocess.DEVNULL,
            timeout=2,
        )
        return ch342_callout_ports(plistlib.loads(registry))
    except (OSError, subprocess.SubprocessError, plistlib.InvalidFileException):
        return []
