# Make file for build plugin DLL with GCC
# mingw32-make.exe all clean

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
LDFLAGS = -shared -static-libgcc -lkernel32 -luser32 -lgdi32 -lcomctl32

all: YamlCheck.dll

YamlCheck.dll: YamlCheck.o
	$(CC) $(CFLAGS) YamlCheck.o $(LDFLAGS) -o YamlCheck.dll
	$(STRIP) --strip-all YamlCheck.dll

YamlCheck.o:
	$(CC) $(CFLAGS) -c -xc YamlCheck.c

clean:
	$(DEL) YamlCheck.o
