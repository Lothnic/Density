#pragma once
// Versioned JSON profile files .lstock, .lgrain and .lprint (1.0 formats.py; .lrecipe is recipes.h).
// Every file is one record: format, format_version, origin, version, status, reference, sha256 and
// content. The checksum covers the canonical JSON of content.
#include <array>
#include <filesystem>
#include <string>
#include <nlohmann/json.hpp>

inline constexpr int profileFormatVersion = 1;  // formats.FORMAT_VERSION
inline constexpr std::array<const char*, 3> profileKinds = {".lstock", ".lgrain", ".lprint"};
inline constexpr std::array<const char*, 4> profileStatuses = {"Experimental", "Calibrated", "Reference-matched", "Verified"};
inline constexpr std::array<const char*, 4> profileReferences = {"none", "datasheet", "measurement", "reference-image"};
inline constexpr size_t profileMaxBytes = 8 << 20;

struct ProfileRecord {
    std::string format;   // one of profileKinds
    int formatVersion = profileFormatVersion;
    std::string origin = "Lumen Desk", version = "1", status = "Experimental", reference = "none";
    std::string sha256;
    nlohmann::json content;  // object; .lgrain/.lprint: {"settings": {name: number}, ...}
};

// formats.checksum: SHA-256 of json.dumps(content, sort_keys=True, separators=(',', ':')).
// Parity: Python escapes non-ASCII (ensure_ascii) and prints floats with repr; match both.
std::string profileChecksum(const nlohmann::json& content);
// formats.validate: throws std::invalid_argument with 1.0's messages. kind: required suffix or "".
ProfileRecord validateProfile(const nlohmann::json& doc, const std::string& kind = "");
ProfileRecord makeProfile(const std::string& kind, const nlohmann::json& content, const std::string& origin = "Lumen Desk",
                          const std::string& version = "1", const std::string& status = "Experimental",
                          const std::string& reference = "none");  // formats.make
ProfileRecord loadProfile(const std::filesystem::path& path);    // formats.load (size cap, suffix = kind)
// formats.save: record for path's suffix, written as <name>.part then renamed (indent 1).
ProfileRecord saveProfile(const std::filesystem::path& path, const nlohmann::json& content, const std::string& origin = "Lumen Desk",
                          const std::string& version = "1", const std::string& status = "Experimental",
                          const std::string& reference = "none");
nlohmann::json toJson(const ProfileRecord& r);
