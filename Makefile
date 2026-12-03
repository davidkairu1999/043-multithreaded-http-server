CC = clang
PYTHON ?= python3
BUILD ?= build
CFLAGS ?= -std=c17 -O2 -g -Wall -Wextra -Wpedantic -Werror
CPPFLAGS = -D_POSIX_C_SOURCE=200809L -Iinclude
LDFLAGS ?=
THREADS = -pthread
SOURCES = src/http.c src/io.c src/pool.c src/server.c src/main.c
HEADERS = include/http.h include/io.h include/pool.h include/server.h

.PHONY: all debug test asan ubsan tsan coverage demo clean
all: $(BUILD)/http-server

$(BUILD):
	mkdir -p $@

$(BUILD)/http-server: $(SOURCES) $(HEADERS) | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(THREADS) $(SOURCES) $(LDFLAGS) -o $@

$(BUILD)/test_http: tests/test_http.c src/http.c include/http.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) tests/test_http.c src/http.c $(LDFLAGS) -o $@

$(BUILD)/test_pool: tests/test_pool.c src/pool.c include/pool.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(THREADS) tests/test_pool.c src/pool.c $(LDFLAGS) -o $@

$(BUILD)/io_faults.o: src/io.c include/io.h include/http.h tests/io_faults.h | $(BUILD)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DP100_IO_FAULT_WRAP -include tests/io_faults.h -c src/io.c -o $@

$(BUILD)/test_io: tests/test_io.c tests/io_faults.c tests/io_faults.h $(BUILD)/io_faults.o src/http.c
	$(CC) $(CPPFLAGS) $(CFLAGS) $(THREADS) tests/test_io.c tests/io_faults.c src/http.c $(BUILD)/io_faults.o $(LDFLAGS) -o $@

debug:
	$(MAKE) BUILD=build/debug CFLAGS='-std=c17 -O0 -g3 -Wall -Wextra -Wpedantic -Werror' all

test: $(BUILD)/http-server $(BUILD)/test_http $(BUILD)/test_pool $(BUILD)/test_io
	$(PYTHON) -c 'import subprocess; [subprocess.run(["$(BUILD)/"+name], check=True, timeout=30) for name in ("test_http","test_pool","test_io")]'
	HTTP_BIN=$(abspath $(BUILD)/http-server) $(PYTHON) -m unittest discover -s tests -p 'test_integration.py' -v

asan:
	$(MAKE) BUILD=build/asan CFLAGS='-std=c17 -O1 -g -Wall -Wextra -Wpedantic -Werror -fno-omit-frame-pointer -fsanitize=address' LDFLAGS=-fsanitize=address test

ubsan:
	$(MAKE) BUILD=build/ubsan CFLAGS='-std=c17 -O1 -g -Wall -Wextra -Wpedantic -Werror -fno-omit-frame-pointer -fsanitize=undefined -fno-sanitize-recover=all' LDFLAGS=-fsanitize=undefined test

tsan:
	$(PYTHON) scripts/tsan.py

coverage:
	$(PYTHON) scripts/coverage.py

demo: all
	HTTP_BIN=$(abspath $(BUILD)/http-server) $(PYTHON) tests/demo.py

clean:
	rm -rf build
