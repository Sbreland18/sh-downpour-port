#!/usr/bin/env python3
"""Build the Khronos Vulkan validation layer from the pinned sources tools/fetch_sdks.py puts in
runtime/thirdparty/vulkan-layers/ and runtime/thirdparty/vulkan/headers (docs/phase6-vulkan.md,
"Validation layers"). Used only for --gpu-validation with Backend = vulkan.

Run from a developer prompt (vcvars64.bat: CMake, Ninja and the MSVC compiler on PATH):

    py tools/build_vulkan_layers.py

Everything is built and installed under build/vulkan-layers/ (git-ignored): the layer is
build/vulkan-layers/install/bin/VkLayer_khronos_validation.dll with its .json manifest. Nothing
is installed or registered on the system: the game points the Vulkan loader at that folder for
its own process only (VK_ADD_LAYER_PATH). Dependencies are built in the order the layer's
scripts/known_good.json lists them, with the options it gives.
"""

import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, 'runtime', 'thirdparty')
OUT = os.path.join(ROOT, 'build', 'vulkan-layers')
INSTALL = os.path.join(OUT, 'install')


def cmake_path(path):
    return path.replace(os.sep, '/')  # CMake reads backslashes in -D values as escapes


def build(name, source, options):
    source = cmake_path(source)
    work = os.path.join(OUT, name)
    configure = ['cmake', '-S', source, '-B', work, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
                 '-DCMAKE_C_COMPILER=cl', '-DCMAKE_CXX_COMPILER=cl',
                 '-DCMAKE_INSTALL_PREFIX=' + cmake_path(INSTALL), '-DCMAKE_PREFIX_PATH=' + cmake_path(INSTALL)] + options
    for command in (configure, ['cmake', '--build', work], ['cmake', '--install', work]):
        print('>', ' '.join(command), flush=True)
        if subprocess.call(command) != 0:
            sys.exit(f'{name}: failed')


def main():
    layers = os.path.join(SRC, 'vulkan-layers')
    for d in ('validation', 'utility', 'spirv-headers', 'spirv-tools', 'mimalloc'):
        if not os.path.isdir(os.path.join(layers, d)):
            sys.exit(f'runtime/thirdparty/vulkan-layers/{d} is missing: run tools/fetch_sdks.py first')
    os.makedirs(OUT, exist_ok=True)
    build('vulkan-headers', os.path.join(SRC, 'vulkan', 'headers'), [])
    build('vulkan-utility', os.path.join(layers, 'utility'), ['-DUPDATE_DEPS=OFF', '-DBUILD_TESTS=OFF'])
    build('spirv-headers', os.path.join(layers, 'spirv-headers'), ['-DSPIRV_HEADERS_ENABLE_TESTS=OFF'])
    build('spirv-tools', os.path.join(layers, 'spirv-tools'),
          ['-DSPIRV-Headers_SOURCE_DIR=' + cmake_path(os.path.join(layers, 'spirv-headers')), '-DSPIRV_WERROR=OFF',
           '-DSPIRV_SKIP_TESTS=ON', '-DSPIRV_SKIP_EXECUTABLES=OFF'])
    build('mimalloc', os.path.join(layers, 'mimalloc'),
          ['-DMI_BUILD_STATIC=ON', '-DMI_BUILD_OBJECT=OFF', '-DMI_BUILD_SHARED=OFF', '-DMI_BUILD_TESTS=OFF'])
    build('validation', os.path.join(layers, 'validation'), ['-DUPDATE_DEPS=OFF', '-DBUILD_TESTS=OFF', '-DBUILD_WERROR=OFF'])
    layer = os.path.join(INSTALL, 'bin', 'VkLayer_khronos_validation.dll')
    if not os.path.isfile(layer):
        sys.exit('the build finished without ' + layer)
    print('built', layer)


if __name__ == '__main__':
    main()
