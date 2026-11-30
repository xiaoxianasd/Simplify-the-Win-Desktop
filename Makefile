CXX      := g++
WINDRES  := windres
TARGET   := build/DeskDrawer.exe

SRCS     := src/main.cpp \
            src/win_compat.cpp \
            src/desktop_store.cpp \
            src/renderer.cpp \
            src/app_controller.cpp

OBJS     := $(patsubst src/%.cpp,build/%.o,$(SRCS)) build/resource.o

CXXFLAGS := -std=c++17 -DUNICODE -D_UNICODE \
            -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DNTDDI_VERSION=0x0A000000 \
            -Os -s -Wall -Wextra -ffunction-sections -fdata-sections

LDFLAGS  := -municode -mwindows -s -Wl,--gc-sections \
            -static-libgcc -static-libstdc++ \
            -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic \
            -lgdiplus -ldwmapi -lshell32 -lole32 -lshlwapi \
            -lcomctl32 -lcomdlg32 -lpsapi -luuid -lgdi32 -luser32 -ladvapi32 -lwinmm

.PHONY: all clean

all: $(TARGET)

build:
	@if not exist build mkdir build

$(TARGET): $(OBJS)
	$(CXX) -o $@ $(OBJS) $(LDFLAGS)

build/%.o: src/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/resource.o: resources/resource.rc resources/app.manifest | build
	$(WINDRES) --preprocessor="gcc -E -xc -DRC_INVOKED" -I resources -i $< -o $@

clean:
	@if exist build rmdir /s /q build
