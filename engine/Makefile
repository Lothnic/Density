# Linux x86-64-v3. GNU Make 4.3+ groups the outputs of a single translation.
CXX = clang++
OBJDUMP ?= $(shell command -v llvm-objdump-18 || command -v llvm-objdump)
B := build
LIB := vendor/libfilm.so
GEN := $(B)/gen
PARTS := $(addprefix $(GEN)/part,$(addsuffix .cpp,$(shell seq -w 0 23)))
TRANSLATED := $(PARTS) $(GEN)/table.cpp
HEADERS := $(GEN)/functions.h $(GEN)/import_wrappers.h
SOURCES := runtime/android.cpp runtime/host.cpp runtime/vulkan.cpp app/density_films.cpp app/dng.cpp
OBJECTS := $(TRANSLATED:.cpp=.o) $(addprefix $(B)/,$(SOURCES:.cpp=.o))
FLAGS := -std=c++20 -O2 -march=x86-64-v3 -ffp-contract=off -fno-strict-aliasing -fwrapv -fno-math-errno \
         -Iruntime -Iapp -I$(GEN) $(shell pkg-config --cflags libraw_r)
.DELETE_ON_ERROR:
.PHONY: all check
all: $(B)/density-engine

$(B)/film.dis: $(LIB) Makefile
	@mkdir -p $(B)
	@echo "f3001eba73829e5707460e72c5e9c112a043fc2c4fec310372b3c1beae200225  $(LIB)" | sha256sum -c -
	@test -n "$(OBJDUMP)" || { echo "Set OBJDUMP to the path of llvm-objdump-18"; exit 1; }
	$(OBJDUMP) -d -M no-aliases --no-print-imm-hex $< > $@

$(TRANSLATED) $(HEADERS) &: $(B)/film.dis $(wildcard recompiler/*.py)
	python3 -B recompiler/translate.py $(LIB) $(B)/film.dis $(GEN) $(words $(PARTS))

$(GEN)/%.o: $(GEN)/%.cpp Makefile | $(HEADERS)
	$(CXX) $(FLAGS) -Wno-parentheses-equality -MMD -MP -c $< -o $@

$(B)/%.o: %.cpp Makefile | $(HEADERS)
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) -MMD -MP -c $< -o $@

$(B)/image.o: runtime/image.S $(LIB)
	@mkdir -p $(@D)
	$(CXX) -c $< -o $@

$(B)/density-engine: $(OBJECTS) $(B)/image.o
	$(CXX) -rdynamic $^ -o $@.next -lvulkan -lz -lpthread -lraw_r
	mv -f $@.next $@

check: all
	python3 test_engine.py $(B)/density-engine

-include $(OBJECTS:.o=.d)
