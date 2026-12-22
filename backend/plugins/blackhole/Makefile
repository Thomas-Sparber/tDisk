CC=gcc
CXX=g++
CFLAGS=-c -O3 -Wall -Wextra  -I./include -I../../utils -I../base/include -isystem../../libs/liboauthcpp/include/ -isystem../../libs/jsoncpp/include -Wdouble-promotion -Wuninitialized -fipa-pure-const -Wtrampolines -Wfloat-equal  -Wunsafe-loop-optimizations -Wcast-qual -Wcast-align -Wconversion -Wlogical-op -Wredundant-decls -Wshadow -Wint-to-pointer-cast
CPPFLAGS=-std=c++11 -Weffc++
LDFLAGS=-Wl,-rpath '-Wl,$$ORIGIN' -L. -lplugin-base -lnl-3 -lnl-genl-3 -luring -lpthread
SOURCES=

CPP_SOURCES= \
	src/main.cpp

OBJECTS=$(SOURCES:src/%.c=bin/%.o) $(CPP_SOURCES:src/%.cpp=bin/%.o)
DEPS=$(OBJECTS:bin/%.o=bin/%.d)

all: bin blackhole

-include $(DEPS)

blackhole: $(OBJECTS) libplugin-base.so
	@echo "Linking" $@
	@$(CXX) -o $@ $(OBJECTS) $(LDFLAGS)

bin/%.o: src/%.c
	@echo "Compiling" $<
	@$(CC) -MD $(CFLAGS) -o $@ $<

bin/%.o: src/%.cpp
	@echo "Compiling" $<
	@$(CXX) -MD $(CFLAGS) $(CPPFLAGS) -o $@ $<

bin:
	@mkdir bin

libplugin-base.so:
	@ln -s ../base/$@ .

clean:
	@echo "Cleaning"
	@rm -rf bin/*.o bin/*.d blackhole libplugin-base.so libnl-3.so libnl-3.so.200 libnl-genl-3.so libnl-genl-3.so.200
