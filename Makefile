#
# Makefile for macfan
#
# Origin: macfanctld Mikael Strom, August 2010
#
# macfand
# Aaron Blakely, June 2022

VERSION = 2.0.0
MACCTL_VERSION = 0.1.0
PREFIX = /usr
MANPREFIX = $(PREFIX)/share/man
DOCDIR = $(PREFIX)/share/doc/macfand
LICENSEDIR = $(PREFIX)/share/licenses/macfand
CC = gcc
CFLAGS ?= -g3 -std=gnu99 -Wall -Wextra
CPPFLAGS += -Iinclude
CPPFLAGS += -DMACFAND_VERSION=\"$(VERSION)\"
LDLIBS += -lconfig -lm
WITH_DBUS ?= 1
ifeq ($(WITH_DBUS),1)
CPPFLAGS += -DWITH_DBUS $(shell pkg-config --cflags libsystemd)
LDLIBS += $(shell pkg-config --libs libsystemd)
DBUS_SOURCE = src/dbus_api.c
DBUS_POLICY = data/org.maccontrol.macfand.policy
DBUS_CONFIG = data/org.maccontrol.Macfand1.conf
else
DBUS_SOURCE = src/dbus_stub.c
DBUS_POLICY =
DBUS_CONFIG =
endif
OBJ=build
SRC=src
EXEC=macfand
ETC_DIR = /etc
MACHINES_DIR = $(PREFIX)/share/macfand/machines
SOURCES = $(filter-out $(SRC)/dbus_api.c $(SRC)/dbus_stub.c,$(wildcard $(SRC)/*.c)) $(DBUS_SOURCE)
OBJECTS = $(patsubst $(SRC)/%.c,$(OBJ)/%.o,$(SOURCES))
all: $(EXEC)

$(EXEC): $(OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

# macctl is a separate, optional D-Bus client. It is not part of macfand's
# default build or runtime dependency set.
macctl: cli/macctl.c cli/power_profile.c cli/power_profile.h
	$(CC) $(CPPFLAGS) -DMACCTL_VERSION=\"$(MACCTL_VERSION)\" $(CFLAGS) $(shell pkg-config --cflags libsystemd) $(LDFLAGS) -o $@ cli/macctl.c cli/power_profile.c $(shell pkg-config --libs libsystemd)

# Experimental read-only probe, not installed or linked to control.c.
macsmc-probe: cli/macsmc-probe.c src/applesmc.c src/util.c include/applesmc.h include/config.h
	$(CC) $(CPPFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ cli/macsmc-probe.c src/applesmc.c src/util.c -lm

$(OBJ)/%.o: $(SRC)/%.c | $(OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(OBJ):
	mkdir -p $@


clean:
	rm -rf build macfand macctl macsmc-probe

install:
	mkdir -p $(DESTDIR)$(PREFIX)/bin
	cp macfand $(DESTDIR)$(PREFIX)/bin/
	chmod 755 $(DESTDIR)$(PREFIX)/bin/macfand
	mkdir -p $(DESTDIR)$(MANPREFIX)/man1
	cp macfand.1 $(DESTDIR)$(MANPREFIX)/man1/macfand.1
	chmod 644 $(DESTDIR)$(MANPREFIX)/man1/macfand.1
	mkdir -p $(DESTDIR)$(ETC_DIR)
	if [ ! -e "$(DESTDIR)$(ETC_DIR)/macfand.conf" ] && [ ! -L "$(DESTDIR)$(ETC_DIR)/macfand.conf" ]; then sed 's!/usr/share/macfand/machines!$(MACHINES_DIR)!' macfand.conf > "$(DESTDIR)$(ETC_DIR)/macfand.conf"; chmod 644 "$(DESTDIR)$(ETC_DIR)/macfand.conf"; else echo "Preserving existing $(ETC_DIR)/macfand.conf"; fi
	mkdir -p $(DESTDIR)$(MACHINES_DIR)
	cp -a machines/* $(DESTDIR)$(MACHINES_DIR)
	mkdir -p $(DESTDIR)$(DOCDIR)/docs
	install -m 644 README.md ROADMAP.md CHANGELOG.md $(DESTDIR)$(DOCDIR)/
	for doc in docs/*.md; do install -m 644 "$$doc" $(DESTDIR)$(DOCDIR)/docs/; done
	mkdir -p $(DESTDIR)$(LICENSEDIR)
	install -m 644 LICENSE LICENSE-MIT NOTICE.md $(DESTDIR)$(LICENSEDIR)/
	#cp macfand.service /usr/lib/systemd/system
	mkdir -p $(DESTDIR)$(PREFIX)/lib/systemd/system
	PREFIX=$(PREFIX) sh macfand.service.gen > $(DESTDIR)$(PREFIX)/lib/systemd/system/macfand.service
	if [ -n "$(DBUS_POLICY)" ]; then mkdir -p $(DESTDIR)$(PREFIX)/share/polkit-1/actions; cp $(DBUS_POLICY) $(DESTDIR)$(PREFIX)/share/polkit-1/actions/; chmod 644 $(DESTDIR)$(PREFIX)/share/polkit-1/actions/org.maccontrol.macfand.policy; fi
	if [ -n "$(DBUS_CONFIG)" ]; then mkdir -p $(DESTDIR)$(PREFIX)/share/dbus-1/system.d; cp $(DBUS_CONFIG) $(DESTDIR)$(PREFIX)/share/dbus-1/system.d/; chmod 644 $(DESTDIR)$(PREFIX)/share/dbus-1/system.d/org.maccontrol.Macfand1.conf; fi

	@echo " "
	@echo "Done!"
	@echo " "
	@echo "Config file location: /etc/macfand.conf"
	@echo "Profiles installed to: $(MACHINES_DIR)"
	@echo " "
	@echo "The macfand service was installed but not enabled or started."
	@echo "Review $(DOCDIR)/docs/physical-qualification.md before any hardware activation."

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/macfand
	rm -f $(DESTDIR)$(MANPREFIX)/man1/macfand.1
	rm -f $(DESTDIR)$(PREFIX)/lib/systemd/system/macfand.service
	rm -f $(DESTDIR)$(PREFIX)/share/polkit-1/actions/org.maccontrol.macfand.policy
	rm -f $(DESTDIR)$(PREFIX)/share/dbus-1/system.d/org.maccontrol.Macfand1.conf
	rm -f $(DESTDIR)$(DOCDIR)/README.md $(DESTDIR)$(DOCDIR)/ROADMAP.md $(DESTDIR)$(DOCDIR)/CHANGELOG.md
	rm -f $(DESTDIR)$(DOCDIR)/docs/*.md
	rm -f $(DESTDIR)$(LICENSEDIR)/LICENSE $(DESTDIR)$(LICENSEDIR)/LICENSE-MIT $(DESTDIR)$(LICENSEDIR)/NOTICE.md

install-cli: macctl
	install -Dm755 macctl $(DESTDIR)$(PREFIX)/bin/macctl
	install -Dm644 macctl.1 $(DESTDIR)$(MANPREFIX)/man1/macctl.1

uninstall-cli:
	rm -f $(DESTDIR)$(PREFIX)/bin/macctl
	rm -f $(DESTDIR)$(MANPREFIX)/man1/macctl.1

.PHONY: all clean install uninstall install-cli uninstall-cli
