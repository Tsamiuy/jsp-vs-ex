"""Starts the built port inside a Godot window.

    python play_in_godot.py --install <folder of your built port> --godot <Godot .exe> --extension <jsp.dll>
                            --play <folder for this way of playing>

The same names can stand in a settings file, one "name = value" a line (see play_in_godot.ini.example); then it is
enough to run
    python play_in_godot.py --settings play_in_godot.ini
A value given on the command line wins over the file.

--way bridge   the port draws as always (Direct3D 12) and Godot shows its picture. The default.
--way draw     Godot draws everything itself. Needs --shaderc, a shaderc_shared.dll (the Vulkan SDK and Blender bring
               one).
--way live     as draw, and in a match Godot draws the converted stages and fighters. Needs --live, the live project
               folder.

The install folder is only read, with one exception: the installed game data (hdd0) is used where it is, unless
--own-hdd0 copies it.
The save is copied to the play folder on the first start, so the port's own save is never changed.
--way live also writes its files into the live project folder.
--extra FOLDER lays more files over the Godot project, for a port of your own that needs them. The folder is built
like the folder this script's folder lies in: runtime/project for bridge and draw; runtime/live and fighters/live for
live. Files with the same name take the place of the usual ones; a start without --extra brings those back.
Needs Windows and a normal Python 3, nothing else.
"""
import argparse, errno, filecmp, glob, json, os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
DRAWS = os.path.join(HERE, '..', 'godot_draws')   # programs.txt and find_programs.py
NAMES = ('install', 'godot', 'extension', 'play', 'disc', 'way', 'shaderc', 'live', 'ready_shaders', 'scale', 'extra',
        'pads', 'limit')
PLAIN = ('way', 'scale', 'pads', 'limit')   # the names that are no files or folders
ART = ('*.dll', '*.jmf', '*.rgba')   # what the port keeps beside its exe: video decoder, menu font, menu labels


def slashes(p):
    return p.replace('\\', '/')


def read_pairs(path, install=None):
    """KEY=VALUE lines; # and ; start a remark; @APP@ is the install folder."""
    out = {}
    if os.path.isfile(path):
        for line in open(path, encoding='utf-8-sig', errors='replace'):
            line = line.strip()
            if '=' in line and line[0] not in '#;[':
                k, v = line.split('=', 1)
                v = v.strip()
                if install and v.startswith('@APP@'):
                    v = install + v[5:]
                out[k.strip()] = v
    return out


def fail(text):
    print('Not started: ' + text)
    sys.exit(2)


def disk_error(e, dst, needed):
    if e.errno == errno.ENOSPC or getattr(e, 'winerror', None) in (39, 112):
        fail('disk full at %s. Allow at least %d bytes for the copy and room for folders.' % (dst, needed))
    raise e


def atomic_file(dst, src=None, data=None):
    parent = os.path.dirname(dst)
    tmp = None
    try:
        os.makedirs(parent, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=parent, delete=False, suffix='.part') as f:
            tmp = f.name
            if src is None:
                f.write(data)
        if src is not None:
            shutil.copy2(src, tmp)
        os.replace(tmp, dst)
    except OSError as e:
        disk_error(e, dst, os.path.getsize(src) if src is not None else len(data))
    finally:
        if tmp and os.path.isfile(tmp):
            os.remove(tmp)


def walk_error(e):
    raise e


def newer_copy(src, dst):
    if not os.path.exists(dst) or os.path.getmtime(src) != os.path.getmtime(dst) or os.path.getsize(
            src) != os.path.getsize(dst):
        atomic_file(dst, src=src)


def options():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--settings', help='file with "name = value" lines for the options below')
    ap.add_argument('--install', help='folder of the built port (holds game, paths.txt, port)')
    ap.add_argument('--godot', help='the Godot editor .exe (4.7, the normal Windows build)')
    ap.add_argument('--extension', help='the built jsp.dll')
    ap.add_argument('--play', help='folder for the save copy, the logs and the shader caches; made when missing')
    ap.add_argument('--disc', help='folder that holds PS3_GAME; default: the one in the install\'s paths.txt')
    ap.add_argument('--way', choices=('bridge', 'draw', 'live'))
    ap.add_argument('--shaderc', help='shaderc_shared.dll, for draw and live')
    ap.add_argument('--live', help='the live project folder (scene files, stage00 to stage11), for live')
    ap.add_argument('--ready-shaders', dest='ready_shaders', help='folder made by make_ready_shaders.py, for live')
    ap.add_argument('--scale', help='render size: 1 = 720p, 2 = 1440p; default: the port\'s own setting, 2 at most')
    ap.add_argument('--extra', help='folder with more files to lay over the Godot project')
    ap.add_argument('--no-shader-list', action='store_true',
            help='draw and live: do not prepare the known shaders before the first start')
    ap.add_argument('--own-hdd0', action='store_true',
            help='copy the installed game data to the play folder too (some GB)')
    ap.add_argument('--windowed', action='store_true', help='a window even when the port is set to full screen')
    ap.add_argument('--window-at', metavar='X,Y', help='place of the window')
    ap.add_argument('--background', action='store_true', help='open the window without the focus, behind the others')
    ap.add_argument('--pads', choices=('always', 'focus'),
            help='controllers count always, as in the port itself (the default), or only while the window has the '
            'focus. --background means focus')
    ap.add_argument('--limit', help='look for a new picture and draw at most so many times a second, for windows '
            'nobody plays in; default: no limit')
    ap.add_argument('--times', action='store_true',
            help='write one row for each picture to times-<way>.csv in the play folder (for frame_times.py)')
    ap.add_argument('--env', action='append', default=[], metavar='KEY=VALUE',
            help='one more switch for the port; may be given several times')
    a = ap.parse_args()
    here = os.getcwd()
    if a.settings:
        if not os.path.isfile(a.settings):
            fail('no settings file ' + a.settings)
        here = os.path.dirname(os.path.abspath(a.settings))
        for k, v in read_pairs(a.settings).items():
            k = k.replace('-', '_')
            if k not in NAMES:
                fail('unknown name in the settings file: ' + k)
            if v and getattr(a, k) is None:
                setattr(a, k, v if k in PLAIN else os.path.join(here, v))
    for k in NAMES:
        if k not in PLAIN and getattr(a, k):
            setattr(a, k, os.path.abspath(getattr(a, k)))
    a.way = a.way or 'bridge'
    if a.way not in ('bridge', 'draw', 'live'):
        fail('way is bridge, draw or live, not ' + a.way)
    a.pads = 'focus' if a.background else a.pads or 'always'
    if a.pads not in ('always', 'focus'):
        fail('pads is always or focus, not ' + a.pads)
    if not (a.limit or '0').isdigit():
        fail('limit is a number, not ' + a.limit)
    return a


def check(a):
    for k in ('install', 'godot', 'extension', 'play'):
        if not getattr(a, k):
            fail('--%s is missing' % k)
    for p in (a.godot, a.extension, os.path.join(a.install, 'game', 'EBOOT.elf'), os.path.join(a.install, 'paths.txt')):
        if not os.path.isfile(p):
            fail('no file ' + p)
    if a.way == 'live' and not (a.live and os.path.isdir(a.live)):
        fail('--way live needs --live <the live project folder>')
    if a.extra and not os.path.isdir(a.extra):
        fail('no folder ' + a.extra)


def files_in(folder):
    return [f for f in sorted(glob.glob(os.path.join(glob.escape(folder), '*'))) if os.path.isfile(f)]


def start_files(way, runtime):
    """{name in the Godot project: file} of a runtime folder."""
    if way != 'live':
        return {os.path.basename(f): f for f in files_in(os.path.join(runtime, 'project'))}
    out = {os.path.basename(f): f for f in files_in(os.path.join(runtime, 'live'))}
    for name, f in (('runtime_play.gd', 'play.gd'), ('jsp.gdextension', 'jsp.gdextension')):
        if os.path.isfile(os.path.join(runtime, 'project', f)):
            out[name] = os.path.join(runtime, 'project', f)
    return out


def busy(to):
    """Is a game running in this project? Then Windows does not let its jsp.dll be written."""
    try:
        open(os.path.join(to, 'bin', 'jsp.dll'), 'r+b').close()
    except FileNotFoundError:
        pass
    except PermissionError:
        return True
    return False


# lay_extra() notes what it does as files in <project>/.extra, so a start that breaks off anywhere can be undone:
# before/NAME = the file that was there, new/NAME = there was none, laid/NAME = a copy of what was put in.
def drop_extra(to):
    """Takes out what lay_extra() put in, and brings back the files that were there before."""
    mine = os.path.join(to, '.extra')
    if not os.path.isdir(mine):
        return
    if busy(to):
        fail('the game is still running in ' + to)
    for f in files_in(os.path.join(mine, 'before')) + files_in(os.path.join(mine, 'new')):
        name = os.path.basename(f)
        now, laid = os.path.join(to, name), os.path.join(mine, 'laid', name)
        if os.path.isfile(now):
            if os.path.isfile(laid) and filecmp.cmp(now, laid, shallow=False):
                os.remove(now)
            else:
                print('%s was changed since the last start: that version is now %s.changed' % (now, name))
                os.replace(now, now + '.changed')
        if os.path.basename(os.path.dirname(f)) == 'before':
            os.replace(f, now)
        else:
            os.remove(f)
    shutil.rmtree(mine)


def lay_extra(a, to):
    # the runtime files last, as in a normal live folder
    files = {}
    if a.way == 'live':
        files.update({os.path.basename(f): f for f in files_in(os.path.join(a.extra, 'fighters', 'live'))})
    files.update(start_files(a.way, os.path.join(a.extra, 'runtime')))
    if files and busy(to):
        fail('the game is still running in ' + to)
    for name, src in files.items():
        now, mine = os.path.join(to, name), os.path.join(to, '.extra')
        for d in ('before', 'new', 'laid'):
            os.makedirs(os.path.join(mine, d), exist_ok=True)
        shutil.copy2(src, now + '.part')
        if os.path.isfile(now):
            os.replace(now, os.path.join(mine, 'before', name))
        else:
            open(os.path.join(mine, 'new', name), 'w').close()
        shutil.copy2(src, os.path.join(mine, 'laid', name))
        os.replace(now + '.part', now)
    if files:
        print('%d more files from %s' % (len(files), a.extra))


def project(a):
    """The Godot project that is started: a copy in the play folder, or the live project with the start files put
    in."""
    to = a.live if a.way == 'live' else os.path.join(a.play, 'project')
    drop_extra(to)
    if a.way == 'live' and not os.path.isfile(os.path.join(to, 'live_play.gd')):
        fail('no live_play.gd in %s: --live is the live project folder' % to)
    for name, f in start_files(a.way, HERE).items():
        newer_copy(f, os.path.join(to, name))
    newer_copy(a.extension, os.path.join(to, 'bin', 'jsp.dll'))
    for pat in ART:
        for f in glob.glob(os.path.join(glob.escape(a.install), 'game', pat)):
            newer_copy(f, os.path.join(to, 'bin', os.path.basename(f)))
    if a.extra:
        lay_extra(a, to)
    # Keep the other extensions and repair an unfinished last line.
    path = os.path.join(to, '.godot', 'extension_list.cfg')
    entry = 'res://jsp.gdextension'
    lines = []
    if os.path.isfile(path):
        with open(path, encoding='utf-8-sig') as f:
            lines = f.read().splitlines()
    keep = [s for s in lines if not (s.strip() and entry.startswith(s.strip()))]
    keep.append(entry)
    if lines != keep:
        atomic_file(path, data=('\n'.join(keep) + '\n').encode('utf-8'))
    return to


def window_start(a, to):
    """--background: the window starts minimised and without the focus; the scene then opens it behind the others."""
    f = os.path.join(to, 'override.cfg')
    text = '[display]\n\nwindow/size/mode=1\nwindow/size/no_focus=true\n'
    if a.background:
        with open(f, 'w', newline='\n') as o:
            o.write(text)
    elif os.path.isfile(f) and open(f).read().startswith(text):
        # also the one the shader process needs for a moment
        os.remove(f)


def copy_folder(src, dst):
    part = dst + '.part'
    if os.path.lexists(part):
        i = 1
        while os.path.lexists(part + '.' + str(i)):
            i += 1
        aside = part + '.' + str(i)
        os.rename(part, aside)
        print('Unfinished copy moved from %s to %s' % (part, aside), flush=True)
    if not src:
        os.makedirs(dst)
        return
    source, target = os.path.normcase(os.path.realpath(src)), os.path.normcase(os.path.realpath(dst))
    if target.startswith(source.rstrip(os.sep) + os.sep):
        fail('choose a play folder outside ' + src)
    needed = sum(os.path.getsize(os.path.join(d, f)) for d, _, files in os.walk(src, onerror=walk_error)
                 for f in files)
    free = shutil.disk_usage(os.path.dirname(dst)).free
    if free < needed:
        fail('%s needs at least %d bytes, %d free. Free at least %d more bytes.' % (dst, needed, free, needed - free))

    def copy_one(a, b):
        try:
            return shutil.copy2(a, b)
        except OSError as e:
            disk_error(e, dst, needed)

    try:
        shutil.copytree(src, part, copy_function=copy_one)
        os.rename(part, dst)
    except shutil.Error as e:
        fail('copy to %s failed. Allow at least %d bytes for the copy. %s' % (dst, needed, e))
    except OSError as e:
        disk_error(e, dst, needed)


def saves(a, paths):
    """The copy of the save. The port keeps it beside its hdd0 folder, named <hdd0>_gamedata."""
    hdd0 = paths.get('PS3_HDD0_ROOT') or os.path.join(a.install, 'hdd0')
    hdd0 = hdd0.rstrip('/\\')
    data = os.path.join(a.play, 'gamedata')
    if not os.path.isdir(data):
        source = hdd0 + '_gamedata'
        copy_folder(source if os.path.isdir(source) else None, data)
    if a.own_hdd0:
        own = os.path.join(a.play, 'hdd0')
        if not os.path.isdir(own):
            print('copying the installed game data, this takes a while')
            copy_folder(hdd0, own)
        hdd0 = own
    os.makedirs(hdd0, exist_ok=True)
    return hdd0, data


def port_settings(a):
    """play_settings.txt as the port's launcher finds it; the play folder keeps a copy, so changes made in the game
    stay there."""
    own = os.path.join(a.play, 'play_settings.txt')
    if not os.path.isfile(own):
        for f in (os.path.join(a.install, 'play_settings.txt'),
                os.path.join(os.environ.get('APPDATA', ''), 'JSP Fan Revival', 'play_settings.txt')):
            if os.path.isfile(f):
                shutil.copy2(f, own)
                break
        else:
            open(own, 'w').close()
    return own, read_pairs(own, a.install)


def ready_shaders(a, to):
    """Shaders built beforehand go where Godot looks for them; files that are there already stay."""
    name = read_pairs(os.path.join(to, 'project.godot')).get('config/name', '').strip('"')
    have = os.path.join(os.environ['APPDATA'], 'Godot', 'app_userdata', name, 'shader_cache')
    mark, old = os.path.join(a.ready_shaders, 'made.txt'), os.path.join(have, 'made.txt')
    if not name or not os.path.isfile(mark) or not os.path.getsize(mark):
        fail('no finished shader folder: ' + a.ready_shaders)
    with open(mark, 'rb') as f:
        stamp = f.read()
    if os.path.isfile(old):
        with open(old, 'rb') as f:
            if f.read() == stamp:
                return
    print('copying the ready-made shaders')
    for d, _, files in os.walk(a.ready_shaders, onerror=walk_error):
        for f in files:
            dst = os.path.join(have, os.path.relpath(d, a.ready_shaders), f)
            if f != 'made.txt' and not f.endswith('.part') and not os.path.exists(dst):
                atomic_file(dst, src=os.path.join(d, f))
    atomic_file(old, data=stamp)


def shader_list(a, hdd0, spv):
    """The shaders the game is known to use are made before its first start: their programs are taken out of the
    installed game into the shader folder, once. Returns the list's path, or None: then they are made while playing."""
    names = os.path.abspath(os.path.join(DRAWS, 'programs.txt'))
    if not os.path.isfile(names):
        print('no list of known shaders at %s: the shaders are made while you play' % names)
        return None
    found = sorted(glob.glob(os.path.join(glob.escape(hdd0), 'game', '*', 'USRDIR', 'data', 'PS3',
            'partition_op_character_ps3.cpk')))
    if not found:
        print('the game data is not installed yet: the shaders are made while you play')
        return None
    script = os.path.join(DRAWS, 'find_programs.py')
    if not os.path.isfile(script):
        print('no %s. Keep godot_draws beside runtime or use --no-shader-list. Shaders will be made while playing.'
                % script)
        return None
    code = subprocess.call([sys.executable, script, os.path.dirname(found[0]),
            os.path.join(a.install, 'game', 'EBOOT.elf'), spv, names])
    if code:
        print('the shader programs could not be taken out of the game (code %d): they are made while you play' % code)
        return None
    return names


def main():
    a = options()
    check(a)
    os.makedirs(a.play, exist_ok=True)
    paths = read_pairs(os.path.join(a.install, 'paths.txt'), a.install)
    disc = a.disc or paths.get('PS3_VFS_ROOT', '')
    if not os.path.isdir(os.path.join(disc, 'PS3_GAME')):
        fail('no PS3_GAME folder in the game disc folder "%s": mount the disc image or give --disc' % disc)
    flash = paths.get('PS3_DEV_FLASH') or os.path.join(a.install, 'dev_flash')
    to = project(a)
    window_start(a, to)
    hdd0, data = saves(a, paths)
    own, env = port_settings(a)

    for k in ('EXE', 'ELF', 'CPU_BOOST'):
        env.pop(k, None)
    full = env.get('FULLSCREEN') == '1' and not a.windowed
    env['FULLSCREEN'] = '0'   # Godot's window goes full screen, not the port's hidden one
    if a.scale:
        env['RES_SCALE'] = a.scale
    elif env.get('RES_SCALE', '').isdigit() and int(env['RES_SCALE']) > 2:
        # the way with Godot is made for 2 at most
        env['RES_SCALE'] = '2'
    env.update({'PS3_TITLE': 'J-Stars Victory VS+', 'TITLE_STATS': '0', 'PS3_VERBOSE': '0',
                'JSP_SETTINGS_FILE': own, 'PS3_GAMEDATA_ROOT': slashes(data),
                'JSP_MENU_LABEL_DIR': os.path.join(to, 'bin'), 'JSP_HDTEX_DIR': os.path.join(a.install, 'hdtex'),
                'JSP_GPU_UPLOAD': '1', 'JSP_HIDE_WINDOW': '1', 'JSP_QUIET_WINDOW': '-9000,-9000', 'GODOT_BRIDGE': '1'})
    if a.way == 'bridge':
        env['GODOT_RD'] = '0'
    else:
        spv = os.path.join(a.play, 'shaders')
        os.makedirs(spv, exist_ok=True)
        env.update({'GODOT_BRIDGE': '0', 'GODOT_RD': '1', 'RSX_RD_CACHE': slashes(spv),
                'GODOT_RD_SHADERC': slashes(a.shaderc or '')})
        names = None if a.no_shader_list or not os.path.isfile(a.shaderc or '') else shader_list(a, hdd0, spv)
        if names:
            env['RSX_RD_LIST'] = slashes(names)
    if a.way == 'live':
        env['JSP_LIVE_LINK'] = os.environ.get('JSP_LIVE_LINK', 'jsplive_%d' % os.getpid())
        if a.ready_shaders:
            ready_shaders(a, to)
    if a.times:
        env['JSP_FRAME_TIMES'] = slashes(os.path.join(a.play, 'times-%s.csv' % a.way))
    for kv in a.env:
        k, _, v = kv.partition('=')
        env[k] = v

    run = os.path.join(a.play, 'run-' + a.way)
    os.makedirs(run, exist_ok=True)
    log = lambda n: slashes(os.path.join(a.play, n))
    for n in ('godot.txt', 'stdout.txt', 'stderr.txt'):
        if os.path.exists(log(n)):
            os.remove(log(n))
    cfg = {'args': [os.path.join(a.install, 'game', 'EBOOT.elf'), '--disc', slashes(disc), '--hdd0', slashes(hdd0),
            '--flash', slashes(flash)], 'env': env, 'run_dir': run, 'out_log': log('stdout.txt'),
            'err_log': log('stderr.txt'), 'godot_log': log('godot.txt'), 'fullscreen': full, 'background': a.background,
            'pads': a.pads, 'limit': int(a.limit or 0)}
    if a.window_at:
        cfg['window_at'] = [int(v) for v in a.window_at.split(',')]
    with open(log('config.json'), 'w', encoding='utf-8') as f:
        json.dump(cfg, f, indent=1)

    line = [a.godot, '--path', to]
    # the game plays its sound itself
    if env.get('GODOT_AUDIO') != '1':
        line += ['--audio-driver', 'Dummy']
    line += ['res://%s.tscn' % ('run_live' if a.way == 'live' else 'play'), '--', '--config=' + log('config.json')]
    print('starting (%s); close the window to end the game' % a.way)
    how = subprocess.STARTUPINFO()
    if a.background:
        how.dwFlags = subprocess.STARTF_USESHOWWINDOW
        how.wShowWindow = 4   # shown without the focus
    with open(log('godot_out.txt'), 'w') as out:
        code = subprocess.call(line, cwd=to, stdout=out, stderr=subprocess.STDOUT, startupinfo=how)
    print('ended, code %d%s' % (code, '' if code == 0 else '; look into stderr.txt, godot.txt and godot_out.txt in '
            + a.play))
    return code


if __name__ == '__main__':
    sys.exit(main())
