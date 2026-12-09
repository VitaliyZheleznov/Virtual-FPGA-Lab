CC ?= cc
CFLAGS ?= -O2 -g -Wall -Wextra
CPPFLAGS += -I../include/uapi

PROGS := vf_user_app vf_test_unbind

all: $(PROGS)

%: %.c ../include/uapi/vf_pcie_ioctl.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $<

clean:
	rm -f $(PROGS)

.PHONY: all clean
