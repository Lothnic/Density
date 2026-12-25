# The renderer. `make check` also runs the smoke test.
CXX = clang++
B := ../build/native
SHADERS := $(wildcard shaders/*.comp)
SPV := $(SHADERS:shaders/%.comp=$(B)/%.spv.h)
SOURCES := $(wildcard *.cpp)
OBJECTS := $(SOURCES:%.cpp=$(B)/%.o) $(B)/density_films.o $(B)/dng.o
FLAGS := -std=c++20 -O2 -march=x86-64-v3 -ffp-contract=off -fno-math-errno -Wall -I. -I../app -I$(B) $(shell pkg-config --cflags libraw_r)
LIBS := -lvulkan -lz -lpthread -lraw_r
.DELETE_ON_ERROR:
.PHONY: all check
all: $(B)/density-engine
check: all
	python3 ../test_engine.py $(B)/density-engine
$(B)/density-engine: $(OBJECTS)
	$(CXX) $^ -o $@.next $(LIBS)
	mv -f $@.next $@
$(B)/%.o: %.cpp Makefile | $(SPV)
	@mkdir -p $(B)
	$(CXX) $(FLAGS) -MMD -MP -c $< -o $@
$(B)/%.o: ../app/%.cpp Makefile
	@mkdir -p $(B)
	$(CXX) $(FLAGS) -MMD -MP -c $< -o $@
# Variants of one shader: a line `//variant NAME DEFINE...` is not needed; include the shared file and define before it.
$(B)/%.spv.h: shaders/%.comp $(wildcard shaders/*.glsl)
	@mkdir -p $(B)
	glslangValidator -V --target-env vulkan1.0 --vn $*_spv -o $@ $<
-include $(wildcard $(B)/*.d)
