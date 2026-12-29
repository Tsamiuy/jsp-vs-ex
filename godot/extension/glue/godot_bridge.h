/* godot_bridge.h -- included by our copy of rsx_d3d12_backend.c: the finished frame, handed to Godot without the CPU.
 *
 * For the way "bridge", in which the port's own D3D12 backend still draws everything (the ways "draw" and "live" use
 * the rd folder instead). At the end of each presented frame the back buffer is copied on the GPU into one of a few
 * shared textures, which Godot (D3D12 driver) opens and shows. On with GODOT_BRIDGE=1. A slot is never written while
 * Godot may still read it (hold mask), and never read before the copy is done (shared fence). The copy is timed on the
 * GPU with timestamps. */
#include "frame_times.h"
#define GBR_SLOTS 6

typedef struct {
    HANDLE tex[GBR_SLOTS];
    HANDLE fence;
    u32 w, h;
    LUID luid;
} GodotBridgeInfo;

static struct {
    int on, ready, cur; /* on: -1 = not asked yet; ready: a first frame is there; cur: slot of the frame being recorded,
                           -1 none */
    ID3D12Resource* tex[GBR_SLOTS];
    ID3D12Fence* fence;
    ID3D12QueryHeap* qh; /* two timestamps a frame, NULL = the copy is not timed */
    ID3D12Resource* qrb;
    u64 qfreq;
    u8 q_used[FRAME_COUNT];
    u64 seq, val[GBR_SLOTS]; /* val: fence value of the frame in the slot, 0 = being written or never */
    u32 hold; /* slots Godot shows or may still have in flight */
    SRWLOCK lock;
    GodotBridgeInfo info;
    u64 n_copied, n_skipped, n_timed;
    double us_sum, us_max;
} s_gbr = { .on = -1, .cur = -1 };

static int gbr_init(void)
{
    ID3D12Device* d = s_d3d.device;
    HRESULT hr = S_OK;
    D3D12_HEAP_PROPERTIES hp;
    memset(&hp, 0, sizeof hp);
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC td;
    memset(&td, 0, sizeof td);
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = s_d3d.bb_w;
    td.Height = s_d3d.bb_h;
    td.DepthOrArraySize = 1;
    td.MipLevels = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    /* simultaneous access: two queues use it without a state agreed between them (always COMMON outside a batch) */
    td.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS;
    for (int i = 0; i < GBR_SLOTS && SUCCEEDED(hr); i++) {
        hr = d->lpVtbl->CreateCommittedResource(d, &hp, D3D12_HEAP_FLAG_SHARED, &td, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                &IID_ID3D12Resource, (void**)&s_gbr.tex[i]);
        if (SUCCEEDED(hr))
            hr = d->lpVtbl->CreateSharedHandle(d, (ID3D12DeviceChild*)s_gbr.tex[i], NULL, GENERIC_ALL, NULL,
                                               &s_gbr.info.tex[i]);
    }
    if (SUCCEEDED(hr))
        hr = d->lpVtbl->CreateFence(d, 0, D3D12_FENCE_FLAG_SHARED, &IID_ID3D12Fence, (void**)&s_gbr.fence);
    if (SUCCEEDED(hr))
        hr = d->lpVtbl->CreateSharedHandle(d, (ID3D12DeviceChild*)s_gbr.fence, NULL, GENERIC_ALL, NULL,
                                           &s_gbr.info.fence);
    if (FAILED(hr)) {
        fprintf(stderr, "[bridge] shared textures failed (0x%08lX): no picture in Godot%c", (long)hr, 10);
        return 0;
    }
    D3D12_QUERY_HEAP_DESC qd;
    memset(&qd, 0, sizeof qd);
    qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    qd.Count = 2 * FRAME_COUNT;
    D3D12_HEAP_PROPERTIES rp;
    memset(&rp, 0, sizeof rp);
    rp.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC bd;
    memset(&bd, 0, sizeof bd);
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bd.Width = 16 * FRAME_COUNT;
    bd.Height = 1;
    bd.DepthOrArraySize = 1;
    bd.MipLevels = 1;
    bd.SampleDesc.Count = 1;
    bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(d->lpVtbl->CreateQueryHeap(d, &qd, &IID_ID3D12QueryHeap, (void**)&s_gbr.qh)) ||
        FAILED(d->lpVtbl->CreateCommittedResource(d, &rp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST,
                                                  NULL, &IID_ID3D12Resource, (void**)&s_gbr.qrb)) ||
        FAILED(s_d3d.cmd_queue->lpVtbl->GetTimestampFrequency(s_d3d.cmd_queue, &s_gbr.qfreq))) {
        s_gbr.qh = NULL;
        fprintf(stderr, "[bridge] no GPU timestamps: the copy is not timed%c", 10);
    }
    s_gbr.info.w = s_d3d.bb_w;
    s_gbr.info.h = s_d3d.bb_h;
    d->lpVtbl->GetAdapterLuid(d, &s_gbr.info.luid);
    fprintf(stderr, "[bridge] on: %u shared textures %ux%u for Godot%c", GBR_SLOTS, s_d3d.bb_w, s_d3d.bb_h, 10);
    return 1;
}

/* GODOT_NO_PRESENT (with the bridge; on unless 0): the hidden window gets no picture at all, no filter pass and no
 * Present. Only while the back buffers are our own render-size targets (s_ds_mode: RES_SCALE above 1 or a present-time
 * look), not the swap chain's. */
static int gbr_no_present(void)
{
    static int on = -1;
    if (on < 0) {
        const char* e = getenv("GODOT_NO_PRESENT");
        on = !(e && *e == '0');
    }
    return on && s_gbr.on > 0 && s_ds_mode;
}

/* in the presenting batch, back buffer fi in PRESENT before and after */
static void gbr_copy(u32 fi)
{
    if (s_gbr.on < 0) {
        const char* e = getenv("GODOT_BRIDGE");
        s_gbr.on = (e && *e == '1') ? gbr_init() : 0;
    }
    s_gbr.cur = -1;
    if (!s_gbr.on) return;
    ID3D12GraphicsCommandList* cl = s_d3d.cmd_list;
    if (s_gbr.qh && s_gbr.q_used[fi]) { /* the last batch on this frame index is done (its allocator is in use again) */
        u64* t = NULL;
        D3D12_RANGE rr = { 16 * fi, 16 * fi + 16 }, none = { 0, 0 };
        if (SUCCEEDED(s_gbr.qrb->lpVtbl->Map(s_gbr.qrb, 0, &rr, (void**)&t)) && t) {
            const u64 a = t[2 * fi], b = t[2 * fi + 1];
            if (b >= a && s_gbr.qfreq) {
                const double us = (double)(b - a) * 1e6 / (double)s_gbr.qfreq;
                AcquireSRWLockExclusive(&s_gbr.lock);
                s_gbr.us_sum += us;
                if (us > s_gbr.us_max) s_gbr.us_max = us;
                s_gbr.n_timed++;
                ReleaseSRWLockExclusive(&s_gbr.lock);
            }
            s_gbr.qrb->lpVtbl->Unmap(s_gbr.qrb, 0, &none);
        }
        s_gbr.q_used[fi] = 0;
    }
    int slot = -1;
    AcquireSRWLockExclusive(&s_gbr.lock);
    for (int i = 0; i < GBR_SLOTS; i++) { /* the oldest free one, never the newest */
        if ((s_gbr.hold >> i & 1) || (s_gbr.seq && s_gbr.val[i] == s_gbr.seq)) continue;
        if (slot < 0 || s_gbr.val[i] < s_gbr.val[slot]) slot = i;
    }
    if (slot >= 0)
        s_gbr.val[slot] = 0;
    else
        s_gbr.n_skipped++;
    ReleaseSRWLockExclusive(&s_gbr.lock);
    if (slot < 0) return;
    ID3D12Resource* rt = s_d3d.render_targets[fi];
    D3D12_RESOURCE_BARRIER b;
    memset(&b, 0, sizeof b);
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = rt;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    if (s_gbr.qh) cl->lpVtbl->EndQuery(cl, s_gbr.qh, D3D12_QUERY_TYPE_TIMESTAMP, 2 * fi);
    cl->lpVtbl->ResourceBarrier(cl, 1, &b);
    cl->lpVtbl->CopyResource(cl, s_gbr.tex[slot], rt);
    b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    cl->lpVtbl->ResourceBarrier(cl, 1, &b);
    if (s_gbr.qh) {
        cl->lpVtbl->EndQuery(cl, s_gbr.qh, D3D12_QUERY_TYPE_TIMESTAMP, 2 * fi + 1);
        cl->lpVtbl->ResolveQueryData(cl, s_gbr.qh, D3D12_QUERY_TYPE_TIMESTAMP, 2 * fi, 2, s_gbr.qrb, 16 * fi);
        s_gbr.q_used[fi] = 1;
    }
    s_gbr.cur = slot;
}

/* the batch with the copy has been handed to the GPU: the fence says when the copy is done */
static void gbr_after_execute(void)
{
    if (s_gbr.on <= 0 || s_gbr.cur < 0) return;
    const u64 v = s_gbr.seq + 1;
    s_d3d.cmd_queue->lpVtbl->Signal(s_d3d.cmd_queue, s_gbr.fence, v);
    AcquireSRWLockExclusive(&s_gbr.lock);
    s_gbr.seq = v;
    s_gbr.val[s_gbr.cur] = v;
    s_gbr.n_copied++;
    ReleaseSRWLockExclusive(&s_gbr.lock);
    s_gbr.cur = -1;
    ft_row(FT_GAME, (uint32_t)v, 0.0, 0.0);
    __atomic_store_n(&s_gbr.ready, 1, __ATOMIC_RELEASE);
}

/* ---- Godot's side (its main thread) ---- */
int godot_bridge_info(GodotBridgeInfo* out)
{
    if (!__atomic_load_n(&s_gbr.ready, __ATOMIC_ACQUIRE)) return 0;
    *out = s_gbr.info;
    return 1;
}

/* The newest finished frame's slot, or -1. in_use: slots Godot may still read (bit mask); the answer is added to it. */
int godot_bridge_take(u32 in_use, u64* value)
{
    if (!__atomic_load_n(&s_gbr.ready, __ATOMIC_ACQUIRE)) return -1;
    const u64 done = s_gbr.fence->lpVtbl->GetCompletedValue(s_gbr.fence);
    int best = -1;
    AcquireSRWLockExclusive(&s_gbr.lock);
    for (int i = 0; i < GBR_SLOTS; i++)
        if (s_gbr.val[i] && s_gbr.val[i] <= done && (best < 0 || s_gbr.val[i] > s_gbr.val[best])) best = i;
    s_gbr.hold = in_use | (best >= 0 ? 1u << best : 0);
    if (value) *value = best >= 0 ? s_gbr.val[best] : 0;
    ReleaseSRWLockExclusive(&s_gbr.lock);
    return best;
}

/* Copies, frames without a free slot, average and highest GPU time of a copy in microseconds (-1 = none timed). Both
 * times start again with every call. */
void godot_bridge_stats(double out[4])
{
    AcquireSRWLockExclusive(&s_gbr.lock);
    out[0] = (double)s_gbr.n_copied;
    out[1] = (double)s_gbr.n_skipped;
    out[2] = s_gbr.n_timed ? s_gbr.us_sum / (double)s_gbr.n_timed : -1.0;
    out[3] = s_gbr.us_max;
    s_gbr.us_sum = 0;
    s_gbr.n_timed = 0;
    s_gbr.us_max = 0;
    ReleaseSRWLockExclusive(&s_gbr.lock);
}

/* Opens the shared textures on Godot's device: 0 ok, 1 another graphics card, 2 open failed */
int godot_bridge_open(void* godot_device, void* out_tex[GBR_SLOTS])
{
    ID3D12Device* d = (ID3D12Device*)godot_device;
    LUID l;
    memset(&l, 0, sizeof l);
    d->lpVtbl->GetAdapterLuid(d, &l);
    fprintf(stderr, "[bridge] Godot's device %p, the game's %p%s%c", (void*)d, (void*)s_d3d.device,
            d == s_d3d.device ? " (the same device)" : "", 10);
    if (memcmp(&l, &s_gbr.info.luid, sizeof l)) return 1;
    for (int i = 0; i < GBR_SLOTS; i++) {
        const HRESULT hr = d->lpVtbl->OpenSharedHandle(d, s_gbr.info.tex[i], &IID_ID3D12Resource, &out_tex[i]);
        if (FAILED(hr)) {
            fprintf(stderr, "[bridge] OpenSharedHandle failed (0x%08lX)%c", (long)hr, 10);
            return 2;
        }
    }
    return 0;
}
