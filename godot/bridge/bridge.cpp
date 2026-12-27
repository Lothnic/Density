// latent::Darkroom as a Godot node: README.md has the interface as GDScript sees it, latent/darkroom.h what each call does.
#include <cmath>
#include <cstring>
#include <iterator>
#include <optional>
#include <string>
#include <vector>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>
#include "darkroom.h"
#include "guest.h"
#include "disk.h"
#include "lanes.h"
#include "soak.h"
#include "thumbnail.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace bridge {
namespace {
using godot::Array, godot::Dictionary, godot::PackedByteArray, godot::PackedFloat32Array, godot::PackedInt64Array, godot::PackedStringArray, godot::Rect2, godot::Rect2i,
    godot::Ref, godot::String, godot::StringName, godot::Variant;
using Picture = Ref<godot::Image>;  // core/image.h has an Image too

// One thread each. Nothing slow comes before a preview, which follows a hand: a photo's first proof opens the photo, up to
// two seconds, and a close-up counts crystals. Files have their own so that a room full of small prints waits for neither.
// Crystals too: the processor finds them, however busy the graphics card is with a close-up.
enum Lane { Previews, Proofs, CloseUps, Crystals, Files, Jobs, laneCount };

// ---- Words ----------------------------------------------------------------------------------------------------

String text(const std::string& s) { return String::utf8(s.data(), int64_t(s.size())); }
String where(const fs::path& p) {  // the whole path, with / on every system
    const std::u8string u = p.generic_u8string();
    return String::utf8(reinterpret_cast<const char*>(u.data()), int64_t(u.size()));
}
std::string utf8(const String& s) {
    const godot::CharString u = s.utf8();
    return {u.get_data(), size_t(u.length())};
}
fs::path path(const String& s) {  // user:// and res:// too; for the main thread
    const std::string u = utf8(godot::ProjectSettings::get_singleton()->globalize_path(s));
    return fs::path(std::u8string(u.begin(), u.end()));
}

// Runs `f`. What went wrong comes back as a sentence for the user, empty when nothing did. Godot is built without
// exceptions: one that got past this would end the program.
template <class F>
String tried(const F& f) {
    std::string said;
    try {
        f();
        return {};
    } catch (const std::bad_alloc&) {
        said = "There isn't enough memory for this. Close something and try again.";
    } catch (const fs::filesystem_error& e) {
#ifdef _WIN32  // its own words are in the user's language, and not in UTF-8
        const std::string why = e.code().default_error_condition().message();
#else
        const std::string why = e.code().message();
#endif
        said = "Density can't use " + latent::disk::name(e.path1()) + ": " + why + ".";
    } catch (const std::exception& e) {
        said = e.what();
    } catch (...) {
    }
    return text(said.empty() ? "Something went wrong, and Density can't say what." : said);
}

// ---- From dictionaries: a missing key means the default --------------------------------------------------------

double number(const Dictionary& from, const char* key, double otherwise) {
    const Variant v = from.get(key, otherwise);
    if (v.get_type() != Variant::INT && v.get_type() != Variant::FLOAT) throw std::invalid_argument(std::string(key) + " must be a number");
    return v;
}
int choice(const Dictionary& from, const char* key, int otherwise, size_t count) {
    const double v = number(from, key, otherwise);
    if (!(v >= 0 && v < double(count)) || v != std::floor(v)) throw std::invalid_argument(std::string(key) + " must be 0 to " + std::to_string(count - 1));
    return int(v);
}
latent::Recipe recipe(const Dictionary& from) {
    latent::Recipe r;
    r.film = latent::Film(choice(from, "film", int(r.film), size_t(latent::filmCount)));
    r.exposure = number(from, "exposure", r.exposure);
    r.format = latent::Format(choice(from, "format", int(r.format), size_t(latent::Format::Medium) + 1));
    r.push = choice(from, "push", r.push, 3);
    latent::check(r);
    return r;
}
latent::Adjust adjust(const Dictionary& from) {
    latent::Adjust a;
    a.brightness = number(from, "brightness", a.brightness);
    a.contrast = number(from, "contrast", a.contrast);
    a.warmth = number(from, "warmth", a.warmth);
    if (const Variant crop = from.get("crop", Variant()); crop.get_type() == Variant::RECT2) {
        const Rect2 r = crop;
        a.crop = {r.position.x, r.position.y, r.size.x, r.size.y};
    } else if (crop.get_type() != Variant::NIL) {
        throw std::invalid_argument("crop must be a Rect2");
    }
    latent::check(a);
    return a;
}
template <class T>  // of a strip
std::vector<T> each(const Array& from, T (*one)(const Dictionary&)) {
    if (from.is_empty()) throw std::invalid_argument("A strip needs at least one picture");
    std::vector<T> out;
    for (int64_t i = 0; i < from.size(); ++i) {
        if (from[i].get_type() != Variant::DICTIONARY) throw std::invalid_argument("A strip is asked for with an array of dictionaries");
        out.push_back(one(from[i]));
    }
    return out;
}
int within(int length, int64_t count = 1) {  // the side of `count` pictures side by side: not all the memory there is
    if (length < 1 || length * count > 8192) throw std::invalid_argument("A picture is 1 to 8192 pixels long, and so is a strip");
    return length;
}

// ---- To dictionaries ------------------------------------------------------------------------------------------

Dictionary pack(const latent::Recipe& r) {
    Dictionary d;
    d["film"] = int(r.film), d["exposure"] = r.exposure, d["format"] = int(r.format), d["push"] = r.push;
    return d;
}
Dictionary pack(const latent::Adjust& a) {
    Dictionary d;
    d["brightness"] = a.brightness, d["contrast"] = a.contrast, d["warmth"] = a.warmth;
    d["crop"] = Rect2(float(a.crop.x), float(a.crop.y), float(a.crop.width), float(a.crop.height));
    return d;
}
Dictionary pack(const latent::Line& l) {
    Dictionary d;
    d["day"] = text(l.day), d["clips"] = l.clips;
    return d;
}
Dictionary pack(const latent::Clip& c) {
    Dictionary d;
    d["id"] = c.id, d["day"] = text(c.day), d["place"] = c.place, d["photo"] = c.photo, d["negative"] = c.negative, d["print"] = c.print;
    d["ready"] = c.stage == latent::Stage::Ready, d["look"] = where(c.look), d["width"] = c.width, d["height"] = c.height, d["binned"] = c.binned;
    return d;
}
Dictionary pack(const latent::PhotoRecord& p) {
    Dictionary d;
    d["id"] = p.id, d["name"] = text(p.name), d["file"] = where(p.file), d["width"] = p.width, d["height"] = p.height;
    d["captured"] = text(p.captured), d["meter"] = p.meter, d["kelvin"] = p.kelvin;
    return d;
}
Dictionary pack(const latent::NegativeRecord& n) {
    Dictionary d;
    d["id"] = n.id, d["photo"] = n.photo, d["recipe"] = pack(n.shot.recipe), d["ready"] = n.stage == latent::Stage::Ready;
    d["width"] = n.width, d["height"] = n.height, d["crystals"] = n.crystals, d["developed"] = n.developed, d["made"] = n.made;
    return d;
}
Dictionary pack(const latent::PrintRecord& p) {
    Dictionary d;
    d["id"] = p.id, d["negative"] = p.negative, d["adjust"] = pack(p.adjust), d["file"] = where(p.file), d["small"] = where(p.small);
    d["width"] = p.width, d["height"] = p.height, d["made"] = p.made;
    return d;
}
Dictionary pack(const latent::Work& w) {
    Dictionary d;
    d["negative"] = w.negative, d["developing"] = w.developing, d["done"] = w.done, d["crystals"] = w.crystals, d["developed"] = w.developed;
    d["seconds_left"] = w.secondsLeft, d["finishing"] = w.finishing;
    return d;
}
Dictionary pack(const latent::Checkup& c) {
    godot::PackedFloat64Array seconds;
    for (const double s : c.seconds) seconds.push_back(s);
    Dictionary d;
    d["ok"] = c.ok, d["card"] = text(c.card), d["reason"] = text(c.reason), d["seconds"] = seconds;
    return d;
}
template <class T>
Dictionary pack(const std::optional<T>& x) { return x ? pack(*x) : Dictionary(); }
template <class T>
Array pack(const std::vector<T>& all) {
    Array out;
    for (const T& x : all) out.push_back(pack(x));
    return out;
}

// ---- Pictures -------------------------------------------------------------------------------------------------

Picture image(int width, int height, const std::vector<uint8_t>& from, godot::Image::Format format) {
    PackedByteArray bytes;
    bytes.resize(int64_t(from.size()));
    std::memcpy(bytes.ptrw(), from.data(), from.size());
    return godot::Image::create_from_data(width, height, false, format, bytes);
}
// `count` pictures of one size side by side, given by make(0), make(1).. RGBA, because a texture is never RGB: Godot would
// add the fourth byte itself, on the main thread.
template <class Make>
Picture strip(size_t count, const Make& make) {
    PackedByteArray bytes;
    int width = 0, height = 0;
    for (size_t i = 0; i < count; ++i) {
        const Rgb8 p = make(i);
        if (!i) width = p.width, height = p.height, bytes.resize(int64_t(count) * width * height * 4);
        if (p.width != width || p.height != height) throw std::logic_error("The pictures of a strip differ in size");
        uint8_t* const at = bytes.ptrw() + i * size_t(width) * 4;
#pragma omp parallel for if (height > 400)
        for (int y = 0; y < height; ++y) {
            const uint8_t* from = &p.data[size_t(y) * width * 3];
            uint8_t* to = at + size_t(y) * count * width * 4;
            for (int x = 0; x < width; ++x, from += 3, to += 4) to[0] = from[0], to[1] = from[1], to[2] = from[2], to[3] = 255;
        }
    }
    const Picture all = godot::Image::create_from_data(int(count) * width, height, false, godot::Image::FORMAT_RGBA8, bytes);
    if (count == 1) all->generate_mipmaps();  // it may be shown smaller, and here is time for them
    return all;
}

}  // namespace

class Darkroom : public godot::Node {
    GDCLASS(Darkroom, godot::Node)

public:
    ~Darkroom() override { close(); }

    // Now. The queue and the tiles are read from the darkroom only after it said there is news: its lock can be taken for
    // a hundredth of a second.

    String open(const String& folder) {
        if (room_) close();
        return tried([&] {
            if (folder.is_empty()) throw std::runtime_error("The room needs a folder.");
            room_ = std::make_unique<latent::Darkroom>(path(folder), [this] { news_ = true; });  // on the developing thread
        });
    }
    bool isOpen() const { return room_ != nullptr; }
    void close() {
        ++closed_;
        if (lanes_) lanes_->close();  // first, because its tasks use the room
        lanes_.reset(), room_.reset();
        news_ = workNews_ = tileNews_ = false, work_.clear(), seen_ = {}, soak_ = {};
    }

    Array films() const {
        Array out;
        for (const latent::FilmLabel& l : latent::films()) {
            Dictionary d;
            d["film"] = int(l.film), d["name"] = text(l.name), d["line"] = text(l.line), d["offered"] = l.offered, d["guest"] = latent::guest(l.film), d["grey"] = l.grey;
            out.push_back(d);
        }
        return out;
    }
    Array lines() const { return look<Array>([](const latent::Room& r) { return r.lines(); }); }
    Array line(const String& day) const { return look<Array>([&](const latent::Room& r) { return r.line(utf8(day)); }); }
    Dictionary clip(int64_t id) const { return look<Dictionary>([&](const latent::Room& r) { return r.clip(id); }); }
    Dictionary photo(int64_t id) const { return look<Dictionary>([&](const latent::Room& r) { return r.photo(id); }); }
    Dictionary negative(int64_t id) const { return look<Dictionary>([&](const latent::Room& r) { return r.negative(id); }); }
    Dictionary print(int64_t id) const { return look<Dictionary>([&](const latent::Room& r) { return r.print(id); }); }
    Array clipsOfPhoto(int64_t photo) const { return look<Array>([&](const latent::Room& r) { return r.clipsOfPhoto(photo); }); }
    Array clipsOfNegative(int64_t negative) const { return look<Array>([&](const latent::Room& r) { return r.clipsOfNegative(negative); }); }
    Array bin() const { return look<Array>([](const latent::Room& r) { return r.bin(); }); }
    double pixel(int64_t negative) const {
        double um = 0;
        tried([&] { um = need()->pixel(negative); });
        return um;
    }

    String choose(const PackedInt64Array& negatives, const Dictionary& chosen) {
        return tried([&] { need()->choose(std::vector<latent::Id>(negatives.ptr(), negatives.ptr() + negatives.size()), recipe(chosen)); });
    }
    Dictionary hangBeside(int64_t clip, const Dictionary& chosen) {
        std::optional<latent::Clip> hung;
        const String trouble = tried([&] { hung = need()->hangBeside(clip, recipe(chosen)); });
        Dictionary d;
        d["clip"] = pack(hung), d["trouble"] = trouble;
        return d;
    }
    String develop(int64_t negative) {
        return tried([&] { need()->develop(negative), news_ = workNews_ = true; });
    }
    void stop(int64_t negative) {
        tried([&] { need()->stop(negative), news_ = workNews_ = true; });
    }
    String takeDown(int64_t clip) {  // may stop its film
        return tried([&] { need()->takeDown(clip), news_ = workNews_ = true; });
    }
    String putBack(int64_t clip) {
        return tried([&] { need()->putBack(clip); });
    }
    void busy(double seconds) {
        if (room_) room_->busy(seconds);
    }
    Array work() {
        tried([&] { if (std::exchange(workNews_, false) && room_) work_ = room_->work(); });
        return pack(work_);
    }
    Dictionary emerging() {
        Dictionary d;
        tried([&] {
            if (!std::exchange(tileNews_, false) || !room_) return;
            const latent::Id before = seen_.negative;
            if (!room_->emerging(seen_)) return;
            if (seen_.negative != before) soak_.start(seen_.width, seen_.height, uint32_t(seen_.negative));
            for (const auto& t : seen_.fresh) soak_.add(t.x, t.y, t.width, t.height);
            d["negative"] = seen_.negative, d["generation"] = seen_.generation;
            d["image"] = image(seen_.width, seen_.height, seen_.rgba, godot::Image::FORMAT_RGBA8);
            d["newest"] = Rect2i(seen_.x, seen_.y, seen_.tileWidth, seen_.tileHeight);
        });
        return d;
    }
    Picture soak(double seconds) {
        Picture now;
        tried([&] { if (soak_.step(seconds)) now = image(soak_.width, soak_.height, soak_.cells, godot::Image::FORMAT_L8); });
        return now;
    }

    // Behind the scenes. Prints and saved files pass pictures that still wait to be hung.

    void hang(const PackedStringArray& files, const Dictionary& chosen) {
        for (const String& file : files)
            job<latent::Darkroom::Hung>(
                false, [&] { return [d = need(), from = path(file), r = recipe(chosen)] { return d->hang(from, r); }; },
                [this, file](const latent::Darkroom::Hung& h, const String& trouble) {
                    emit_signal("hung", file, pack(h.clip), trouble.is_empty() ? text(h.trouble) : trouble);
                });
    }
    void printClip(int64_t clip, const Dictionary& how) {
        job<std::optional<latent::Clip>>(
            true, [&] { return [d = need(), clip, a = adjust(how)] { return d->print(clip, a); }; },
            [this, clip](const std::optional<latent::Clip>& c, const String& trouble) { emit_signal("printed", clip, pack(c), trouble); });
    }
    void save(int64_t print, const String& target, bool replace) {
        job<bool>(
            true, [&] {
                const String end = target.get_extension().to_lower();
                const auto as = end == "tif" || end == "tiff" ? latent::SaveAs::Tiff : latent::SaveAs::Jpeg;
                return [d = need(), print, as, to = path(target), replace] { return d->save(print, as, to, replace), true; };
            },
            [this, print, target](bool, const String& trouble) { emit_signal("saved", print, target, trouble); });
    }
    void check() {  // seconds, the first time: where only close-ups wait for it
        job<latent::Checkup>(
            true, [] { return latent::checkup; },
            [this](latent::Checkup c, const String& trouble) {
                if (!trouble.is_empty()) c.ok = false, c.reason = utf8(trouble);
                emit_signal("checked", pack(c));
            }, CloseUps);
    }

    // Pictures.

    void askProof(const StringName& channel, int64_t negative, const Dictionary& chosen, int side) {
        proofs(channel, "proof", negative, Array::make(chosen), side);
    }
    void askProofs(const StringName& channel, int64_t negative, const Array& chosen, int side) { proofs(channel, "proofs", negative, chosen, side); }
    void askPreview(const StringName& channel, int64_t negative, const Dictionary& how, int side) {
        previews(channel, "preview", negative, Array::make(how), side);
    }
    void askPreviews(const StringName& channel, int64_t negative, const Array& how, int side) { previews(channel, "previews", negative, how, side); }
    void askNegative(const StringName& channel, int64_t negative, int side) {
        ask(Previews, channel, about("negative", negative, side), [&] {
            return [d = need(), negative, side = within(side)](const Stop&) { return strip(1, [&](size_t) { return d->negativeLook(negative, side); }); };
        });
    }
    void askCloser(const StringName& channel, int64_t negative, double x, double y, double pitch, int width, int height, const Variant& how) {
        ask(CloseUps, channel, {}, [&] {
            std::optional<latent::Adjust> print;
            if (how.get_type() == Variant::DICTIONARY) print = adjust(how);
            else if (how.get_type() != Variant::NIL) throw std::invalid_argument("A close-up is printed with a dictionary, or null for a light table");
            return [=, d = need(), width = within(width), height = within(height)](const Stop& stop) -> Picture {
                const latent::View v = d->closer(negative, x, y, pitch, width, height, print ? &*print : nullptr, &stop);
                return v.rgba.empty() ? Picture() : image(v.width, v.height, v.rgba, godot::Image::FORMAT_RGBA8);
            };
        });
    }
    // As the buffer of a MultiMesh in the plane, see README.md.
    void askGrains(const StringName& channel, int64_t negative, double x, double y, double width, double height, double slice) {
        ask<PackedFloat32Array>(Crystals, channel, {}, [&] {
            return [=, d = need()](const Stop& stop) {
                const std::vector<latent::Grain> all = d->grains(negative, x, y, width, height, slice, &stop);
                PackedFloat32Array out;
                out.resize(int64_t(all.size()) * 16);
                float* to = out.ptrw();
                for (const latent::Grain& g : all) {
                    const float one[16] = {1, 0, 0, g.x, 0, 1, 0, g.y, g.dye * .5f, g.plate ? 1.f : 0.f, g.thick, g.random,
                                           g.size, g.angle, g.depth, float(g.latent + 2 * g.developed + 4 * g.reached)};
                    to = std::copy(std::begin(one), std::end(one), to);
                }
                return out;
            };
        }, "grains");
    }
    void askFile(const StringName& channel, const String& file, int side) {
        ask(Files, channel, about("file " + utf8(file), 0, side), [&] {
            return [from = path(file), side = within(side)](const Stop&) { return strip(1, [&](size_t) { return thumbnail(from, side); }); };
        });
    }
    void askOriginal(const StringName& channel, int64_t photo, int side) {
        ask(Files, channel, about("original", photo, side), [&] {
            return [d = need(), photo, side = within(side)](const Stop&) { return strip(1, [&](size_t) { return d->original(photo, side); }); };
        });
    }
    void forget(const StringName& channel) {
        if (lanes_) lanes_->forget(utf8(channel));
    }

protected:
    void _notification(int what) {
        // Not _process(): a script on this node that has its own would take its place.
        if (what == NOTIFICATION_ENTER_TREE) set_process_internal(true);
        else if (what == NOTIFICATION_INTERNAL_PROCESS) deliver();
        else if (what == NOTIFICATION_EXIT_TREE) close();
    }
    static void _bind_methods();

private:
    using Stop = std::atomic<bool>;

    latent::Darkroom* need() const {
        if (!room_) throw std::runtime_error("No room is open.");
        return room_.get();
    }
    template <class T, class F>
    T look(const F& f) const {
        T out;
        tried([&] { out = pack(f(need()->room())); });
        return out;
    }

    // Everything that arrived since the last frame. What is connected to the signals may do anything, close() included.
    void deliver() {
        if (news_.exchange(false) && room_) {
            workNews_ = tileNews_ = true;
            std::vector<latent::Ended> ended;
            tried([&] { ended = room_->ended(); });
            // The same film can come back, with its tiles counted from 1 again.
            for (const latent::Ended& e : ended)
                if (e.negative == seen_.negative) seen_ = {};
            const uint64_t before = closed_;
            for (const latent::Ended& e : ended) {
                emit_signal("ended", e.negative, int(e.how), text(e.text));
                if (closed_ != before) return;
            }
            emit_signal("changed");
        }
        if (const std::shared_ptr<Lanes> all = lanes_) all->deliver();
    }

    Lanes& running() {
        if (!lanes_) lanes_ = std::make_shared<Lanes>(laneCount, setupRendering);  // OpenMP counts its threads for every caller
        return *lanes_;
    }
    // `prepare` reads the arguments now and gives what to do on the lane; `tell` hands the result over on the main thread.
    // What goes wrong in either comes out as the trouble.
    template <class T, class Prepare, class Tell>
    void job(bool ahead, const Prepare& prepare, const Tell& tell, int lane = Jobs) {
        std::function<T()> make;
        const String wrong = tried([&] { make = prepare(); });
        tried([&] {
            running().add(lane, [make, wrong, tell](const Stop&) -> Lanes::Answer {
                T result{};
                const String trouble = make ? tried([&] { result = make(); }) : wrong;
                return [tell, result, trouble] { tell(result, trouble); };
            }, ahead);
        });
    }
    template <class T = Picture, class Prepare>
    void ask(int lane, const StringName& channel, const std::string& about, const Prepare& prepare, const char* signal = "picture") {
        std::function<T(const Stop&)> make;
        const String wrong = tried([&] { make = prepare(); });
        tried([&] {
            running().ask(lane, utf8(channel), about, [this, make, wrong, channel, signal](const Stop& stop) -> Lanes::Answer {
                T made;
                const String trouble = make ? tried([&] { made = make(stop); }) : wrong;
                if (stop) return {};
                return [this, channel, made, trouble, signal] { emit_signal(signal, channel, made, trouble); };
            });
        });
    }
    static std::string about(const std::string& what, int64_t negative, int side, int64_t count = 1) {
        return what + " " + std::to_string(negative) + " " + std::to_string(side) + " " + std::to_string(count);
    }
    void proofs(const StringName& channel, const char* what, int64_t negative, const Array& chosen, int side) {
        ask(Proofs, channel, about(what, negative, side, chosen.size()), [&] {
            return [d = need(), negative, all = each(chosen, recipe), side = within(side, chosen.size())](const Stop&) {
                const auto shown = strip(all.size(), [&](size_t i) { return d->proof(negative, all[i], side); });
                if (all.size() > 1) d->expect(negative);  // a strip to choose from: it lies before the user
                return shown;
            };
        });
    }
    void previews(const StringName& channel, const char* what, int64_t negative, const Array& how, int side) {
        ask(Previews, channel, about(what, negative, side, how.size()), [&] {
            return [d = need(), negative, all = each(how, adjust), side = within(side, how.size())](const Stop&) {
                return strip(all.size(), [&](size_t i) { return d->preview(negative, all[i], side); });
            };
        });
    }

    std::unique_ptr<latent::Darkroom> room_;
    std::shared_ptr<Lanes> lanes_;          // from the first question on; shared, because an answer may close()
    uint64_t closed_ = 0;                   // how often
    std::atomic<bool> news_{false};         // from the developing thread, for the next frame
    bool workNews_ = false, tileNews_ = false;
    std::vector<latent::Work> work_;
    latent::Emerging seen_;
    Soak soak_;                             // of the negative that was seen last
};

void Darkroom::_bind_methods() {
    using godot::ClassDB, godot::D_METHOD, godot::MethodInfo, godot::PropertyInfo;
    ClassDB::bind_method(D_METHOD("open", "folder"), &Darkroom::open);
    ClassDB::bind_method(D_METHOD("is_open"), &Darkroom::isOpen);
    ClassDB::bind_method(D_METHOD("close"), &Darkroom::close);
    ClassDB::bind_method(D_METHOD("films"), &Darkroom::films);
    ClassDB::bind_method(D_METHOD("lines"), &Darkroom::lines);
    ClassDB::bind_method(D_METHOD("line", "day"), &Darkroom::line);
    ClassDB::bind_method(D_METHOD("clip", "id"), &Darkroom::clip);
    ClassDB::bind_method(D_METHOD("photo", "id"), &Darkroom::photo);
    ClassDB::bind_method(D_METHOD("negative", "id"), &Darkroom::negative);
    ClassDB::bind_method(D_METHOD("print", "id"), &Darkroom::print);
    ClassDB::bind_method(D_METHOD("clips_of_photo", "photo"), &Darkroom::clipsOfPhoto);
    ClassDB::bind_method(D_METHOD("clips_of_negative", "negative"), &Darkroom::clipsOfNegative);
    ClassDB::bind_method(D_METHOD("bin"), &Darkroom::bin);
    ClassDB::bind_method(D_METHOD("pixel", "negative"), &Darkroom::pixel);
    ClassDB::bind_method(D_METHOD("choose", "negatives", "recipe"), &Darkroom::choose);
    ClassDB::bind_method(D_METHOD("hang_beside", "clip", "recipe"), &Darkroom::hangBeside);
    ClassDB::bind_method(D_METHOD("develop", "negative"), &Darkroom::develop);
    ClassDB::bind_method(D_METHOD("stop", "negative"), &Darkroom::stop);
    ClassDB::bind_method(D_METHOD("take_down", "clip"), &Darkroom::takeDown);
    ClassDB::bind_method(D_METHOD("put_back", "clip"), &Darkroom::putBack);
    ClassDB::bind_method(D_METHOD("busy", "seconds"), &Darkroom::busy);
    ClassDB::bind_method(D_METHOD("work"), &Darkroom::work);
    ClassDB::bind_method(D_METHOD("emerging"), &Darkroom::emerging);
    ClassDB::bind_method(D_METHOD("soak", "seconds"), &Darkroom::soak);

    ClassDB::bind_method(D_METHOD("hang", "files", "recipe"), &Darkroom::hang);
    ClassDB::bind_method(D_METHOD("print_clip", "clip", "adjust"), &Darkroom::printClip);
    ClassDB::bind_method(D_METHOD("save", "print", "path", "replace"), &Darkroom::save);
    ClassDB::bind_method(D_METHOD("check"), &Darkroom::check);

    ClassDB::bind_method(D_METHOD("ask_proof", "channel", "negative", "recipe", "side"), &Darkroom::askProof);
    ClassDB::bind_method(D_METHOD("ask_proofs", "channel", "negative", "recipes", "side"), &Darkroom::askProofs);
    ClassDB::bind_method(D_METHOD("ask_preview", "channel", "negative", "adjust", "side"), &Darkroom::askPreview);
    ClassDB::bind_method(D_METHOD("ask_previews", "channel", "negative", "adjusts", "side"), &Darkroom::askPreviews);
    ClassDB::bind_method(D_METHOD("ask_negative", "channel", "negative", "side"), &Darkroom::askNegative);
    ClassDB::bind_method(D_METHOD("ask_closer", "channel", "negative", "x", "y", "pitch", "width", "height", "adjust"), &Darkroom::askCloser);
    ClassDB::bind_method(D_METHOD("ask_grains", "channel", "negative", "x", "y", "width", "height", "slice"), &Darkroom::askGrains);
    ClassDB::bind_method(D_METHOD("ask_file", "channel", "path", "side"), &Darkroom::askFile);
    ClassDB::bind_method(D_METHOD("ask_original", "channel", "photo", "side"), &Darkroom::askOriginal);
    ClassDB::bind_method(D_METHOD("forget", "channel"), &Darkroom::forget);

    const PropertyInfo trouble(Variant::STRING, "trouble"), clip(Variant::DICTIONARY, "clip"), print(Variant::INT, "print");
    ADD_SIGNAL(MethodInfo("changed"));
    ADD_SIGNAL(MethodInfo("ended", PropertyInfo(Variant::INT, "negative"), PropertyInfo(Variant::INT, "how"), PropertyInfo(Variant::STRING, "text")));
    ADD_SIGNAL(MethodInfo("hung", PropertyInfo(Variant::STRING, "file"), clip, trouble));
    ADD_SIGNAL(MethodInfo("printed", PropertyInfo(Variant::INT, "clip_asked"), clip, trouble));
    ADD_SIGNAL(MethodInfo("saved", print, PropertyInfo(Variant::STRING, "path"), trouble));
    ADD_SIGNAL(MethodInfo("checked", PropertyInfo(Variant::DICTIONARY, "result")));
    ADD_SIGNAL(MethodInfo("picture", PropertyInfo(Variant::STRING_NAME, "channel"),
                          PropertyInfo(Variant::OBJECT, "image", godot::PROPERTY_HINT_RESOURCE_TYPE, "Image"), trouble));
    ADD_SIGNAL(MethodInfo("grains", PropertyInfo(Variant::STRING_NAME, "channel"), PropertyInfo(Variant::PACKED_FLOAT32_ARRAY, "crystals"), trouble));
}

}  // namespace bridge

extern "C" GDExtensionBool GDE_EXPORT density_init(GDExtensionInterfaceGetProcAddress find, GDExtensionClassLibraryPtr library,
                                                   GDExtensionInitialization* out) {
#ifdef _WIN32  // stays loaded until the program ends, as with -z nodelete on Linux (CMakeLists.txt)
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&density_init), &self);
#endif
    const godot::GDExtensionBinding::InitObject init(find, library, out);
    init.register_initializer([](godot::ModuleInitializationLevel level) {
        if (level != godot::MODULE_INITIALIZATION_LEVEL_SCENE) return;
        setupRendering();
        GDREGISTER_CLASS(bridge::Darkroom);
    });
    init.register_terminator([](godot::ModuleInitializationLevel) {});
    init.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);
    return init.init();
}
