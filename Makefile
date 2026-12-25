# Build trên Linux bằng MinGW-w64: make            -> build/MinhPDF.exe
#                                  make installer  -> dist/MinhPDF-<phiên bản>-Setup.exe
#                                  make test       -> chạy bộ kiểm thử lõi (cần wine, python3 + reportlab)
CXX      := x86_64-w64-mingw32-g++
WINDRES  := x86_64-w64-mingw32-windres
PDFIUM   ?= third_party/pdfium
WINE     ?= wine
VERSION  := $(shell sed -n 's/^\#define MP_VERSION "\(.*\)"/\1/p' src/version.h)
CXXFLAGS := -std=c++20 -Os -municode -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -Wall -ffunction-sections -fdata-sections -I$(PDFIUM)/include $(EXTRA)
LIBS     := $(PDFIUM)/lib/pdfium.dll.lib -lgdiplus -lcomctl32 -lcomdlg32 -lshell32 -lshlwapi -lole32 -loleaut32 -luuid -lsapi -lwinhttp -lbcrypt -luxtheme -ldwmapi -lwindowscodecs -lgdi32
SRC      := main view side ui doc renderer print update
OBJ      := $(SRC:%=build/%.o)

all: build/MinhPDF.exe
build/%.o: src/%.cpp $(wildcard src/*.h) | $(PDFIUM)/include
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c $< -o $@
build/res.o: res/app.rc res/app.ico res/app.manifest src/version.h
	@mkdir -p build
	$(WINDRES) -I res $< $@
build/MinhPDF.exe: $(OBJ) build/res.o
	$(CXX) -municode -mwindows -static -s -Wl,--gc-sections -Wl,--dynamicbase,--nxcompat,--high-entropy-va $^ $(LIBS) -o $@
	cp $(PDFIUM)/bin/pdfium.dll build/
installer: build/MinhPDF.exe
	@mkdir -p dist
	makensis -V2 -DVERSION=$(VERSION) -DPDFIUM=$(abspath $(PDFIUM)) installer/setup.nsi
build/core_test.exe: tests/core_test.cpp build/doc.o
	$(CXX) $(CXXFLAGS) $^ $(PDFIUM)/lib/pdfium.dll.lib -static -lgdi32 -o $@
	cp $(PDFIUM)/bin/pdfium.dll build/
test: build/core_test.exe
	mkdir -p build/tmp && python3 tests/make_samples.py build/samples
	cd build && WINEDEBUG=-all $(WINE) ./core_test.exe tmp samples
third_party/pdfium/include:
	sh tools/get_pdfium.sh
clean:
	rm -rf build dist
.PHONY: all installer test clean
