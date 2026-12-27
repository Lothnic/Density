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
all: $(B)/density-engine $(B)/density-lab
check: all $(B)/test_tone
	$(B)/test_tone
	python3 ../test_engine.py $(B)/density-engine
$(B)/test_tone: ../test_tone.cpp positive.cpp positive.h film.h rows.h film_data.cpp copper_data.cpp xenon_data.cpp Makefile
	@mkdir -p $(B)
	$(CXX) $(FLAGS) -I.. $< film_data.cpp copper_data.cpp xenon_data.cpp -o $@ -lpthread
$(B)/density-engine: $(OBJECTS)
	$(CXX) $^ -o $@.next $(LIBS)
	mv -f $@.next $@
# Measures and compares renderers: ../lab/README.md
$(B)/density-lab: ../lab/lab.cpp Makefile
	@mkdir -p $(B)
	$(CXX) -std=c++20 -O2 -Wall -DDENSITY_ROOT='"$(abspath ../..)"' $< -o $@.next -lz
	mv -f $@.next $@
# Bit by bit: the light spread on the card against the light in blocks. ../compare/test_light.cpp
.PHONY: light-test
light-test: $(B)/light-test
$(B)/light-test: ../compare/test_light.cpp $(filter-out $(B)/density_films.o,$(OBJECTS))
	$(CXX) $(FLAGS) $^ -o $@ $(LIBS)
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
