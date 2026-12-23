"""Builds jsp.dll: the recompiled game as a Godot extension.

    python build_extension.py --install <folder of your built port> --godot-cpp <godot-cpp folder> --work <empty work folder>

What it does (nothing in the install folder is changed):
  1. copies the install's `port` and `ps3recomp` folders into the work folder,
  2. applies godot-extension.patch to the copies (git must be on the PATH),
  3. copies the glue, rd and godot-cpp folders beside them,
  4. configures and builds with the install's own toolchain and its recompiled game code,
  5. leaves the result in <work>/build/jsp.dll.
The first build takes several minutes. Run it with a normal Python 3 (it also generates godot-cpp's bindings).
"""
import argparse, os, re, shlex, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))


def configure_args(install):
    """The -D settings the install's own build used (build/build-port.cmd), so the DLL is built the same way."""
    cmd = os.path.join(install, 'build', 'build-port.cmd')
    text = open(cmd, encoding='utf-8', errors='replace').read()
    line = next(l for l in text.splitlines() if ' -S ' in l and ' -B ' in l)
    args = [a for a in shlex.split(line, posix=False) if a.strip('"').startswith('-D')]
    return [a.strip('"') for a in args]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--install', required=True, help='folder of the built port (holds port, ps3recomp, build, toolchain)')
    ap.add_argument('--godot-cpp', required=True, help='a godot-cpp checkout that matches your Godot version')
    ap.add_argument('--work', required=True, help='work folder for the copies and the build')
    ap.add_argument('--jobs', type=int, default=6)
    ap.add_argument('--skip-patch', action='store_true', help='the copies in the work folder were fitted by hand: do not copy or patch again')
    a = ap.parse_args()
    install, work = os.path.abspath(a.install), os.path.abspath(a.work)
    src = os.path.join(work, 'src'); build = os.path.join(work, 'build')
    marker = os.path.join(src, '.patched')
    if not os.path.exists(marker):
        if os.path.isdir(src) and not a.skip_patch:
            sys.exit('The work folder holds an unfinished copy. Delete %s and start again,\n'
                     'or fit the files by hand and run again with --skip-patch.' % src)
        if not a.skip_patch:
            os.makedirs(src)
            for d in ('port', 'ps3recomp'):
                shutil.copytree(os.path.join(install, d), os.path.join(src, d))
            subprocess.check_call(['git', 'init', '-q'], cwd=src)   # a repo of its own, so git apply stays inside this folder
            if subprocess.call(['git', 'apply', '--whitespace=nowarn', os.path.join(HERE, 'godot-extension.patch')], cwd=src):
                sys.exit('The patch does not fit this version of the port source (git names the files above).\n'
                         'Fit them by hand in %s, then run again with --skip-patch.' % src)
        for d in ('glue', 'rd'):
            if not os.path.isdir(os.path.join(src, d)): shutil.copytree(os.path.join(HERE, d), os.path.join(src, d))
        if not os.path.isdir(os.path.join(src, 'godot-cpp')):
            shutil.copytree(os.path.abspath(a.godot_cpp), os.path.join(src, 'godot-cpp'), ignore=shutil.ignore_patterns('.git'))
        os.makedirs(os.path.join(src, 'cmake'), exist_ok=True)
        tc = open(os.path.join(install, 'cmake', 'llvm-mingw.cmake'), encoding='utf-8').read()
        tc += '\nset(CMAKE_SHARED_LINKER_FLAGS_INIT "-static")   # Godot: the DLL carries its runtime, as the exe does\n'
        open(os.path.join(src, 'cmake', 'llvm-mingw.cmake'), 'w', encoding='utf-8').write(tc)
        open(marker, 'w').write('ok\n')
    tool = os.path.join(install, 'toolchain')
    env = dict(os.environ)
    env['PATH'] = os.pathsep.join([os.path.join(tool, 'llvm-mingw', 'bin'), os.path.join(tool, 'cmake', 'bin'), os.path.join(tool, 'ninja'), env['PATH']])
    env['PYTHONDONTWRITEBYTECODE'] = '1'
    cmake = os.path.join(tool, 'cmake', 'bin', 'cmake.exe')
    if not os.path.exists(os.path.join(build, 'build.ninja')):
        keep = []
        for d in configure_args(install):
            name = d[2:].split('=', 1)[0]
            if name in ('PS3RECOMP_DIR', 'CMAKE_TOOLCHAIN_FILE', 'Python3_EXECUTABLE'): continue
            keep.append(d)
        keep += ['-DPS3RECOMP_DIR=' + os.path.join(src, 'ps3recomp').replace('\\', '/'),
                 '-DCMAKE_TOOLCHAIN_FILE=' + os.path.join(src, 'cmake', 'llvm-mingw.cmake').replace('\\', '/'),
                 '-DPython3_EXECUTABLE=' + sys.executable.replace('\\', '/')]
        subprocess.check_call([cmake, '-S', os.path.join(src, 'port'), '-B', build, '-G', 'Ninja'] + keep, env=env)
    subprocess.check_call([cmake, '--build', build, '--target', 'jsp', '-j', str(a.jobs)], env=env)
    print('built', os.path.join(build, 'jsp.dll'))


if __name__ == '__main__':
    main()
