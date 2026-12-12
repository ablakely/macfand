#
# Makefile for macfan
#
# Origin: macfanctld Mikael Strom, August 2010
#
# macfand
# Aaron Blakely, June 2022

VERSION = 1.1.0b
PREFIX = /usr/local
MANPREFIX = $(PREFIX)/share/man
CC = gcc
CFLAGS ?= -g3 -std=gnu99 -Wall -Wextra
CPPFLAGS += -Iinclude
LDLIBS += -lconfig -lm $(shell pkg-config --libs libsystemd)
CPPFLAGS += $(shell pkg-config --cflags libsystemd)
OBJ=build
SRC=src
EXEC=macfand
ETC_DIR = /etc
MACHINES_DIR = $(PREFIX)/share/macfand/machines
SOURCES = $(wildcard $(SRC)/*.c)
OBJECTS = $(patsubst $(SRC)/%.c,$(OBJ)/%.o,$(SOURCES))
all: $(EXEC)

$(EXEC): $(OBJECTS)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(OBJ)/%.o: $(SRC)/%.c | $(OBJ)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(OBJ):
	mkdir -p $@


clean:
	rm -rf build macfand

install:
	mkdir -p $(DESTDIR)$(PREFIX)/bin
	cp macfand $(DESTDIR)$(PREFIX)/bin/
	chmod 755 $(DESTDIR)$(PREFIX)/bin/macfand
	mkdir -p $(DESTDIR)$(MANPREFIX)/man1
	cp macfand.1 $(DESTDIR)$(MANPREFIX)/man1/macfand.1
	chmod 644 $(DESTDIR)$(MANPREFIX)/man1/macfand.1
	install -Dm644 macfand.conf $(DESTDIR)$(ETC_DIR)/macfand.conf
	mkdir -p $(DESTDIR)$(MACHINES_DIR)
	cp -a machines/* $(DESTDIR)$(MACHINES_DIR)
	#cp macfand.service /usr/lib/systemd/system
	PREFIX=$(PREFIX) sh macfand.service.gen > $(DESTDIR)$(PREFIX)/lib/systemd/system/macfand.service

	@echo " "
	@echo "Done!"
	@echo " "
	@echo "Config file location: /etc/macfand.conf"
	@echo "Profiles installed to: $(MACHINES_DIR)"
	@echo " "
	@echo "Be sure to enable macfand with systemd to run on startup. This can be done with:"
	@echo "   sudo systemctl enable --now macfand"

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/macfand
	$(ETC_DIR)/macfan.conf

.PHONY: all clean install uninstall
