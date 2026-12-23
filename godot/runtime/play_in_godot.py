"""Starts the built port inside a Godot window.

    python play_in_godot.py --install <folder of your built port> --godot <Godot .exe> --extension <jsp.dll> --play <folder for this way of playing>

The same names can stand in a settings file, one "name = value" a line (see play_in_godot.ini.example); then it is enough to run
    python play_in_godot.py --settings play_in_godot.ini
A value given on the command line wins over the file.

--way bridge   the port draws as always (Direct3D 12) and Godot shows its picture. The default.
--way draw     Godot draws everything itself. Needs --shaderc, a shaderc_shared.dll (the Vulkan SDK and Blender bring one).
--way live     as draw, and in a match Godot draws the converted stages and fighters. Needs --live, the live project folder.

The install folder is only read, with one exception: the installed game data (hdd0) is used where it is, unless --own-hdd0 copies it.
The save is copied to the play folder on the first start, so the port's own save is never changed.
Needs Windows and a normal Python 3, nothing else.
"""
import argparse, glob, json, os, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
NAMES = ('install', 'godot', 'extension', 'play', 'disc', 'way', 'shaderc', 'live', 'ready_shaders', 'scale')
ART = ('*.dll', '*.jmf', '*.rgba')          # what the port keeps beside its exe: video decoder, menu font, menu labels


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
                if install and v.startswith('@APP@'): v = install + v[5:]
                out[k.strip()] = v
    return out


def fail(text):
    print('Not started: ' + text)
    sys.exit(2)


def newer_copy(src, dst):
    if not os.path.exists(dst) or os.path.getmtime(src) != os.path.getmtime(dst) or os.path.getsize(src) != os.path.getsize(dst):
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy2(src, dst)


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
    ap.add_argument('--own-hdd0', action='store_true', help='copy the installed game data to the play folder too (some GB)')
    ap.add_argument('--windowed', action='store_true', help='a window even when the port is set to full screen')
    ap.add_argument('--window-at', metavar='X,Y', help='place of the window')
    ap.add_argument('--background', action='store_true', help='open the window without the focus, behind the others')
    ap.add_argument('--env', action='append', default=[], metavar='KEY=VALUE', help='one more switch for the port; may be given several times')
    a = ap.parse_args()
    here = os.getcwd()
    if a.settings:
        if not os.path.isfile(a.settings): fail('no settings file ' + a.settings)
        here = os.path.dirname(os.path.abspath(a.settings))
        for k, v in read_pairs(a.settings).items():
            k = k.replace('-', '_')
            if k not in NAMES: fail('unknown name in the settings file: ' + k)
            if v and getattr(a, k) is None:
                setattr(a, k, v if k in ('way', 'scale') else os.path.join(here, v))
    for k in NAMES:
        if k not in ('way', 'scale') and getattr(a, k): setattr(a, k, os.path.abspath(getattr(a, k)))
    a.way = a.way or 'bridge'
    if a.way not in ('bridge', 'draw', 'live'): fail('way is bridge, draw or live, not ' + a.way)
    return a


def check(a):
    for k in ('install', 'godot', 'extension', 'play'):
        if not getattr(a, k): fail('--%s is missing' % k)
    for p in (a.godot, a.extension, os.path.join(a.install, 'game', 'EBOOT.elf'), os.path.join(a.install, 'paths.txt')):
        if not os.path.isfile(p): fail('no file ' + p)
    if a.way != 'bridge' and not (a.shaderc and os.path.isfile(a.shaderc)): fail('--way %s needs --shaderc <shaderc_shared.dll>' % a.way)
    if a.way == 'live' and not (a.live and os.path.isfile(os.path.join(a.live, 'live_play.gd'))): fail('--way live needs --live <the live project folder, with live_play.gd>')


def project(a):
    """The Godot project that is started: a copy in the play folder, or the live project with the start files put in."""
    if a.way == 'live':
        to = a.live
        for f in glob.glob(os.path.join(HERE, 'live', '*')): newer_copy(f, os.path.join(to, os.path.basename(f)))
        newer_copy(os.path.join(HERE, 'project', 'play.gd'), os.path.join(to, 'runtime_play.gd'))
        newer_copy(os.path.join(HERE, 'project', 'jsp.gdextension'), os.path.join(to, 'jsp.gdextension'))
    else:
        to = os.path.join(a.play, 'project')
        for f in glob.glob(os.path.join(HERE, 'project', '*')): newer_copy(f, os.path.join(to, os.path.basename(f)))
    newer_copy(a.extension, os.path.join(to, 'bin', 'jsp.dll'))
    for pat in ART:
        for f in glob.glob(os.path.join(a.install, 'game', pat)): newer_copy(f, os.path.join(to, 'bin', os.path.basename(f)))
    if not os.path.isfile(os.path.join(to, '.godot', 'extension_list.cfg')):       # Godot reads its extensions from this list
        os.makedirs(os.path.join(to, '.godot'), exist_ok=True)
        with open(os.path.join(to, '.godot', 'extension_list.cfg'), 'w', newline='\n') as f: f.write('res://jsp.gdextension\n')
    return to


def window_start(a, to):
    """--background: the window starts minimised and without the focus; the scene then opens it behind the others."""
    f = os.path.join(to, 'override.cfg')
    text = '[display]\n\nwindow/size/mode=1\nwindow/size/no_focus=true\n'
    if a.background:
        with open(f, 'w', newline='\n') as o: o.write(text)
    elif os.path.isfile(f) and open(f).read() == text: os.remove(f)


def saves(a, paths):
    """The copy of the save. The port keeps it beside its hdd0 folder, named <hdd0>_gamedata."""
    hdd0 = paths.get('PS3_HDD0_ROOT') or os.path.join(a.install, 'hdd0')
    hdd0 = hdd0.rstrip('/\\')
    data = os.path.join(a.play, 'gamedata')
    if not os.path.isdir(data):
        if os.path.isdir(hdd0 + '_gamedata'):
            shutil.copytree(hdd0 + '_gamedata', data + '.part')
            os.rename(data + '.part', data)
        else: os.makedirs(data)
    if a.own_hdd0:
        own = os.path.join(a.play, 'hdd0')
        if not os.path.isdir(own):
            print('copying the installed game data, this takes a while')
            shutil.copytree(hdd0, own + '.part')
            os.rename(own + '.part', own)
        hdd0 = own
    os.makedirs(hdd0, exist_ok=True)
    return hdd0, data


def port_settings(a):
    """play_settings.txt as the port's launcher finds it; the play folder keeps a copy, so changes made in the game stay there."""
    own = os.path.join(a.play, 'play_settings.txt')
    if not os.path.isfile(own):
        for f in (os.path.join(a.install, 'play_settings.txt'), os.path.join(os.environ.get('APPDATA', ''), 'JSP Fan Revival', 'play_settings.txt')):
            if os.path.isfile(f):
                shutil.copy2(f, own)
                break
        else: open(own, 'w').close()
    return own, read_pairs(own, a.install)


def ready_shaders(a, to):
    """Shaders built beforehand go where Godot looks for them; files that are there already stay."""
    name = read_pairs(os.path.join(to, 'project.godot')).get('config/name', '').strip('"')
    have = os.path.join(os.environ['APPDATA'], 'Godot', 'app_userdata', name, 'shader_cache')
    mark, old = os.path.join(a.ready_shaders, 'made.txt'), os.path.join(have, 'made.txt')
    if not name or not os.path.isfile(mark): fail('no finished shader folder: ' + a.ready_shaders)
    if os.path.isfile(old) and open(old).read() == open(mark).read(): return
    print('copying the ready-made shaders')
    for d, _, files in os.walk(a.ready_shaders):
        for f in files:
            dst = os.path.join(have, os.path.relpath(d, a.ready_shaders), f)
            if f != 'made.txt' and not os.path.exists(dst):
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                shutil.copy2(os.path.join(d, f), dst)
    shutil.copy2(mark, old)


def main():
    a = options()
    check(a)
    os.makedirs(a.play, exist_ok=True)
    paths = read_pairs(os.path.join(a.install, 'paths.txt'), a.install)
    disc = a.disc or paths.get('PS3_VFS_ROOT', '')
    if not os.path.isdir(os.path.join(disc, 'PS3_GAME')): fail('no PS3_GAME folder in the game disc folder "%s": mount the disc image or give --disc' % disc)
    flash = paths.get('PS3_DEV_FLASH') or os.path.join(a.install, 'dev_flash')
    to = project(a)
    window_start(a, to)
    hdd0, data = saves(a, paths)
    own, env = port_settings(a)

    for k in ('EXE', 'ELF', 'CPU_BOOST'): env.pop(k, None)
    full = env.get('FULLSCREEN') == '1' and not a.windowed
    env['FULLSCREEN'] = '0'                                     # Godot's window goes full screen, not the port's hidden one
    if a.scale: env['RES_SCALE'] = a.scale
    elif env.get('RES_SCALE', '').isdigit() and int(env['RES_SCALE']) > 2: env['RES_SCALE'] = '2'      # higher is not tested inside Godot
    env.update({'PS3_TITLE': 'J-Stars Victory VS+', 'TITLE_STATS': '0', 'PS3_VERBOSE': '0',
                'JSP_SETTINGS_FILE': own, 'PS3_GAMEDATA_ROOT': slashes(data),
                'JSP_MENU_LABEL_DIR': os.path.join(to, 'bin'), 'JSP_HDTEX_DIR': os.path.join(a.install, 'hdtex'),
                'JSP_GPU_UPLOAD': '1', 'JSP_HIDE_WINDOW': '1', 'JSP_QUIET_WINDOW': '-9000,-9000', 'GODOT_BRIDGE': '1'})
    if a.way != 'bridge':
        spv = os.path.join(a.play, 'shaders')
        os.makedirs(spv, exist_ok=True)
        env.update({'GODOT_BRIDGE': '0', 'GODOT_RD': '1', 'RSX_RD_CACHE': slashes(spv), 'GODOT_RD_SHADERC': slashes(a.shaderc)})
    if a.way == 'live':
        env['JSP_LIVE_LINK'] = 'jsplive_play'
        if a.ready_shaders: ready_shaders(a, to)
    for kv in a.env:
        k, _, v = kv.partition('=')
        env[k] = v

    run = os.path.join(a.play, 'run-' + a.way)
    os.makedirs(run, exist_ok=True)
    log = lambda n: slashes(os.path.join(a.play, n))
    for n in ('godot.txt', 'stdout.txt', 'stderr.txt'):
        if os.path.exists(log(n)): os.remove(log(n))
    cfg = {'args': [os.path.join(a.install, 'game', 'EBOOT.elf'), '--disc', slashes(disc), '--hdd0', slashes(hdd0), '--flash', slashes(flash)],
           'env': env, 'run_dir': run, 'out_log': log('stdout.txt'), 'err_log': log('stderr.txt'), 'godot_log': log('godot.txt'),
           'fullscreen': full, 'background': a.background}
    if a.window_at: cfg['window_at'] = [int(v) for v in a.window_at.split(',')]
    with open(log('config.json'), 'w', encoding='utf-8') as f: json.dump(cfg, f, indent=1)

    line = [a.godot, '--path', to]
    if env.get('GODOT_AUDIO') != '1': line += ['--audio-driver', 'Dummy']      # the game plays its sound itself
    line += ['res://%s.tscn' % ('run_live' if a.way == 'live' else 'play'), '--', '--config=' + log('config.json')]
    print('starting (%s); close the window to end the game' % a.way)
    how = subprocess.STARTUPINFO()
    if a.background:
        how.dwFlags = subprocess.STARTF_USESHOWWINDOW
        how.wShowWindow = 4                                     # shown without the focus
    with open(log('godot_out.txt'), 'w') as out: code = subprocess.call(line, cwd=to, stdout=out, stderr=subprocess.STDOUT, startupinfo=how)
    print('ended, code %d%s' % (code, '' if code == 0 else '; look into stderr.txt, godot.txt and godot_out.txt in ' + a.play))
    return code


if __name__ == '__main__':
    sys.exit(main())
