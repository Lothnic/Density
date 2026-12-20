#pragma once
// 3D tables and the film stock registry, ported from 1.0 lutio.py, stocks.py and userstocks.py.
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "image.h"
#include "settings.h"

// Normalized display sRGB table, rows in .cube order (red fastest): rgb[3*(r + n*(g + n*b))].
struct Lut {
    int edge = 0;
    std::vector<float> rgb;
};

// 1.0 lutio.load: a .cube or a square Hald PNG/TIFF (OpenImageIO), with the same limits, checks
// and messages. Throws std::invalid_argument.
Lut loadLut(const std::string& path);

// 1.0 stocks.sample: trilinear lookup of the input clipped to 0-1, same arithmetic order.
Image sampleLut(const Lut& t, const Image& in);

// One entry of 1.0 stocks.profiles. Built-ins come from the stocks/catalogue tables; user profiles
// from userstocks.describe. cube: the table, a .cube for built-ins, <dir>/<key>.rgb for user profiles.
struct Stock {
    std::string key, name, category, cube;
    int iso = 200;
    bool bw = false, custom = false;
    double grain = 1, radius = 80, strength = 0, bloom = 0;
    double halation[3] = {1, .35, .12};
    std::string kind, source, status = "Experimental", reference = "none";
};

// userstocks.location: LUMEN_PROFILE_DIR, else <data dir>/LumenDesk/films.
std::string profileDir();
// portable.data_dir: %LOCALAPPDATA% (or %APPDATA%), ~/Library/Application Support, or XDG_DATA_HOME/~/.local/share.
std::string dataDir();

// Python parity pieces, shared with api/formats: strict UTF-8 decode, str.isprintable,
// repr() of a float and a json.dumps string (ensure_ascii), as 1.0 writes them.
bool utf8(std::string_view s, std::u32string* out = nullptr);
bool printable(const std::u32string& s);
std::string pyRepr(double v);
std::string pyString(const std::string& utf);

// Built-in stock tables, the demo chart and recipes/: LUMEN_DATA_DIR, else <exe dir>/../share/lumendesk
// when installed, else the source tree.
std::string shareDir();

// stocks.ids without the leading '': built-ins (cube paths joined onto root), then valid user
// profiles in userDir sorted by name. Damaged user profiles are skipped with a warning, as 1.0 scan.
std::vector<Stock> loadStocks(const std::string& root, const std::string& userDir);

// userstocks.read: metadata checks, integrity digest and table. Throws std::invalid_argument.
std::pair<Stock, Lut> readUserStock(const std::string& dir, const std::string& key);

// stocks.table for a Stock::cube path: user .rgb blobs through readUserStock, else loadLut.
Lut stockTable(const std::string& cube);

// The grade's "Stock" index resolved to profile.* keys, as tools/refcommon.py grade().
Settings withStock(const Settings& s, const std::vector<Stock>& stocks);
