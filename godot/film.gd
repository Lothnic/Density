class_name FilmShape
## The shape of a piece of film for a picture, in millimetres. The frame's long side is what the simulation uses
## (latent/recipe.h); margins are those of the real formats.

const LONG := [5.8, 36.0, 56.0]                          # Super 8, 35 mm, medium
const NAMES := ["Super 8", "35 mm", "Medium format"]
const MARGIN := [[1.5, 0.15, 0.7, 0.15], [1.0, 5.5, 1.0, 5.5], [2.75, 1.5, 2.75, 1.5]]  # of a wide picture: left, top, right, bottom

var size: Vector2
var gate: Rect2
var upright: bool    # the film runs up and down
var format: int

func _init(aspect: float, format_: int) -> void:
	format = format_
	var tall := aspect < 1.0
	var long: float = LONG[format]
	var m: Array = MARGIN[format]
	if tall: m = [m[1], m[0], m[3], m[2]]
	gate = Rect2(m[0], m[1], long * minf(aspect, 1.0), long / maxf(aspect, 1.0))
	size = gate.size + Vector2(m[0] + m[2], m[1] + m[3])
	upright = tall == (format == 1)
