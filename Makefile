vi.prg: main.c editor.c editor.h
	cl65 -t c64 -Oirs -m vi.map -o $@ main.c editor.c
	rm -f *.o

c64vi.d64: vi.prg
	c1541 -format "c64vi,01" d64 $@ -write vi.prg vi

test:
	cc -g -Wall -fsanitize=address,undefined -o test_host test.c editor.c
	./test_host

run: c64vi.d64
	x64sc -autostart $<

clean:
	rm -f vi.prg vi.map c64vi.d64 test_host *.o

.PHONY: test run clean
