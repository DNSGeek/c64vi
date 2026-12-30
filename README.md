# c64vi: a small vi-like editor for the Commodore 64

    make          # vi.prg (needs cc65)
    make run      # disk image, then start it in VICE
    make test     # editor core tests on the host

Esc is the left-arrow key (top left) or RUN/STOP.

Move     h j k l, cursor keys, w b e, 0 ^ $, gg, G, counts
Insert   i a I A o O
Edit     x X r J D C, d/c/y + motion, dd cc yy, p P, u (u again redoes)
Search   /text, n
Files    :e name, :w [name], :q, :q!, :wq, :x, ZZ, :12

Limits: 24 KB of text, 4 KB yank and undo, one undo level, forward
plain-text search only. Files are PETSCII SEQ files. Long lines scroll
sideways. Saving writes vi.tmp first, then renames it over the old file,
so the disk needs room for both.
