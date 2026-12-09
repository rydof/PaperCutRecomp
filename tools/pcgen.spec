# PyInstaller spec: freeze tools/gen.py and its modules into a standalone onedir helper (pcgen/pcgen[.exe])
# so packaged releases can lift the player's local game files without Python installed.
import glob
import importlib.util
import os
import sys

from PyInstaller.utils.hooks import collect_dynamic_libs, collect_submodules

TOOLS = os.path.normpath(SPECPATH)

_uc_lib_dir = os.path.join(os.path.dirname(importlib.util.find_spec('unicorn').origin), 'lib')
_uc_versioned = (
    glob.glob(os.path.join(_uc_lib_dir, 'libunicorn.so*'))
    + glob.glob(os.path.join(_uc_lib_dir, 'libunicorn.*.dylib'))
    + glob.glob(os.path.join(_uc_lib_dir, 'unicorn.dll'))
)

a = Analysis(
    [os.path.join(TOOLS, 'gen.py')],
    pathex=[TOOLS],
    binaries=(
        collect_dynamic_libs('capstone')
        + collect_dynamic_libs('unicorn')
        + [(p, 'unicorn/lib') for p in _uc_versioned]
    ),
    datas=[],
    hiddenimports=collect_submodules('unicorn'),
    excludes=[
        'tkinter', 'pydoc', 'doctest', 'unittest', 'pdb', 'IPython', 'numpy',
        'setuptools', '_distutils_hack', 'pkg_resources', 'ssl', '_ssl',
        '_hashlib', '_multibytecodec', '_codecs_cn', '_codecs_hk',
        '_codecs_iso2022', '_codecs_jp', '_codecs_kr', '_codecs_tw', '_decimal',
    ],
    noarchive=False,
)
pyz = PYZ(a.pure)
exe = EXE(
    pyz,
    a.scripts,
    [('hash_seed=0', None, 'OPTION')],
    exclude_binaries=True,
    name='pcgen',
    console=True,
    strip=sys.platform == 'darwin',
    upx=False,
)
coll = COLLECT(exe, a.binaries, a.datas, strip=sys.platform == 'darwin', upx=False, name='pcgen')
