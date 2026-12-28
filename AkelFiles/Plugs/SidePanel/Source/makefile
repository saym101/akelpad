# Make file for build plugin DLL with GCC
ifndef BIT
  BIT = 32
endif
ifndef NIX
  DEL = del
else
  DEL = rm -f
endif
ifeq ($(BIT), 64)
  CC = x86_64-w64-mingw32-g++.exe
  RES = windres.exe
  STRIP = strip.exe
else
  CC = g++.exe
  RES = windres.exe
  STRIP = strip.exe
endif
CFLAGS = -Os -g0 -Wall -Wno-unused-parameter -fno-strict-aliasing -I../../Coder/Source
LDFLAGS = -shared -static-libgcc -lkernel32 -luser32 -lgdi32 -lcomctl32 -lshell32 -lole32 -luuid
all: SidePanel.dll
SidePanel.dll: SidePanel.o
	$(CC) $(CFLAGS) SidePanel.o $(LDFLAGS) -o SidePanel.dll
	$(STRIP) --strip-all SidePanel.dll
SidePanel.o:
	$(CC) $(CFLAGS) -c -xc SidePanel.c
clean:
	$(DEL) SidePanel.o
