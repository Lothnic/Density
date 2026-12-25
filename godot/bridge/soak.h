#pragma once
// A film develops tile by tile. This makes one stain of the tiles, that creeps outwards like a fluid: 128 cells along the
// longer side, from 0, dry, to 255, done. It is smooth in space and time and stays inside what is developed. It holds back
// here more than there, so that it never ends as straight as the tiles do.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

namespace bridge {

class Soak {
public:
    int width = 0, height = 0;
    std::vector<uint8_t> cells;

    void start(int filmWidth, int filmHeight, uint32_t film = 0) {  // dry
        const double most = std::max({filmWidth, filmHeight, 1});
        width = std::max(1, int(std::lround(128 * filmWidth / most))), height = std::max(1, int(std::lround(128 * filmHeight / most)));
        across_ = double(width) / std::max(filmWidth, 1), down_ = double(height) / std::max(filmHeight, 1);
        done_.assign(size_t(width) * height, 0.f), goal_ = now_ = done_, cells.assign(done_.size(), 0);
        moving_ = true, fresh_ = false;
        // Waves of 16 to 44 cells, this way and that, other ones for every film.
        late_.assign(done_.size(), .5f);
        std::mt19937 random(film);
        const auto chance = [&] { return random() / 4294967296.; };
        for (int wave = 0; wave < 6; ++wave) {
            const double way = 6.2832 * chance(), k = 6.2832 / (16 + 28 * chance()), x = k * std::cos(way), y = k * std::sin(way), from = 6.2832 * chance();
            for (size_t i = 0; i < late_.size(); ++i) late_[i] += float(.17 * std::sin(x * double(i % width) + y * double(i / width) + from));
        }
        for (float& l : late_) l = std::clamp(l, 0.f, 1.f);
    }
    void add(int x, int y, int w, int h) {  // this tile is developed
        const double x0 = x * across_, x1 = (x + w) * across_, y0 = y * down_, y1 = (y + h) * down_;
        for (int j = int(y0); j < std::min(int(std::ceil(y1)), height); ++j)
            for (int i = int(x0); i < std::min(int(std::ceil(x1)), width); ++i)
                done_[size_t(j) * width + i] += float((std::min(x1, i + 1.) - std::max(x0, double(i))) * (std::min(y1, j + 1.) - std::max(y0, double(j))));
        moving_ = fresh_ = true;
    }
    bool step(double seconds) {  // false: nothing moves
        if (!moving_) return false;
        if (fresh_) spread();
        const float k = float(1 - std::exp(-seconds / .28));
        moving_ = false;
        for (size_t i = 0; i < now_.size(); ++i) {
            now_[i] += k * (goal_[i] - now_[i]);
            moving_ |= std::abs(goal_[i] - now_[i]) > .002f;
            cells[i] = uint8_t(std::lround(255 * now_[i]));
        }
        return true;
    }

private:
    void spread() {
        fresh_ = false;
        // How many cells it is from each one to the next that isn't developed. Past the film's end nothing is missing.
        std::vector<float> far(done_.size());
        for (size_t i = 0; i < far.size(); ++i) far[i] = done_[i] > .999f ? float(width + height) : 0;
        const auto pass = [&](int i, int j, int d) {
            float& f = far[size_t(j) * width + i];
            for (const auto [a, b] : {std::pair{i - d, j}, {i - d, j - d}, {i, j - d}, {i + d, j - d}})
                if (a >= 0 && a < width && b >= 0 && b < height) f = std::min(f, far[size_t(b) * width + a] + 1);
        };
        for (int j = 0; j < height; ++j)
            for (int i = 0; i < width; ++i) pass(i, j, 1);
        for (int j = height; j--;)
            for (int i = width; i--;) pass(i, j, -1);
        // The stain ends four cells before, in places up to eighteen more, but less while there is little of it. It falls
        // off over seven cells, and has come to nothing in the last one that is developed.
        const float back = std::min(18.f, .6f * *std::max_element(far.begin(), far.end()));
        for (size_t i = 0; i < far.size(); ++i) far[i] = far[i] > 4 + back * late_[i];
        sum(far, 1, width, height, width), sum(far, width, height, width, 1);
        for (size_t i = 0; i < far.size(); ++i) goal_[i] = std::max(goal_[i], std::min(far[i] / 49, 1.f));  // what is wet stays wet
    }
    // Each cell with three on either side, for `lines` lines of n cells that lie `step` apart; past the film's end its last cell goes on.
    static void sum(std::vector<float>& of, int step, int n, int lines, int next) {
        std::vector<float> line(static_cast<size_t>(n));
        for (int l = 0; l < lines; ++l) {
            float* const at = &of[size_t(l) * next];
            for (int i = 0; i < n; ++i) line[size_t(i)] = at[i * step];
            for (int i = 0; i < n; ++i)
                for (int d = -3; d <= 3; ++d)
                    if (d) at[i * step] += line[size_t(std::clamp(i + d, 0, n - 1))];
        }
    }
    double across_ = 1, down_ = 1;                // cells per point of the film
    std::vector<float> late_, done_, goal_, now_;  // how much each cell holds back, 0..1; its developed share, where that leads, how far it has come
    bool moving_ = false, fresh_ = false;
};

}  // namespace bridge
