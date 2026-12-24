#include "develop.h"
#include <algorithm>
#include <functional>
#include <stdexcept>
#include "dng.h"
#include "graph.h"

static size_t indexOf(const std::vector<Stock>& stocks, const std::string& key) {
    for (size_t i = 0; i < stocks.size(); ++i)
        if (stocks[i].key == key) return i;
    throw std::invalid_argument("Unknown film " + key);
}

// Checks everything before `source` reads the picture, and writes the pixels only once it is developed.
static void developFrom(const std::function<Image()>& source, uint8_t* pixels, int width, int height, size_t stride,
                        const std::string& films, const std::string& film, const std::map<std::string, double>& grade) {
    if (!pixels || width < 1 || height < 1 || stride < size_t(width) * 4) throw std::invalid_argument("Bad image");
    for (const auto& [key, value] : grade) {
        const Control* c = findControl(key);
        if (!c || key == "Stock" || !(value >= c->min && value <= c->max)) throw std::invalid_argument("Invalid setting " + key);
    }
    const auto stocks = loadStocks(films, "");
    auto numbers = grade;
    if (!film.empty()) numbers["Stock"] = double(indexOf(stocks, film) + 1);
    const Settings s = withStock(Settings(numbers), stocks);
    const Image in = source();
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

void developRgba(uint8_t* pixels, int width, int height, size_t stride, const std::string& films,
                 const std::string& film, const std::map<std::string, double>& grade) {
    developFrom([&] {
        Image in(width, height);
#pragma omp parallel for schedule(guided)
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                for (int c = 0; c < 3; ++c) in.data[3 * (size_t(y) * width + x) + c] = pixels[y * stride + 4 * size_t(x) + c] / 255.f;
        return in;
    }, pixels, width, height, stride, films, film, grade);
}

void developRaw(uint8_t* pixels, int width, int height, size_t stride, const std::string& raw, int orientation, double zoom,
                const std::string& films, const std::string& film, const std::map<std::string, double>& grade) {
    auto rest = grade;
    const auto ev = grade.find("Exposure");
    const double stops = ev == grade.end() ? 0 : ev->second / 10;
    const Control* c = findControl("Exposure");
    if (ev != grade.end() && !(ev->second >= c->min && ev->second <= c->max)) throw std::invalid_argument("Invalid setting Exposure");
    rest.erase("Exposure");
    developFrom([&] {
        const bool turned = orientation >= 5 && orientation <= 8;
        Image in = orient(readDng(raw, zoom, turned ? height : width, turned ? width : height), orientation);
        toneLike(in, pixels, stride, stops);
        return in;
    }, pixels, width, height, stride, films, film, rest);
}

void turnRgba(const uint32_t* pixels, int width, int height, size_t stride, int quarters, uint32_t* out, size_t outStride) {
    if (quarters < 1 || quarters > 3 || width < 1 || height < 1) throw std::invalid_argument("Bad turn");
    const std::ptrdiff_t row = std::ptrdiff_t(stride), w = width, h = height;
    // Where the first pixel comes from, and how far the source moves per step right and down.
    const uint32_t* from = pixels + (quarters == 1 ? (h - 1) * row : quarters == 2 ? (h - 1) * row + w - 1 : w - 1);
    const std::ptrdiff_t right = quarters == 1 ? -row : quarters == 2 ? -1 : row, down = quarters == 1 ? 1 : quarters == 2 ? -row : -1;
    const std::ptrdiff_t W = quarters == 2 ? w : h, H = quarters == 2 ? h : w, tile = 32;  // tiles keep both sides in the cache
#pragma omp parallel for schedule(guided)
    for (std::ptrdiff_t ty = 0; ty < H; ty += tile)
        for (std::ptrdiff_t tx = 0; tx < W; tx += tile)
            for (std::ptrdiff_t y = ty; y < std::min(ty + tile, H); ++y)
                for (std::ptrdiff_t x = tx; x < std::min(tx + tile, W); ++x) out[y * std::ptrdiff_t(outStride) + x] = from[x * right + y * down];
}

std::vector<uint8_t> tableRgba(const std::string& films, const std::string& film) {
    const auto stocks = loadStocks(films, "");
    const Lut t = stockTable(stocks[indexOf(stocks, film)].cube);
    std::vector<uint8_t> out(t.rgb.size() / 3 * 4, 255);
    for (size_t i = 0; i < t.rgb.size(); ++i) out[i / 3 * 4 + i % 3] = uint8_t(t.rgb[i] * 255 + .5f);
    return out;
}
