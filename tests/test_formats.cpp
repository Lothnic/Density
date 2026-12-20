// formats lane: 1.0 test_formats.py and the profile cases of test_calibration.py, plus references
// from tools/ref_formats.py (checksums, validation verdicts, metadata digests, files 1.0 wrote).
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include "check.h"
#include "formats.h"
#include "stocks_user.h"

namespace fs = std::filesystem;
using nlohmann::json;
using std::string;

static const string dir = "tests/ref/formats/";

static string slurp(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

template <class F> static string error(F f) {
    try {
        f();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

int main() {
    // formats.checksum: canonical JSON as Python writes it (repr floats, ensure_ascii, sorted keys).
    for (const json& c : json::parse(slurp(dir + "checksums.json"))) CHECK(profileChecksum(c["content"]) == c["sha256"].get<string>());

    // formats.validate: same verdict and message as 1.0 for every mutated record.
    int cases = 0;
    for (const json& c : json::parse(slurp(dir + "validate.json"))) {
        const string got = error([&] { validateProfile(c["doc"], c["kind"]); });
        const string want = c["error"].is_null() ? "" : c["error"].get<string>();
        if (got != want) std::fprintf(stderr, "validate %d: got '%s' want '%s'\n", cases, got.c_str(), want.c_str());
        CHECK(got == want);
        ++cases;
    }
    std::printf("  %d validation verdicts match 1.0\n", cases);

    // Files 1.0 wrote open in 2.0.
    for (const char* f : {"t.lstock", "t.lgrain", "t.lprint", "look.lstock", "cal.lstock", "cal2.lstock"}) {
        const ProfileRecord r = loadProfile(dir + "files/" + f);
        CHECK(r.sha256 == json::parse(slurp(dir + "files/" + f))["sha256"].get<string>());
    }
    CHECK(loadProfile(dir + "files/t.lgrain").content["settings"]["Size"] == 4.5);
    CHECK(loadProfile(dir + "files/cal.lstock").status == "Calibrated");

    const fs::path tmp = fs::temp_directory_path() / "lumen_test_formats";
    fs::remove_all(tmp);
    fs::create_directories(tmp);

    // Every kind round-trips with version, origin, status, reference and checksum.
    for (const char* kind : profileKinds) {
        const json c = string(kind) == ".lstock" ? json{{"name", "x"}, {"edge", 2}, {"table", ""}}
                                                 : json{{"settings", {{"Grain", 32}, {"Size", 4.5}}}};
        const fs::path p = tmp / (string("t") + kind);
        const ProfileRecord doc = saveProfile(p, c, "Test bench", "2.1", "Calibrated", "measurement");
        CHECK(!fs::exists(p.string() + ".part"));
        const ProfileRecord back = loadProfile(p);
        CHECK(toJson(back) == toJson(doc) && doc.formatVersion == profileFormatVersion && doc.format == kind);
        CHECK(doc.sha256 == json::parse(slurp(dir + "files/t" + kind))["sha256"].get<string>());  // same as 1.0's file
        json tampered = toJson(doc);
        tampered["content"]["extra"] = 1;
        CHECK(error([&] { validateProfile(tampered); }) == "Profile file failed its checksum");
    }
    CHECK(error([&] { validateProfile(toJson(loadProfile(tmp / "t.lgrain")), ".lprint"); }) == "Wrong profile format");
    json v99 = toJson(loadProfile(tmp / "t.lgrain"));
    v99["format_version"] = 99;
    CHECK(error([&] { validateProfile(v99); }) == "Unsupported profile format version");
    CHECK(error([&] { makeProfile(".lgrain", {{"settings", json::object()}}, "Lumen Desk", "1", "Verified"); }) ==
          "Verified needs a reference type");
    CHECK(error([&] { makeProfile(".lgrain", {{"settings", json::object()}}, "Lumen Desk", "1", "Great"); }) ==
          "Invalid status or reference type");
    CHECK(error([&] { makeProfile(".lrecipe", {{"settings", json::object()}}); }) == "Wrong profile format");
    CHECK(error([&] { makeProfile(".lgrain", {{"settings", {{"Grain", "a"}}}}); }) == "Content needs a settings object of numbers");
    {
        std::ofstream(tmp / "big.lgrain") << string(profileMaxBytes + 1, ' ');
        CHECK(error([&] { loadProfile(tmp / "big.lgrain"); }) == "Profile file is too large");
    }

    // userstocks.meta and digest: 1.0's verdicts; default status adds nothing, so legacy keys hold.
    const string raw24 = [] { string s; for (int i = 0; i < 24; ++i) s += char(i); return s; }();
    for (const json& c : json::parse(slurp(dir + "meta.json"))) {
        const json& a = c["args"];
        UserStockMeta m{a["name"], a["iso"], a["kind"], a["grain"], a["source"], a["edge"],
                        a.value("status", "Experimental"), a.value("reference", "none")};
        UserStockMeta got;
        const string e = error([&] { got = validateMeta(m); });
        if (c.contains("error")) {
            CHECK(e == c["error"].get<string>());
            continue;
        }
        CHECK(e.empty() && got.name == c["ok"]["name"].get<string>() && stockDigest(got, raw24) == c["digest"].get<string>());
    }

    // Install from .cube: same key and the same .json/.rgb bytes 1.0 wrote.
    const json want = json::parse(slurp(dir + "install.json"));
    setenv("LUMEN_PROFILE_DIR", (tmp / "a").c_str(), 1);
    const UserStockMeta look{"Look", 400, "negative", 1.2, "Test"};
    auto [key, info] = installStock(dir + "files/look.cube", look, {});
    CHECK(key == want["look"].get<string>() && info.status == "Experimental" && info.name == "Custom · Look" && info.custom);
    for (const char* ext : {".json", ".rgb"}) CHECK(slurp(tmp / "a" / (key + ext)) == slurp(dir + "films/" + key + ext));
    // Already installed: returned as is, nothing written. A clashing display name is refused.
    CHECK(installStock(dir + "files/look.cube", look, {info}).second.cube == info.cube);
    UserStockMeta clash = look;
    clash.grain = 1;
    CHECK(error([&] { installStock(dir + "files/look.cube", clash, {info}); }) ==
          "That name is in use. Give the new profile a version or scan name.");

    // Export .lstock (same content as 1.0's export), reinstall elsewhere: identical key and table.
    exportStock(key, tmp / "look.lstock", "Test bench");
    const ProfileRecord doc = loadProfile(tmp / "look.lstock");
    CHECK(doc.status == "Experimental" && doc.content["name"] == "Look" && doc.origin == "Test bench");
    CHECK(doc.content == loadProfile(dir + "files/look.lstock").content && doc.content["table"] == want["table"]);
    setenv("LUMEN_PROFILE_DIR", (tmp / "b").c_str(), 1);
    CHECK(installStock(tmp / "look.lstock", look, {}).first == key);
    CHECK(readUserStock((tmp / "a").string(), key).second.rgb == readUserStock((tmp / "b").string(), key).second.rgb);

    // A calibrated .lstock keeps its status and gets its own key; tampering is refused.
    const auto [cal, calInfo] = installStock(dir + "files/cal.lstock", {"Look cal", 400, "negative", 1.2, "Test"}, {});
    CHECK(cal == want["cal"].get<string>() && cal != key && calInfo.status == "Calibrated" && calInfo.reference == "measurement");
    for (const char* ext : {".json", ".rgb"}) CHECK(slurp(tmp / "b" / (cal + ext)) == slurp(dir + "films/" + cal + ext));
    CHECK(readUserStock((tmp / "b").string(), cal).first.status == "Calibrated");
    exportStock(cal, tmp / "cal2.lstock");
    CHECK(loadProfile(tmp / "cal2.lstock").status == "Calibrated");
    CHECK(toJson(loadProfile(tmp / "cal2.lstock")) == toJson(loadProfile(dir + "files/cal2.lstock")));
    const UserStockMeta badMeta{"Bad", 400, "negative", 1, "Test"};
    CHECK(error([&] { installStock(dir + "files/bad.lstock", badMeta, {}); }) == want["bad"].get<string>());
    CHECK(error([&] { installStock(dir + "files/badtable.lstock", badMeta, {}); }) == want["badtable"].get<string>());
    CHECK(error([&] { exportStock(key, tmp / "look.json"); }) == "Wrong profile format");

    // test_calibration: the Delta study cube as a monochrome profile, then a damaged table.
    setenv("LUMEN_PROFILE_DIR", (tmp / "stocks").c_str(), 1);
    const auto [delta, deltaInfo] = installStock("Delta100_study.cube", {"Delta 100 study", 100, "mono", .7, "Published curve study"}, {});
    CHECK(delta == want["delta"].get<string>() && deltaInfo.bw && deltaInfo.category == "Monochrome · sRGB");
    const auto stocks = loadStocks(".", profileDir());
    CHECK(stocks.back().key == delta && stocks.back().bw && stocks.back().name == "Custom · Delta 100 study");
    std::ofstream(tmp / "stocks" / (delta + ".rgb"), std::ios::binary) << "x";
    CHECK(!error([&] { readUserStock(profileDir(), delta); }).empty());
    CHECK(error([&] { installStock(tmp / "missing.txt", badMeta, {}); }) == "Choose a .cube or a square Hald PNG/TIFF");

    unsetenv("LUMEN_PROFILE_DIR");
    fs::remove_all(tmp);
    {  // a .lstock nested 200000 deep: a parse error, not a stack overflow
        const fs::path deep = fs::temp_directory_path() / "lumen_deep.lstock";
        std::ofstream(deep) << R"({"content": {"x": )" << std::string(200000, '[') + std::string(200000, ']') << "}}";
        CHECK(error([&] { loadProfile(deep); }).find("nested too deeply") != string::npos);
        fs::remove(deep);
    }
    std::puts("PASS formats: checksums, validation, 1.0 files, .lstock import/export, legacy keys, calibration profile");
}
