#!/usr/bin/env python3
"""Builds web/dist/photo.wasm: the engine's photo documents for the browser, from the same source as the desktop.

    pip install ziglang==0.17.1      # clang and a C++ library for wasm32, nothing else to install
    python3 web/build.py [--native]  # --native also builds the desktop shared library web/test.mjs is compared with
"""
import pathlib, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
DIST = ROOT / 'web' / 'dist'
SOURCES = ['web/photo_api.cpp', 'sdk/src/photo_api.cpp', 'engine/src/core/Json.cpp',
           *(f'engine/src/photo/{f}.cpp' for f in ('Adjust', 'Arrange', 'Bend', 'Brush', 'Commands', 'Compositor', 'Document', 'Effects', 'Filters', 'FiltersGallery', 'FiltersMore', 'Geometry', 'Heal', 'Liquify', 'Paint', 'Pattern', 'Puppet', 'Raster', 'Raw', 'RawMore', 'Smart', 'Stroke', 'TypeSpec'))]


def run(*args):
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True)


DIST.mkdir(parents=True, exist_ok=True)
run(sys.executable, '-m', 'ziglang', 'c++', '-target', 'wasm32-wasi', '-mexec-model=reactor', '-std=c++20', '-O3', '-msimd128',
    '-fno-exceptions', '-fno-rtti', '-ffp-contract=off', '-fvisibility=hidden', '-Iweb/include', '-Iengine/include', '-Isdk/include',
    *SOURCES, '-s', '-Wl,--export-dynamic',
    '-o', DIST / 'photo.wasm')
print('photo.wasm', (DIST / 'photo.wasm').stat().st_size, 'bytes')
if '--native' in sys.argv:
    run('c++', '-std=c++20', '-O2', '-ffp-contract=off', '-Wall', '-Wextra', '-Iengine/include', '-Isdk/include', *SOURCES,
        'engine/src/core/JobSystem.cpp', 'web/test_native.cpp', '-DQD_PHOTO_NO_TEXT', '-lpthread', '-o', DIST / 'photo-native')
