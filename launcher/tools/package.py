"""Packages a launcher release into launcher/dist/<channel>/ (git-ignored).

    py -I launcher/tools/package.py [--channel stable|nightly] [--no-build] [--out DIR]
    python3 -I launcher/tools/package.py --licences FILE      (only the licence list, for this system)

--out puts dist/ somewhere else (a scratch folder for a local release check).

Writes:
  DownpourLauncher.exe          cargo build --release (with the pinned toolchain)
  THIRD-PARTY-LICENSES.txt       every crate compiled into the exe: name, version, licence,
                                 repository and the licence/notice files it ships
  CHANGELOG.txt                  the last 100 commit subjects
  SHA256SUMS                     sha256sum format, for the web page and for checking by hand
and copies launcher/web/ into dist/web/, with dist/web/<channel>/SHA256SUMS for every channel
packaged so far (so packaging nightly, then stable, lists both).

It publishes nothing: uploading a release (and signing, if wanted) is left to the owner.
Only the Python standard library is used.
"""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
LAUNCHER = os.path.dirname(HERE)
REPO = os.path.dirname(LAUNCHER)
TARGET = 'x86_64-pc-windows-msvc' if os.name == 'nt' else 'x86_64-unknown-linux-gnu'
PROGRAM = 'DownpourLauncher.exe' if os.name == 'nt' else 'DownpourLauncher (Linux)'
LICENSE_PREFIXES = ('license', 'licence', 'copying', 'notice', 'copyright', 'unlicense')


def run(cmd, cwd):
    return subprocess.run(cmd, cwd=cwd, check=True, capture_output=True, text=True, encoding='utf-8').stdout


def shipped_packages():
    """Packages reachable from the launcher through normal (not build or dev) dependencies."""
    meta = json.loads(run(['cargo', 'metadata', '--format-version', '1', '--locked', '--filter-platform', TARGET], LAUNCHER))
    packages = {p['id']: p for p in meta['packages']}
    nodes = {n['id']: n for n in meta['resolve']['nodes']}
    root = meta['resolve']['root']
    seen, todo = set(), [root]
    while todo:
        pid = todo.pop()
        if pid in seen:
            continue
        seen.add(pid)
        for dep in nodes[pid]['deps']:
            if any(k['kind'] is None for k in dep['dep_kinds']):
                todo.append(dep['pkg'])
    seen.discard(root)
    return sorted((packages[p] for p in seen), key=lambda p: (p['name'].lower(), p['version']))


def licence_files(package):
    folder = os.path.dirname(package['manifest_path'])
    out = []
    for name in sorted(os.listdir(folder)):
        path = os.path.join(folder, name)
        if os.path.isfile(path) and name.lower().startswith(LICENSE_PREFIXES):
            out.append(path)
    if package.get('license_file'):
        path = os.path.join(folder, package['license_file'])
        if os.path.isfile(path) and path not in out:
            out.append(path)
    return out


# Licences some crates declare without shipping the text: the standard text is taken from
# another crate in the cargo registry that ships it (found by these markers).
STANDARD = {
    'MIT': 'Permission is hereby granted, free of charge',
    'Apache-2.0': 'TERMS AND CONDITIONS FOR USE, REPRODUCTION, AND DISTRIBUTION',
    'BSL-1.0': 'Boost Software License - Version 1.0',
}
NOTES = {
    'LicenseRef-Slint-Royalty-free-2.0': 'Slint Royalty-free Desktop, Mobile, and Web Applications License 2.0, the licence this '
        'launcher uses Slint under: https://slint.dev/terms-and-conditions#royalty-free (and LICENSES/ in https://github.com/slint-ui/slint)',
}


def standard_text(spdx, packages):
    marker = STANDARD[spdx]
    folders = [os.path.dirname(p['manifest_path']) for p in packages]
    registry = os.path.dirname(folders[0]) if folders else None
    if registry:
        folders += [os.path.join(registry, d) for d in sorted(os.listdir(registry))]
    for folder in folders:
        try:
            names = sorted(os.listdir(folder))
        except OSError:
            continue
        for name in names:
            path = os.path.join(folder, name)
            if os.path.isfile(path) and name.lower().startswith(LICENSE_PREFIXES):
                with open(path, encoding='utf-8', errors='replace') as f:
                    text = f.read()
                if marker in text and (spdx != 'MIT' or 'Apache' not in text):
                    return text.strip(), os.path.basename(folder)
    return None, None


def write_licences(path, packages):
    missing = []
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(f'Third-party software compiled into {PROGRAM}\n')
        f.write('=' * 60 + '\n\n')
        f.write('Slint is used under the Slint Royalty-free Desktop License 2.0 (attribution: the\n'
                'About screen). Every other crate is listed below with the licence it declares and\n'
                'the licence and notice files it ships.\n\n')
        for p in packages:
            f.write(f"{p['name']} {p['version']}\n  licence: {p.get('license') or '(see files)'}\n")
            if p.get('authors'):
                f.write(f"  authors: {', '.join(p['authors'])}\n")
            if p.get('repository'):
                f.write(f"  source: {p['repository']}\n")
            f.write('\n')
        f.write('\n' + '=' * 60 + '\nLicence and notice texts\n' + '=' * 60 + '\n')
        for p in packages:
            files = licence_files(p)
            if not files:
                missing.append(p['name'])
            for path in files:
                f.write(f"\n----- {p['name']} {p['version']}: {os.path.basename(path)} -----\n\n")
                with open(path, encoding='utf-8', errors='replace') as src:
                    f.write(src.read().rstrip() + '\n')
        if missing:
            needed = set()
            for p in packages:
                if p['name'] in missing:
                    needed.update(t.strip('()') for t in (p.get('license') or '').replace('/', ' OR ').split() if t not in ('OR', 'AND', 'WITH'))
            f.write('\n' + '=' * 60 + '\nStandard texts of licences declared by crates that ship no licence file\n'
                    f"({', '.join(missing)}). For MIT the copyright holders are each crate's authors, listed above.\n" + '=' * 60 + '\n')
            for spdx in sorted(needed):
                if spdx in STANDARD:
                    text, source = standard_text(spdx, packages)
                    if text:
                        f.write(f"\n----- {spdx} (standard text, as shipped by {source}) -----\n\n{text}\n")
                    else:
                        f.write(f"\n----- {spdx}: https://spdx.org/licenses/{spdx}.html -----\n")
                elif spdx in NOTES:
                    f.write(f"\n----- {spdx} -----\n\n{NOTES[spdx]}\n")
    return missing


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for block in iter(lambda: f.read(1 << 20), b''):
            h.update(block)
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--channel', choices=['stable', 'nightly'], default='nightly')
    ap.add_argument('--no-build', action='store_true', help='use the existing target/package/release exe')
    ap.add_argument('--out', help='folder to package into instead of launcher/dist')
    ap.add_argument('--licences', metavar='FILE', help='write only the licence list to FILE')
    args = ap.parse_args()

    if args.licences:
        packages = shipped_packages()
        write_licences(args.licences, packages)
        print(f'{len(packages)} crates in {args.licences}')
        return 0

    if not args.no_build:
        # Rust writes source paths into the program (panic messages); without this they would
        # show the packager's user name.
        cargo_home = os.environ.get('CARGO_HOME') or os.path.join(os.path.expanduser('~'), '.cargo')
        flags = ['--remap-path-prefix=%s=cargo' % cargo_home, '--remap-path-prefix=%s=downpour' % REPO]
        env = dict(os.environ, CARGO_ENCODED_RUSTFLAGS='\x1f'.join(flags), CARGO_TARGET_DIR=os.path.join(LAUNCHER, 'target', 'package'))
        subprocess.run(['cargo', 'build', '--release', '--locked'], cwd=LAUNCHER, check=True, env=env)
    exe = os.path.join(LAUNCHER, 'target', 'package', 'release', 'DownpourLauncher.exe')
    home = os.path.expanduser('~').lower().encode()
    with open(exe, 'rb') as f:
        data = f.read().lower()
    if home in data or home.replace(b'\\', b'/') in data:
        raise SystemExit('the launcher still holds a path of this user folder; not packaged')
    root = os.path.abspath(args.out) if args.out else os.path.join(LAUNCHER, 'dist')
    dist = os.path.join(root, args.channel)
    if os.path.isdir(dist):
        shutil.rmtree(dist)
    os.makedirs(dist)
    shutil.copy2(exe, os.path.join(dist, 'DownpourLauncher.exe'))

    packages = shipped_packages()
    missing = write_licences(os.path.join(dist, 'THIRD-PARTY-LICENSES.txt'), packages)
    with open(os.path.join(dist, 'CHANGELOG.txt'), 'w', encoding='utf-8', newline='\n') as f:
        f.write(run(['git', 'log', '--format=%h %ad %s', '--date=short', '-100'], REPO))

    names = ['DownpourLauncher.exe', 'THIRD-PARTY-LICENSES.txt', 'CHANGELOG.txt']
    sums = ''.join(f"{sha256(os.path.join(dist, n))}  {n}\n" for n in names)
    with open(os.path.join(dist, 'SHA256SUMS'), 'w', encoding='utf-8', newline='\n') as f:
        f.write(sums)

    web = os.path.join(root, 'web')
    if os.path.isdir(web):
        shutil.rmtree(web)
    shutil.copytree(os.path.join(LAUNCHER, 'web'), web)
    # Every channel packaged so far keeps its SHA256SUMS on the page, not only this one.
    for channel in ('stable', 'nightly'):
        channel_sums = os.path.join(root, channel, 'SHA256SUMS')
        if os.path.isfile(channel_sums):
            os.makedirs(os.path.join(web, channel), exist_ok=True)
            shutil.copy2(channel_sums, os.path.join(web, channel, 'SHA256SUMS'))

    print(f"{len(packages)} crates in THIRD-PARTY-LICENSES.txt"
          + (f"; {len(missing)} ship no licence file (their declared licence is listed): {', '.join(missing)}" if missing else ''))
    print(sums, end='')
    print(f"wrote {dist}")
    return 0


if __name__ == '__main__':
    sys.exit(main())
