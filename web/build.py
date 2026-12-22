#!/usr/bin/env python3
"""Builds web/dist/photo.wasm: the engine's photo compositor for the browser, from the same source as the desktop.

    pip install ziglang==0.17.1      # clang and a C++ library for wasm32, nothing else to install
    python3 web/build.py [--native]  # --native also builds the desktop shared library web/test.mjs is compared with
"""
import pathlib, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
DIST = ROOT / 'web' / 'dist'
SOURCES = ['web/photo_api.cpp', 'engine/src/photo/Compositor.cpp']


def run(*args):
    subprocess.run([str(a) for a in args], cwd=ROOT, check=True)


DIST.mkdir(parents=True, exist_ok=True)
run(sys.executable, '-m', 'ziglang', 'c++', '-target', 'wasm32-wasi', '-mexec-model=reactor', '-std=c++20', '-O3', '-msimd128',
    '-fno-exceptions', '-fno-rtti', '-ffp-contract=off', '-Iweb/include', '-Iengine/include', *SOURCES, '-s',
    '-o', DIST / 'photo.wasm')
print('photo.wasm', (DIST / 'photo.wasm').stat().st_size, 'bytes')
if '--native' in sys.argv:
    run('c++', '-std=c++20', '-O2', '-ffp-contract=off', '-Wall', '-Wextra', '-Iengine/include', *SOURCES,
        'engine/src/core/JobSystem.cpp', 'web/test_native.cpp', '-lpthread', '-o', DIST / 'photo-native')
