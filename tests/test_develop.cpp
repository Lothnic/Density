// core/develop.h, built twice: against the full core and the phone's lite core.
//   test_develop OUT          develops the reference crop with every film and writes the pixels
//   test_develop OUT REF [N]  also compares them with REF: no channel may differ by more than N levels
#include <cstring>
#include <fstream>
#include <iterator>
#include "check.h"
#include "develop.h"

int main(int argc, char** argv) {
    CHECK(argc >= 2);
    const Image crop = loadReference("tests/ref/luts/input").image;
    const int k = 3, w = crop.width * k, h = crop.height * k;  // tiled: room for halation and grain
    std::vector<uint8_t> source(size_t(w) * h * 4, 200);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c)
                source[4 * (size_t(y) * w + x) + c] = uint8_t(crop.data[3 * (size_t(y % crop.height) * crop.width + x % crop.width) + c] * 255 + .5f);

    std::vector<uint8_t> all;
    using Grade = std::map<std::string, double>;
    auto develop = [&](const std::string& film, const Grade& g) {
        auto px = source;
        developRgba(px.data(), w, h, size_t(w) * 4, ".", film, g);
        CHECK(px[3] == 200);  // alpha untouched
        all.insert(all.end(), px.begin(), px.end());
        return px;
    };
    CHECK(develop("", {}) == source);
    const auto stocks = loadStocks(".", "");
    CHECK(stocks.size() == 24);
    for (const Stock& s : stocks)
        CHECK(develop(s.key, {{"Mix", 100}, {"Exposure", 3}, {"Grain", 32}, {"Size", 4}, {"Halation", 30}, {"Bloom", 10}}) != source);
    // The phone's coarse halo at its strongest, with every blur of it wide enough to be coarse.
    CHECK(develop("GOLD_200", {{"Mix", 100}, {"Halation", 100}, {"Broad halo", 100}, {"Gauge", 3}}) != source);
    CHECK(develop("GOLD_200", {{"Renderer", 1}, {"Grain", 32}, {"Size", 4}, {"Halation", 15}}) != source);

    // Refused grades leave the pixels alone.
    auto px = source;
    for (const auto& [film, g] : {std::pair<std::string, Grade>{"NOPE", {}}, {"GOLD_200", {{"Grain", 101}}}, {"", {{"Unknown", 1}}}}) {
        bool threw = false;
        try { developRgba(px.data(), w, h, size_t(w) * 4, ".", film, g); } catch (const std::exception&) { threw = true; }
        CHECK(threw && px == source);
    }
    const auto table = tableRgba(".", "REEL_8");
    CHECK(table.size() == 33 * 1089 * 4 && table[3] == 255);
    all.insert(all.end(), table.begin(), table.end());

    std::ofstream(argv[1], std::ios::binary).write(reinterpret_cast<const char*>(all.data()), std::streamsize(all.size()));
    if (argc > 2) {
        std::ifstream in(argv[2], std::ios::binary);
        const std::vector<char> ref{std::istreambuf_iterator<char>(in), {}};
        CHECK(ref.size() == all.size());
        int worst = 0;
        size_t off = 0;
        for (size_t i = 0; i < all.size(); ++i) {
            const int d = std::abs(int(all[i]) - int(uint8_t(ref[i])));
            worst = std::max(worst, d), off += d > 0;
        }
        std::printf("max difference %d levels, %zu of %zu values differ\n", worst, off, all.size());
        CHECK(worst <= (argc > 3 ? std::atoi(argv[3]) : 0));
    }
    std::puts("PASS develop");
}
