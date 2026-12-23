// The phone's develop call, timed on the phone (or here): mobile/modules/lumen-core/check_arm.sh builds it.
//   adb push build/arm64/phonebench Kodak… /data/local/tmp; phonebench FILMS_DIR [WIDTH HEIGHT]
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <vector>
#include "develop.h"
#include "image.h"

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const int w = argc > 2 ? std::atoi(argv[2]) : 2592, h = argc > 3 ? std::atoi(argv[3]) : 1944;
    std::vector<uint8_t> photo(size_t(w) * h * 4, 255);
    for (int y = 0; y < h; ++y)  // smooth shading with bright spots, some texture
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) {
                const double spot = std::exp(-(std::pow((x % 900) - 450., 2) + std::pow((y % 700) - 350., 2)) / 3000.);
                photo[4 * (size_t(y) * w + x) + c] = uint8_t(std::min(255., 40 + 90. * x / w + 60. * y / h + (x * 7 + y * 13 + c * 5) % 9 + 200 * spot));
            }
    setupRendering();
    const auto run = [&](const char* what, const std::string& film, const std::map<std::string, double>& grade) {
        std::vector<double> ms;
        uint64_t sum = 0;
        for (int i = 0; i < 5; ++i) {
            auto px = photo;
            const auto t = std::chrono::steady_clock::now();
            developRgba(px.data(), w, h, size_t(w) * 4, argv[1], film, grade);
            ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
            sum = 14695981039346656037u;
            for (uint8_t v : px) sum = (sum ^ v) * 1099511628211u;
        }
        std::printf("%-28s first %7.1f", what, ms[0]);
        std::sort(ms.begin(), ms.end());
        std::printf("  p50 %7.1f ms  pixels %016llx\n", ms[2], static_cast<unsigned long long>(sum));
    };
    {
        const auto t = std::chrono::steady_clock::now();
        for (const Stock& s : loadStocks(argv[1], "")) tableRgba(argv[1], s.key);
        std::printf("24 film tables read %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
    }
    std::printf("%d x %d\n", w, h);
    for (int i = 0; i < 3; ++i) {
        std::vector<uint32_t> out(size_t(w) * h);
        const auto t = std::chrono::steady_clock::now();
        turnRgba(reinterpret_cast<const uint32_t*>(photo.data()), w, h, size_t(w), 1, out.data(), size_t(h));
        std::printf("quarter turn %.1f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
    }
    run("film, grain, halo", "GOLD_200", {{"Mix", 100}, {"Grain", 32}, {"Size", 2}, {"Halation", 15}, {"Bloom", 0}});
    run("film, grain, halo, exposure", "GOLD_200", {{"Mix", 100}, {"Exposure", 3}, {"Grain", 32}, {"Size", 2}, {"Halation", 15}, {"Bloom", 10}});
    run("film only", "GOLD_200", {{"Mix", 100}, {"Grain", 0}, {"Halation", 0}});
}
