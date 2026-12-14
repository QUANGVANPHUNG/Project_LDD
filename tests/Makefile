# Bien dich chuong trinh test (lien ket tinh de chay duoc trong may ao
# du phien ban glibc khac voi may build).
CC      ?= gcc
# -Wno-unused-result: mot so lenh read()/write() chi dung de dua thiet bi
# ve trang thai mong muon, ket qua duoc kiem tra o buoc doc lai phia sau.
CFLAGS  ?= -O2 -g -Wall -Wextra -Werror -Wno-unused-result -pthread
LDFLAGS ?= -static -pthread

BIN := bin
PROGS := $(BIN)/sbtest $(BIN)/sbstress

all: $(PROGS)

$(BIN)/%: %.c common.h | $(BIN)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS)

$(BIN):
	mkdir -p $(BIN)

clean:
	rm -rf $(BIN)

.PHONY: all clean
