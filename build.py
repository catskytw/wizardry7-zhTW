"""Compile the overlay and put the player's package together.

usage: python build.py [version]        writes dist/Wizardry7_zhTW_v<version>.zip

Needs Python 3 and the zig compiler: "pip install ziglang", or zig on PATH, or ZIG=<path to zig>.
Nothing from the game or from DOSBox is needed to build.
"""
import hashlib
import importlib.util
import os
import shutil
import subprocess
import sys
import zipfile

ROOT = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(ROOT, 'src')
DATA = os.path.join(ROOT, 'data')
INSTALLER = os.path.join(ROOT, 'installer')
TABLES = ('dict.txt', 'story.idx', 'combat.txt', 'signs.txt')


def zig():
    if os.environ.get('ZIG'):
        return [os.environ['ZIG']]
    if shutil.which('zig'):
        return [shutil.which('zig')]
    if importlib.util.find_spec('ziglang'):
        return [sys.executable, '-m', 'ziglang']
    sys.exit('zig not found: run "pip install ziglang" or set ZIG to zig.exe')


def compile_c(out, source, *flags):
    subprocess.run(zig() + ['cc', '-target', 'x86-windows-gnu', '-O2', '-Wall', '-Wno-unused-function', *flags,
                            '-o', out, os.path.join(SRC, source), '-lgdi32', '-luser32', '-lkernel32'], check=True)


def read(path):
    with open(path, encoding='utf-8-sig') as f:
        return f.read()


def write(path, text, bom=True):
    """Windows line ends; a BOM so that Notepad and PowerShell 5 read the Chinese (never in .bat or .ini)."""
    with open(path, 'w', encoding='utf-8-sig' if bom else 'ascii', newline='') as f:
        f.write(text.replace('\r\n', '\n').replace('\n', '\r\n'))


def main():
    version = sys.argv[1] if len(sys.argv) > 1 else '0.5'
    name = f'Wizardry7_zhTW_v{version}'
    out = os.path.join(ROOT, 'dist', name)
    shutil.rmtree(out, ignore_errors=True)
    files = os.path.join(out, 'files')
    zh = os.path.join(files, 'zhtw')
    os.makedirs(zh)

    compile_c(os.path.join(files, 'SDL.dll'), 'sdl_proxy.c', '-shared', '-fms-extensions')
    os.makedirs(os.path.join(ROOT, 'build'), exist_ok=True)
    compile_c(os.path.join(ROOT, 'build', 'offline.exe'), 'offline.c', '-municode')    # tests on saved frames
    for f in os.listdir(files):
        if f != 'SDL.dll' and os.path.isfile(os.path.join(files, f)):
            os.remove(os.path.join(files, f))               # linker by-products

    for f in TABLES:
        shutil.copy2(os.path.join(DATA, f), zh)
    write(os.path.join(zh, 'config.ini'), read(os.path.join(DATA, 'config.ini')), bom=False)

    names = ['files\\SDL.dll'] + [f'files\\zhtw\\{f}' for f in TABLES]
    hashes = '\n'.join(
        f'{hashlib.sha256(open(os.path.join(out, *n.split(chr(92))), "rb").read()).hexdigest()}  {n}' for n in names)
    write(os.path.join(out, 'install.ps1'), read(os.path.join(INSTALLER, 'install.ps1')))
    write(os.path.join(out, 'README.txt'),
          read(os.path.join(INSTALLER, 'README.txt')).replace('@VERSION@', version).replace('@HASHES@', hashes))
    write(os.path.join(out, '授權與致謝.txt'), read(os.path.join(INSTALLER, '授權與致謝.txt')))
    write(os.path.join(out, '安裝中文化.bat'),
          '@echo off\npowershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1"\npause\n', bom=False)
    shutil.copytree(SRC, os.path.join(out, '原始碼'))
    shutil.copy2(os.path.join(ROOT, 'LICENSE'), os.path.join(out, '原始碼'))
    shutil.copy2(os.path.join(DATA, 'LICENSE-RRSAL-1.0.md'), out)

    with zipfile.ZipFile(out + '.zip', 'w', zipfile.ZIP_DEFLATED) as z:
        for d, _, fs in os.walk(out):
            for f in sorted(fs):
                full = os.path.join(d, f)
                z.write(full, os.path.join(name, os.path.relpath(full, out)))
    print('built', out + '.zip')
    print(hashes)


if __name__ == '__main__':
    main()
