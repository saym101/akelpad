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

all: XmlTree.dll

XmlTree.dll: XmlTree.o
	$(CC) $(CFLAGS) XmlTree.o $(LDFLAGS) -o XmlTree.dll
	$(STRIP) --strip-all XmlTree.dll

XmlTree.o:
	$(CC) $(CFLAGS) -c -xc XmlTree.c

clean:
	$(DEL) XmlTree.o
