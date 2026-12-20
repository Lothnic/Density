// lumen-cli: the 2.0 command line. --version, and batch rendering (1.0 batch.py, cli/batch.cpp)
// once the modules it calls are in the build (LUMEN_CLI_BATCH, see cli/CMakeLists.txt).
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "cli.h"

int main(int argc, char** argv) {
    if (argc == 2 && (!std::strcmp(argv[1], "--version") || !std::strcmp(argv[1], "-V"))) {
        std::printf("lumen-cli %s\n", LUMEN_VERSION);
        return 0;
    }
#ifdef LUMEN_CLI_BATCH
    return runBatch(std::vector<std::string>(argv + 1, argv + argc));
#else
    std::fprintf(stderr, "lumen-cli: this build lacks the modules batch rendering needs (see cli/CMakeLists.txt)\n");
    return 2;
#endif
}
