# sh4hc, a small HolyC for SH4.    make SH4CC_DIR=/path/to/sh4cc
SH4CC_DIR = ../sh4cc
CC = cc
SH4CC = $(SH4CC_DIR)/sh4cc
SHLINK = $(SH4CC_DIR)/shlink
SIM = $(SH4CC_DIR)/build/sh4sim
SRC = lex parse gen main rt f64 table
WARN = -Wall -Wno-multichar -Wno-char-subscripts -Wno-pointer-to-int-cast -Wno-int-to-pointer-cast \
       -Wno-builtin-declaration-mismatch -Wno-parentheses -Wno-misleading-indentation -Wno-int-in-bool-context

all: sh4hc obj/sh4hc.bin obj/hcrt.a holyc.hh3
# on the PC: only sh4hc -c
sh4hc: $(SRC:%=src/%.c) src/unix.c src/hc.h
	$(CC) -O2 $(WARN) -o $@ $(SRC:%=src/%.c) src/unix.c
obj/%.o: src/%.c src/hc.h
	@mkdir -p obj
	$(SH4CC) $< -o $@
obj/softfp.o: $(SH4CC_DIR)/rt/softfp.c
	@mkdir -p obj
	$(SH4CC) $< -o $@
obj/int64.o: $(SH4CC_DIR)/rt/int64.c
	@mkdir -p obj
	$(SH4CC) $< -o $@
obj/simrt.o: $(SH4CC_DIR)/test/simrt.c
	@mkdir -p obj
	$(SH4CC) $< -o $@
# on the SH4 simulator: everything
$(SIM):
	$(MAKE) -C $(SH4CC_DIR) build/sh4sim
obj/sh4hc.bin: obj/simrt.o $(SRC:%=obj/%.o) obj/unix.o obj/int64.o obj/softfp.o
	$(SHLINK) -f bin -e _sim_start -o $@ $^
# what programs made with -c are linked with
obj/hcrt.a: obj/start.o obj/rt.o obj/f64.o obj/int64.o obj/softfp.o
	$(SHLINK) -f lib -o $@ $^
check: all $(SIM)
	python3 test/check.py $(SH4CC_DIR)
clean:
	rm -rf obj sh4hc holyc.hh3
.PHONY: all check clean

# the module for cITRON: needs the directory of nichestack-sh4 for citron_api.h
CITRON = ../nichestack-sh4
obj/net-table.o: src/table.c src/hc.h
	$(SH4CC) -DHC_NET $< -o $@
obj/net-gen.o: src/gen.c src/hc.h
	$(SH4CC) -DHC_NET $< -o $@
obj/citron.o: src/citron.c src/hc.h $(CITRON)/sh4/h/citron_api.h
	$(SH4CC) -I$(CITRON)/sh4/h $< -o $@
holyc.hh3: $(filter-out obj/table.o obj/gen.o,$(SRC:%=obj/%.o)) obj/net-table.o obj/net-gen.o obj/citron.o obj/int64.o obj/softfp.o
	$(SHLINK) -f elf -base 0x8cc80000 -e __start -o $@ $^
