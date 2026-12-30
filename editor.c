#include <ctype.h>
#include <string.h>
#include "editor.h"

char text[TEXT_MAX];
unsigned gap_start, gap_end;
unsigned cur;
unsigned char mode, modified, quit, redraw;
const char *msg;
char cmdline[CMD_MAX + 1];
char cmd_prompt;
char filename[NAME_MAX_LEN + 1];

static unsigned nl_before_gap;        /* newlines in text[0..gap_start) */
static unsigned want;                 /* column j/k try to return to */
static unsigned count, opcount;
static char op, pending;              /* pending: 'g', 'r' or 'Z' */
static unsigned char cmdlen;

static char yank[YANK_MAX];
static unsigned yank_len;
static unsigned char yank_lines;

/* One level of undo: at u_pos, u_ins new chars replaced u_del[0..u_dlen). */
static char u_del[UNDO_MAX];
static unsigned u_pos, u_ins, u_dlen, u_cur;
static unsigned char u_valid, u_open, u_fresh;

static char search[CMD_MAX + 1];

/* ---------------------------------------------------------------- buffer */

unsigned ed_len(void) { return TEXT_MAX - (gap_end - gap_start); }

char ed_at(unsigned pos)
{
    return text[pos < gap_start ? pos : pos + (gap_end - gap_start)];
}

static void move_gap(unsigned pos)
{
    unsigned n, i;
    if (pos < gap_start) {
        n = gap_start - pos;
        for (i = pos; i < gap_start; ++i)
            if (text[i] == '\n') --nl_before_gap;
        memmove(text + gap_end - n, text + pos, n);
        gap_start = pos;
        gap_end -= n;
    } else if (pos > gap_start) {
        n = pos - gap_start;
        memmove(text + gap_start, text + gap_end, n);
        for (i = gap_start; i < pos; ++i)
            if (text[i] == '\n') ++nl_before_gap;
        gap_start = pos;
        gap_end += n;
    }
}

static void begin_change(void) { u_open = 1; u_fresh = 1; }

static void note_first(unsigned pos)
{
    if (u_fresh) {
        u_fresh = 0;
        u_valid = 1;
        u_pos = pos;
        u_ins = u_dlen = 0;
        u_cur = cur;
    }
}

/* Grow the undo region until it covers [a, b) of the current text. */
static void cover(unsigned a, unsigned b)
{
    unsigned n, i;
    note_first(a);
    if (!u_valid) return;
    if (a < u_pos) {
        n = u_pos - a;
        if (n > UNDO_MAX - u_dlen) { u_valid = 0; return; }
        memmove(u_del + n, u_del, u_dlen);
        for (i = 0; i < n; ++i) u_del[i] = ed_at(a + i);
        u_dlen += n;
        u_ins += n;
        u_pos = a;
    }
    if (b > u_pos + u_ins) {
        if (b - (u_pos + u_ins) > UNDO_MAX - u_dlen) { u_valid = 0; return; }
        for (i = u_pos + u_ins; i < b; ++i) u_del[u_dlen++] = ed_at(i);
        u_ins = b - u_pos;
    }
}

static unsigned char insert_char(unsigned pos, char c)
{
    if (gap_start == gap_end) { msg = "out of memory"; return 0; }
    if (u_open) { cover(pos, pos); ++u_ins; }
    move_gap(pos);
    text[gap_start++] = c;
    if (c == '\n') ++nl_before_gap;
    modified = 1;
    redraw = R_ALL;
    return 1;
}

static void delete_range(unsigned pos, unsigned n)
{
    if (!n) return;
    if (u_open) { cover(pos, pos + n); u_ins -= n; }
    move_gap(pos);
    gap_end += n;
    modified = 1;
    redraw = R_ALL;
}

/* Swap the changed region with the saved text, so a second u redoes. */
static void undo(void)
{
    unsigned i, n, m;
    if (!u_valid) { msg = "nothing to undo"; return; }
    n = u_dlen;
    m = u_ins;
    if (n > gap_end - gap_start) { msg = "out of memory"; return; }
    u_open = 0;
    /* put the old text back first, which frees u_del for the new text */
    for (i = 0; i < n; ++i) insert_char(u_pos + i, u_del[i]);
    if (m > UNDO_MAX) u_valid = 0;            /* too big to redo */
    else for (i = 0; i < m; ++i) u_del[i] = ed_at(u_pos + n + i);
    delete_range(u_pos + n, m);
    u_dlen = m;
    u_ins = n;
    i = cur;
    cur = u_cur < ed_len() ? u_cur : ed_len() - 1;
    u_cur = i;
}

/* ----------------------------------------------------------------- lines */

unsigned ed_line_start(unsigned pos)
{
    while (pos && ed_at(pos - 1) != '\n') --pos;
    return pos;
}

unsigned ed_line_end(unsigned pos)
{
    unsigned len = ed_len();
    while (pos < len - 1 && ed_at(pos) != '\n') ++pos;
    return pos;
}

unsigned ed_line_number(void)
{
    unsigned n = nl_before_gap + 1, i;
    if (cur >= gap_start) {
        for (i = gap_start; i < cur; ++i)
            if (ed_at(i) == '\n') ++n;
    } else {
        for (i = cur; i < gap_start; ++i)
            if (text[i] == '\n') --n;
    }
    return n;
}

static unsigned first_nonblank(unsigned pos)
{
    pos = ed_line_start(pos);
    while (ed_at(pos) == ' ') ++pos;
    return pos;
}

static unsigned column_in(unsigned start, unsigned col)
{
    unsigned end = ed_line_end(start);
    return col < end - start ? start + col : end;
}

static unsigned line_down(unsigned pos, unsigned n)
{
    unsigned e;
    while (n--) {
        e = ed_line_end(pos);
        if (e + 1 >= ed_len()) break;
        pos = e + 1;
    }
    return ed_line_start(pos);
}

static unsigned line_up(unsigned pos, unsigned n)
{
    pos = ed_line_start(pos);
    while (n-- && pos) pos = ed_line_start(pos - 1);
    return pos;
}

static unsigned goto_line(unsigned n)     /* n == 0 means the last line */
{
    if (!n) return ed_line_start(ed_len() - 1);
    return line_down(0, n - 1);
}

/* ----------------------------------------------------------------- words */

static unsigned char class_of(char c)
{
    if (c == ' ' || c == '\n' || c == '\t') return 0;
    return (isalnum((unsigned char)c) || c == '_') ? 1 : 2;
}

static unsigned char empty_line(unsigned p)
{
    return ed_at(p) == '\n' && (!p || ed_at(p - 1) == '\n');
}

static unsigned word_next(unsigned p)
{
    unsigned len = ed_len();
    unsigned char k;
    if (p >= len) return len;
    k = class_of(ed_at(p));
    if (k) while (p < len && class_of(ed_at(p)) == k) ++p;
    else ++p;
    while (p < len && !class_of(ed_at(p)) && !empty_line(p)) ++p;
    return p;
}

static unsigned word_back(unsigned p)
{
    unsigned char k;
    if (!p) return 0;
    --p;
    while (p && !class_of(ed_at(p)) && !empty_line(p)) --p;
    k = class_of(ed_at(p));
    if (k) while (p && class_of(ed_at(p - 1)) == k) --p;
    return p;
}

static unsigned word_end(unsigned p)
{
    unsigned len = ed_len();
    unsigned char k;
    ++p;
    while (p < len && !class_of(ed_at(p))) ++p;
    if (p >= len) return len - 1;
    k = class_of(ed_at(p));
    while (p + 1 < len && class_of(ed_at(p + 1)) == k) ++p;
    return p;
}

/* --------------------------------------------------------- yank and put */

static unsigned char do_yank(unsigned a, unsigned b, unsigned char lines)
{
    unsigned i;
    if (b - a > YANK_MAX) { msg = "too big to yank"; return 0; }
    for (i = a; i < b; ++i) yank[i - a] = ed_at(i);
    yank_len = b - a;
    yank_lines = lines;
    return 1;
}

static void put(unsigned char after, unsigned n)
{
    unsigned p, start, i;
    if (!yank_len) return;
    if (yank_len > (gap_end - gap_start) / n) { msg = "out of memory"; return; }
    if (yank_lines)
        p = after ? ed_line_end(cur) + 1 : ed_line_start(cur);
    else
        p = (after && ed_at(cur) != '\n') ? cur + 1 : cur;
    start = p;
    begin_change();
    while (n--)
        for (i = 0; i < yank_len; ++i) insert_char(p++, yank[i]);
    cur = yank_lines ? first_nonblank(start) : p - 1;
}

/* ------------------------------------------------------------- operators */

static void enter_insert(void)
{
    mode = M_INSERT;
    msg = 0;
}

/* The buffer must always end in a newline. */
static void keep_newline(void)
{
    if (!ed_len() || ed_at(ed_len() - 1) != '\n') insert_char(ed_len(), '\n');
}

/* Apply d/c/y to [a, b). */
static void operate(char o, unsigned a, unsigned b, unsigned char lines)
{
    if (!do_yank(a, b, lines)) return;
    if (o == 'y') {
        if (!lines || a < ed_line_start(cur)) cur = a;
        return;
    }
    begin_change();
    note_first(a);
    u_cur = cur;
    if (o == 'c') {
        if (lines) --b;               /* keep one newline to type on */
        delete_range(a, b - a);
        keep_newline();
        cur = a;
        enter_insert();
        return;
    }
    delete_range(a, b - a);
    keep_newline();
    cur = a < ed_len() ? a : ed_len() - 1;
    if (lines) cur = first_nonblank(cur);
}

static void linewise(char o, unsigned from, unsigned to)
{
    unsigned a, b, t;
    if (from > to) { t = from; from = to; to = t; }
    a = ed_line_start(from);
    b = ed_line_end(to) + 1;
    operate(o, a, b, 1);
}

/* Handle a motion, either moving the cursor or feeding an operator. */
static unsigned char motion(int k, unsigned n, unsigned char explicit_n)
{
    unsigned p = cur, s, e, t;
    unsigned char lines = 0, incl = 0, vert = 0;

    s = ed_line_start(cur);
    e = ed_line_end(cur);
    switch (k) {
    case 'h': case K_LEFT: case K_BS:
        p = cur - s > n ? cur - n : s;
        break;
    case 'l': case K_RIGHT: case ' ':
        p = e - cur > n ? cur + n : e;
        break;
    case 'j': case K_DOWN: case '\n':
        p = column_in(line_down(cur, n), want); lines = vert = 1;
        break;
    case 'k': case K_UP:
        p = column_in(line_up(cur, n), want); lines = vert = 1;
        break;
    case '0': p = s; break;
    case '^': p = first_nonblank(cur); break;
    case '$':
        t = line_down(cur, n - 1);
        e = ed_line_end(t);
        p = (op || e == t) ? e : e - 1;
        break;
    case 'w':
        if (op == 'c' && class_of(ed_at(cur))) {
            p = cur;
            while (class_of(ed_at(p + 1)) == class_of(ed_at(p))) ++p;
            while (--n) p = word_end(p);
            incl = 1;
            break;
        }
        while (n-- && p < ed_len()) { t = p; p = word_next(p); }
        if (op) {                     /* dw stops at the end of a line */
            e = ed_line_end(t);
            if (p > e) p = (e > cur || op == 'c') ? e : e + 1;
        }
        break;
    case 'b': while (n--) p = word_back(p); break;
    case 'e': while (n--) p = word_end(p); incl = 1; break;
    case 'G':
        p = goto_line(explicit_n ? n : 0); lines = 1;
        if (!op) p = first_nonblank(p);
        break;
    case 'g':
        p = goto_line(n); lines = 1;
        if (!op) p = first_nonblank(p);
        break;
    default:
        return 0;
    }

    if (op) {
        if (lines) {
            /* dj on the last line (or dk on the first) does nothing */
            if (vert && ed_line_start(p) == s) return 1;
            linewise(op, cur, p);
        } else {
            if (p < cur) { t = p; p = cur; cur = t; }
            if (incl && p < ed_len() - 1) ++p;
            if (p > ed_len()) p = ed_len();
            if (p > cur) operate(op, cur, p, 0);
            else if (op == 'c') { begin_change(); enter_insert(); }
        }
    } else {
        if (p >= ed_len()) p = ed_len() - 1;
        cur = p;
        if (!vert) want = k == '$' ? 0xFFFFu : cur - ed_line_start(cur);
    }
    return 1;
}

/* ---------------------------------------------------------------- search */

static void find_next(void)
{
    unsigned len = ed_len(), i, p, m;
    if (!search[0]) { msg = "no search pattern"; return; }
    m = strlen(search);
    p = cur;
    for (i = 0; i < len; ++i) {
        if (++p >= len) p = 0;
        if (ed_at(p) == search[0]) {
            unsigned j = 1;
            while (j < m && p + j < len && ed_at(p + j) == search[j]) ++j;
            if (j == m) { cur = p; want = p - ed_line_start(p); return; }
        }
    }
    msg = "not found";
}

/* ----------------------------------------------------------- : commands */

static unsigned char valid_name(const char *s)
{
    if (!*s || strlen(s) > NAME_MAX_LEN) return 0;
    return s[strcspn(s, ",:*?=\"@$#")] == 0;  /* special to CBM DOS */
}

static unsigned char save_to(const char *arg)
{
    const char *name = filename;
    if (*arg) name = arg;
    if (!*name) { msg = "no file name"; return 0; }
    if (!valid_name(name)) { msg = "bad file name"; return 0; }
    if (fs_save(name)) return 0;
    if (name != filename && !*filename) strcpy(filename, name);
    if (!strcmp(name, filename)) modified = 0;
    msg = "written";
    return 1;
}

static void run_command(void)
{
    char *arg = cmdline;
    char word[5];
    unsigned char n = 0, force = 0;

    if (isdigit((unsigned char)*arg)) {
        unsigned line = 0;
        while (isdigit((unsigned char)*arg)) line = line * 10 + (*arg++ - '0');
        cur = first_nonblank(goto_line(line ? line : 1));
        return;
    }
    while (*arg && *arg != ' ' && *arg != '!' && n < 4) word[n++] = *arg++;
    word[n] = 0;
    if (*arg == '!') { force = 1; ++arg; }
    while (*arg == ' ') ++arg;

    if (!strcmp(word, "q")) {
        if (modified && !force) msg = "unsaved changes (use :q!)";
        else quit = 1;
    } else if (!strcmp(word, "w")) {
        save_to(arg);
    } else if (!strcmp(word, "wq") || !strcmp(word, "x")) {
        if ((word[0] == 'x' && !modified && !*arg) || save_to(arg)) {
            if (modified && !force) msg = "unsaved changes (use :q!)";
            else quit = 1;
        }
    } else if (!strcmp(word, "e")) {
        if (modified && !force) { msg = "unsaved changes (use :e!)"; return; }
        if (!*arg) arg = filename;
        if (!valid_name(arg)) { msg = "bad file name"; return; }
        {
            static char name[NAME_MAX_LEN + 1];
            strcpy(name, arg);
            if (!fs_load(name)) strcpy(filename, name);
        }
    } else if (n) {
        msg = "unknown command";
    }
}

static void key_cmd(int k)
{
    if (k == K_ESC) { mode = M_NORMAL; return; }
    if (k == K_BS) {
        if (cmdlen) cmdline[--cmdlen] = 0; else mode = M_NORMAL;
        return;
    }
    if (k == '\n') {
        mode = M_NORMAL;
        redraw = R_ALL;
        if (cmd_prompt == ':') run_command();
        else {
            if (cmdlen) strcpy(search, cmdline);
            find_next();
        }
        return;
    }
    if (k < 256 && cmdlen < CMD_MAX) {
        cmdline[cmdlen++] = (char)k;
        cmdline[cmdlen] = 0;
    }
}

/* ---------------------------------------------------------------- insert */

static void key_insert(int k)
{
    unsigned char was_nl;
    switch (k) {
    case K_ESC:
        mode = M_NORMAL;
        u_open = 0;
        if (cur > ed_line_start(cur)) --cur;
        want = cur - ed_line_start(cur);
        return;
    case K_BS:
        if (cur) {
            was_nl = ed_at(cur - 1) == '\n';
            delete_range(--cur, 1);
            if (!was_nl) redraw = R_LINE;
        }
        return;
    case K_LEFT: case K_RIGHT: case K_UP: case K_DOWN:
        /* moving starts a new undo step */
        if (k == K_LEFT) { if (cur > ed_line_start(cur)) --cur; }
        else if (k == K_RIGHT) { if (cur < ed_line_end(cur)) ++cur; }
        else if (k == K_UP)
            cur = column_in(line_up(cur, 1), cur - ed_line_start(cur));
        else
            cur = column_in(line_down(cur, 1), cur - ed_line_start(cur));
        begin_change();
        return;
    default:
        if (k < 256 && insert_char(cur, (char)k)) {
            ++cur;
            if (k != '\n') redraw = R_LINE;
        }
    }
}

/* ---------------------------------------------------------------- normal */

static void reset_pending(void) { count = opcount = 0; op = pending = 0; }

static void key_normal(int k)
{
    unsigned n, i, p;
    unsigned char explicit_n;

    msg = 0;
    if (k == K_ESC) { reset_pending(); return; }

    if (pending == 'r') {
        n = count ? count : 1;
        if (k < 256 && ed_line_end(cur) - cur >= n) {
            begin_change();
            for (i = 0; i < n; ++i) {
                delete_range(cur + i, 1);
                insert_char(cur + i, (char)k);
                if (k == '\n') break;
            }
            cur += (k == '\n') ? 1 : n - 1;
            u_open = 0;
        }
        reset_pending();
        return;
    }

    if (k < 256 && isdigit(k) && (k != '0' || count)) {
        if (count < 1000) count = count * 10 + (k - '0');
        return;
    }

    explicit_n = count || opcount;
    n = (unsigned)(opcount ? opcount : 1);
    if (count) n = (count > 9999u / n) ? 9999u : n * count;

    if (pending == 'g') {
        if (k == 'g') motion('g', n, explicit_n);
        reset_pending();
        goto done;
    }
    if (pending == 'Z') {
        if (k == 'Z') { cmdline[0] = 'x'; cmdline[1] = 0; run_command(); }
        reset_pending();
        return;
    }
    if (k == 'g') { pending = 'g'; return; }

    if (op) {
        if (k == op) linewise(op, cur, line_down(cur, n - 1));
        else motion(k, n, explicit_n);
        reset_pending();
        goto done;
    }

    switch (k) {
    case 'd': case 'c': case 'y':
        op = (char)k; opcount = count; count = 0;
        return;
    case 'r': case 'Z':
        pending = (char)k;
        return;
    case 'i': begin_change(); enter_insert(); break;
    case 'a':
        begin_change(); enter_insert();
        if (ed_at(cur) != '\n') ++cur;
        break;
    case 'I': begin_change(); enter_insert(); cur = first_nonblank(cur); break;
    case 'A': begin_change(); enter_insert(); cur = ed_line_end(cur); break;
    case 'o':
        p = ed_line_end(cur);
        begin_change(); note_first(p);
        if (insert_char(p, '\n')) { cur = p + 1; enter_insert(); }
        break;
    case 'O':
        p = ed_line_start(cur);
        begin_change(); note_first(p);
        if (insert_char(p, '\n')) { cur = p; enter_insert(); }
        break;
    case 'x':
        op = 'd'; motion('l', n, 0); break;
    case 'X':
        op = 'd'; motion('h', n, 0); break;
    case 'D': op = 'd'; motion('$', n, 0); break;
    case 'C': op = 'c'; motion('$', n, 0); break;
    case 'p': put(1, n); break;
    case 'P': put(0, n); break;
    case 'u': undo(); break;
    case 'J':
        begin_change();
        if (n > 1) --n;
        while (n--) {
            p = ed_line_end(cur);
            if (p + 1 >= ed_len()) break;
            delete_range(p, 1);
            while (ed_at(p) == ' ') delete_range(p, 1);
            if (ed_at(p) != '\n' && p && ed_at(p - 1) != '\n') insert_char(p, ' ');
            cur = p;
        }
        u_open = 0;
        break;
    case 'n': find_next(); break;
    case ':': case '/':
        mode = M_CMD; cmd_prompt = (char)k; cmdlen = 0; cmdline[0] = 0;
        break;
    default:
        motion(k, n, explicit_n);
    }
    reset_pending();

done:
    if (mode == M_NORMAL) {
        u_open = 0;
        if (ed_at(cur) == '\n' && cur > ed_line_start(cur)) --cur;
    }
}

void ed_key(int k)
{
    redraw = R_CURSOR;
    if (mode == M_INSERT) key_insert(k);
    else if (mode == M_CMD) {
        key_cmd(k);
        if (mode == M_NORMAL && ed_at(cur) == '\n' && cur > ed_line_start(cur))
            --cur;
    } else key_normal(k);
}

/* ------------------------------------------------------------- load/init */

void ed_load_begin(void)
{
    gap_start = 0;
    gap_end = TEXT_MAX;
    nl_before_gap = 0;
    cur = want = 0;
    u_valid = u_open = 0;
    modified = 0;
    mode = M_NORMAL;
    redraw = R_ALL;
}

unsigned char ed_load_append(const char *p, unsigned n)
{
    unsigned i;
    if (n >= gap_end - gap_start) return 0;   /* leave room for final '\n' */
    for (i = 0; i < n; ++i) {
        text[gap_start++] = p[i];
        if (p[i] == '\n') ++nl_before_gap;
    }
    return 1;
}

void ed_load_end(void)
{
    if (!gap_start || text[gap_start - 1] != '\n') {
        text[gap_start++] = '\n';
        ++nl_before_gap;
    }
}

void ed_init(void)
{
    ed_load_begin();
    ed_load_end();
    reset_pending();
    yank_len = 0;
    quit = 0;
    msg = 0;
    filename[0] = search[0] = 0;
}
