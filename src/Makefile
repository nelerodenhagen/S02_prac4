CC = gcc
CFLAGS = -Wall -Wextra -O2 -std=gnu11
PTHREAD = -pthread

TARGETS = secuencial paralelo prodcons

CATALOG = ../catalogo.csv
SMALL = ../XVPCA_small.csv
FULL = ../XVPCA.csv

H = 2
N = 100
B = 4

.PHONY: all debug clean run small full pretty test

all: $(TARGETS)

secuencial: secuencial.c
	$(CC) $(CFLAGS) secuencial.c -o secuencial

paralelo: paralelo.c
	$(CC) $(CFLAGS) $(PTHREAD) paralelo.c -o paralelo

prodcons: prodcons.c
	$(CC) $(CFLAGS) $(PTHREAD) prodcons.c -o prodcons

debug:
	$(MAKE) clean
	$(MAKE) all CFLAGS="$(CFLAGS) -g"

run: small

small: all
	./secuencial $(CATALOG) $(SMALL) > ../results_small.tsv
	./paralelo $(CATALOG) $(SMALL) $(H) $(N) > ../results_paralelo_small.tsv
	./prodcons $(CATALOG) $(SMALL) $(H) $(N) $(B) > ../results_prodcons_small.tsv

full: all
	./secuencial $(CATALOG) $(FULL) > ../results_full.tsv
	./paralelo $(CATALOG) $(FULL) $(H) $(N) > ../results_paralelo_full.tsv
	./prodcons $(CATALOG) $(FULL) $(H) $(N) $(B) > ../results_prodcons_full.tsv

pretty: secuencial
	./secuencial $(CATALOG) $(SMALL) | column -t -s "$$(printf '\t')"

test: all
	./secuencial tests/catalogo_test.csv tests/valid.csv
	./paralelo tests/catalogo_test.csv tests/valid.csv $(H) $(N)
	./prodcons tests/catalogo_test.csv tests/valid.csv $(H) $(N) $(B)

clean:
	rm -f $(TARGETS) *.o