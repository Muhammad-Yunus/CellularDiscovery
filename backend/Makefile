CC       ?= gcc
CFLAGS   ?= -O2 -Wall -Wextra -Werror -std=gnu11 -pthread -Iinclude
LDFLAGS  ?= -pthread
LDLIBS   ?= -lmicrohttpd -lsqlite3 -lm

# Optional direct librtlsdr detection (falls back to zero-dep /sys/bus/usb/devices check)
HAS_RTLSDR := $(shell pkg-config --exists librtlsdr 2>/dev/null && echo 1 || echo 0)
ifeq ($(HAS_RTLSDR),1)
  CFLAGS += -DHAVE_RTLSDR $(shell pkg-config --cflags librtlsdr)
  LDLIBS += $(shell pkg-config --libs librtlsdr)
endif

TARGET   := cellular_discovery_d
SRCS     := src/main.c src/json_util.c src/db.c src/gps_nmea.c src/rf_source.c src/nr_scanner.c src/sdr_scanner.c src/sys_health.c src/http_server.c
OBJS     := $(SRCS:.c=.o)

PREFIX   ?= /opt/cellular-discovery

.PHONY: all clean install install-www

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $(OBJS) $(LDLIBS)

%.o: %.c include/daemon.h include/rf_source.h include/nr_scanner.h
	$(CC) $(CFLAGS) -c -o $@ $<

install: $(TARGET)
	install -d $(PREFIX)/www $(PREFIX)/data
	install -m 0755 $(TARGET) $(PREFIX)/$(TARGET)
	install -m 0644 cellular_discovery_d.service /etc/systemd/system/cellular_discovery_d.service

install-www:
	install -d $(PREFIX)/www
	rm -rf $(PREFIX)/www/*
	cp -r ../dist/* $(PREFIX)/www/

clean:
	rm -f $(OBJS) $(TARGET)
