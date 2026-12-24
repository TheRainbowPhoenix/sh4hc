# sh4hc: a small HolyC for SH4

A HolyC compiler in C, compiled by sh4cc: JIT, prompt and ahead-of-time objects, all for the glorious SuperH 4.

```
    make                                 # sh4cc and nichestack-sh4 next to it, or SH4CC_DIR=... CITRON=...
    ../sh4cc/build/sh4sim obj/sh4hc.bin                     # the prompt, on the SH4 simulator
    ../sh4cc/build/sh4sim obj/sh4hc.bin samples/Tour.HC     # JIT a file
    ./sh4hc -c x.HC -o x.o                                  # AOT, on the PC (or on the SH4: same object)
    ../sh4cc/shlink -f bin -e _sim_start -o x.bin obj/simrt.o x.o obj/hcrt.a
    make check
```

Warning: the output `holyc.hh3` is a cITRON hh3, not a real hh3. upload it by FTP, connect to TCP port 7777 and have fun.

## Language
Top-level statements run as they are read. `"text %d\n", x;` prints. `Fun;` calls. Default arguments anywhere,
`argc`/`argv`, `5 < i < 10`, `case 1...3:`, `case:`, `start:`/`end:` in switch, `switch [i]`, `x.u8[2]`, `x(I64)`,
`` ` `` for power, `^^`, 'ABCDEFGH', classes that inherit, unions, function pointers, `try`/`catch`/`throw`,
`#ifjit`/`#ifaot`, nested comments, `$FG,4$` colours. Shifts bind tighter than `*`, and `&` `^` `|` tighter
than `+`, as in TempleOS. At the prompt: `Uf("Name");` unassembles, `Who;` lists, `MemRep;` counts.

## Different from TempleOS
* Pointers are 4 bytes; members are aligned to at most 4; memory is big-endian (`x.u8[0]` still is the lowest byte).
* `x(F64)` and `x(I64)` convert between numbers, except on `argv[i]`. TempleOS keeps the bits.
* A caught exception is handled; `Fs->catch_except` is ignored.
* Not there: `asm {}`, `#exe {}`, class meta data, `lastclass`, classes by value as arguments, DolDoc beyond colours.
* F64 is IEEE double in software; + - * / and text are rounded right, Sin, Exp, Ln, Pow are series.
* An endless loop that never prints holds the module until reset.