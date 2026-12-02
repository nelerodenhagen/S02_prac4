
CC = gcc
CFLAGS = -Wall -Wextra -O2 -g

TARGET = secuencial

CATALOG = ../catalogo.csv
SMALL = ../XVPCA_small.csv
FULL = ../XVPCA.csv

.PHONY: all clean run small full pretty test

all: $(TARGET)

$(TARGET): secuencial.c
	$(CC) $(CFLAGS) secuencial.c -o $(TARGET)

run: small

small: $(TARGET)
	./$(TARGET) $(CATALOG) $(SMALL) > ../results_small.tsv

full: $(TARGET)
	./$(TARGET) $(CATALOG) $(FULL) > ../results_full.tsv

pretty: $(TARGET)
	./$(TARGET) $(CATALOG) $(SMALL) | column -t

test: $(TARGET)
	./$(TARGET) tests/catalogo_test.csv tests/valid.csv

clean:
	rm -f $(TARGET)
