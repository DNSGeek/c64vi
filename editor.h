/* Portable editor core: no C64 dependencies, so it can be tested on a PC. */
#ifndef EDITOR_H
#define EDITOR_H

#ifndef TEXT_MAX
#define TEXT_MAX 24576u
#endif
#define YANK_MAX 4096u
#define UNDO_MAX 4096u
#define NAME_MAX_LEN 16
#define CMD_MAX 38

/* Keys that are not plain characters. The front end translates into these. */
enum { K_ESC = 256, K_BS, K_UP, K_DOWN, K_LEFT, K_RIGHT };
enum { M_NORMAL, M_INSERT, M_CMD };
enum { R_CURSOR, R_LINE, R_ALL };

extern char text[TEXT_MAX];
extern unsigned gap_start, gap_end;   /* the gap is [gap_start, gap_end) */
extern unsigned cur;                  /* logical cursor offset */
extern unsigned char mode, modified, quit, redraw;
extern const char *msg;
extern char cmdline[CMD_MAX + 1];
extern char cmd_prompt;
extern char filename[NAME_MAX_LEN + 1];

void ed_init(void);
void ed_key(int k);
unsigned ed_len(void);
char ed_at(unsigned pos);
unsigned ed_line_start(unsigned pos);
unsigned ed_line_end(unsigned pos);   /* position of the line's '\n' */
unsigned ed_line_number(void);        /* 1-based, of the cursor */

/* Loading: begin, append chunks (0 = out of room), end. */
void ed_load_begin(void);
unsigned char ed_load_append(const char *p, unsigned n);
void ed_load_end(void);

/* Supplied by the front end. Return 0 on success, else set msg. */
unsigned char fs_load(const char *name);
unsigned char fs_save(const char *name);

#endif
