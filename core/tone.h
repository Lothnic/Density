#pragma once
// Tonal path of 1.0 engine.render: exposure, warmth, shadows/highlights, midtones/whites/blacks,
// tint, vibrance, push, flash, analogize, contrast, fade, then curves.apply and hsl.apply.
// Saturation runs much later in 1.0 (after grain), so it is its own stage.
#include "stage.h"

// Exposure in stops: "Exposure"/10 plus flicker. Flicker draws from a counter hash, not NumPy's
// generator, so it matches 1.0 statistically only (docs/2.0.md). Renderer 1 passes this to its own path.
double exposureEv(const Settings& s, const FrameInfo& f);
// 1.0 curves.apply: PCHIP master then channel curves, only on values strictly inside (0, 1).
void curves(Image& x, const Settings& s);
// 1.0 hsl.apply: eight-band hue/saturation/lightness mixer keyed on the incoming hue.
void hsl(Image& x, const Settings& s);

// Fills Image::luma with the luma taken after warmth (1.0 `y`), which bloom, halation and grain reuse.
// 1.0 reuses the luma taken after warmth for bloom, halation and grain; later stages recompute it.
class ToneStage : public Stage {
public:
    std::string name() const override { return "tone"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;
};

class SaturationStage : public Stage {
public:
    std::string name() const override { return "saturation"; }
    Image apply(Image in, const Settings& s, const FrameInfo& f) const override;
    bool gpu(GpuFrame& g, const Settings& s, const FrameInfo& f) const override;
};
