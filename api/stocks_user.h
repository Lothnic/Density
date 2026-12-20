#pragma once
// User film profiles: content-addressed .json/.rgb pairs in the profile folder (1.0 userstocks.py).
// Reading and listing them is core/lut.h (profileDir, loadStocks, readUserStock); this adds import,
// validation and export. No executable files or embedded paths.
#include <filesystem>
#include <string>
#include <utility>
#include <vector>
#include "lut.h"

// userstocks.meta. kind: negative, positive, mono or creative.
struct UserStockMeta {
    std::string name;
    int iso = 200;            // 6..6400
    std::string kind = "negative";
    double grain = 1;         // 0..2
    std::string source;       // up to 120 printable characters
    int edge = 33;            // table edge 2..65
    std::string status = "Experimental", reference = "none";  // stored only when not the defaults
};
UserStockMeta validateMeta(const UserStockMeta& m);  // userstocks.meta: throws std::invalid_argument
std::string stockDigest(const UserStockMeta& m, const std::string& raw);  // "USER_" + sha256(json(meta) + table)
Stock describeStock(const UserStockMeta& m, const std::string& key);       // userstocks.describe

// userstocks.install: import a .cube, Hald PNG/TIFF or .lstock into profileDir(). Returns the key
// and the registry entry; an identical profile already in `current` is returned as is. Throws on a
// display name already in use ("That name is in use...") or a bad table.
std::pair<std::string, Stock> installStock(const std::filesystem::path& source, const UserStockMeta& meta,
                                           const std::vector<Stock>& current);
// userstocks.export: write an installed profile as a portable .lstock (formats.h record).
void exportStock(const std::string& key, const std::filesystem::path& path, const std::string& origin = "Lumen Desk",
                 const std::string& version = "1");
