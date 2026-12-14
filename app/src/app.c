/*
 * Compagnon: the E16 front end (phases 2-3: controller, looper and clock).
 * Everything that isn't input, drawing or I/O lives in the portable core
 * (src/core).
 *
 * Gestures (stock's where they exist):
 *   turn                 the knob's control on the current page; capture
 *                        armed: records it; not armed: erases its loop
 *   push (tap, no turn)  capture armed: starts / ends that knob's recording;
 *                        else its push action: swap Dest 1 / Dest 2,
 *                        reset to the anchor, or the next state (on
 *                        release)
 *   Shift tap            the pages view: knobs 1-12 pick a page; 13 Capt
 *                        and 14 Play toggle (back to the controls); hold
 *                        Capt 1 s = "clear all loops?" (3 yes); 16 Exit
 *   Shift held           the Hold menu (spec/looper.md): turn / tap knobs
 *                        1-11 for the looper's settings and transport;
 *                        hold 8 (Clr) 1 s clears every loop
 *   Snapshot / Random    special knobs (spec/phase6.md): Snapshot turn =
 *   knobs                morph, hold + turn left / right = store A / B;
 *                        Random turn = amount, hold + turn = glide, tap =
 *                        fire; either held: tap a knob = in / out, hold one
 *                        1 s = the whole page
 *   Prst (pages view)    presets: tap a knob = load that slot, hold 1 s =
 *                        store there; Shift tap = back
 *   knob held + Shift    reserved for editing a control (dropped: editor-first)
 *   Shift alone 5 s      the launcher's leave prompt
 *
 * The scene: /apps/compagnon/scene00a.bin + scene00b.bin (store.h: the newer
 * valid one loads; a save writes the other), else the built-in uroboros.
 * Saved only when asked: an editor COMMIT, SAVE (03), and on leaving if
 * TouchDesigner changed labels or colours. A save the flash's erase budget
 * refuses (E16_EBUSY) is retried every SAVE_RETRY_MS until it's done.
 *
 * The file buffer (15.6 KB) is lent to the looper as more loop memory
 * whenever no file is loaded or saved and no editor Send is staged in it.
 * A save takes it back by moving loops into the looper's own 20 KB; if
 * they don't fit, the save waits (retried; leaving clears the loops). An
 * editor Send clears the loops at its start if they don't fit, as its
 * COMMIT would anyway; a Send that stops half way is dropped after
 * STAGE_IDLE_MS.
 *
 * Each loop pass:
 *   1. MIDI in: our SysEx to the editor protocol or the router (replies
 *      queued), clock and transport to the clock, short messages to the
 *      controller (feedback, PC page select, control CCs)
 *   2. the clock, the surface, the looper
 *   3. MIDI out (out.c's budgets)
 *   4. the legacy page message and STATE when owed
 *   5. rings + OLED at ~30 Hz
 *   6. leaving, when the launcher's prompt was confirmed
 */
#include <stddef.h>
#include "e16_app.h"

#include "clock.h"
#include "ctl.h"
#include "editor.h"
#include "loop.h"
#include "model.h"
#include "out.h"
#include "perf.h"
#include "proto.h"
#include "router.h"
#include "store.h"
#include "sxq.h"
#include "ui.h"

/* ---- libc bits the compiler may call ---- */

void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
void *memmove(void *d, const void *s, size_t n);

void *memcpy(void *d, const void *s, size_t n)
{
    unsigned char *a = d;
    const unsigned char *b = s;
    while (n--)
        *a++ = *b++;
    return d;
}

void *memmove(void *d, const void *s, size_t n)
{
    unsigned char *a = d;
    const unsigned char *b = s;
    if (a < b) {
        while (n--)
            *a++ = *b++;
    } else {
        while (n--)
            a[n] = b[n];
    }
    return d;
}

void *memset(void *d, int c, size_t n)
{
    unsigned char *a = d;
    while (n--)
        *a++ = (unsigned char)c;
    return d;
}

/* ---- state ---- */

#define SHIFT_TAP_MS 400u
#define PUSH_TAP_MS 500u
#define LEAVE_HOLD_MS 1000u  /* Shift + hold knob 16 (or hold 16 in the pages view) = leave */
#define LEAVE_HINT_MS 350u
#define LONG_MS 1000u        /* hold Capt (pages view) / Clr (Hold menu) */
#define DRAW_MS 33u
#define MIDI_IN_PER_PASS 64
#define SAVE_RETRY_MS 2000u
#define PRESET_LIST_MS 4000u /* CC 113's list closes this long after the last one */
#define STAGE_IDLE_MS 5000u
#define SP_REMOTE E1_ENCODERS /* view.sp_held: held by CC 108 / 116 / 117, no knob */
#define SP_REMOTE_IDLE_MS 15000u /* a remote hold with no "up" and no knob touched: let go */

extern const e1_scene_t e1_scene_uroboros;

static const e16_api_t *api;
static e1_scene_t scene;
static e1_ctl_t ctl;
static e1_out_t out;
static e1_router_t rt;
static e1_view_t view;
static e1_editor_t ed;
static e1_clock_t clk;
static e1_looper_t loop;
static e1_perf_t perf;
static uint16_t preset_valid;   /* stored slots */
static int preset_pending = -1; /* a store the flash refused: retried */
static uint32_t preset_retry_at, list_ms, input_ms;
static uint8_t list_auto;       /* the presets view came from CC 113: it closes by itself */
static int sp_used;             /* a special knob held: members were toggled */
static uint8_t sp_remote_cc;    /* the CC holding it remotely (108, 116, 117) */
static uint32_t sp_remote_ms;   /* ... its last sign of life */
static char flash_buf[24];
static uint16_t fbuf_mem[(E1_FILE_SIZE + 1) / 2]; /* file load / save, the editor's blob, loops */
#define fbuf ((uint8_t *)fbuf_mem)
static int fbuf_lent;
static uint32_t stage_ms; /* the last editor WRITE */
static e1_pair_t pair;
static int unsaved, save_pending;
static uint32_t save_retry_at;

static const char *const file_name[2] = {"scene00a.bin", "scene00b.bin"};
static const char *const file_path[2] = {"/apps/compagnon/scene00a.bin", "/apps/compagnon/scene00b.bin"};

static const int port_map[E1_OUT_PORTS] = {E16_MIDI_TRS_1, E16_MIDI_TRS_2, E16_MIDI_USB};

static int write_fn(void *ctx, int port, const uint8_t *bytes, int len)
{
    (void)ctx;
    if (port < 0 || port >= E1_OUT_PORTS || len <= 0)
        return 0;
    return api->midi_write(port_map[port], bytes, (uint32_t)len) ? 1 : 0;
}

/* ---- outgoing SysEx: kept in order until the port takes it (core/sxq.h) ---- */

static e1_sxq_t sxq;

static void sx_queue(int port, const uint8_t *m, int n)
{
    e1_sxq_put(&sxq, (uint8_t)port, m, n);
}

/* A message refused this long is dropped: USB with no computer attached
 * refuses for good, and must not hold the rest up. */
#define SXQ_GIVE_UP_MS 250u
static uint32_t sxq_refused_ms;
static int sxq_refusing;

static void sx_flush(void)
{
    uint8_t port;
    const uint8_t *m;
    int n;
    while (e1_sxq_front(&sxq, &port, &m, &n)) {
        if (!api->midi_write(port, m, (uint32_t)n)) {
            uint32_t now = api->millis();
            if (!sxq_refusing) {
                sxq_refusing = 1;
                sxq_refused_ms = now;
            }
            if (now - sxq_refused_ms < SXQ_GIVE_UP_MS)
                return;
            sxq.dropped++;
        }
        sxq_refusing = 0;
        e1_sxq_pop(&sxq);
    }
}

/* ---- events ---- */

static void flash(const char *msg)
{
    view.flash = msg;
    view.flash_ms = api->millis();
}

static void preset_remote(uint8_t cc, uint8_t v);
static void menu_close(int save);
static int menu_learn(const uint8_t *msg, int len);
static void special_remote(uint8_t cc, uint8_t v);
static uint8_t preset_store(int slot);

/* What a remote command (CC on the control channel, SysEx) shows on the
 * E16: a flash, or the Random amount / morph overlay. */
enum { FB_NONE, FB_SNAP_A, FB_SNAP_B, FB_RANDOM, FB_AMOUNT, FB_MORPH, FB_CAPTURE, FB_PLAY, FB_CLEAR, FB_CLEAR1 };

static void feedback(int what)
{
    switch (what) {
    case FB_SNAP_A:
        flash("snapshot A stored");
        break;
    case FB_SNAP_B:
        flash("snapshot B stored");
        break;
    case FB_RANDOM:
        flash("random");
        break;
    case FB_AMOUNT:
    case FB_MORPH:
        view.rmt_kind = (uint8_t)(what == FB_AMOUNT ? E1_RMT_RAND : E1_RMT_MORPH);
        view.rmt_ms = api->millis();
        view.touch_ctl = -1;
        break;
    case FB_CAPTURE:
        flash(loop.capture ? "capture on" : "capture off");
        break;
    case FB_PLAY:
        flash(loop.playing ? "play" : "stop");
        break;
    case FB_CLEAR:
        flash("loops cleared");
        break;
    case FB_CLEAR1:
        flash("loop cleared");
        break;
    default:
        break;
    }
}

static int feedback_of_cc(uint8_t cc, uint8_t v)
{
    if (cc == 115)
        return FB_MORPH;
    if (!v || (v == 64 && (cc == 112 || cc == 114)))
        return FB_NONE;
    switch (cc) {
    case 102: return FB_SNAP_A;
    case 103: return FB_SNAP_B;
    case 108: return FB_RANDOM;
    case 109: return FB_CAPTURE;
    case 110: return FB_PLAY;
    case 111: return FB_CLEAR;
    case 112: return FB_AMOUNT;
    case 114: return FB_MORPH;
    default: return FB_NONE; /* 104-107, 113: the preset list's own */
    }
}

static void events(uint32_t ev)
{
    e1_router_events(&rt, ev);
    if (ev & E1_EV_REMOTE) {
        feedback(feedback_of_cc(ctl.remote_cc, ctl.remote_val));
        preset_remote(ctl.remote_cc, ctl.remote_val);
        special_remote(ctl.remote_cc, ctl.remote_val);
    }
    if (ev & E1_EV_SCENE)
        flash("scene: one scene for now");
}

/* A message on the control channel (Program Change, Bank Select, CC
 * 102-117): a remote command, it wakes the screensaver. Knob feedback
 * doesn't. */
static int is_remote(const uint8_t *m, int len)
{
    uint8_t ch = scene.pc_channel;
    if (len < 2 || ch < 1 || ch > 16 || (m[0] & 0x0F) != ch - 1)
        return 0;
    if ((m[0] & 0xF0) == 0xC0)
        return 1;
    return (m[0] & 0xF0) == 0xB0 && len >= 3 &&
           (m[1] == 0 || (m[1] >= E1_REMOTE_FIRST && m[1] <= E1_REMOTE_LAST));
}

static char *put_slot_num(char *p, int slot) /* "P5" */
{
    *p++ = 'P';
    if (slot + 1 >= 10)
        *p++ = (char)('0' + (slot + 1) / 10);
    *p++ = (char)('0' + (slot + 1) % 10);
    return p;
}

static char *put_flash_text(char *p, const char *s, int n)
{
    while (n-- > 0 && *s && p < flash_buf + sizeof flash_buf - 1)
        *p++ = *s++;
    *p = 0;
    return p;
}

/* The slot's name (or "P" + n) + what, e.g. "Verse stored", "P5 stored" */
static void flash_slot(int slot, const char *what)
{
    const char *nm = perf.snaps.names[slot];
    char *p = nm[0] ? put_flash_text(flash_buf, nm, E1_PNAME_LEN) : put_slot_num(flash_buf, slot);
    put_flash_text(p, what, 99);
    flash(flash_buf);
}

/* A preset renamed (SysEx 32): "P5 = Verse", "P5: no name" */
static void flash_named(int slot)
{
    const char *nm = perf.snaps.names[slot];
    char *p = put_slot_num(flash_buf, slot);
    if (nm[0])
        put_flash_text(put_flash_text(p, " = ", 3), nm, E1_PNAME_LEN);
    else
        put_flash_text(p, ": no name", 99);
    flash(flash_buf);
}

static void loop_events(void)
{
    uint32_t ev = loop.ev;
    loop.ev = 0;
    if (ev & E1_LEV_FULL)
        flash("loop memory full");
    else if (ev & E1_LEV_LONG)
        flash("loop over 60 s");
    else if (ev & E1_LEV_TRACKS)
        flash("32 loops at most");
    else if (ev & E1_LEV_MAXLEN)
        flash("loop ended at 60 s");
}

/* ---- the scene file ---- */

static void set_unsaved(int u)
{
    unsaved = u;
    rt.unsaved = (uint8_t)u;
    ed.unsaved = (uint8_t)u;
    view.unsaved = (uint8_t)u;
}

/* Reads a whole file into buf; its length, or < 0. */
static int read_file(const char *path, uint8_t *buf, uint32_t cap)
{
    int fd = api->file_open(path, E16_FILE_READ);
    if (fd < 0)
        return fd;
    uint32_t got = 0;
    for (;;) {
        int r = api->file_read(fd, buf + got, cap - got);
        if (r < 0) {
            got = 0;
            break;
        }
        if (r == 0 || (got += (uint32_t)r) >= cap)
            break;
    }
    api->file_close(fd);
    return (int)got;
}

static int check_file(int which, uint32_t *fmt)
{
    int n = read_file(file_path[which], fbuf, E1_FILE_SIZE);
    uint32_t seq = 0;
    if (n <= 0 || e1_file_check(fbuf, (uint32_t)n, &seq, fmt) != E1_STORE_OK)
        return 0;
    pair.valid[which] = 1;
    pair.seq[which] = seq;
    return n;
}

static void load_scene(void)
{
    uint32_t fmt[2] = {0, 0};
    int len[2];
    len[0] = check_file(0, &fmt[0]);
    len[1] = check_file(1, &fmt[1]);
    int w = e1_pair_newest(&pair);
    if (w >= 0) {
        if (w == 0)
            len[0] = check_file(0, &fmt[0]); /* the buffer holds file 1's bytes: read 0 again */
        uint32_t hdr = (uint32_t)(fbuf[6] | (fbuf[7] << 8));
        if (e1_store_decode(fbuf + hdr, (uint32_t)len[w] - hdr, fmt[w], &scene) >= 0) {
            api->log(w ? "scene from scene00b.bin" : "scene from scene00a.bin");
            return;
        }
        api->log("scene file unreadable (format?): built-in uroboros");
    } else {
        api->log("no scene file: built-in uroboros");
    }
    scene = e1_scene_uroboros;
    if (e1_scene_sanitize(&scene))
        api->log("built-in scene had out-of-range fields (clamped)");
}

/* Takes the file buffer back from the looper: 1 if it's ours. force:
 * clears every loop if they don't fit the looper's own memory. */
static int fbuf_take(int force)
{
    if (!fbuf_lent)
        return 1;
    if (!e1_loop_reclaim(&loop)) {
        if (!force)
            return 0;
        e1_loop_clear(&loop, -1);
        e1_loop_reclaim(&loop);
    }
    fbuf_lent = 0;
    return 1;
}

/* Lends it again, unless an editor Send is staged in it. */
static void fbuf_lend(void)
{
    if (fbuf_lent || ed.state == E1_BUF_STAGING)
        return;
    e1_loop_lend(&loop, fbuf_mem, sizeof fbuf_mem);
    fbuf_lent = 1;
}

/* Saves the scene into the older file of the pair: E1_OK, E1_ERR_BUSY
 * (retried later) or E1_ERR_IO. force: the loops may be cleared for the
 * buffer (leaving); else a save waits while they don't fit without it. */
static uint8_t save_scene(int force)
{
    if (!fbuf_take(force)) {
        if (!save_pending)
            flash("save waits: loops");
        save_pending = 1;
        save_retry_at = api->millis() + SAVE_RETRY_MS;
        return E1_ERR_BUSY;
    }
    uint32_t seq;
    int which = e1_pair_target(&pair, &seq);
    e1_editor_encode(&ed);
    e1_file_seal(fbuf, seq);
    int r = api->file_write(file_name[which], fbuf, E1_FILE_SIZE);
    fbuf_lend();
    if (r == 0) {
        e1_pair_written(&pair, which, seq);
        save_pending = 0;
        set_unsaved(0);
        return E1_OK;
    }
    if (r == E16_EBUSY) {
        save_pending = 1;
        save_retry_at = api->millis() + SAVE_RETRY_MS;
        return E1_ERR_BUSY;
    }
    save_pending = 0;
    api->log("scene save failed (I/O)");
    flash("save failed");
    return E1_ERR_IO;
}

static void save_service(void)
{
    /* a retry blocks for a while: not while the looper records (review #10) */
    if (save_pending && !e1_loop_busy(&loop) && (int32_t)(api->millis() - save_retry_at) >= 0)
        save_scene(0);
    if (preset_pending >= 0 && !e1_loop_busy(&loop) && (int32_t)(api->millis() - preset_retry_at) >= 0)
        preset_store(preset_pending);
    /* a Send that stopped half way: its buffer goes back to the looper */
    if (ed.state == E1_BUF_STAGING && api->millis() - stage_ms >= STAGE_IDLE_MS) {
        e1_editor_drop(&ed);
        fbuf_lend();
    }
}

/* ---- snapshots and presets on file (spec/phase6.md) ---- */

static const char snaps_path[] = "/apps/compagnon/snaps.bin";

static void snaps_load(void)
{
    int n = read_file(snaps_path, (uint8_t *)&perf.snaps, sizeof perf.snaps);
    e1_snaps_check(&perf, n); /* cleared unless it's good */
    perf.snaps_dirty = 0;
}

/* Writes snaps.bin if A / B changed: E1_OK, E1_ERR_BUSY or E1_ERR_IO. */
static uint8_t snaps_save(void)
{
    if (!perf.snaps_dirty)
        return E1_OK;
    e1_snaps_seal(&perf);
    int r = api->file_write("snaps.bin", &perf.snaps, sizeof perf.snaps);
    if (r == 0) {
        perf.snaps_dirty = 0;
        return E1_OK;
    }
    return r == E16_EBUSY ? E1_ERR_BUSY : E1_ERR_IO;
}

static void preset_name(char *n, int slot) /* preset01.bin .. preset16.bin */
{
    static const char base[] = "preset00.bin";
    for (unsigned i = 0; i < sizeof base; i++)
        n[i] = base[i];
    n[6] = (char)('0' + (slot + 1) / 10);
    n[7] = (char)('0' + (slot + 1) % 10);
}

static int preset_read(int slot, e1_presetfile_t *f)
{
    char path[32] = "/apps/compagnon/";
    preset_name(path + 16, slot);
    return e1_preset_check(f, read_file(path, (uint8_t *)f, sizeof *f));
}

static void preset_scan(void)
{
    e1_presetfile_t f;
    for (int s = 0; s < E1_PRESETS; s++)
        if (preset_read(s, &f))
            preset_valid |= (uint16_t)(1u << s);
    view.presets = preset_valid;
}

/* target: 0 the values, 1 snapshot A, 2 B (of the current page). */
static uint8_t preset_load(int slot, int target)
{
    e1_presetfile_t f;
    if (!preset_read(slot, &f)) {
        flash_slot(slot, " is empty");
        return E1_ERR_BAD_ARG;
    }
    if (target) {
        e1_snap_from(&perf, ctl.page, target - 1, f.pos);
        flash_slot(slot, target == 1 ? " as A" : " as B");
        return E1_OK;
    }
    e1_preset_apply(&perf, f.pos, scene.tx_preset);
    rt.preset = (uint8_t)slot;
    view.preset_loaded = slot;
    flash_slot(slot, " loaded");
    return E1_OK;
}

/* The current values into slot. A busy flash: retried every
 * SAVE_RETRY_MS with the values of that moment. */
static uint8_t preset_store(int slot)
{
    e1_presetfile_t f;
    char name[16];
    e1_preset_capture(&ctl, f.pos);
    e1_preset_seal(&f);
    preset_name(name, slot);
    int r = api->file_write(name, &f, sizeof f);
    if (r == 0) {
        preset_pending = -1;
        preset_valid |= (uint16_t)(1u << slot);
        view.presets = preset_valid;
        rt.preset = (uint8_t)slot;
        view.preset_loaded = slot;
        flash_slot(slot, " stored");
        return E1_OK;
    }
    if (r == E16_EBUSY) {
        if (preset_pending != slot)
            flash_slot(slot, " store waits");
        preset_pending = slot;
        preset_retry_at = api->millis() + SAVE_RETRY_MS;
        return E1_ERR_BUSY;
    }
    preset_pending = -1;
    flash_slot(slot, " store failed");
    return E1_ERR_IO;
}

/* CC 113 (open / scroll the list) and 104-107 (act on its highlight). */
static void preset_remote(uint8_t cc, uint8_t v)
{
    int keep = view.preset_loaded >= 0 ? view.preset_loaded : 0;
    if (cc == 113) {
        int step = v == 0 || v == 64 ? 0 : v < 64 ? v : (int)v - 128;
        if (view.view != E1_VIEW_PRESETS) {
            view.view = E1_VIEW_PRESETS;
            view.confirm = 0;
            list_auto = 1;
            view.preset_hl = keep;
        } else if (view.preset_hl < 0) {
            view.preset_hl = keep;
        } else {
            int h = view.preset_hl + step;
            view.preset_hl = h < 0 ? 0 : h >= E1_PRESETS ? E1_PRESETS - 1 : h;
        }
        list_ms = api->millis();
        return;
    }
    if (cc < 104 || cc > 107 || !v)
        return;
    if (view.view != E1_VIEW_PRESETS || view.preset_hl < 0) {
        flash("scroll presets first");
        return;
    }
    int s = view.preset_hl;
    if (cc == 107)
        preset_store(s);
    else
        preset_load(s, cc - 104);
    view.view = E1_VIEW_CONTROL;
    view.preset_hl = -1;
    list_auto = 0;
}

/* Before leaving: save what isn't, retrying a busy flash for up to
 * wait_ms. 1 if nothing is left unsaved (snaps.bin is best effort). */
static int save_before_exit(uint32_t wait_ms)
{
    uint32_t t0 = api->millis();
    while (snaps_save() == E1_ERR_BUSY && api->millis() - t0 < wait_ms)
        api->delay_ms(200);
    if (!unsaved && !save_pending)
        return 1;
    for (;;) {
        uint8_t r = save_scene(1);
        if (r != E1_ERR_BUSY)
            return r == E1_OK;
        if (api->millis() - t0 >= wait_ms)
            return 0;
        api->delay_ms(200);
    }
}

static void handle_sysex(const uint8_t *msg, int len)
{
    static e1_cmd_t cmd;   /* 252 bytes: kept off the launcher's stack */
    static uint8_t reply[E1_PROTO_MAX];
    int r = e1_proto_parse(msg, len, &cmd);
    if (r == 0)
        return;
    if (r > 0 && cmd.cmd != E1_CMD_STATE_REQ)
        input_ms = api->millis(); /* a command wakes the screensaver; a state poll doesn't */
    if (r < 0) {
        sx_queue(E16_MIDI_USB, reply, e1_proto_ack(reply, cmd.cmd, (uint8_t)-r));
        return;
    }
    if (cmd.cmd >= E1_CMD_HELLO && cmd.cmd <= E1_CMD_COMMIT) {
        if (cmd.cmd == E1_CMD_WRITE) {
            if (ed.state != E1_BUF_STAGING)
                fbuf_take(1); /* a Send replaces the scene: loops that need the buffer go now */
            stage_ms = api->millis();
        }
        int n = e1_editor_handle(&ed, &cmd, reply, sizeof reply);
        if (n == 0 && ed.committed) {
            ed.committed = 0;
            e1_loop_clear(&loop, -1); /* a new scene: loops are lost, as on a stock scene change */
            if (view.menu)
                menu_close(0); /* the editor's scene wins */
            e1_ctl_remap(&ctl);
            e1_perf_remap(&perf);
            set_unsaved(1);
            flash("scene from editor");
            n = e1_proto_ack(reply, E1_CMD_COMMIT, save_scene(1));
        }
        fbuf_lend(); /* unless a Send is staged */
        sx_queue(E16_MIDI_USB, reply, n);
        return;
    }
    uint8_t err;
    if (cmd.cmd == E1_CMD_SAVE) {
        snaps_save(); /* best effort: again on leaving */
        err = unsaved || save_pending ? save_scene(0) : E1_OK;
    } else if (cmd.cmd == E1_CMD_PRESET_LOAD) {
        err = preset_load(cmd.data[0], cmd.n > 1 ? cmd.data[1] : 0);
    } else if (cmd.cmd == E1_CMD_PRESET_STORE) {
        err = preset_store(cmd.data[0]);
    } else {
        err = e1_router_cmd(&rt, &cmd);
        if (err == E1_OK) {
            static const uint8_t fb[] = {FB_CAPTURE, FB_PLAY, FB_CLEAR, 0, FB_RANDOM, FB_AMOUNT, FB_MORPH};
            if (cmd.cmd == E1_CMD_PRESET_NAME)
                flash_named(cmd.data[0]);
            else if (cmd.cmd == E1_CMD_SNAP_STORE)
                feedback(cmd.data[0] ? FB_SNAP_B : FB_SNAP_A);
            else if (cmd.cmd == E1_CMD_CLEAR && cmd.data[0] != 0x7F)
                feedback(FB_CLEAR1);
            else if (cmd.cmd >= E1_CMD_CAPTURE && cmd.cmd <= E1_CMD_MORPH)
                feedback(fb[cmd.cmd - E1_CMD_CAPTURE]);
        }
    }
    if (rt.edited) {
        rt.edited = 0;
        e1_editor_scene_changed(&ed);
        set_unsaved(1);
        rt.edits = (rt.edits + 1u) & 127u; /* the editor's copy is out of date */
    }
    sx_queue(E16_MIDI_USB, reply, e1_proto_ack(reply, cmd.cmd, err));
}

static void midi_in(void)
{
    e16_midi_msg_t m;
    for (int n = 0; n < MIDI_IN_PER_PASS && api->midi_read(&m); n++) {
        if (m.len == 0)
            continue;
        if (m.data[0] >= 0xF8 || m.data[0] == 0xF2)
            e1_clock_midi(&clk, api->millis() * 1000u, m.data, (int)m.len);
        else if (m.data[0] == 0xF0)
            handle_sysex(m.data, (int)m.len);
        else if (m.len <= 3) {
            if (menu_learn(m.data, (int)m.len))
                continue;
            if (is_remote(m.data, (int)m.len))
                input_ms = api->millis();
            events(e1_ctl_midi_in(&ctl, m.data, (int)m.len));
        }
    }
}

static void host_out(void)
{
    if (rt.bcast_due) {
        rt.bcast_due = 0;
        uint8_t m[E1_PROTO_MAX];
        int n = e1_proto_page_legacy(m, ctl.page);
        for (int p = 0; p < E1_OUT_PORTS; p++)
            if (scene.bcast_ports & (1u << p))
                sx_queue(port_map[p], m, n);
    }
    e1_state_t st;
    if (e1_router_state_due(&rt, &st)) {
        uint8_t m[E1_PROTO_MAX];
        sx_queue(E16_MIDI_USB, m, e1_proto_state(m, &st));
        e1_router_state_sent(&rt, &st);
    }
    sx_flush();
}

/* ---- the surface ---- */

static uint8_t down[E16_ENC_COUNT], turned[E16_ENC_COUNT], long_done[E16_ENC_COUNT];
static uint8_t leave_ok[E16_ENC_COUNT]; /* pressed with Shift held, or in the pages view */
static uint8_t leave_hinted;
static uint32_t press_ms[E16_ENC_COUNT];
static int shift_down, shift_used, shift_over_knob;
static int shift_knob = -1; /* the first knob held when Shift went down */
static uint32_t shift_ms;

static int any_down(void)
{
    for (int e = 0; e < E16_ENC_COUNT; e++)
        if (down[e])
            return 1;
    return 0;
}

static void touch(int enc)
{
    view.touch_ctl = ctl.page * E1_ENCODERS + enc;
    view.touch_ms = api->millis();
    view.rmt_kind = E1_RMT_NONE; /* the hand's knob replaces a remote overlay */
}

/* ---- a CC push (E1_PUSH_CC_*): sent at press; a momentary's 0 at
 * release, from the message held here (the page or scene may change while
 * it's down). Not while Shift, a special knob or another view has the
 * knobs. ---- */
static uint8_t cc_held[E16_ENC_COUNT][3], cc_held_ports[E16_ENC_COUNT];

static void push_cc_send(const uint8_t *m, uint8_t ports)
{
    for (int p = 0; p < E1_OUT_PORTS; p++)
        if (ports >> p & 1u)
            sx_queue(port_map[p], m, 3);
    char *f = put_flash_text(flash_buf, "CC ", 3);
    if (m[1] >= 100)
        *f++ = (char)('0' + m[1] / 100);
    if (m[1] >= 10)
        *f++ = (char)('0' + m[1] / 10 % 10);
    *f++ = (char)('0' + m[1] % 10);
    put_flash_text(f, m[2] ? " on" : " off", 4);
    flash(flash_buf);
}

static void push_cc_press(int e)
{
    if (e >= E1_ENCODERS || shift_down || view.view != E1_VIEW_CONTROL || view.sp_held >= 0)
        return;
    int c = ctl.page * E1_ENCODERS + e;
    uint8_t m[3];
    int ports = e1_ctl_push_cc(&ctl, c, m);
    if (ports < 0)
        return;
    push_cc_send(m, (uint8_t)ports);
    if (scene.ctl[c].push == E1_PUSH_CC_MOM) {
        cc_held[e][0] = m[0];
        cc_held[e][1] = m[1];
        cc_held[e][2] = 0;
        cc_held_ports[e] = (uint8_t)(ports | 0x80u); /* bit 7: held */
    }
}

static void push_cc_release(int e)
{
    if (!(cc_held_ports[e] & 0x80u))
        return;
    push_cc_send(cc_held[e], cc_held_ports[e] & E1_PORT_ALL);
    cc_held_ports[e] = 0;
}

/* ---- editing on the E16 (menu.h): hold a knob + tap Shift ---- */

static e1_menu_t menu;

static char *put_num(char *p, unsigned v)
{
    char t[4];
    int n = 0;
    do {
        t[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v && n < 4);
    while (n && p < flash_buf + sizeof flash_buf - 1)
        *p++ = t[--n];
    *p = 0;
    return p;
}

/* After a menu step: its flash; a changed scene is remapped, unsaved, and
 * the editor's copy of it out of date. */
static void menu_after(int r)
{
    static const char said[][17] = {"", "", "", "", "copied", "pasted", "nothing copied", "cleared",
                                    "learn: send a CC", "learn off"}; /* not pointers: those are RAM */
    if (r > 0 && r < (int)(sizeof said / sizeof *said) && said[r][0])
        flash(said[r]);
    if (menu.mapped) {
        menu.mapped = 0;
        e1_ctl_remap(&ctl);
        e1_perf_remap(&perf);
        set_unsaved(1);
        e1_editor_scene_changed(&ed);
        rt.edits = (rt.edits + 1u) & 127u; /* STATE: the editor offers Read */
    }
}

/* Opens the knob held as Shift went down (the control view only). Held
 * knobs won't tap on release; a special knob held lets go unfired. */
static void menu_open(void)
{
    if (view.view != E1_VIEW_CONTROL || shift_knob < 0 || shift_knob >= E1_ENCODERS)
        return;
    for (int e = 0; e < E16_ENC_COUNT; e++)
        long_done[e] = 1;
    view.sp_held = -1;
    view.sp_turn = 0;
    view.touch_glide = 0;
    e1_menu_open(&menu, &scene, ctl.page * E1_ENCODERS + shift_knob);
    view.menu = &menu;
    view.flash = 0;
}

/* Leaving: saved, if it changed (save = 0: the editor replaced the scene). */
static void menu_close(int save)
{
    view.menu = 0;
    for (int e = 0; e < E16_ENC_COUNT; e++)
        long_done[e] = 1;
    if (save && menu.changed && save_scene(0) == E1_OK)
        flash("saved");
}

/* A knob while the menu is up: knob 1 moves / changes, its tap selects;
 * on the text screen knob n turns character n. Shift + knob 16 held still
 * leaves the app. */
static void menu_knob(int e, int steps, int p, uint32_t now)
{
    if (p && !down[e]) {
        down[e] = 1;
        press_ms[e] = now;
        turned[e] = 0;
        long_done[e] = 0;
        leave_ok[e] = shift_down;
        if (e == 15)
            leave_hinted = 0;
        if (shift_down)
            shift_used = 1;
    }
    if (steps) {
        if (down[e])
            turned[e] = 1;
        if (shift_down)
            shift_used = 1;
        if (menu.level == E1_MN_TEXT)
            e1_menu_text_turn(&menu, e, steps);
        else if (e == 0)
            e1_menu_turn(&menu, steps, shift_down);
        menu_after(0);
    }
    if (!p && down[e]) {
        down[e] = 0;
        push_cc_release(e); /* the knob held to get here */
        if (e == 0 && !turned[e] && !long_done[e] && !shift_down && now - press_ms[e] < PUSH_TAP_MS)
            menu_after(e1_menu_tap(&menu));
    }
}

/* Learn: the CC taken; its flash. */
static int menu_learn(const uint8_t *msg, int len)
{
    if (!view.menu || !e1_menu_learn(&menu, msg, len))
        return 0;
    char *f = put_num(put_flash_text(flash_buf, "learned ch ", 11), (msg[0] & 15u) + 1u);
    put_num(put_flash_text(f, " CC ", 4), msg[1] & 127u);
    menu_after(0);
    flash(flash_buf);
    return 1;
}

static void tap(int e)
{
    if (view.view == E1_VIEW_PRESETS) {
        if (preset_valid >> e & 1u) {
            preset_load(e, 0);
            view.view = E1_VIEW_CONTROL;
        } else {
            flash_slot(e, ": hold 1 s = store");
        }
        view.preset_hl = -1;
        list_auto = 0;
        return;
    }
    if (view.view == E1_VIEW_PAGES) {
        if (view.confirm) {
            view.confirm = 0;
            if (e == 2) {
                e1_loop_clear(&loop, -1);
                flash("loops cleared");
            } else {
                flash("loops kept");
            }
        } else if (e < E1_PAGES) {
            events(e1_ctl_set_page(&ctl, e));
            view.view = E1_VIEW_CONTROL;
        } else if (e == 12) {
            e1_loop_capture(&loop, 2);
            view.view = E1_VIEW_CONTROL;
            flash(loop.capture ? "capture on" : "capture off");
        } else if (e == 13) {
            e1_loop_play(&loop, 2);
            view.view = E1_VIEW_CONTROL;
            flash(loop.playing ? "play" : "stop");
        } else if (e == 14) {
            view.view = E1_VIEW_PRESETS;
            view.preset_hl = -1;
            list_auto = 0;
        } else {
            view.view = E1_VIEW_CONTROL; /* Exit: one scene, so back to it */
        }
        return;
    }
    int c = ctl.page * E1_ENCODERS + e;
    if (view.sp_held >= 0 && e != view.sp_held) { /* a special knob held: in / out */
        e1_perf_toggle(&perf, c, view.sp_kind);
        sp_used = 1;
        return;
    }
    if (E1_PUSH_IS_CC(scene.ctl[c].push))
        return; /* its press sent the CC; the looper records it by turning */
    if (e1_loop_tap(&loop, c, e1_ctl_shown_dest(&ctl, c))) {
        touch(e);
        return;
    }
    if (e1_anchor_ramp(&perf, c)) { /* the knob's or page's anchor ramp: perf moves it */
        touch(e);
        return;
    }
    if (e1_ctl_push(&ctl, e))
        touch(e);
}

/* ---- the Hold menu (Shift held) ---- */

static void hold_changed(void)
{
    e1_editor_scene_changed(&ed);
    set_unsaved(1);
}

static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static void hold_turn(int e, int steps)
{
    e1_scene_t *s = &scene;
    view.hold_half = (uint8_t)(e >= 8);
    view.hold_touch = e;
    int dir = steps > 0 ? 1 : -1, v;
    switch (e1_hold_items[e]) {
    case E1_HOLD_MODE:
        v = clampi(s->loop_mode + dir, 0, E1_LM_COUNT - 1);
        if (v == s->loop_mode)
            return;
        s->loop_mode = (uint8_t)v;
        break;
    case E1_HOLD_SMOD:
        v = dir > 0 ? E1_SM_TAIL : E1_SM_WRAP;
        if (v == s->loop_smode)
            return;
        s->loop_smode = (uint8_t)v;
        break;
    case E1_HOLD_STME:
        v = clampi(s->loop_stime + steps, 0, E1_STIME_MAX);
        if (v == s->loop_stime)
            return;
        s->loop_stime = (uint8_t)v;
        break;
    case E1_HOLD_BPM: /* 1 BPM a step, 0.1 with the knob pushed */
        v = clampi(s->bpm_x10 + steps * (down[e] ? 1 : 10), E1_BPM_MIN, E1_BPM_MAX);
        if (v == s->bpm_x10)
            return;
        s->bpm_x10 = (uint16_t)v;
        break;
    case E1_HOLD_QNTZ:
        if (s->loop_mode == E1_LM_NOSYNC)
            return;
        v = dir < 0 ? E1_LQ_BAR : s->loop_mode == E1_LM_FIXED ? E1_LQ_PHRASE : E1_LQ_BEAT;
        if (v == s->loop_quant)
            return;
        s->loop_quant = (uint8_t)v;
        break;
    case E1_HOLD_LEN:
        if (s->loop_mode != E1_LM_FIXED)
            return;
        v = clampi(s->loop_len + steps, 1, E1_LOOP_LEN_MAX);
        if (v == s->loop_len)
            return;
        s->loop_len = (uint8_t)v;
        break;
    case E1_HOLD_ODUB:
        if (s->loop_mode != E1_LM_FIXED || s->loop_odub == (dir > 0))
            return;
        s->loop_odub = (uint8_t)(dir > 0);
        break;
    default:
        return;
    }
    hold_changed();
}

static void hold_tap(int e)
{
    e1_scene_t *s = &scene;
    view.hold_half = (uint8_t)(e >= 8);
    view.hold_touch = e;
    switch (e1_hold_items[e]) {
    case E1_HOLD_CAPT:
        e1_loop_capture(&loop, 2);
        break;
    case E1_HOLD_PLAY:
        e1_loop_play(&loop, 2);
        break;
    case E1_HOLD_SMOD:
        s->loop_smode = (uint8_t)(s->loop_smode == E1_SM_TAIL ? E1_SM_WRAP : E1_SM_TAIL);
        hold_changed();
        break;
    case E1_HOLD_QNTZ:
        if (s->loop_mode == E1_LM_NOSYNC)
            break;
        s->loop_quant = (uint8_t)(s->loop_quant != E1_LQ_BAR ? E1_LQ_BAR
                                  : s->loop_mode == E1_LM_FIXED ? E1_LQ_PHRASE : E1_LQ_BEAT);
        hold_changed();
        break;
    case E1_HOLD_ODUB:
        if (s->loop_mode != E1_LM_FIXED)
            break;
        s->loop_odub = (uint8_t)!s->loop_odub;
        hold_changed();
        break;
    case E1_HOLD_CLR:
        flash("hold Clr 1 s to clear");
        break;
    default:
        break;
    }
}

/* Back to the launcher menu (Disk mode is a few steps down from compagnon). */
static void leave(void)
{
    flash("saving, leaving");
    view.now_ms = api->millis();
    ui_oled(&view);
    if (!save_before_exit(3000u)) {
        flash("save busy: try again");
        return;
    }
    api->log("left with Shift + hold 16");
    api->exit(0);
}

/* ---- special knobs held (spec/phase6.md) ---- */

static int special_kind(int e)
{
    uint8_t sp = scene.ctl[ctl.page * E1_ENCODERS + e].special;
    return sp == E1_SP_SNAP ? E1_KIND_SNAP : sp == E1_SP_RAND ? E1_KIND_RAND : -1;
}

static void special_press(int e)
{
    int k = special_kind(e);
    if (k < 0 || view.sp_held >= 0 || shift_down || view.view != E1_VIEW_CONTROL)
        return;
    view.sp_held = e;
    view.sp_ms = press_ms[e];
    view.sp_kind = (uint8_t)k;
    view.sp_turn = 0;
    sp_used = 0;
}

/* Held + turned: Snapshot collects the direction (A / B on release),
 * Random sets its glide. */
static void special_turn(int e, int steps)
{
    if (view.sp_kind == E1_KIND_SNAP) {
        view.sp_turn += steps;
    } else {
        e1_rand_glide(&perf, ctl.page, scene.page[ctl.page].rnd_glide + steps);
        view.touch_glide = 1;
        touch(e);
    }
}

static void special_release(int e, uint32_t now)
{
    int c = ctl.page * E1_ENCODERS + e;
    if (view.sp_kind == E1_KIND_SNAP && view.sp_turn) {
        e1_snap_store(&perf, ctl.page, view.sp_turn > 0);
        flash(view.sp_turn > 0 ? "snapshot B stored" : "snapshot A stored");
    } else if (!turned[e] && !sp_used && !long_done[e] && now - press_ms[e] < PUSH_TAP_MS) {
        if (view.sp_kind == E1_KIND_RAND) {
            e1_rand_fire(&perf, ctl.page);
            flash("random");
            touch(e);
        } else if (e1_loop_tap(&loop, c, 0)) {
            touch(e); /* the Snapshot knob's tap: the looper's, when armed */
        }
    }
    view.sp_held = -1;
    view.sp_turn = 0;
    view.touch_glide = 0;
}

/* CC 108 / 116 / 117 on the control channel: the Random / Snapshot /
 * Random knob held from outside, no knob needed on the page (1-127 =
 * down, 0 = up). As with the knob: tap a knob = in / out, hold one 1 s =
 * the page. CC 108 down has fired Random already (the router); its up
 * only lets go. CC 117 let go within PUSH_TAP_MS with nothing toggled
 * fires Random (the knob's tap). Snapshot stores stay CC 102 / 103. A lost
 * "up" can't leave the knobs toggling: Shift on the E16 lets go, and so
 * does SP_REMOTE_IDLE_MS with no knob touched. */
static void special_remote(uint8_t cc, uint8_t v)
{
    if (cc != 108 && cc != 116 && cc != 117)
        return;
    uint8_t k = cc == 116 ? E1_KIND_SNAP : E1_KIND_RAND;
    uint32_t now = api->millis();
    if (v) {
        if (view.sp_held >= 0 || shift_down || view.view != E1_VIEW_CONTROL)
            return; /* a knob already held, or another view */
        view.sp_held = SP_REMOTE;
        view.sp_ms = now;
        view.sp_kind = k;
        view.sp_turn = 0;
        view.touch_glide = 0;
        sp_used = 0;
        sp_remote_cc = cc;
        sp_remote_ms = now;
    } else if (view.sp_held == SP_REMOTE && view.sp_kind == k && sp_remote_cc == cc) {
        if (cc == 117 && !sp_used && now - view.sp_ms < PUSH_TAP_MS) {
            e1_rand_fire(&perf, ctl.page);
            flash("random");
        }
        view.sp_held = -1;
    }
}

static void surface(uint32_t now)
{
    int sh = api->shift_pressed();
    if (sh != shift_down)
        input_ms = now;
    if (sh && !shift_down) {
        shift_down = 1;
        shift_ms = now;
        shift_over_knob = any_down();
        shift_used = shift_over_knob;
        shift_knob = -1;
        for (int e = E16_ENC_COUNT - 1; e >= 0; e--)
            if (down[e])
                shift_knob = e;
        if (view.sp_held == SP_REMOTE)
            view.sp_held = -1; /* Shift lets go of a remote hold */
    }
    for (int e = 0; e < E16_ENC_COUNT; e++) {
        int steps = api->enc_read(e);
        int p = api->enc_pressed(e);
        if (steps || p != down[e])
            input_ms = now;
        if (view.menu) {
            menu_knob(e, steps, p, now);
            continue;
        }
        if (p && !down[e]) {
            down[e] = 1;
            press_ms[e] = now;
            turned[e] = 0;
            long_done[e] = 0;
            leave_ok[e] = shift_down || view.view == E1_VIEW_PAGES;
            if (e == 15)
                leave_hinted = 0;
            if (shift_down)
                shift_used = 1;
            special_press(e);
            push_cc_press(e);
        }
        if (steps) {
            if (down[e])
                turned[e] = 1;
            if (shift_down) {
                shift_used = 1;
                if (!shift_over_knob)
                    hold_turn(e, steps);
            } else if (e == view.sp_held) {
                special_turn(e, steps);
            } else if (view.view == E1_VIEW_CONTROL) {
                int c = ctl.page * E1_ENCODERS + e;
                int d = e1_ctl_shown_dest(&ctl, c);
                if (e1_ctl_turn(&ctl, e, steps, now))
                    touch(e);
                e1_loop_turned(&loop, c, d);
                e1_perf_touched(&perf, c, d);
            }
        }
        if (!p && down[e])
            push_cc_release(e);
        if (!p && down[e] && e == view.sp_held) {
            down[e] = 0;
            special_release(e, now);
        } else if (!p && down[e]) {
            down[e] = 0;
            if (!turned[e] && !long_done[e] && now - press_ms[e] < PUSH_TAP_MS) {
                if (!shift_down)
                    tap(e);
                else if (!shift_over_knob)
                    hold_tap(e);
            }
        }
    }
    for (int e = 0; e < E1_ENCODERS && !view.menu; e++) {
        if (!down[e] || turned[e] || long_done[e] || shift_down || now - press_ms[e] < LONG_MS)
            continue;
        if (view.sp_held >= 0 && e != view.sp_held) { /* a special knob held + hold a knob: the page */
            long_done[e] = 1;
            e1_perf_toggle_page(&perf, ctl.page, view.sp_kind);
            sp_used = 1;
        } else if (view.view == E1_VIEW_PRESETS) { /* hold a slot 1 s: store */
            long_done[e] = 1;
            preset_store(e);
            view.view = E1_VIEW_CONTROL;
            view.preset_hl = -1;
            list_auto = 0;
        }
    }
    /* Hold menu: hold Clr (knob 8) 1 s clears every loop */
    if (down[7] && shift_down && !shift_over_knob && !view.menu && !turned[7] && !long_done[7] && now - press_ms[7] >= LONG_MS) {
        long_done[7] = 1;
        e1_loop_clear(&loop, -1);
        flash("loops cleared");
    }
    /* pages view: hold Capt 1 s asks to clear every loop (stock) */
    if (down[12] && view.view == E1_VIEW_PAGES && !shift_down && !view.confirm && !turned[12] && !long_done[12] &&
        now - press_ms[12] >= LONG_MS) {
        long_done[12] = 1;
        view.confirm = 1;
    }
    /* Shift + hold knob 16, or hold 16 in the pages view (its "Exit") */
    if (down[15] && leave_ok[15] && !turned[15] && (shift_down || view.view == E1_VIEW_PAGES)) {
        uint32_t held = now - press_ms[15];
        if (held >= LEAVE_HOLD_MS) {
            leave_ok[15] = 0; /* once per press, also when the save was busy */
            leave();
        } else if (held >= LEAVE_HINT_MS && !leave_hinted) {
            leave_hinted = 1;
            flash("hold: leave");
        }
    }
    if (!sh && shift_down) {
        shift_down = 0;
        if (view.menu) {
            if (!shift_used && e1_menu_back(&menu)) /* Shift tap: back; from the top, leave */
                menu_close(1);
            menu_after(0);
        } else if (shift_over_knob) {
            menu_open();
        } else if (!shift_used && now - shift_ms < SHIFT_TAP_MS) {
            view.view = view.view == E1_VIEW_CONTROL ? E1_VIEW_PAGES : E1_VIEW_CONTROL;
            view.confirm = 0;
            view.preset_hl = -1;
            list_auto = 0;
        }
    }
    /* the Hold menu shows while Shift is held on its own, once it's clearly not a tap */
    int hold = shift_down && !shift_over_knob && !view.menu && (shift_used || now - shift_ms >= SHIFT_TAP_MS);
    if (hold && !view.hold) {
        view.hold_touch = -1;
        view.hold_half = 0;
    }
    view.hold = (uint8_t)hold;
}

/* ---- main ---- */

int app_main(const e16_api_t *a)
{
    api = a;
    ui_init(api);

    load_scene();
    e1_editor_init(&ed, &scene, fbuf);
    e1_ctl_init(&ctl, &scene);
    e1_out_init(&out, api->millis());
    e1_router_init(&rt, &ctl);
    e1_clock_init(&clk, api->millis() * 1000u, scene.bpm_x10);
    e1_loop_init(&loop, &ctl, &clk, api->millis());
    fbuf_lend(); /* the scene is loaded: the buffer is loop memory till a save or a Send */
    rt.loop = &loop;
    e1_perf_init(&perf, &ctl, api->millis() * 2654435761u + 1u, api->millis());
    snaps_load();
    rt.perf = &perf;
    e1_sxq_init(&sxq);
    if (scene.tx_entry)
        e1_ctl_transmit_page(&ctl);

    view.ctl = &ctl;
    view.view = E1_VIEW_CONTROL;
    view.touch_ctl = -1;
    view.loop = &loop;
    view.clk = &clk;
    view.hold_touch = -1;
    view.perf = &perf;
    view.sp_held = -1;
    view.preset_loaded = -1;
    view.preset_hl = -1;
    preset_scan();
    input_ms = api->millis();

    /* whatever was pushed or turned on the way in doesn't count */
    for (int e = 0; e < E16_ENC_COUNT; e++) {
        (void)api->enc_read(e);
        down[e] = api->enc_pressed(e) ? 1 : 0;
        turned[e] = 1;
    }
    shift_down = api->shift_pressed();
    shift_used = 1;

    api->log("Shift tap = pages; Shift held = looper menu; Shift + hold 16 (1 s) = leave");

    uint32_t t_draw = api->millis() - DRAW_MS;
    for (;;) {
        uint32_t now = api->millis();
        midi_in();
        now = api->millis();
        e1_clock_tick(&clk, now * 1000u, scene.bpm_x10);
        surface(now);
        if (view.sp_held == SP_REMOTE) { /* a lost "up": let go when idle */
            if (any_down())
                sp_remote_ms = now;
            else if (now - sp_remote_ms >= SP_REMOTE_IDLE_MS)
                view.sp_held = -1;
        }
        e1_loop_service(&loop, now);
        loop_events();
        e1_perf_service(&perf, now);
        if (view.touch_ctl >= 0 && e1_anchor_ramping(&perf, view.touch_ctl))
            view.touch_ms = now; /* the overlay stays up while its knob ramps back */
        if (perf.edited) { /* members, Random amount / glide: the scene changed */
            perf.edited = 0;
            hold_changed();
        }
        if (list_auto && now - list_ms >= PRESET_LIST_MS) {
            list_auto = 0;
            view.preset_hl = -1;
            if (view.view == E1_VIEW_PRESETS)
                view.view = E1_VIEW_CONTROL;
        }
        view.saver = (uint8_t)(scene.ssaver && now - input_ms >= scene.ssaver * 60000u);
        e1_out_service(&out, &ctl, api->millis(), write_fn, 0);
        host_out();

        now = api->millis();
        if (now - t_draw >= DRAW_MS) {
            t_draw = now;
            view.now_ms = now;
            ui_leds(&view);
            ui_oled(&view);
        } else {
            ui_leds_flush();
        }

        save_service();
        if (E16_API_HAS(api, exit_pending) && api->exit_pending()) {
            save_before_exit(1000u); /* the launcher leaves anyway 1.5 s on */
            api->exit(0);
        }
    }
}
