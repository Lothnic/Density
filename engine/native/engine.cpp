// The entry points of app/engine.h that develop pictures. The proofs' are in study.cpp.
#include "develop.h"
#include <fcntl.h>
#include <unistd.h>

bool engineLoad() { return true; }          // everything the engine needs is compiled in

Render engineRender(const std::string &raw, const std::string &folder, const Settings &s, const std::function<bool(int)> &progress, const std::function<void(int, int)> &size) {
    Render r = film::develop([&] { return film::loadScene(raw, s.stock < 2, s.cap); }, folder, s, progress, size);
    if (!r.error.empty()) r.error = "java/io/IOException: " + r.error;          // the command line's users know the reference's words
    return r;
}

std::string engineCheckRaw(const std::string &raw, int cap) {
    const int fd = open(raw.c_str(), O_RDONLY); if (fd < 0) return "cannot open the file";
    std::string answer; try { answer = film::checkRaw(fd, cap); } catch (const std::exception &e) { answer = e.what(); }
    close(fd); return answer;
}
