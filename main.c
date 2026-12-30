/* Commodore 64 front end: keyboard, 40x25 screen and disk. */
#include <c64.h>
#include <cbm.h>
#include <conio.h>
#include <peekpoke.h>
#include <string.h>
#include "editor.h"

#define SCREEN ((unsigned char *)0x0400)
#define ROWS 24
#define COLS 40

static unsigned top;                  /* offset of the first visible line */
static unsigned left;                 /* horizontal scroll */
static unsigned cursor_cell = 0xFFFF;
static unsigned char device = 8;

static unsigned char screencode(unsigned char c)
{
    if (c >= 0x20 && c < 0x40) return c;
    if (c >= 0x40 && c < 0x60) return c - 0x40;
    if (c >= 0x60 && c < 0x80) return c - 0x20;
    if (c >= 0xA0 && c < 0xC0) return c - 0x40;
    if (c >= 0xC0 && c < 0xE0) return c - 0x80;
    return c == 9 ? 0x20 : 0x2E;
}

/* Draw one text line into a screen row; returns the next line's offset. */
static unsigned draw_line(unsigned char row, unsigned pos)
{
    unsigned char *s = SCREEN + row * COLS;
    unsigned len = ed_len(), skip = left, gap = gap_end - gap_start;
    unsigned char x = 0;
    char c;

    if (pos >= len) {
        *s = screencode('^');
        memset(s + 1, 0x20, COLS - 1);
        return pos;
    }
    while (pos < len) {
        c = text[pos < gap_start ? pos : pos + gap];
        ++pos;
        if (c == '\n') break;
        if (skip) --skip;
        else if (x < COLS) s[x++] = screencode(c);
    }
    memset(s + x, 0x20, COLS - x);
    return pos;
}

static void scroll_to_cursor(void)
{
    unsigned ls = ed_line_start(cur), p, col;
    unsigned char rows = 0;

    if (top >= ed_len()) top = ed_len() - 1;
    top = ed_line_start(top);
    if (ls < top) {
        top = ls;
        redraw = R_ALL;
    } else {
        /* walk back from the cursor to see whether top is on screen */
        p = ls;
        while (p > top && rows < ROWS - 1) { p = ed_line_start(p - 1); ++rows; }
        if (p > top) { top = p; redraw = R_ALL; }
    }
    col = cur - ls;
    if (col < left) { left = col; redraw = R_ALL; }
    else if (col >= left + COLS) { left = col - COLS + 1; redraw = R_ALL; }
}

static void status(const char *s, unsigned char *x)
{
    while (*s && *x < COLS) SCREEN[ROWS * COLS + (*x)++] = screencode(*s++) | 0x80;
}

static void status_number(unsigned n, unsigned char *x)
{
    char buf[6];
    unsigned char i = 5;
    buf[5] = 0;
    do { buf[--i] = '0' + n % 10; n /= 10; } while (n);
    status(buf + i, x);
}

static void draw_status(void)
{
    unsigned char x = 0;
    char p[2];

    memset(SCREEN + ROWS * COLS, 0xA0, COLS);
    if (mode == M_CMD) {
        p[0] = cmd_prompt; p[1] = 0;
        status(p, &x);
        status(cmdline, &x);
        return;
    }
    if (msg) status(msg, &x);
    else if (mode == M_INSERT) status("-- insert --", &x);
    else {
        status(filename[0] ? filename : "[no name]", &x);
        if (modified) status(" [+]", &x);
    }
    if (x < 28) {
        x = 29;
        status_number(ed_line_number(), &x);
        status(",", &x);
        status_number(cur - ed_line_start(cur) + 1, &x);
    }
}

static void refresh(void)
{
    unsigned p, ls;
    unsigned char row, cur_row = 0;

    if (cursor_cell != 0xFFFF) SCREEN[cursor_cell] ^= 0x80;
    scroll_to_cursor();
    ls = ed_line_start(cur);
    for (p = top; p < ls; p = ed_line_end(p) + 1) ++cur_row;

    if (redraw == R_ALL) {
        p = top;
        for (row = 0; row < ROWS; ++row) p = draw_line(row, p);
    } else if (redraw == R_LINE) {
        draw_line(cur_row, ls);
    }
    draw_status();
    if (mode == M_CMD) {
        cursor_cell = ROWS * COLS + 1 + strlen(cmdline);
        if (cursor_cell >= 1000) cursor_cell = 999;
    } else {
        cursor_cell = cur_row * COLS + (cur - ls - left);
    }
    SCREEN[cursor_cell] ^= 0x80;
    redraw = R_CURSOR;
}

/* ------------------------------------------------------------------ disk */

static char disk_msg[COLS];

/* Read the drive's status channel (15 must be open). 0 = OK. */
static unsigned char drive_error(void)
{
    int n = cbm_read(15, disk_msg, sizeof disk_msg - 1);
    if (n < 2) { msg = "drive not responding"; return 1; }
    disk_msg[n] = 0;
    if (disk_msg[n - 1] == '\r') disk_msg[n - 1] = 0;
    if (disk_msg[0] == '0' || (disk_msg[0] == '6' && disk_msg[1] == '3'))
        return disk_msg[0] == '6';
    msg = disk_msg;
    return 1;
}

static unsigned char open_drive(void)
{
    if (cbm_open(15, device, 15, "")) {
        cbm_close(15);
        msg = "drive not responding";
        return 1;
    }
    return 0;
}

static unsigned char dos(const char *cmd, const char *a, const char *b)
{
    static char buf[48];
    strcpy(buf, cmd);
    strcat(buf, a);
    if (b) { strcat(buf, "="); strcat(buf, b); }
    cbm_write(15, buf, strlen(buf));
    /* "01, files scratched" also counts as success */
    if (cbm_read(15, disk_msg, sizeof disk_msg - 1) < 2 || disk_msg[0] != '0') {
        msg = "disk error";
        return 1;
    }
    return 0;
}

unsigned char fs_load(const char *name)
{
    static char chunk[128], spec[24];
    int n;
    unsigned char bad = 1;

    if (open_drive()) return 1;
    strcpy(spec, name);
    strcat(spec, ",s,r");
    if (!cbm_open(2, device, 2, spec) && !drive_error()) {
        ed_load_begin();
        bad = 0;
        while ((n = cbm_read(2, chunk, sizeof chunk)) > 0) {
            if (!ed_load_append(chunk, n)) { msg = "file too big"; bad = 1; break; }
        }
        if (n < 0) { msg = "read error"; bad = 1; }
        if (bad) {
            /* never keep a partial file: saving it would lose data */
            ed_load_begin();
            filename[0] = 0;
        }
        ed_load_end();
        top = left = 0;
    } else if (!msg) msg = "cannot open file";
    cbm_close(2);
    cbm_close(15);
    return bad;
}

/* Write to a temporary file first, so a failed save keeps the old one. */
unsigned char fs_save(const char *name)
{
    static const char tmp[] = "vi.tmp";
    unsigned char bad = 1;

    if (!strcmp(name, tmp)) { msg = "name is reserved"; return 1; }
    if (open_drive()) return 1;
    if (dos("s0:", tmp, 0)) goto out;
    if (cbm_open(2, device, 2, "0:vi.tmp,s,w") || drive_error()) goto out;
    bad = 0;
    if (gap_start &&
        cbm_write(2, text, gap_start) != (int)gap_start) bad = 1;
    if (!bad && gap_end < TEXT_MAX &&
        cbm_write(2, text + gap_end, TEXT_MAX - gap_end) !=
            (int)(TEXT_MAX - gap_end)) bad = 1;
    cbm_close(2);
    if (drive_error() || bad) { msg = "write failed"; bad = 1; goto out; }
    bad = dos("s0:", name, 0) || dos("r0:", name, tmp);
out:
    cbm_close(2);
    cbm_close(15);
    return bad;
}

/* ------------------------------------------------------------------ main */

static int read_key(void)
{
    unsigned char c = cgetc();
    switch (c) {
    case 95: case CH_STOP: return K_ESC;    /* left arrow or RUN/STOP */
    case CH_DEL: return K_BS;
    case CH_CURS_UP: return K_UP;
    case CH_CURS_DOWN: return K_DOWN;
    case CH_CURS_LEFT: return K_LEFT;
    case CH_CURS_RIGHT: return K_RIGHT;
    case CH_ENTER: return '\n';
    }
    if (c < 32 || (c >= 128 && c < 160)) return -1;   /* other control keys */
    return c;
}

int main(void)
{
    int k;
    unsigned char old_charset = PEEK(0xD018);

    if (PEEK(0xBA) >= 8) device = PEEK(0xBA);
    bordercolor(COLOR_BLACK);
    bgcolor(COLOR_BLACK);
    textcolor(COLOR_LIGHTGREEN);
    clrscr();
    memset(COLOR_RAM, COLOR_LIGHTGREEN, 1000);
    POKE(0xD018, 0x17);               /* lower/upper case characters */
    POKE(0x0291, 0x80);               /* lock the charset */
    POKE(0x028A, 0x80);               /* all keys repeat */

    ed_init();
    msg = "c64vi - :e name  :w  :q";
    redraw = R_ALL;
    refresh();

    while (!quit) {
        k = read_key();
        if (k < 0) continue;
        ed_key(k);
        /* when typing ahead, skip the drawing and catch up afterwards */
        if (kbhit()) {
            while (kbhit() && !quit) {
                k = read_key();
                if (k >= 0) ed_key(k);
            }
            redraw = R_ALL;
        }
        if (!quit) refresh();
    }

    POKE(0x0291, 0);
    POKE(0x028A, 0);
    POKE(0xD018, old_charset);
    clrscr();
    return 0;
}
