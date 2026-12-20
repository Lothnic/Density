// lumen-cli: the 2.0 command line (1.0 batch.py and grain_meter lands here). Today: --version.
#include <cstdio>
#include <cstring>

int main(int argc, char** argv) {
    if (argc == 2 && (!std::strcmp(argv[1], "--version") || !std::strcmp(argv[1], "-V"))) {
        std::printf("lumen-cli %s\n", LUMEN_VERSION);
        return 0;
    }
    std::fprintf(stderr, "usage: lumen-cli --version\n");
    return 2;
}
