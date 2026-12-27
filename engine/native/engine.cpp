// The entry points of app/engine.h that develop pictures. The proofs' are in study_entry.cpp.
#include "develop.h"
#include "stage.h"
#include <future>
#include <utility>

bool engineLoad() { return true; }          // everything the engine needs is compiled in

static std::unique_ptr<film::Card> cardFor(Grain grain) {
    const Stage stage("- start the card"); return std::make_unique<film::Card>(grain == Grain::statistics ? film::Card::statistical() : grain == Grain::fast ? film::Card::fast() : film::Card::quick());
}
struct Engine::Inside {
    const Grain grain; Raw photo; int cap = 0; std::shared_ptr<film::Opened> opened;
    film::Field scene; bool tungsten = false; std::unique_ptr<film::Card> waiting;          // from prepare()
    std::future<std::unique_ptr<film::Card>> card = std::async(std::launch::async | std::launch::deferred, [grain = grain] { return cardFor(grain); });
};
Engine::Engine(Grain g) : inside(new Inside{g}) {}
Engine::~Engine() = default;                // waits for a card that is still starting

std::string Engine::open(Raw photo, int cap) { inside->photo = std::move(photo); inside->cap = cap; return film::checkRaw(inside->photo, cap, inside->opened); }

std::string Engine::prepare(const Settings &s, bool light) {
    auto &i = *inside; const Stage stage("open the photo");
    try { if (light) i.scene = film::loadScene(i.photo, i.tungsten = s.stock < 2, i.cap, std::move(i.opened)); i.waiting = i.card.get(); return ""; } catch (const std::exception &e) { return e.what(); }
}

Render Engine::render(const Settings &wanted, const Watch &watch) {
    Settings s = wanted; if (s.grain == Grain::fast && film::profile(s.stock).reversal) s.grain = Grain::exact;      // developed.h knows only crystals that light has hit
    auto &i = *inside; if (i.tungsten != (s.stock < 2)) i.scene = {};         // opened for the other kind of film
    Render r = film::develop([&] { return i.scene.px.empty() ? film::loadScene(i.photo, s.stock < 2, i.cap, std::move(i.opened)) : std::exchange(i.scene, {}); },
                             [&] {
                                 if (s.grain != i.grain) { i.waiting.reset(); if (i.card.valid()) i.card.wait(); return cardFor(s.grain); }     // started for another kind of film
                                 return i.waiting ? std::move(i.waiting) : i.card.get(); }, s, watch);
    if (!r.error.empty()) r.error = "java/io/IOException: " + r.error;          // the command line's users know the reference's words
    return r;
}
