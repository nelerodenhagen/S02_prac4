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

common.o: common.c common.h
	$(CC) $(CFLAGS) -c common.c -o $@

secuencial: secuencial.c common.o common.h
	$(CC) $(CFLAGS) $< common.o -o $@

paralelo prodcons: %: %.c common.o common.h
	$(CC) $(CFLAGS) $(PTHREAD) $< common.o -o $@

debug:
	$(MAKE) clean
	$(MAKE) all CFLAGS="$(CFLAGS) -g"

run: small

small full: all
	./secuencial $(CATALOG) $(if $(filter small,$@),$(SMALL),$(FULL)) > ../results_$@.tsv
	./paralelo $(CATALOG) $(if $(filter small,$@),$(SMALL),$(FULL)) $(H) $(N) > ../results_paralelo_$@.tsv
	./prodcons $(CATALOG) $(if $(filter small,$@),$(SMALL),$(FULL)) $(H) $(N) $(B) > ../results_prodcons_$@.tsv
	diff -u ../results_$@.tsv ../results_paralelo_$@.tsv
	diff -u ../results_$@.tsv ../results_prodcons_$@.tsv

pretty: secuencial
	./secuencial $(CATALOG) $(SMALL) | column -t -s "$$(printf '\t')"

test: all
	@set -e; tmp=$$(mktemp -d); trap 'rm -rf "$$tmp"' EXIT; \
	for data in tests/valid.csv tests/empty.csv; do \
	  ./secuencial tests/catalogo_test.csv "$$data" > "$$tmp/ref"; \
	  ./paralelo tests/catalogo_test.csv "$$data" $(H) $(N) > "$$tmp/par"; \
	  ./prodcons tests/catalogo_test.csv "$$data" $(H) $(N) $(B) > "$$tmp/pc"; \
	  diff -u "$$tmp/ref" "$$tmp/par"; diff -u "$$tmp/ref" "$$tmp/pc"; \
	  echo "PASS: $$data (matching outputs)"; \
	done; \
	for data in tests/invalid*.csv; do \
	  test -f "$$data" || continue; \
	  if ./secuencial tests/catalogo_test.csv "$$data" > "$$tmp/out" 2> "$$tmp/err"; then \
	    echo "Unexpected success: $$data"; exit 1; \
	  fi; \
	  test ! -s "$$tmp/out"; grep -Eq 'Invalid data at line [0-9]+' "$$tmp/err"; \
	  echo "PASS: $$data (rejected)"; \
	done

clean:
	rm -f $(TARGETS) *.o

.PHONY: check verify
check: test
	python3 tests/check.py

verify: small full
	python3 tests/check.py "$(SMALL)" ../results_small.tsv
	python3 tests/check.py "$(FULL)" ../results_full.tsv
