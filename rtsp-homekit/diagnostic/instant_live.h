/* Instant Home live view: replay encoder 1's current GOP into a new HomeKit session. */
#ifndef EUFY_INSTANT_LIVE_H
#define EUFY_INSTANT_LIVE_H
#include <stdint.h>

#define ILV_FEED_SITE 0x4874f8u    /* zx_video_callback_main_homekit: jal zx_homekit_stream_get_info */
#define ILV_FEED_CALL 0x0c124075u
#define ILV_GET_INFO 0x4901d4u
#define ILV_INJECT_SITE 0x48d724u  /* zx_homekit_send_video_frame, send gate: jal zx_homekit_force_keyframe */
#define ILV_INJECT_CALL 0x0c122d20u
#define ILV_FORCE_KEYFRAME 0x48b480u
#define ILV_STUB 0x0f001000u       /* jal reaches only the first 256 MiB; talk uses 0x0f000000 */
#define ILV_CAP 0xe0000u           /* inside the 1 MiB live queue with headroom */
#define ILV_MAX_FRAMES 400u
#define ILV_HDR 12u
#define ILV_START_WAIT_MS 30u
#define ILV_STUB_WORDS 42u        /* code, then magic and &ilv for inspection */
#define ILV_INJECT_ENTRY 0x40u

enum ilv_mode {ILV_FEED = 0x100, ILV_AT_START = 1};
enum ilv_refusal {ILV_OFF = 1, ILV_EMPTY = 2, ILV_SIZE = 3, ILV_STALE = 4, ILV_ROOM = 5, ILV_PARTIAL = 6, ILV_SESSION = 7};

struct ilv_ops {
    int (*is_iframe)(const void *);
    int (*put)(void *, const void *, int, int64_t, int, int, int, int, int);
    void *(*alloc)(uint32_t);
    void *(*copy)(void *, const void *, uint32_t);
    int (*lock)(void *);
    int (*unlock)(void *);
    int (*post)(void *);
    int (*sleep)(unsigned);
};

struct ilv_state {
    uint32_t magic, mode, cap, spacing;
    unsigned char *buf;
    uint32_t used, n, valid, w, h;
    uint32_t injects, reason, last_off;
};

extern struct ilv_state ilv;
extern const struct ilv_ops ilv_camera_ops;
void ilv_feed_with(const struct ilv_ops *o, char *callback_frame);
int ilv_inject_with(const struct ilv_ops *o, char *send_frame, int retry);
void ilv_stub_words(uint32_t feed, uint32_t inject, uint32_t words[ILV_STUB_WORDS]);
/* 0 installed; -1 refused before any write; -2 a write failed. */
int ilv_install(uint32_t mode);
#endif
