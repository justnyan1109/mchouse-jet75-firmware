# cfgd - cross-platform build (Linux gcc / Windows MinGW-w64)
CC      ?= cc
CFLAGS  ?= -O2 -g -std=gnu99 -Wall -Wextra -Wno-unused-parameter -Ithird_party/lua
LDFLAGS ?=

SRC := src/main.c src/http.c src/json.c src/util.c src/profile.c src/proto.c src/browser.c src/mouse.c src/macros.c src/lua_engine.c
LUA_SRC := $(wildcard third_party/lua/*.c)
ifneq (,$(findstring MINGW,$(shell uname -s 2>/dev/null)))
  SRC += src/hid_win.c src/webview_win.c
  CFLAGS += -DLUA_USE_WINDOWS
  LIBS := -lws2_32 -lsetupapi -lhid -luser32 -lshell32 -lgdi32 -lole32 -lbcrypt -lm
  EXE := .exe
else
  SRC += src/hid_linux.c
  LIBS := -lm -ldl -lpthread
  EXE :=
endif

all: cfgd$(EXE)

cfgd$(EXE): $(SRC) $(LUA_SRC) src/*.h
	$(CC) $(CFLAGS) -o $@ $(SRC) $(LUA_SRC) $(LDFLAGS) $(LIBS)

clean:
	rm -f cfgd cfgd.exe

.PHONY: all clean
