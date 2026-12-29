"""HCA (CRI) -> WAV with the FFmpeg DLLs of your built port (libavutil 61, libavcodec 63: the places in their
structures are fixed below).
    decode(hca bytes) -> (rate, channels, loop or None, interleaved 16-bit samples)"""
import array, ctypes as C, os, struct, wave
import settings
DLLS = os.path.join(settings.INSTALL, 'game')
_h = os.add_dll_directory(DLLS)
_u = C.CDLL(os.path.join(DLLS, 'avutil-61.dll'))
_a = C.CDLL(os.path.join(DLLS, 'avcodec-63.dll'))
P = C.c_void_p
for lib, name, res, args in ((_a, 'avcodec_find_decoder_by_name', P, [C.c_char_p]),
        (_a, 'avcodec_alloc_context3', P, [P]), (_a, 'avcodec_open2', C.c_int, [P, P, P]),
        (_a, 'av_packet_alloc', P, []), (_u, 'av_frame_alloc', P, []), (_a, 'av_new_packet', C.c_int, [P, C.c_int]),
        (_a, 'avcodec_send_packet', C.c_int, [P, P]), (_a, 'avcodec_receive_frame', C.c_int, [P, P]),
        (_a, 'av_packet_unref', None, [P]), (_a, 'avcodec_parameters_alloc', P, []),
        (_a, 'avcodec_parameters_to_context', C.c_int, [P, P]),
        (_u, 'av_opt_set_int', C.c_int, [P, C.c_char_p, C.c_int64, C.c_int]),
        (_u, 'av_opt_set', C.c_int, [P, C.c_char_p, C.c_char_p, C.c_int]), (_a, 'avcodec_free_context', None, [P]),
        (_a, 'av_packet_free', None, [P]), (_u, 'av_frame_free', None, [P]),
        (_a, 'avcodec_parameters_free', None, [P]), (_u, 'av_log_set_level', None, [C.c_int])):
    f = getattr(lib, name)
    f.restype, f.argtypes = res, args


def info(b):
    if b[:4] != b'HCA\0':
        raise ValueError('not a plain HCA')
    i = {'header': struct.unpack('>H', b[6:8])[0], 'loop': None, 'cipher': 0}
    p = 8
    while p < i['header']:
        tag = b[p:p + 4]
        if tag == b'fmt\0':
            i['channels'] = b[p + 4]
            i['rate'] = int.from_bytes(b[p + 5:p + 8], 'big')
            i['blocks'], i['delay'], i['pad'] = struct.unpack('>IHH', b[p + 8:p + 16])
            p += 16
        elif tag == b'comp':
            i['block'] = struct.unpack('>H', b[p + 4:p + 6])[0]
            p += 16
        elif tag == b'loop':
            i['loop'] = struct.unpack('>IIHH', b[p + 4:p + 16])
            p += 16
        elif tag == b'ciph':
            i['cipher'] = struct.unpack('>H', b[p + 4:p + 6])[0]
            p += 6
        elif tag == b'ath\0':
            p += 6
        elif tag == b'rva\0':
            p += 8
        else:
            break
    return i


def decode(b):
    i = info(b)
    _u.av_log_set_level(16)
    dec = _a.avcodec_find_decoder_by_name(b'hca')
    ctx, par = _a.avcodec_alloc_context3(dec), _a.avcodec_parameters_alloc()
    # the decoder wants the HCA header before it opens
    head = C.create_string_buffer(b[:i['header']], i['header'] + 64)
    C.c_int.from_address(par).value = 1   # audio
    C.c_int.from_address(par + 4).value = C.c_int.from_address(dec + 20).value
    P.from_address(par + 16).value = C.addressof(head)
    C.c_int.from_address(par + 24).value = i['header']
    _a.avcodec_parameters_to_context(ctx, par)
    P.from_address(par + 16).value = None
    C.c_int.from_address(par + 24).value = 0
    _u.av_opt_set_int(ctx, b'ar', i['rate'], 0)
    _u.av_opt_set(ctx, b'ch_layout', {1: b'mono', 2: b'stereo'}.get(i['channels'], b'%dc' % i['channels']), 0)
    r = _a.avcodec_open2(ctx, None, None)
    if r < 0:
        raise RuntimeError('open %d' % r)
    pkt, frm = _a.av_packet_alloc(), _u.av_frame_alloc()
    out = [array.array('f') for _ in range(i['channels'])]
    H, S = i['header'], i['block']
    for part in [b[H + k * S:H + (k + 1) * S] for k in range(i['blocks'])]:
        _a.av_new_packet(pkt, len(part))
        C.memmove(P.from_address(pkt + 24).value, part, len(part))
        r = _a.avcodec_send_packet(ctx, pkt)
        _a.av_packet_unref(pkt)
        if r < 0:
            raise RuntimeError('send %d' % r)
        while _a.avcodec_receive_frame(ctx, frm) >= 0:
            n, fmt = C.c_int.from_address(frm + 112).value, C.c_int.from_address(frm + 116).value
            assert fmt == 8, fmt   # planar float
            for c in range(i['channels']):
                out[c].frombytes(C.string_at(P.from_address(frm + 8 * c).value, 4 * n))
    for free, v in ((_a.avcodec_free_context, ctx), (_a.avcodec_parameters_free, par), (_a.av_packet_free, pkt),
            (_u.av_frame_free, frm)):
        v = P(v)
        free(C.addressof(v))
    end = i['blocks'] * 1024 - i['pad']
    cols = [o[i['delay']:end] for o in out]
    pcm = array.array('h', (max(-32768, min(32767, round(x * 32767))) for t in zip(*cols) for x in t))
    return i['rate'], i['channels'], i['loop'], pcm


def loop_samples(b):
    """(first, last) sample of the loop in the decoded sound, or None"""
    i = info(b)
    if not i['loop']:
        return None
    sb, eb, sd, ep = i['loop']
    n = i['blocks'] * 1024 - i['pad'] - i['delay']
    return max(0, sb * 1024 + sd - i['delay']), min(n, (eb + 1) * 1024 - ep - i['delay']) - 1


def write_wav(path, rate, ch, pcm, loop=None):
    with wave.open(path, 'wb') as w:
        w.setnchannels(ch)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm.tobytes())
    if loop:   # the usual "smpl" loop mark, which Godot's import reads by itself
        c = struct.pack('<4sI9I6I', b'smpl', 60, 0, 0, 10 ** 9 // rate, 60, 0, 0, 0, 1, 0, 0, 0, loop[0], loop[1], 0, 0)
        with open(path, 'r+b') as f:
            f.seek(0, 2)
            f.write(c)
            n = f.tell()
            f.seek(4)
            f.write(struct.pack('<I', n - 8))
