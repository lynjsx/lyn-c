# Lyn C: make, make test, make coverage, make check-demos, make clean; with SAN=1 everything is built with sanitizers in build/asan
CC        ?= cc
SDK_INC   := $(shell xcrun --show-sdk-path 2>/dev/null)/usr/include
CFLAGS    := -O2 -std=c11 -Wall -Wextra -Werror=implicit-function-declaration -Wno-unused-parameter -Iinclude -Isrc $(if $(wildcard $(SDK_INC)/sqlite3.h),-I$(SDK_INC),)
LDFLAGS   := -lsqlite3 -lm -lpthread -ldl
CFLAGS    += $(shell echo 'int x;' | $(CC) -Werror -Wno-format-truncation -xc -c -o /dev/null - 2>/dev/null && echo -Wno-format-truncation)

# make SAN=1 ...: the same in build/asan, with AddressSanitizer and UndefinedBehaviorSanitizer
# make coverage (clang): the same in build/cov, and every process notes which lines ran, also one that is stopped
O         := $(if $(SAN),build/asan,$(if $(COV),build/cov,build))
BIN       := $(if $(SAN)$(COV),$(O),bin)
ifdef SAN
SAN_FLAGS := -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=undefined
CFLAGS    := $(filter-out -O2,$(CFLAGS)) $(SAN_FLAGS)
endif
ifdef COV
SAN_FLAGS := -O1 -g -fprofile-instr-generate=$(CURDIR)/build/cov/raw/%4m%c.profraw -fcoverage-mapping $(if $(filter Darwin,$(shell uname -s)),,-mllvm -runtime-counter-relocation=true)
CFLAGS    := $(filter-out -O2,$(CFLAGS)) $(SAN_FLAGS)
endif

C_SRCS    := $(filter-out src/main.c,$(wildcard src/*.c))
C_OBJS    := $(patsubst src/%.c,$(O)/obj/%.o,$(C_SRCS)) $(O)/obj/lyn_runtime_files.o
C_HDRS    := $(wildcard src/*.h include/*.h)
RUNTIME   := $(sort $(shell find runtime/dist runtime/kit runtime/new runtime/make runtime/ui runtime/port -type f ! -name .DS_Store)) include/lyn.h $(wildcard src/*.h)

UNAME_S   := $(shell uname -s)
COMMA     := ,
FORCE_LIB := $(if $(filter Darwin,$(UNAME_S)),-Wl$(COMMA)-force_load$(COMMA)$(O)/liblync.a,-Wl$(COMMA)--whole-archive $(O)/liblync.a -Wl$(COMMA)--no-whole-archive)
EXPORT    := $(if $(filter Darwin,$(UNAME_S)),,-rdynamic)

.PHONY: all clean test coverage check-demos

all: $(BIN)/lync

# The first build: what the machine needs is there, or one sentence says what isn't
$(O)/obj:
	@echo '#include <sqlite3.h>' | $(CC) $(CFLAGS) -E -xc - >/dev/null 2>&1 || { echo "Lyn C needs a C compiler and SQLite's header sqlite3.h. Ubuntu, Debian: sudo apt install build-essential libsqlite3-dev; macOS: xcode-select --install"; exit 1; }
	@mkdir -p $(O)/obj $(BIN)

$(O)/obj/%.o: src/%.c $(C_HDRS) | $(O)/obj
	$(CC) $(CFLAGS) -c $< -o $@

$(O)/embed: tools/embed.c | $(O)/obj
	$(CC) -O2 -std=c11 -Wall -Wextra $< -o $@

$(O)/obj/lyn_runtime_files.c: $(O)/embed $(RUNTIME)
	./$(O)/embed $(RUNTIME) > $@.tmp && mv $@.tmp $@

$(O)/obj/lyn_runtime_files.o: $(O)/obj/lyn_runtime_files.c src/lyn_runtime_files.h
	$(CC) $(CFLAGS) -c $< -o $@

$(O)/liblync.a: $(C_OBJS)
	ar rcs $@ $(C_OBJS)

$(BIN)/lync: src/main.c $(O)/liblync.a $(C_HDRS) | $(O)/obj
	$(CC) $(CFLAGS) $(EXPORT) src/main.c $(FORCE_LIB) $(LDFLAGS) -o $@

$(O)/lyn_core_test: tests/run_core_tests.c $(O)/liblync.a $(C_HDRS) | $(O)/obj
	$(CC) $(CFLAGS) $(EXPORT) $< $(FORCE_LIB) $(LDFLAGS) -o $@

$(O)/lyn_compiler_test: tests/run_compiler_tests.c $(O)/liblync.a $(C_HDRS) | $(O)/obj
	$(CC) $(CFLAGS) $(EXPORT) $< $(FORCE_LIB) $(LDFLAGS) -o $@

$(O)/lyn_broken_test: tests/run_broken_input.c $(O)/liblync.a $(C_HDRS) | $(O)/obj
	$(CC) $(CFLAGS) $(EXPORT) $< $(FORCE_LIB) $(LDFLAGS) -o $@

$(O)/lyn_visitor_test: tests/run_visitor_tests.c $(O)/liblync.a $(C_HDRS) | $(O)/obj
	$(CC) $(CFLAGS) $(EXPORT) $< $(FORCE_LIB) $(LDFLAGS) -o $@

# The headers of the core are for C++, too
$(O)/lyn_headers_test: tests/headers.cc $(O)/liblync.a $(C_HDRS) | $(O)/obj
	$(CXX) -std=c++17 -Wall -Wextra -Wno-unused-parameter -Iinclude -Isrc $(SAN_FLAGS) $(if $(wildcard $(SDK_INC)/sqlite3.h),-I$(SDK_INC),) $< $(FORCE_LIB) $(LDFLAGS) -o $@

# Runs everything, also after a failure, and fails at the end
test: all $(O)/lyn_core_test $(O)/lyn_compiler_test $(O)/lyn_broken_test $(O)/lyn_visitor_test $(O)/lyn_headers_test
	@failed=; \
	for t in $(O)/lyn_headers_test $(O)/lyn_core_test $(O)/lyn_compiler_test $(O)/lyn_visitor_test "$(O)/lyn_broken_test 2000"; do ./$$t || failed="$$failed $$t"; done; \
	for t in $(sort $(wildcard tests/test_*.mjs)); do LYNC="$(CURDIR)/$(BIN)/lync" node $$t || failed="$$failed $$t"; done; \
	if [ -n "$$failed" ]; then echo "FAILED:$$failed"; exit 1; fi; echo "All tests passed"

# All tests with every process noting which lines ran; fails when fewer are reached than tools/coverage.mjs asks for
coverage:
	rm -rf build/cov/raw && mkdir -p build/cov/raw
	$(MAKE) COV=1 test
	node tools/coverage.mjs

check-demos: bin/lync
	./bin/lync check examples/site
	./bin/lync check examples/kanban
	./bin/lync check examples/roster
	./bin/lync check examples/coop

clean:
	rm -rf build bin/lync examples/*/.lyn-cache
