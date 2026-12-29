"""Builds jsp.dll: the recompiled game as a Godot extension.

    python build_extension.py --install <folder of your built port> --godot-cpp <godot-cpp folder>
                              --work <empty work folder>

What it does (nothing in the install folder is changed):
  1. copies the install's `port` and `ps3recomp` folders into the work folder,
  2. applies godot-extension.patch to the copies (git must be on the PATH) and makes the port's CMakeLists.txt build a
     DLL with glue/godot_port.cmake. A port source of your own may differ in some files so much that the patch does not
     fit there: give a patch of your own for just these files with --patch, and it takes the place of
     godot-extension.patch in every file it changes. A patch given with --add goes on top of the patched copies.
     hud_in_pause.py then changes the HUD's size rule in the copy, unless the port has that change already,
  3. copies the glue, rd and godot-cpp folders beside them,
  4. configures and builds with the install's own toolchain and its recompiled game code,
  5. leaves the result in <work>/build/jsp.dll.
The first build takes several minutes. Run it with a normal Python 3 (it also generates godot-cpp's bindings).
Steps 1 to 3 are done once. A later run only builds, so change the source in <work>/src, or give a new work folder to
take over changed files from here.
"""
import argparse, hashlib, os, re, shlex, shutil, subprocess, sys

from hud_in_pause import hud_in_pause

HERE = os.path.dirname(os.path.abspath(__file__))


def configure_args(install):
    """The -D settings the install's own build used (build/build-port.cmd), so the DLL is built the same way."""
    cmd = os.path.join(install, 'build', 'build-port.cmd')
    text = open(cmd, encoding='utf-8', errors='replace').read()
    line = next(l for l in text.splitlines() if ' -S ' in l and ' -B ' in l)
    args = [a for a in shlex.split(line, posix=False) if a.strip('"').startswith('-D')]
    return [a.strip('"') for a in args]


def patch_calls(own, more):
    """The git commands that patch the copies: all of godot-extension.patch, or all but the files of `own`, then
    `own`, then the patches in `more`."""
    # --ignore-whitespace: files with Windows line ends; --reject: whatever fits goes in, the rest is left as .rej files
    base = ['git', 'apply', '--whitespace=nowarn', '--ignore-whitespace', '--reject']
    first = base + [os.path.join(HERE, 'godot-extension.patch')]
    last = [base + [f] for f in more]
    if not own:
        return [first] + last
    text = open(own, encoding='utf-8', errors='replace').read()
    files = re.findall('^diff --git a/.+ b/(.+)$', text, re.M)
    if not files:
        sys.exit('No changes of files ("diff --git ...") in ' + own)
    return [first + ['--exclude=' + f for f in files], base + [own]] + last


def made_from(install, own, more):
    """What a work folder is made from: the port's folder and the patches."""
    out = [os.path.normcase(install)]
    for f in (os.path.join(HERE, 'godot-extension.patch'), os.path.join(HERE, 'hud_in_pause.py'), own, *more):
        out.append(hashlib.sha256(open(f, 'rb').read()).hexdigest() if f else 'no other patch')
    return '\n'.join(out) + '\n'


def make_dll_target(cmake_lists):
    """In the copy of the port's CMakeLists.txt: a DLL instead of an exe, and the Godot part at the end."""
    text = open(cmake_lists, encoding='utf-8').read()
    exe = 'add_executable(${PROJECT_NAME}\n'
    if text.count(exe) != 1:
        sys.exit('%s has no line "%s" of its own: this port source needs another build_extension.py' %
                (cmake_lists, exe.strip()))
    text = text.replace(exe, 'add_library(${PROJECT_NAME} SHARED\n')
    text += '\ninclude("${CMAKE_CURRENT_SOURCE_DIR}/../glue/godot_port.cmake")\n'
    open(cmake_lists, 'w', encoding='utf-8', newline='\n').write(text)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--install', required=True,
            help='folder of the built port (holds port, ps3recomp, cmake, build, toolchain)')
    ap.add_argument('--godot-cpp', required=True, help='a godot-cpp checkout that matches your Godot version')
    ap.add_argument('--work', required=True, help='work folder for the copies and the build')
    ap.add_argument('--jobs', type=int, default=6)
    ap.add_argument('--patch', metavar='FILE',
            help='a patch of your own, used instead of godot-extension.patch in the files it changes')
    ap.add_argument('--add', metavar='FILE', action='append', default=[],
            help='one more patch, made against the copies as the other patches leave them (can be given again)')
    ap.add_argument('--skip-patch', action='store_true',
            help='the copies in the work folder were fitted by hand: do not copy or patch again')
    a = ap.parse_args()
    install, work = os.path.abspath(a.install), os.path.abspath(a.work)
    src = os.path.join(work, 'src')
    build = os.path.join(work, 'build')
    marker = os.path.join(src, '.patched')
    if (a.patch or a.add) and a.skip_patch:
        sys.exit('--patch or --add and --skip-patch do not go together')
    for f in ([a.patch] if a.patch else []) + a.add:
        if not os.path.isfile(f):
            sys.exit('no file ' + f)
    own = a.patch and os.path.abspath(a.patch)
    more = [os.path.abspath(f) for f in a.add]
    calls, made = patch_calls(own, more), made_from(install, own, more)
    if os.path.exists(marker) and open(marker, encoding='utf-8').read() != made:
        sys.exit('%s was made from another port folder or with other patches: give a new work folder.' % work)
    if not os.path.exists(marker):
        if os.path.isdir(src) and not a.skip_patch:
            sys.exit('The work folder holds an unfinished copy. Delete %s and start again,\n'
                     'or fit the files by hand and run again with --skip-patch.' % src)
        if not a.skip_patch:
            os.makedirs(src)
            for d in ('port', 'ps3recomp'):
                shutil.copytree(os.path.join(install, d), os.path.join(src, d))
            # a repo of its own, so git apply stays inside this folder
            subprocess.check_call(['git', 'init', '-q'], cwd=src)
            make_dll_target(os.path.join(src, 'port', 'CMakeLists.txt'))
            if any([subprocess.call(call, cwd=src) for call in calls]):
                sys.exit(
                        'The patch does not fit this version of the port source everywhere. Put in by hand what is in\n'
                        'the .rej files in %s, then run again with --skip-patch.' % src)
            hud_in_pause(os.path.join(src, 'port', 'jsp_game.cpp'))
        for d in ('glue', 'rd'):
            if not os.path.isdir(os.path.join(src, d)):
                shutil.copytree(os.path.join(HERE, d), os.path.join(src, d))
        if not os.path.isdir(os.path.join(src, 'godot-cpp')):
            shutil.copytree(os.path.abspath(a.godot_cpp), os.path.join(src, 'godot-cpp'),
                    ignore=shutil.ignore_patterns('.git'))
        os.makedirs(os.path.join(src, 'cmake'), exist_ok=True)
        tc = open(os.path.join(install, 'cmake', 'llvm-mingw.cmake'), encoding='utf-8').read()
        tc += '\nset(CMAKE_SHARED_LINKER_FLAGS_INIT "-static")   # Godot: the DLL carries its runtime, as the exe does\n'
        open(os.path.join(src, 'cmake', 'llvm-mingw.cmake'), 'w', encoding='utf-8').write(tc)
        open(marker, 'w', encoding='utf-8', newline='\n').write(made)
    tool = os.path.join(install, 'toolchain')
    env = dict(os.environ)
    env['PATH'] = os.pathsep.join([os.path.join(tool, 'llvm-mingw', 'bin'), os.path.join(tool, 'cmake', 'bin'),
            os.path.join(tool, 'ninja'), env['PATH']])
    env['PYTHONDONTWRITEBYTECODE'] = '1'
    cmake = os.path.join(tool, 'cmake', 'bin', 'cmake.exe')
    if not os.path.exists(os.path.join(build, 'build.ninja')):
        keep = []
        for d in configure_args(install):
            name = d[2:].split('=', 1)[0]
            if name in ('PS3RECOMP_DIR', 'CMAKE_TOOLCHAIN_FILE', 'Python3_EXECUTABLE'):
                continue
            keep.append(d)
        keep += ['-DPS3RECOMP_DIR=' + os.path.join(src, 'ps3recomp').replace('\\', '/'),
                 '-DCMAKE_TOOLCHAIN_FILE=' + os.path.join(src, 'cmake', 'llvm-mingw.cmake').replace('\\', '/'),
                 '-DPython3_EXECUTABLE=' + sys.executable.replace('\\', '/')]
        subprocess.check_call([cmake, '-S', os.path.join(src, 'port'), '-B', build, '-G', 'Ninja'] + keep, env=env)
    subprocess.check_call([cmake, '--build', build, '--target', 'jsp', '-j', str(a.jobs)], env=env)
    print('built', os.path.join(build, 'jsp.dll'))


if __name__ == '__main__':
    main()
