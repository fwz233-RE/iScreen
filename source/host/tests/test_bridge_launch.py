import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import desktop_worker


class BridgeLaunchTests(unittest.TestCase):
    def test_macos_uses_bundled_executable_without_dart_or_checkout(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            host = root / 'host'
            host.mkdir()
            binary = root / 'bridge/bin/iscreen_bao_bridge'
            binary.parent.mkdir(parents=True)
            binary.write_text('fixture')
            with patch.object(desktop_worker, 'ROOT', host), patch.object(
                desktop_worker.sys, 'platform', 'darwin'
            ), patch.dict(os.environ, {}, clear=True), patch.object(desktop_worker.subprocess, 'Popen') as popen:
                child, pairing = desktop_worker.launch_bridge('fixture-secret', root)
                command = popen.call_args.args[0]
                self.assertEqual(command[0], str(binary))
                self.assertNotIn('dart', command)
                self.assertEqual(popen.call_args.kwargs['cwd'], binary.parent)
                self.assertNotIn('fixture-secret', command)
                self.assertEqual(pairing.read_text(), 'fixture-secret')
                self.assertEqual(child, popen.return_value)

    def test_macos_missing_bridge_reports_explicit_packaging_error(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            with patch.object(desktop_worker, 'ROOT', root), patch.object(
                desktop_worker.sys, 'platform', 'darwin'
            ), patch.dict(os.environ, {}, clear=True), patch.object(desktop_worker.subprocess, 'Popen') as popen:
                with self.assertRaisesRegex(desktop_worker.SetupError, '内置 BaoCode'):
                    desktop_worker.launch_bridge('', root)
                popen.assert_not_called()


if __name__ == '__main__':
    unittest.main()
