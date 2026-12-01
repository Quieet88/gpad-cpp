# Prefer g++, fall back to c++ (clang and others). Command-line CXX=... wins.
ifeq ($(origin CXX),default)
CXX := $(shell command -v g++ >/dev/null 2>&1 && echo g++ || echo c++)
endif
CXXFLAGS ?= -std=c++20 -O2 -Wall -Wextra -pthread
CPPFLAGS ?=
PREFIX ?= $(HOME)/.local
BINDIR ?= $(PREFIX)/bin
EVDEV_CFLAGS := $(shell pkg-config --cflags libevdev)
EVDEV_LIBS := $(shell pkg-config --libs libevdev)

SRC := $(wildcard src/*.cpp)
OBJ := $(SRC:.cpp=.o)
DEP := $(OBJ:.o=.d)

gpad-cpp: $(OBJ)
	$(CXX) $(CXXFLAGS) -o $@ $(OBJ) $(EVDEV_LIBS)

src/%.o: src/%.cpp
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(EVDEV_CFLAGS) -MMD -MP -c -o $@ $<

install: gpad-cpp
	install -Dm755 gpad-cpp $(DESTDIR)$(BINDIR)/gpad-cpp

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/gpad-cpp

test: gpad-cpp
	sh tests/run.sh

clean:
	rm -f gpad-cpp $(OBJ) $(DEP)

-include $(DEP)

.PHONY: install uninstall test clean
