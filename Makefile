# RTScope - QNX SDP 8.0 build
#
# Requires a QNX SDP 8.0 environment:
#   Linux/macOS-less host: source ~/qnx800/qnxsdp-env.sh
#   Windows host:         open the QNX SDP command prompt (sets QNX_HOST/QNX_TARGET)
#
# Targets:
#   make                    build rtscope + rtscope-ctl for $(ARCH)
#   make ARCH=aarch64le     build for Raspberry Pi 5
#   make deploy TARGET=root@10.0.2.15
#
# Note: QNX pthreads live in libc, there is no -lpthread on QNX. Do not add it.

ARCH   ?= x86_64
CC      = qcc -Vgcc_nto$(ARCH)
CFLAGS ?= -g -O2 -Wall -Wextra -D_QNX_SOURCE
LDLIBS  = -lsocket -lm

SRCS = src/main.c src/resmgr.c src/control.c src/stats.c src/stress.c \
       src/commands.c src/telemetry.c
OBJS = $(SRCS:.c=.o)

TARGET ?= root@localhost

all: rtscope rtscope-ctl

rtscope: $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS) $(LDLIBS)

src/%.o: src/%.c src/rtscope.h
	$(CC) $(CFLAGS) -c $< -o $@

rtscope-ctl: src/rtscope-ctl.c src/rtscope.h
	$(CC) $(CFLAGS) -o $@ src/rtscope-ctl.c $(LDLIBS)

deploy: all
	scp -O rtscope rtscope-ctl $(TARGET):/tmp/

clean:
	rm -f $(OBJS) rtscope rtscope-ctl

.PHONY: all clean deploy
