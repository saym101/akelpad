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
CFLAGS = -Os -g0 -Wall -Wno-unused-parameter -I../../Coder/Source -fno-strict-aliasing
LDFLAGS = -shared -static-libgcc -lkernel32 -luser32 -lgdi32 -lcomdlg32 -lcomctl32 -lole32 -loleaut32 -luuid
DEFINES = -D CINTERFACE -D COBJMACROS

all: MdPreview.dll

MdPreview.dll: MdPreview.o MdRender.o
	$(CC) $(CFLAGS) $(DEFINES) MdPreview.o MdRender.o $(LDFLAGS) -o MdPreview.dll
	$(STRIP) --strip-all MdPreview.dll

MdPreview.o:
	$(CC) $(CFLAGS) $(DEFINES) -c -xc MdPreview.c

MdRender.o:
	$(CC) $(CFLAGS) $(DEFINES) -c -xc MdRender.c

clean:
	$(DEL) MdPreview.o
	$(DEL) MdRender.o
