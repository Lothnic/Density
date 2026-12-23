#include "develop.h"
#include <algorithm>
#include <stdexcept>
#include "graph.h"

static size_t indexOf(const std::vector<Stock>& stocks, const std::string& key) {
    for (size_t i = 0; i < stocks.size(); ++i)
        if (stocks[i].key == key) return i;
    throw std::invalid_argument("Unknown film " + key);
}

void developRgba(uint8_t* pixels, int width, int height, size_t stride, const std::string& films,
                 const std::string& film, const std::map<std::string, double>& grade) {
    if (!pixels || width < 1 || height < 1 || stride < size_t(width) * 4) throw std::invalid_argument("Bad image");
    for (const auto& [key, value] : grade) {
        const Control* c = findControl(key);
        if (!c || key == "Stock" || !(value >= c->min && value <= c->max)) throw std::invalid_argument("Invalid setting " + key);
    }
    const auto stocks = loadStocks(films, "");
    auto numbers = grade;
    if (!film.empty()) numbers["Stock"] = double(indexOf(stocks, film) + 1);
    const Settings s = withStock(Settings(numbers), stocks);
    Image in(width, height);
#pragma omp parallel for schedule(guided)
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            for (int c = 0; c < 3; ++c) in.data[3 * (size_t(y) * width + x) + c] = pixels[y * stride + 4 * size_t(x) + c] / 255.f;
    FrameInfo f;
    f.span = std::max(width, height);
    const Image out = Graph().run(in, s, f);
    if (out.width != width || out.height != height) throw std::runtime_error("This setting changes the image size");
#pragma omp parallel for schedule(guided)
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            for (int c = 0; c < 3; ++c)
                pixels[y * stride + 4 * size_t(x) + c] =
                    uint8_t(std::clamp(out.data[3 * (size_t(y) * width + x) + c], 0.f, 1.f) * 255 + .5f);
}

std::vector<uint8_t> tableRgba(const std::string& films, const std::string& film) {
    const auto stocks = loadStocks(films, "");
    const Lut t = stockTable(stocks[indexOf(stocks, film)].cube);
    std::vector<uint8_t> out(t.rgb.size() / 3 * 4, 255);
    for (size_t i = 0; i < t.rgb.size(); ++i) out[i / 3 * 4 + i % 3] = uint8_t(t.rgb[i] * 255 + .5f);
    return out;
}
