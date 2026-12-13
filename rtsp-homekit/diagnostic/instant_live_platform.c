/* Camera side of instant_live.c: vendor calls and hooks. */
#include "instant_live.h"
extern int mprotect(void *, unsigned, int); extern int cacheflush(void *, int, int);
extern void *mmap(void *, unsigned, int, int, int, long); extern int munmap(void *, unsigned);
extern void *malloc(unsigned);
extern void *memcpy(void *, const void *, unsigned);

#define WORD(a) (*(volatile uint32_t *)(uintptr_t)(a))

static void *camera_alloc(uint32_t n) {return malloc(n);}
static void *camera_copy(void *d, const void *s, uint32_t n) {return memcpy(d, s, n);}
const struct ilv_ops ilv_camera_ops = {
    (int (*)(const void *))0x5c0a48,                                          /* isIFrame */
    (int (*)(void *, const void *, int, int64_t, int, int, int, int, int))0x5c2a08, /* zx_mempool_put_video_buf */
    camera_alloc, camera_copy,
    (int (*)(void *))0xa47e40, (int (*)(void *))0xa479b0, (int (*)(void *))0xa482c0, /* mutex lock/unlock, sem_post */
    (int (*)(unsigned))0xa483c0};                                                       /* usleep */

static void feed(char *callback_frame) {ilv_feed_with(&ilv_camera_ops, callback_frame);}
static int inject(char *send_frame, int retry) {return ilv_inject_with(&ilv_camera_ops, send_frame, retry);}

/* The frame layouts and calls the hooks rely on, as in home_security 2.3.2.6. */
static const uint32_t guards[][2] = {
    {0x48746c, 0x27bdff68}, {0x4874f4, 0x8fc40070}, {0x48cd50, 0x27bdff28}, {0x48cd7c, 0xafc20058},
    {0x48cf84, 0xafc00084}, {0x48d04c, 0xafc200ac}, {0x48d058, 0xafc20090}, {0x48d07c, 0xafc20094},
    {0x48d12c, 0xafc20084}, {0x48d228, 0xafc200b8}, {0x48d6e8, 0x8fc20094}, {0x48d714, 0x8fc40064},
    {0x48d7d8, 0x0c170a82}, {0x5c2a08, 0x27bdff78}, {0x5c0c7c, 0x8c430010}, {0x5c0d28, 0x8c430078},
    {0x48cd64, 0xafc50068}, {0x48df98, 0xac43002c},
    {ILV_FEED_SITE, ILV_FEED_CALL}, {ILV_INJECT_SITE, ILV_INJECT_CALL}};

/* -1: nothing written; -2: the site may be half installed. */
static int set_call(uint32_t site, uint32_t target) {
    uint32_t page = site & ~4095u;
    if (mprotect((void *)(uintptr_t)page, 4096, 7)) return -1;
    WORD(site) = 0x0c000000u | (target >> 2 & 0x03ffffffu);
    if (cacheflush((void *)(uintptr_t)site, 4, 3) || mprotect((void *)(uintptr_t)page, 4096, 5)) return -2;
    return 0;
}

int ilv_install(uint32_t mode) {
    for (unsigned i = 0; i < sizeof guards / sizeof guards[0]; i++)
        if (WORD(guards[i][0]) != guards[i][1]) return -1;
    /* The callback stores the frame time at $fp+0x80, natively or via the capture-time bridge. */
    if (WORD(0x4874e4) != 0xafc20080u && WORD(0x4874e4) != 0x0320f809u) return -1;
    void *p = mmap((void *)(uintptr_t)ILV_STUB, 4096, 3, 0x802, -1, 0);  /* MAP_PRIVATE|MAP_ANONYMOUS */
    if (p == (void *)-1) return -1;
    if (p != (void *)(uintptr_t)ILV_STUB) {munmap(p, 4096); return -1;}
    uint32_t words[ILV_STUB_WORDS];
    ilv_stub_words((uint32_t)(uintptr_t)feed, (uint32_t)(uintptr_t)inject, words);
    for (unsigned i = 0; i < ILV_STUB_WORDS; i++) WORD(ILV_STUB + 4 * i) = words[i];
    if (cacheflush(p, 4096, 3) || mprotect(p, 4096, 5)) {munmap(p, 4096); return -1;}
    ilv.cap = ILV_CAP; ilv.spacing = 1; ilv.mode = mode | ILV_FEED; ilv.magic = 0x31564c49u;
    int r = set_call(ILV_FEED_SITE, ILV_STUB);
    if (r == -1) {munmap(p, 4096); return -1;}
    if (r || set_call(ILV_INJECT_SITE, ILV_STUB + ILV_INJECT_ENTRY)) return -2;
    return WORD(ILV_FEED_SITE) == (0x0c000000u | ILV_STUB >> 2) &&
           WORD(ILV_INJECT_SITE) == (0x0c000000u | (ILV_STUB + ILV_INJECT_ENTRY) >> 2) ? 0 : -2;
}
