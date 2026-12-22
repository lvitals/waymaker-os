# Waymaker OS graphical installer (libwings)
# SPDX-License-Identifier: GPL-3.0-or-later

.POSIX:

CC = cc
CFLAGS = -std=c99 -Wall -Wextra -Wpedantic -O2
LIBWINGS_INC ?= ../vendor/waymaker/libwings/include
LIBWINGS_LIB ?= ../vendor/waymaker/libwings

CPPFLAGS = -I$(LIBWINGS_INC) -DWMOS_LOCALE_DIR=\"../locales\"
LDFLAGS =
# libwings.a by name: -lwings would take libwings.so, built beside it, and the installer
# would need the libwings of the system it runs on
LDLIBS = $(LIBWINGS_LIB)/libwings.a -lm -lpthread

SRCS = src/main.c src/app.c src/parts.c src/config.c src/i18n.c src/pages.c src/backend.c src/sysdata.c src/job.c src/json.c src/users.c src/faces.c src/users_page.c src/disks.c src/disk_page.c src/hostname.c src/net.c src/net_page.c src/software.c src/software_page.c src/xkb.c src/keyboard_page.c src/gfx.c src/online.c
OBJS = $(SRCS:.c=.o)
# what the computer has, for wmos-install and the installer's work in the background: no libwings
PROBE_OBJS = src/probe.o src/gfx.o src/online.o src/catalog.o

all: wmos-installer wmos-probe

wmos-installer: $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS) $(LDFLAGS) $(LDLIBS)

wmos-probe: $(PROBE_OBJS)
	$(CC) $(CFLAGS) -o $@ $(PROBE_OBJS) $(LDFLAGS) -lz

src/%.o: src/%.c src/app.h src/parts.h src/config.h src/sysdata.h src/i18n.h src/net.h src/xkb.h src/job.h src/json.h src/users.h src/faces.h src/disks.h src/software.h src/hostname.h src/gfx.h src/online.h src/catalog.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

clean:
	rm -f $(OBJS) $(PROBE_OBJS) wmos-installer wmos-probe test_ui test_net test_disks test_users

check: wmos-installer
	./wmos-installer --dump-config /tmp/wmos-config-selftest.json --lang en
	./wmos-installer --list-langs >/dev/null

TEST_OBJS = src/app.o src/parts.o src/config.o src/i18n.o src/pages.o src/backend.o src/sysdata.o src/job.o src/json.o src/users.o src/faces.o src/users_page.o src/disks.o src/disk_page.o src/hostname.o src/net.o src/net_page.o src/software.o src/software_page.o src/xkb.o src/keyboard_page.o src/gfx.o src/online.o
test_ui: $(TEST_OBJS) wmos-probe ../tests/test_ui.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ ../tests/test_ui.c $(TEST_OBJS) $(LDLIBS)

.PHONY: all clean check

test_net: $(TEST_OBJS) ../tests/test_net.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ ../tests/test_net.c $(TEST_OBJS) $(LDLIBS)

check_net: test_net
	./test_net

.PHONY: check_net

test_disks: $(TEST_OBJS) ../tests/test_disks.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ ../tests/test_disks.c $(TEST_OBJS) $(LDLIBS)

check_disks: test_disks
	./test_disks

.PHONY: check_disks

test_users: $(TEST_OBJS) ../tests/test_users.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ ../tests/test_users.c $(TEST_OBJS) $(LDLIBS)

check_users: test_users
	./test_users

.PHONY: check_users
