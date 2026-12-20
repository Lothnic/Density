// api/ headers: every lane contract compiles in one translation unit, and the inline parts hold
// 1.0's values. Lanes add their own tests as they implement a header.
#include <string>
#include "check.h"
#include "export.h"
#include "formats.h"
#include "keyframes.h"
#include "library.h"
#include "media.h"
#include "microscope.h"
#include "project.h"
#include "recipes.h"
#include "scheduler.h"
#include "stocks_user.h"

int main() {
    CHECK(std::string(easingName(Easing::Linear)) == "linear" && std::string(easingName(Easing::EaseInOut)) == "ease-in-out" &&
          std::string(easingName(Easing::Hold)) == "hold");
    CHECK(projectVersion == 5 && recoveryKeep == 5 && History::limit == 80);
    History h;
    CHECK(!h.canUndo() && !h.canRedo());
    CHECK(profileKinds.size() == 3 && std::string(profileStatuses[0]) == "Experimental" && profileMaxBytes == 8u << 20);
    CHECK(recipeFormatVersion == 1 && recipePreserve.size() == 3);
    CHECK(rawExtensions.size() == 8 && (Rational{24000, 1001}.value() > 23.97));
    CHECK(stillFormats.size() == 5 && stillFormats[3].deep && !stillFormats[0].deep && sequenceExtensions.size() == 3);
    CHECK(Renderer::tile == 512);
    CHECK(MicroscopeMode::Difference != MicroscopeMode::Render);
    std::puts("PASS api");
}
