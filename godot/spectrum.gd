class_name Spectrum
## The light each film is named after: the strong visible lines of neutral helium and neon, as wavelength in nm and
## relative strength (NIST Handbook of Basic Atomic Spectroscopic Data). It marks the films wherever they appear, and
## stands on the film's edge where real film has its barcode.

const LINES := [
	[438.8, 10, 447.1, 200, 471.3, 30, 492.2, 20, 501.6, 100, 504.8, 10, 587.6, 500, 667.8, 200, 706.5, 100, 728.1, 50],
	[453.8, 100, 470.4, 150, 471.5, 150, 478.9, 100, 482.7, 100, 488.5, 100, 533.1, 60, 534.1, 100, 540.1, 200, 576.4, 70,
	585.2, 200, 588.2, 100, 594.5, 50, 597.6, 60, 603.0, 100, 607.4, 100, 609.6, 30, 614.3, 100, 616.4, 100, 621.7, 100,
	626.6, 100, 632.8, 30, 633.4, 100, 638.3, 100, 640.2, 200, 650.7, 150, 659.9, 100, 667.8, 50, 692.9, 1000, 703.2, 800,
	717.4, 800, 724.5, 800]]
const FROM := 430.0
const TO := 732.0

## CIE 1931 (the fit of Wyman, Sloan and Shirley 2013), moved to the nearest colour a screen can show.
static func color(wave: float) -> Color:
	var nm := minf(wave, 680.0)  # beyond, the eye sees the same red, only dimmer
	var x := 0.362 * _lobe(nm, 442.0, 0.0624, 0.0374) + 1.056 * _lobe(nm, 599.8, 0.0264, 0.0323) - 0.065 * _lobe(nm, 501.1, 0.0490, 0.0382)
	var y := 0.821 * _lobe(nm, 568.8, 0.0213, 0.0247) + 0.286 * _lobe(nm, 530.9, 0.0613, 0.0322)
	var z := 1.217 * _lobe(nm, 437.0, 0.0845, 0.0278) + 0.681 * _lobe(nm, 459.0, 0.0385, 0.0725)
	var c := Vector3(3.2406 * x - 1.5372 * y - 0.4986 * z, -0.9689 * x + 1.8758 * y + 0.0415 * z, 0.0557 * x - 0.2040 * y + 1.0570 * z)
	c -= Vector3.ONE * minf(0.0, minf(c.x, minf(c.y, c.z)))
	c /= maxf(c.x, maxf(c.y, c.z))
	return Color(c.x, c.y, c.z).linear_to_srgb()
static func _lobe(x: float, middle: float, left: float, right: float) -> float:
	var t := (x - middle) * (left if x < middle else right)
	return exp(-0.5 * t * t)

## In its own colours, or all in one `ink` for the edge of the film.
static func draw(on: CanvasItem, film: int, r: Rect2, ink := Color.TRANSPARENT, strength := 1.0) -> void:
	if film >= LINES.size(): return  # a guest
	var lines: Array = LINES[film]
	var top := 1.0
	for i in range(1, lines.size(), 2): top = maxf(top, lines[i])
	var w := maxf(1.0, r.size.x / 90.0)
	for i in range(0, lines.size(), 2):
		var x: float = r.position.x + (lines[i] - FROM) / (TO - FROM) * r.size.x
		var k: float = pow(lines[i + 1] / top, 0.33)
		if ink.a > 0:
			on.draw_rect(Rect2(x - w * 0.6, r.position.y, w * 1.2, r.size.y), Color(ink, k))
			continue
		var c := color(lines[i])
		on.draw_rect(Rect2(x - w * 2, r.position.y, w * 4, r.size.y), Color(c, k * 0.16 * strength))
		on.draw_rect(Rect2(x - w * 0.6, r.position.y, w * 1.2, r.size.y), Color(c, k * strength))
