/* Host tests for the editor core: make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "editor.h"

static char disk[TEXT_MAX * 2];
unsigned char fs_save(const char *name)
{
    unsigned i, n = ed_len();
    (void)name;
    for (i = 0; i < n; ++i) disk[i] = ed_at(i);
    disk[n] = 0;
    return 0;
}
unsigned char fs_load(const char *name)
{
    (void)name;
    ed_load_begin();
    ed_load_append(disk, strlen(disk));
    ed_load_end();
    return 0;
}

/* In key strings, \033 is Esc and \010 is backspace. */
static void keys(const char *k)
{
    for (; *k; ++k)
        ed_key(*k == '\033' ? K_ESC : *k == '\010' ? K_BS : (unsigned char)*k);
}

static char *contents(void)
{
    static char b[TEXT_MAX + 1];
    unsigned i, n = ed_len();
    for (i = 0; i < n; ++i) b[i] = ed_at(i);
    b[n] = 0;
    return b;
}

static int fails, total;
static void check(const char *start, const char *k, const char *want)
{
    ed_init();
    ed_load_begin();
    ed_load_append(start, strlen(start));
    ed_load_end();
    keys(k);
    ++total;
    if (strcmp(contents(), want)) {
        ++fails;
        printf("FAIL keys=[%s] on [%s]\n  got  [%s]\n  want [%s]\n",
               k, start, contents(), want);
    }
}

#define T "one two\nthree four\nfive\n"

static void fuzz(void)
{
    static const char set[] = "hjklwbe0$^gGdcyiIaAoOxXDCpPurJZn:/ 123\n\n\033\033\010.q!ab";
    unsigned run, i, p, nl;
    for (run = 0; run < 3000; ++run) {
        ed_init();
        ed_load_begin(); ed_load_append(T, strlen(T)); ed_load_end();
        srand(run);
        for (i = 0; i < 600; ++i) {
            int c = (unsigned char)set[rand() % (sizeof set - 1)];
            ed_key(c == 27 ? K_ESC : c == 8 ? K_BS : c);
            quit = 0;
            if (!ed_len() || cur >= ed_len() + (mode == M_INSERT) ||
                ed_at(ed_len() - 1) != '\n') {
                printf("FAIL invariant: seed %u step %u cur %u len %u\n",
                       run, i, cur, ed_len());
                exit(1);
            }
            for (p = 0, nl = 1; p < cur; ++p) nl += ed_at(p) == '\n';
            if (nl != ed_line_number()) {
                printf("FAIL line number: seed %u step %u\n", run, i);
                exit(1);
            }
        }
    }
}

int main(void)
{
    check("", "ihello\033", "hello\n");
    check(T, "x", "ne two\nthree four\nfive\n");
    check(T, "dw", "two\nthree four\nfive\n");
    check(T, "wdw", "one \nthree four\nfive\n");
    check(T, "2dw", "\nthree four\nfive\n");
    check(T, "de", " two\nthree four\nfive\n");
    check(T, "cwuno\033", "uno two\nthree four\nfive\n");
    check(T, "d$", "\nthree four\nfive\n");
    check(T, "wD", "one \nthree four\nfive\n");
    check(T, "dd", "three four\nfive\n");
    check(T, "2dd", "five\n");
    check(T, "Gdd", "one two\nthree four\n");
    check(T, "dj", "five\n");
    check(T, "Gdj", T);
    check(T, "dG", "\n");
    check(T, "Gdgg", "\n");
    check(T, "ccnew\033", "new\nthree four\nfive\n");
    check(T, "yyp", "one two\none two\nthree four\nfive\n");
    check(T, "ddp", "three four\none two\nfive\n");
    check(T, "GyyggP", "five\none two\nthree four\nfive\n");
    check(T, "xp", "noe two\nthree four\nfive\n");
    check(T, "ywP", "one one two\nthree four\nfive\n");
    check(T, "J", "one two three four\nfive\n");
    check(T, "3J", "one two three four five\n");
    check(T, "rX", "Xne two\nthree four\nfive\n");
    check(T, "oab\033", "one two\nab\nthree four\nfive\n");
    check(T, "Oab\033", "ab\none two\nthree four\nfive\n");
    check(T, "A!\033", "one two!\nthree four\nfive\n");
    check(T, "jI>\033", "one two\n>three four\nfive\n");
    check(T, "wbx", "ne two\nthree four\nfive\n");
    check(T, "2Gx", "one two\nhree four\nfive\n");
    check(T, "ddu", T);
    check(T, "dduu", "three four\nfive\n");
    check(T, "cwuno\033u", T);
    check(T, "A\010\010\010x\033u", T);
    check(T, "3Ju", T);
    check(T, "rXu", T);
    check(T, "yyppu", "one two\none two\nthree four\nfive\n");
    check(T, "/four\nx", "one two\nthree our\nfive\n");
    check(T, "/e\nnx", "one two\nthre four\nfive\n");
    check(T, ":2\nx", "one two\nhree four\nfive\n");
    check(T, "dd:w a\ndd:e! a\n", "three four\nfive\n");
    check("a\n\n", "jdw", "a\n");
    check(T, "2wd9w", "one two\n\n");
    check(T, "jdwu", T);
    check(T, "3Juu", "one two three four five\n");
    check(T, "ywjp", "one two\ntone hree four\nfive\n");
    check("a\n\n", "jcwb\033", "a\nb\n");
    fuzz();
    printf("%d/%d tests passed, fuzz done\n", total - fails, total);
    return fails != 0;
}
