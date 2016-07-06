CC=gcc
CXX=g++
CFLAGS=-c -O3 -I../../backend/utils -Wall -Wextra  -Wdouble-promotion -Wuninitialized -fipa-pure-const -Wtrampolines -Wfloat-equal  -Wunsafe-loop-optimizations -Wcast-qual -Wcast-align -Wconversion -Wlogical-op -Wredundant-decls -Wshadow -Wint-to-pointer-cast -Wno-strict-aliasing
CPPFLAGS=-std=c++11 -Weffc++
LDFLAGS=
#-mwindows
SOURCES=

CPP_SOURCES= \
	main.cpp
	

OBJECTS=$(SOURCES:%.c=%.o) $(CPP_SOURCES:%.cpp=%.o)
DEPS=$(OBJECTS:%.o=%.d)

all: launcher

-include $(DEPS)

launcher: $(OBJECTS) icon.res
	@echo "Linking" $@
	@$(CXX) -o $@ $(OBJECTS) icon.res $(LDFLAGS)

%.o: %.c
	@echo "Compiling" $<
	@$(CC) -MD $(CFLAGS) -o $@ $<

%.o: %.cpp
	@echo "Compiling" $<
	@$(CXX) -MD $(CFLAGS) $(CPPFLAGS) -o $@ $<

icon.res: icon.ico icon.rc
	@echo "Creating icon"
	@windres icon.rc -O coff -o icon.res

clean:
	@echo "Cleaning"
	@rm -rf *.o *.d launcher icon.res