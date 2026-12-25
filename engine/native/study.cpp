// The proof: 0x979dc makes the light, 0x98420 with its row worker 0xa0480 the picture. Always on the processor, as in the reference.
#include "study.h"
#include "positive.h"
#include "response.h"
#include "rows.h"
#include <cmath>

namespace film {
namespace {
constexpr int longest = 640;

// The dyes an even area gets from this light: every record's own exposure, looked up on a scale of 40 stops from 2^-20 on, then added.
Rgb dyes(const float light[3], float stops, int stock, bool silver) {
    float d[3] = {};
    for (int k = 0; k < (silver ? 1 : 3); k++) {
        const float at = (stops + std::log2(std::max(1e-20f, light[k])) + 20) * 255 / 40, x = at < 0 ? 0 : std::min(at, 255.f);
        const int i = whole(x); const auto *here = response(stock, k) + i, *next = response(stock, k) + std::min(i, 254) + 1;
        for (int c = 0; c < 3; c++) d[c] += std::fma((*next)[c] - (*here)[c], x - (float)i, (*here)[c]);
    }
    return {d[0], d[1], d[2]};
}
}

Field lightOnFilm(const Field &small, int stock) {
    const float longSide = (float)std::max(small.w, small.h), shortSide = (float)std::min(small.w, small.h);     // of a frame of 36 x 24 mm
    return transport(small, profile(stock), std::min(36000 / longSide, 24000 / shortSide), .5f, [] {});
}

Field study(const std::string &raw, const Settings &s) { return lightOnFilm(shrink(loadScene(raw, s.stock != 2, s.cap), longest), s.stock); }

Picture proof(const std::vector<float> &field, const Settings &s) {
    const int w = field.size() < 2 ? 0 : (int)field[0], h = field.size() < 2 ? 0 : (int)field[1];
    if (w < 1 || h < 1 || w > longest || h > longest || field.size() != (size_t)w * h * 3 + 2) throw Error("Invalid preview");
    const Profile &film = profile(s.stock); const Positive print(film, film.lift + s.lift, false); Picture out{w, h, std::vector<uint32_t>((size_t)w * h)};
    eachRow(h, [&](int y, int) {
        for (int x = 0; x < w; x++) {
            const size_t i = (size_t)y * w + x; const Rgb dye = dyes(&field[2 + 3 * i], s.film, s.stock, film.silver), p = print(film.silver ? dye : stained(dye), 0);
            out.px[i] = displayByte(p.r) | displayByte(p.g) << 8 | displayByte(p.b) << 16 | 255u << 24;
        }
    });
    return out;
}
}
