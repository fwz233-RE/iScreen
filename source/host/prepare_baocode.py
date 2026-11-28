"""Copy the link packages from a local checkout of BaoCode d759d8c."""

import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('checkout', type=Path)
    args = parser.parse_args()
    root = Path(__file__).resolve().parent
    checkout = args.checkout.resolve()
    revision = subprocess.check_output(['git', '-C', str(checkout), 'rev-parse', 'HEAD'], text=True).strip()
    if not revision.startswith('d759d8c'):
        parser.error('check out BaoCode revision d759d8c first')
    destination = root / '.deps'
    if destination.exists():
        parser.error('move the existing .deps directory aside before preparing another copy')
    with tempfile.TemporaryDirectory(dir=root, prefix='.baocode-stage-') as scratch:
        staging = Path(scratch) / 'packages'
        staging.mkdir()
        for name in ('bao_link', 'bao_iroh'):
            package = staging / name
            shutil.copytree(checkout / 'packages' / name, package,
                            ignore=shutil.ignore_patterns('.dart_tool', 'target', 'test'))
            manifest = package / 'pubspec.yaml'
            text = manifest.read_text(encoding='utf-8').partition('\ndev_dependencies:')[0]
            text = text.replace('\nresolution: workspace\n', '\n')
            manifest.write_text(text + '\n', encoding='utf-8')
        binding = staging / 'bao_iroh/lib/src/iroh.dart'
        text = binding.read_text(encoding='utf-8')
        old = '..keepIsolateAlive = false;'
        if old in text:
            binding.write_text(text.replace(old, '..keepIsolateAlive = true;', 1), encoding='utf-8')
        staging.rename(destination)
    print('BaoCode link packages are ready for dart pub get')


if __name__ == '__main__':
    main()
