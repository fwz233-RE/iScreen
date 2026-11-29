"""Build a self-contained BaoCode bridge; no Dart or checkout is needed at app runtime.

Inputs are explicit: a Dart SDK executable, the pinned BaoCode source packages, and
an ABI-compatible bao_iroh library. No SDK/source installation happens implicitly.
"""

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--dart', required=True, type=Path)
    parser.add_argument('--baocode-source', required=True, type=Path)
    parser.add_argument('--transport', required=True, type=Path)
    parser.add_argument('--baocode-license', type=Path,
                        help='Root BaoCode LICENSE, when absent from the source export')
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    dart = args.dart.resolve(strict=True)
    checkout = args.baocode_source.resolve(strict=True)
    transport = args.transport.resolve(strict=True)
    output = args.output.resolve()
    root_license = (args.baocode_license or checkout / 'LICENSE').resolve(strict=True)
    if output.exists():
        parser.error('output must be a new directory')
    host = Path(__file__).resolve().parents[2]
    arch = os.uname().machine
    triple = {'arm64': 'aarch64-apple-darwin', 'x86_64': 'x86_64-apple-darwin'}[arch]
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='iscreen-bridge-build-', dir=output.parent) as scratch:
        stage = Path(scratch)
        project = stage / 'project'
        project.mkdir()
        shutil.copy2(host / 'pubspec.yaml', project / 'pubspec.yaml')
        for name in ('bin', 'lib'):
            shutil.copytree(host / name, project / name)
        for name in ('bao_link', 'bao_iroh'):
            package = project / '.deps' / name
            shutil.copytree(checkout / 'packages' / name, package,
                            ignore=shutil.ignore_patterns('.dart_tool', 'target', 'test', 'build'))
            manifest = package / 'pubspec.yaml'
            text = manifest.read_text().partition('\ndev_dependencies:')[0]
            manifest.write_text(text.replace('\nresolution: workspace\n', '\n') + '\n')
        binding = project / '.deps/bao_iroh/lib/src/iroh.dart'
        text = binding.read_text()
        binding.write_text(text.replace('..keepIsolateAlive = false;', '..keepIsolateAlive = true;', 1))
        prebuilt = project / '.deps/bao_iroh/build/prebuilt' / triple / 'libbao_iroh.dylib'
        prebuilt.parent.mkdir(parents=True)
        shutil.copy2(transport, prebuilt)
        env = os.environ.copy()
        env['DART_SUPPRESS_ANALYTICS'] = 'true'
        subprocess.run([str(dart), 'pub', 'get'], cwd=project, env=env, check=True)
        subprocess.run([str(dart), 'build', 'cli', '--target=bin/iscreen_bao_bridge.dart',
                        '--output=' + str(stage / 'compiled')], cwd=project, env=env, check=True)
        bundle = stage / 'compiled/bundle'
        licenses = bundle / 'licenses'
        licenses.mkdir()
        for name in ('bao_link', 'bao_iroh'):
            license_file = checkout / 'packages' / name / 'LICENSE'
            if license_file.is_file():
                shutil.copy2(license_file, licenses / (name + '.txt'))
        shutil.copy2(root_license, licenses / 'BaoCode.txt')
        shutil.copy2(project / 'pubspec.lock', licenses / 'pubspec.lock')
        (licenses / 'NOTICE.txt').write_text(
            'BaoCode bridge dependencies: baocode-dev/baocode revision '
            'd759d8c6315542a58528abc927310e5c31274d7f.\n'
            'Source: https://github.com/baocode-dev/baocode/tree/d759d8c6315542a58528abc927310e5c31274d7f\n'
            'The standalone Dart callback is configured with keepIsolateAlive=true.\n'
            'Transport binary source supplied by the build operator: ' + str(transport) + '\n'
            'Transport SHA-256: ' + hashlib.sha256(transport.read_bytes()).hexdigest() + '\n'
            'Dart SDK: ' + subprocess.check_output([str(dart), '--version'], text=True).strip() + '\n')
        for native in sorted((bundle / 'lib').glob('*')):
            if native.is_file():
                subprocess.run(['/usr/bin/codesign', '--force', '--sign', '-', str(native)], check=True)
        executable = bundle / 'bin/iscreen_bao_bridge'
        subprocess.run(['/usr/bin/codesign', '--force', '--sign', '-', str(executable)], check=True)
        subprocess.run([str(executable), '--self-check'], check=True, timeout=10)
        shutil.move(str(bundle), output)
    print('Built standalone bridge:', output)


if __name__ == '__main__':
    main()
