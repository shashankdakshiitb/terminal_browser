# wb - Terminal Web Browser
# Author: Shashank
#
# Build system — supports plain HTTP and optional HTTPS via OpenSSL

CC      = gcc
CFLAGS  = -std=c11 -Wall -Wextra -Wpedantic -Wshadow -Wformat=2 \
          -O2 -g -D_POSIX_C_SOURCE=200809L -D_DEFAULT_SOURCE
LDFLAGS = -lm

TARGET  = wb
SRCDIR  = src
OBJDIR  = obj
BINDIR  = .

SRCS = $(SRCDIR)/main.c      \
       $(SRCDIR)/browser.c   \
       $(SRCDIR)/http.c      \
       $(SRCDIR)/html.c      \
       $(SRCDIR)/render.c    \
       $(SRCDIR)/input.c     \
       $(SRCDIR)/cookies.c   \
       $(SRCDIR)/bookmarks.c \
       $(SRCDIR)/search.c    \
       $(SRCDIR)/util.c

OBJS = $(SRCS:$(SRCDIR)/%.c=$(OBJDIR)/%.o)

# ─── HTTPS / OpenSSL detection ─────────────────────────────────────────────

OPENSSL_CFLAGS  =
OPENSSL_LDFLAGS =

ifneq ($(shell pkg-config --exists openssl 2>/dev/null && echo yes),)
  OPENSSL_CFLAGS  := $(shell pkg-config --cflags openssl) -DHAVE_OPENSSL
  OPENSSL_LDFLAGS := $(shell pkg-config --libs openssl)
  $(info [wb] OpenSSL found via pkg-config — HTTPS enabled)
else ifneq ($(wildcard /usr/include/openssl/ssl.h),)
  OPENSSL_CFLAGS  := -DHAVE_OPENSSL
  OPENSSL_LDFLAGS := -lssl -lcrypto
  $(info [wb] OpenSSL found in /usr/include — HTTPS enabled)
else
  $(info [wb] OpenSSL NOT found — HTTPS will show a notice; HTTP still works)
endif

CFLAGS  += $(OPENSSL_CFLAGS)
LDFLAGS += $(OPENSSL_LDFLAGS)

# ─── Targets ───────────────────────────────────────────────────────────────

.PHONY: all clean install uninstall help debug release

all: $(BINDIR)/$(TARGET)

debug: CFLAGS += -DDEBUG -Og -fsanitize=address,undefined
debug: LDFLAGS += -fsanitize=address,undefined
debug: all

release: CFLAGS += -O3 -DNDEBUG -march=native
release: all

$(BINDIR)/$(TARGET): $(OBJS)
	@echo "[wb] Linking $@"
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)
	@echo "[wb] Build complete: $(BINDIR)/$(TARGET)"
	@echo "[wb] Run: ./$(TARGET) [URL]"

$(OBJDIR)/%.o: $(SRCDIR)/%.c | $(OBJDIR)
	@echo "[wb] Compiling $<"
	$(CC) $(CFLAGS) -c -o $@ $<

$(OBJDIR):
	mkdir -p $(OBJDIR)

clean:
	@echo "[wb] Cleaning..."
	rm -rf $(OBJDIR) $(BINDIR)/$(TARGET)

INSTALL_PREFIX ?= /usr/local
install: $(BINDIR)/$(TARGET)
	@echo "[wb] Installing to $(INSTALL_PREFIX)/bin/$(TARGET)"
	install -d $(INSTALL_PREFIX)/bin
	install -m 755 $(BINDIR)/$(TARGET) $(INSTALL_PREFIX)/bin/$(TARGET)
	@echo "[wb] Installed. Run: wb"

uninstall:
	@echo "[wb] Removing $(INSTALL_PREFIX)/bin/$(TARGET)"
	rm -f $(INSTALL_PREFIX)/bin/$(TARGET)

help:
	@echo "wb — Terminal Web Browser by Shashank"
	@echo ""
	@echo "Targets:"
	@echo "  make          Build wb (auto-detects OpenSSL)"
	@echo "  make debug    Build with address/UB sanitizers"
	@echo "  make release  Build with max optimization"
	@echo "  make install  Install to $(INSTALL_PREFIX)/bin"
	@echo "  make uninstall Remove from $(INSTALL_PREFIX)/bin"
	@echo "  make clean    Remove build artifacts"
	@echo ""
	@echo "Usage after build:"
	@echo "  ./wb                         Open home screen"
	@echo "  ./wb example.com             Browse a site"
	@echo "  ./wb https://example.com     Browse with HTTPS"
