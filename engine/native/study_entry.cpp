// The command line's entries to the proof.
#include "study.h"

Study engineStudy(const std::string &raw, const Settings &s) {
    Study out;
    try {
        const film::Field light = film::study(raw, s); out.field.reserve(2 + 3 * light.px.size()); out.field = {(float)light.w, (float)light.h};
        for (const film::Rgb &p : light.px) out.field.insert(out.field.end(), {p.r, p.g, p.b});
    } catch (const std::exception &e) { out.error = std::string("java/io/IOException: ") + e.what(); }
    return out;
}

Render engineProof(const Study &study, const Settings &s) {
    Render out;
    try { out.picture = film::proof(study.field, s); } catch (const std::exception &e) { out.error = std::string("java/io/IOException: ") + e.what(); }
    return out;
}
