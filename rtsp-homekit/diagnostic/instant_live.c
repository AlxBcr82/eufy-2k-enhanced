/* Cache encoder 1's frames since its last key frame; replay them into a new session. */
#include "instant_live.h"

struct ilv_state ilv;

#define AT(base, off, type) (*(type *)((base) + (off)))

static uint32_t padded(uint32_t len) {return ILV_HDR + ((len + 3) & ~3u);}

/* callback_frame: $fp of zx_video_callback_main_homekit at ILV_FEED_SITE. */
void ilv_feed_with(const struct ilv_ops *o, char *callback_frame) {
    if (!(ilv.mode & ILV_FEED)) return;
    unsigned char *data = AT(callback_frame, 0x6c, unsigned char *);
    int len = AT(callback_frame, 0x68, int);
    if (!data || len < 6) return;  /* isIFrame reads past a bare start code */
    uint32_t seq = AT(callback_frame, 0x40, uint32_t);   /* IMPEncoderStream.seq */
    if (o->is_iframe(data)) {
        if (!ilv.buf && !(ilv.buf = o->alloc(ilv.cap))) {ilv.mode &= ~(uint32_t)ILV_FEED; return;}
        ilv.used = ilv.n = 0; ilv.valid = 1;
        ilv.w = AT(callback_frame, 0x54, uint32_t); ilv.h = AT(callback_frame, 0x50, uint32_t);
    } else if (!ilv.valid) return;
    else if (seq != ((uint32_t *)(ilv.buf + ilv.last_off))[1] + 1) {ilv.valid = 0; return;}  /* a reference frame was missed */
    uint32_t need = padded((uint32_t)len);
    if (ilv.used + need > ilv.cap || ilv.n >= ILV_MAX_FRAMES) {ilv.valid = 0; return;}
    uint32_t *h = (uint32_t *)(ilv.buf + ilv.used);
    h[0] = (uint32_t)len;
    h[1] = seq; h[2] = AT(callback_frame, 0x5c, uint32_t);
    o->copy(h + 3, data, (uint32_t)len);
    ilv.last_off = ilv.used; ilv.used += need; ilv.n++;
}

static int refuse(uint32_t why) {ilv.reason = why; return 0;}

/* Free bytes in the vendor ring, as zx_mempool_put_video_buf finds them (0x5c0bec, 0x5c2c70). */
static uint32_t ring_room(char *ring) {
    uint32_t base = AT(ring, 0, uint32_t), end = AT(ring, 8, uint32_t);
    uint32_t rd = AT(ring, 0xc, uint32_t), wr = AT(ring, 0x10, uint32_t), state = AT(ring, 0x78, uint32_t);
    if (wr < rd) return rd - wr - 1;
    if (wr == rd && state == 1) return AT(ring, 0x14, uint32_t);
    if (wr == rd && state != 4) return 0;
    /* Contiguous tail, or the front after wrapping: the burst must fit one of them. */
    uint32_t tail = end - wr, front = rd > base ? rd - base - 1 : 0;
    return tail > front ? tail : front;
}

/* Still the session this frame opened: its timeline starts here (sub+0xc4, set at
   0x48d100). A replacement closes the gate (0x48ed08) and resets it (0x48ed1c). */
static int same_session(char *send_frame) {
    return *(volatile int64_t *)AT(send_frame, 0xa8, char *) == AT(send_frame, 0x48, int64_t);
}

/* send_frame: $fp of zx_homekit_send_video_frame at ILV_INJECT_SITE. 1 replaces the key-frame request. */
int ilv_inject_with(const struct ilv_ops *o, char *send_frame, int retry) {
    if (retry || !(ilv.mode & ILV_AT_START)) return refuse(ILV_OFF);  /* timed retries keep the vendor path */
    /* 0x84: set at 0x48d12c only on a session's first frame. */
    if (!AT(send_frame, 0x84, uint32_t)) return refuse(ILV_SESSION);
    uint32_t seq = AT(send_frame, 0x3c, uint32_t);
    if (!ilv.valid) return refuse(ILV_EMPTY);   /* valid: buffer set, at least the key frame cached */
    if (AT(send_frame, 0x54, uint32_t) != ilv.w || AT(send_frame, 0x50, uint32_t) != ilv.h) return refuse(ILV_SIZE);
    uint32_t n = ilv.n, used = ilv.used, off = 0, *last = (uint32_t *)(ilv.buf + ilv.last_off);
    /* The cache must end with this frame; both Home callbacks pass the encoder sequence,
       which the vendor queue refuses once negative (0x5c2a90). Cached sequences are
       consecutive, so the first is negative only if this one is. */
    if (last[1] != seq || last[0] != AT(send_frame, 0x58, uint32_t) || (int32_t)seq < 0) return refuse(ILV_STALE);
    char *pool = AT(send_frame, 0x90, char *);
    if (!pool) return refuse(ILV_ROOM);
    /* The first frame can come before session start empties the queue (0x48ede4); the RTP
       thread, which sets sub+0x2c at 0x48df98, starts just after. Wait briefly for it. */
    char *sub = AT(send_frame, 0x68, char *);
    volatile uint32_t *running = (volatile uint32_t *)(sub + 0x2c);
    for (uint32_t waited = 0; *running != 1; waited++) {
        if (waited == ILV_START_WAIT_MS) return refuse(ILV_SESSION);
        o->sleep(1000);
    }
    uint32_t spacing = ilv.spacing;
    int64_t pts = AT(send_frame, 0xb8, int64_t) - (int64_t)((n - 1) * spacing), first = pts;
    int channel = AT(send_frame, 0x64, int);
    uint32_t put = 0;
    o->lock(pool + 0x1c);
    /* A replacement session in this slot clears the queue under this lock (0x48ede4). */
    uint32_t why = !same_session(send_frame) ? ILV_SESSION :
                   used + n * 0x40u + 0x10000u > ring_room(pool) ? ILV_ROOM : 0;
    if (why) {o->unlock(pool + 0x1c); return refuse(why);}
    for (; put < n; put++, pts += spacing) {
        uint32_t *h = (uint32_t *)(ilv.buf + off);
        if (o->put(pool, h + 3, (int)h[0], pts, (int)h[1], (int)h[2], (int)ilv.w, (int)ilv.h, channel) <= 0) break;
        off += padded(h[0]);
    }
    /* A partial burst, or a session replaced meanwhile, keeps the gate closed. */
    int opened = put == n && same_session(send_frame);
    if (opened) {
        volatile uint32_t *gate = AT(send_frame, 0x94, uint32_t *);   /* sub+0x1f0 */
        *gate = 0;
        /* A replacement may have closed its gate (0x48ed08) since the check: close it again. */
        if (!same_session(send_frame)) *gate = 1, opened = 0;
        /* Audio waits behind the same gate (0x48dbec): start its RTP clock with the replay's
           (packetizer origin sub+0x16c, taken at 0x48c8dc only while unset). */
        else if (*(int64_t *)(sub + 0x16c) == INT64_MIN) *(int64_t *)(sub + 0x16c) = first;
    }
    o->unlock(pool + 0x1c);
    for (uint32_t i = 0; i < put; i++) o->post(pool + 0x68);
    if (put != n) {ilv.valid = 0; return refuse(ILV_PARTIAL);}
    if (!opened) return refuse(ILV_SESSION);
    ilv.injects++;
    return 1;
}

#define J(a) (0x08000000u | ((a) >> 2 & 0x03ffffffu))
static const uint32_t stub_code[ILV_STUB_WORDS] = {
    0x27bdffe0, 0xafbf001c, 0x3c190000, 0x37390000,   /* lui/ori t9,feed */
    0x0320f809, 0x03c02021, 0x8fbf001c, 0x27bd0020,   /* jalr t9; move a0,fp */
    0x8fc40070, J(ILV_GET_INFO), 0, 0, 0, 0, 0, 0,     /* lw a0,0x70(fp); j get_info */
    0x27bdffd8, 0xafbf0024, 0xafa40010, 0xafa50014,
    0xafa60018, 0xafa7001c, 0x3c190000, 0x37390000,   /* lui/ori t9,inject */
    0x00c02821, 0x0320f809, 0x03c02021, 0x8fbf0024,   /* move a1,a2; jalr t9; move a0,fp */
    0x8fa40010, 0x8fa50014, 0x8fa60018, 0x8fa7001c,
    0x14400003, 0x27bd0028, J(ILV_FORCE_KEYFRAME), 0, /* bnez v0,1f; addiu sp,40; j force_keyframe */
    0x03e00008, 0, 0, 0,                               /* 1: jr ra */
    0x31564c49u, 0};                                   /* magic, &ilv */

/* Feed at stub, inject at stub+0x40. Both keep the vendor's $ra and arguments. */
void ilv_stub_words(uint32_t feed, uint32_t inject, uint32_t w[ILV_STUB_WORDS]) {
    for (unsigned i = 0; i < ILV_STUB_WORDS; i++) w[i] = stub_code[i];
    w[2] |= feed >> 16; w[3] |= feed & 0xffff; w[22] |= inject >> 16; w[23] |= inject & 0xffff;
    w[41] = (uint32_t)(uintptr_t)&ilv;
}
