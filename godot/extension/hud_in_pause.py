"""The port's HUD size rule (ui_scale in port/jsp_game.cpp), for a HUD smaller than 100 %: the HUD keeps its size in the
pause, the windows of the pause are left whole, and the small map keeps its ground. build_extension.py runs this on its
copy of the port. A port that has the change already, or whose source looks different, is left as it is."""
import re


class NoPlace(Exception):
    pass


def change(s):
    """The changed text of jsp_game.cpp."""

    def sub(a, b):
        nonlocal s
        if s.count(a) != 1:
            raise NoPlace('%d places for "%s"' % (s.count(a), a.strip().splitlines()[0][:70]))
        s = s.replace(a, b)

    # 1. what counts as a paused fight
    sub('extern "C" int jsp_fight_hud_up(void) { return fight_hud_up() ? 1 : 0; }\n',
    '''extern "C" int jsp_fight_hud_up(void) { return fight_hud_up() ? 1 : 0; }
namespace {
/* A fight is paused from the pause menu's first frame until the fight's own HUD runs again or the scene goes on. The
 * windows opened from the menu (Skill table) count too: the menu itself is not asked while they are up. */
bool fight_paused()
{
    static bool on = false;
    static uint32_t at = 0;
    const uint32_t step = vm_read32(0x0094DEC4u);
    if (pause_up()) {
        on = true;
        at = step;
    } else if (on && (step != at || fight_hud_up()))
        on = false;
    return on;
}
} // namespace
extern "C" int jsp_fight_paused(void) { return fight_paused() ? 1 : 0; }
''')
    sub('float ui_scale(uint32_t rt_off, const float* box, float* ax, float* ay)\n{\n',
        'bool fight_paused();\nfloat ui_scale(uint32_t rt_off, const float* box, float* ax, float* ay)\n{\n')
    # 2. the HUD keeps its size in the pause
    rule = r' && !fight_hud_up\(\)( && !\(training_active\(\) && pause_up\(\)\))?\) return 1\.0f; \}\n'
    n = len(re.findall(rule, s))
    if n != 1:
        raise NoPlace('%d places for the size in the pause' % n)
    s = re.sub(rule, ' && !fight_hud_up() && !fight_paused()) return 1.0f; }\n', s)
    # 3. the windows of the pause and the small map's contents
    sub('    static bool guide_win = false, obj_bar = false;\n', '''    static bool guide_win = false, obj_bar = false;
    /* The windows of the pause (menu, Skill table) are drawn last; each begins with its left edge, 0.1 wide. They are no
     * part of the fight's HUD and keep their size: a K.O. slot span still open would pull their left half to the top.
     * (Where the Training menu hides the game's panel, that was decided above.) */
    static bool pause_win = false;
    /* The small map: its disc (0.497,-0.850..0.897,-0.139) is drawn twice, then the ground (0.8 x 1.422, slides with the
     * player) and the dots, then the disc again and its ring (0.455 x 0.809). The ground's centre and some dots lie above
     * the bottom line, so they stayed behind and the disc was empty: everything from the disc to the ring goes with it. */
    static bool map_in = false;
''')
    start = 'split = false; tags = true; guide_win = false; obj_bar = false;'
    sub(start, start + ' pause_win = false; map_in = false;')
    sub('    const float cx = (box[0] + box[2]) * 0.5f, cy = (box[1] + box[3]) * 0.5f;\n    if (cy > 0.65f) {', '''    const float cx = (box[0] + box[2]) * 0.5f, cy = (box[1] + box[3]) * 0.5f;
    {
        const float w = box[2] - box[0], h = box[3] - box[1];
        if (w > 0.098f && w < 0.102f && h > 0.17f && cx < 0.0f && cy > -0.6f && fight_paused()) pause_win = true;
        if (pause_win) return 1.0f;
        if (w > 0.39f && w < 0.41f && h > 0.7f && h < 0.72f && cx > 0.65f && cx < 0.75f && cy < -0.45f) map_in = true;
        else if (map_in && ((w > 0.44f && w < 0.47f && h > 0.79f && h < 0.84f) || box[2] < 0.2f)) map_in = false;
        else if (map_in && !banner_prev && !banner_cur) { *ax = 1.0f; *ay = -1.0f; return s; }
    }
    if (cy > 0.65f) {''')
    return s


def hud_in_pause(path):
    with open(path, encoding='utf-8', newline='') as f:
        text = f.read()
    if 'jsp_fight_paused' in text:
        print('HUD in the pause: the port has it already')
        return
    nl = '\r\n' if '\r\n' in text else '\n'
    try:
        text = change(text.replace('\r\n', '\n'))
    except NoPlace as e:
        print('HUD in the pause: left out, this port source has', e)
        return
    with open(path, 'w', encoding='utf-8', newline='') as f:
        f.write(text.replace('\n', nl))
    print('HUD in the pause: put in')
