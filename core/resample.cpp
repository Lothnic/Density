#include "resample.h"
#include <algorithm>
#include <cmath>

using namespace std;

namespace {

// Pillow and SciPy run their vertical passes on transposed data; so do we.
template <class T>
vector<T> transpose(const vector<T>& in, int w, int h) {
    vector<T> out(in.size());
#pragma omp parallel for schedule(guided)
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            for (int c = 0; c < 3; ++c) out[(size_t(x) * h + y) * 3 + c] = in[(size_t(y) * w + x) * 3 + c];
    return out;
}

double bilinear(double x) {
    x = fabs(x);
    return x < 1 ? 1 - x : 0;
}

double bicubic(double x) {
    const double a = -.5;
    x = fabs(x);
    if (x < 1) return ((a + 2) * x - (a + 3)) * x * x + 1;
    if (x < 2) return (((x - 5) * x + 8) * x - 4) * a;
    return 0;
}

// Pillow precompute_coeffs with box (0, inSize).
struct Coeffs {
    int ksize = 0;
    vector<int> bounds;  // xmin, count per output
    vector<double> k;
};

Coeffs coeffs(int inSize, int outSize, double (*filter)(double), double support) {
    Coeffs c;
    double scale = double(float(inSize)) / outSize, filterscale = max(1., scale);
    support *= filterscale;
    c.ksize = int(ceil(support)) * 2 + 1;
    c.bounds.resize(size_t(outSize) * 2);
    c.k.assign(size_t(outSize) * c.ksize, 0);
    for (int xx = 0; xx < outSize; ++xx) {
        double center = (xx + .5) * scale, ww = 0, ss = 1 / filterscale;
        int xmin = max(0, int(center - support + .5));
        int xmax = min(inSize, int(center + support + .5)) - xmin;
        double* k = &c.k[size_t(xx) * c.ksize];
        for (int x = 0; x < xmax; ++x) ww += k[x] = filter((x + xmin - center + .5) * ss);
        for (int x = 0; x < xmax; ++x)
            if (ww != 0) k[x] /= ww;
        c.bounds[xx * 2] = xmin;
        c.bounds[xx * 2 + 1] = xmax;
    }
    return c;
}

int32_t fixed22(double k) { return k < 0 ? int32_t(-.5 + k * (1 << 22)) : int32_t(.5 + k * (1 << 22)); }

// One horizontal Pillow pass: 8-bit in 22-bit fixed point, float accumulated in double.
vector<uint8_t> pass(const vector<uint8_t>& in, int w, int h, int outW, const Coeffs& c) {
    vector<int32_t> k(c.k.size());
    for (size_t i = 0; i < k.size(); ++i) k[i] = fixed22(c.k[i]);
    vector<uint8_t> out(size_t(outW) * h * 3);
#pragma omp parallel for schedule(guided)
    for (int y = 0; y < h; ++y)
        for (int xx = 0; xx < outW; ++xx)
            for (int ch = 0; ch < 3; ++ch) {
                int32_t ss = 1 << 21;
                const int32_t* kk = &k[size_t(xx) * c.ksize];
                for (int x = 0; x < c.bounds[xx * 2 + 1]; ++x)
                    ss += in[(size_t(y) * w + c.bounds[xx * 2] + x) * 3 + ch] * kk[x];
                out[(size_t(y) * outW + xx) * 3 + ch] = uint8_t(clamp(ss >> 22, 0, 255));
            }
    return out;
}

vector<float> pass(const vector<float>& in, int w, int h, int outW, const Coeffs& c) {
    vector<float> out(size_t(outW) * h * 3);
#pragma omp parallel for schedule(guided)
    for (int y = 0; y < h; ++y)
        for (int xx = 0; xx < outW; ++xx)
            for (int ch = 0; ch < 3; ++ch) {
                double ss = 0;
                const double* kk = &c.k[size_t(xx) * c.ksize];
                for (int x = 0; x < c.bounds[xx * 2 + 1]; ++x)
                    ss += in[(size_t(y) * w + c.bounds[xx * 2] + x) * 3 + ch] * kk[x];
                out[(size_t(y) * outW + xx) * 3 + ch] = float(ss);
            }
    return out;
}

// The same passes down the columns, a whole row at a time: the sums are the transposed ones, without transposing.
vector<uint8_t> passDown(const vector<uint8_t>& in, int w, int outH, const Coeffs& c) {
    vector<uint8_t> out(size_t(w) * outH * 3);
    const int n = 3 * w;
#pragma omp parallel
    {
    vector<int32_t> sum(n);
#pragma omp for schedule(guided)
    for (int y = 0; y < outH; ++y) {
        fill(sum.begin(), sum.end(), 1 << 21);
        for (int t = 0; t < c.bounds[y * 2 + 1]; ++t) {
            const uint8_t* row = &in[size_t(c.bounds[y * 2] + t) * n];
            const int32_t k = fixed22(c.k[size_t(y) * c.ksize + t]);
            for (int i = 0; i < n; ++i) sum[i] += row[i] * k;
        }
        uint8_t* to = &out[size_t(y) * n];
        for (int i = 0; i < n; ++i) to[i] = uint8_t(clamp(sum[i] >> 22, 0, 255));
    }
    }
    return out;
}

vector<float> passDown(const vector<float>& in, int w, int outH, const Coeffs& c) {
    vector<float> out(size_t(w) * outH * 3);
    const int n = 3 * w;
#pragma omp parallel
    {
    vector<double> sum(n);
#pragma omp for schedule(guided)
    for (int y = 0; y < outH; ++y) {
        fill(sum.begin(), sum.end(), 0.);
        for (int t = 0; t < c.bounds[y * 2 + 1]; ++t) {
            const float* row = &in[size_t(c.bounds[y * 2] + t) * n];
            const double k = c.k[size_t(y) * c.ksize + t];
            for (int i = 0; i < n; ++i) sum[i] += row[i] * k;
        }
        for (int i = 0; i < n; ++i) out[size_t(y) * n + i] = float(sum[i]);
    }
    }
    return out;
}

// Pillow ImagingResampleInner: horizontal pass, then vertical, each only when the size changes.
template <class T>
vector<T> resize(vector<T> v, int w, int h, int outW, int outH, double (*filter)(double), double support) {
    if (outW != w) v = pass(v, w, h, outW, coeffs(w, outW, filter, support));
    if (outH != h) v = passDown(v, outW, outH, coeffs(h, outH, filter, support));
    return v;
}

// Pillow ImagingLineBoxBlur8 on one channel of a line, in place.
void boxLine(uint8_t* line, int n, int radius, uint32_t ww, uint32_t fw, vector<uint8_t>& in) {
    in.assign(line, line + n);
    const int last = n - 1, edgeA = min(radius + 1, n), edgeB = max(n - radius - 1, 0);
    uint32_t acc = in[0] * uint32_t(radius + 1);
    for (int x = 0; x < edgeA - 1; ++x) acc += in[x];
    acc += in[last] * uint32_t(radius - edgeA + 1);
    auto step = [&](int x, int sub, int add, int left, int right) {
        acc += in[add] - in[sub];
        uint32_t bulk = acc * ww + (in[left] + in[right]) * fw;
        line[x] = uint8_t((bulk + (1 << 23)) >> 24);
    };
    if (edgeA <= edgeB) {
        for (int x = 0; x < edgeA; ++x) step(x, 0, x + radius, 0, x + radius + 1);
        for (int x = edgeA; x < edgeB; ++x) step(x, x - radius - 1, x + radius, x - radius - 1, x + radius + 1);
        for (int x = edgeB; x <= last; ++x) step(x, x - radius - 1, last, x - radius - 1, last);
    } else {
        for (int x = 0; x < edgeB; ++x) step(x, 0, x + radius, 0, x + radius + 1);
        for (int x = edgeB; x < edgeA; ++x) step(x, 0, last, 0, last);
        for (int x = edgeA; x <= last; ++x) step(x, x - radius - 1, last, x - radius - 1, last);
    }
}

Box boxWeights(float radius) {
    const int r = int(radius);
    const uint32_t ww = uint32_t(float(1 << 24) / (radius * 2 + 1));
    return {r, ww, ((1 << 24) - uint32_t(r * 2 + 1) * ww) / 2};
}

// Pillow ImagingHorizontalBoxBlur, `passes` times on every row.
void boxRows(vector<uint8_t>& v, int w, int h, float radius, int passes) {
    const Box b = boxWeights(radius);  // not a structured binding: the Android NDK's clang 18 crashes on those in OpenMP
#pragma omp parallel
    {
    vector<uint8_t> line(w), scratch;
#pragma omp for schedule(guided)
    for (int y = 0; y < h; ++y)
        for (int c = 0; c < 3; ++c) {
            for (int x = 0; x < w; ++x) line[x] = v[(size_t(y) * w + x) * 3 + c];
            for (int i = 0; i < passes; ++i) boxLine(line.data(), w, b.r, b.ww, b.fw, scratch);
            for (int x = 0; x < w; ++x) v[(size_t(y) * w + x) * 3 + c] = line[x];
        }
    }
}

// Pillow _gaussian_blur_radius, float as in C.
float boxRadius(float radius, int passes) {
    float sigma2 = radius * radius / passes;
    float L = float(sqrt(12.0 * sigma2 + 1.0));
    float l = float(floor((L - 1.0) / 2.0));
    float a = (2 * l + 1) * (l * (l + 1) - 3 * sigma2);
    a /= 6 * (sigma2 - (l + 1) * (l + 1));
    return l + a;
}

// SciPy correlate1d with a symmetric kernel, mode 'nearest', along rows; float32 out.
vector<float> gaussRows(const vector<float>& in, int w, int h, const vector<double>& k) {
    const int r = int(k.size() / 2);
    vector<float> out(in.size());
#pragma omp parallel
    {
    vector<double> line(size_t(w) + 2 * r);
#pragma omp for schedule(guided)
    for (int y = 0; y < h; ++y)
        for (int c = 0; c < 3; ++c) {
            for (int x = -r; x < w + r; ++x) line[x + r] = in[(size_t(y) * w + clamp(x, 0, w - 1)) * 3 + c];
            for (int x = 0; x < w; ++x) {
                const double* p = &line[x + r];
                double t = p[0] * k[r];
                for (int j = 1; j <= r; ++j) t += (p[-j] + p[j]) * k[r + j];
                out[(size_t(y) * w + x) * 3 + c] = float(t);
            }
        }
    }
    return out;
}

}  // namespace

float linear(float v) {
    v = clamp(v, 0.f, 1.f);
    return v <= .04045f ? v / 12.92f : pow((v + .055f) / 1.055f, 2.4f);
}

float display(float v) {
    v = clamp(v, 0.f, 1.f);
    return v <= .0031308f ? v * 12.92f : 1.055f * pow(v, float(1 / 2.4)) - .055f;
}

Bytes toBytes(const Image& x) {
    Bytes b{x.width, x.height, vector<uint8_t>(x.data.size())};
#pragma omp parallel for schedule(guided)
    for (size_t i = 0; i < x.data.size(); ++i) b.data[i] = uint8_t(clamp(x.data[i] * 255.f + .5f, 0.f, 255.f));
    return b;
}

Bytes resizeBicubic(const Bytes& in, int w, int h) {
    return {w, h, resize(in.data, in.width, in.height, w, h, bicubic, 2)};
}

Image resizeBilinear(const Image& in, int w, int h) {
    Image out(w, h);
    out.data = resize(in.data, in.width, in.height, w, h, bilinear, 1);
    return out;
}

vector<float> resizeTable(int in, int out, bool cubic) {
    vector<float> t{1};
    if (in == out) {
        for (int i = 0; i < out; ++i) t.insert(t.end(), {float(i), 1});
        t.insert(t.end(), size_t(out), cubic ? float(1 << 22) : 1.f);
        return t;
    }
    const Coeffs c = cubic ? coeffs(in, out, bicubic, 2) : coeffs(in, out, bilinear, 1);
    t[0] = float(c.ksize);
    for (int b : c.bounds) t.push_back(float(b));
    for (double k : c.k) t.push_back(cubic ? float(fixed22(k)) : float(k));
    return t;
}

Box gaussianBox(float radius) {
    const float r = radius == 0 ? 0 : boxRadius(radius, 3);
    return r == 0 ? Box{-1, 0, 0} : boxWeights(r);
}

Bytes gaussianBlur(const Bytes& in, float radius) {
    Bytes out = in;
    if (radius == 0) return out;  // ImageFilter.GaussianBlur copies
    const float r = boxRadius(radius, 3);
    if (r == 0) return out;
    boxRows(out.data, in.width, in.height, r, 3);
    out.data = transpose(out.data, in.width, in.height);
    boxRows(out.data, in.height, in.width, r, 3);
    out.data = transpose(out.data, in.height, in.width);
    return out;
}

vector<double> gaussKernel(double sigma) {
    const int r = int(4 * sigma + .5);
    vector<double> k(size_t(2 * r + 1));
    double sum = 0;
    for (int i = -r; i <= r; ++i) sum += k[i + r] = exp(-.5 / (sigma * sigma) * double(i * i));
    for (double& v : k) v /= sum;
    return k;
}

Image gaussianFilter(const Image& in, double sigma) {
    if (sigma <= 1e-15) return in;
    const vector<double> k = gaussKernel(sigma);
    Image out = in;
    // SciPy filters axis 0 (columns) first, then axis 1 (rows).
    out.data = transpose(gaussRows(transpose(in.data, in.width, in.height), in.height, in.width, k), in.height, in.width);
    out.data = gaussRows(out.data, in.width, in.height, k);
    return out;
}

double labBlurSize(double sigma, int w, int h, int& sw, int& sh) {
    const double s = max(1., sigma / 3);
    // Python round(): half to even, as nearbyint in the default rounding mode.
    sw = max(1, int(nearbyint(w / s))), sh = max(1, int(nearbyint(h / s)));
    return s;
}

Image labBlur(const Image& x, double sigma) {
    int w, h;
    const double s = labBlurSize(sigma, x.width, x.height, w, h);
    if (s <= 1) return gaussianFilter(x, sigma);
    Image out = resizeBilinear(gaussianFilter(resizeBilinear(x, w, h), sigma / s), x.width, x.height);
    out.luma = x.luma;
    return out;
}
