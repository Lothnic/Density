class_name Edge extends Node
## Prints what stands on a film's edge: the film's name and size, the number of the negative, and the spectrum where
## real film has its barcode. One picture at a time, drawn once and kept.

const SIDE := 1200.0
var _waiting: Array[Dictionary] = []
var _busy := false

## Calls `then`, a method of what wears the picture, unless that is gone by then.
func make(shape: FilmShape, film: int, number: int, then: Callable) -> void:
	_waiting.append({"shape": shape, "film": film, "number": number, "then": then})
	if not _busy: _work()

func _work() -> void:
	_busy = true
	while not _waiting.is_empty():
		var job: Dictionary = _waiting.pop_front()
		if not (job.then as Callable).is_valid(): continue
		var shape: FilmShape = job.shape
		var view := SubViewport.new()
		view.size = Vector2i(shape.size * SIDE / maxf(shape.size.x, shape.size.y))
		view.disable_3d = true
		view.msaa_2d = Viewport.MSAA_4X
		view.render_target_update_mode = SubViewport.UPDATE_ONCE
		var ink := Ink.new()
		ink.job = job
		ink.k = view.size.x / shape.size.x
		view.add_child(ink)
		add_child(view)
		await RenderingServer.frame_post_draw
		var image := view.get_texture().get_image()
		view.queue_free()
		image.convert(Image.FORMAT_R8)
		image.generate_mipmaps()
		if (job.then as Callable).is_valid(): job.then.call(ImageTexture.create_from_image(image))
	_busy = false

class Ink extends Control:
	var job: Dictionary
	var k: float  # pixels per millimetre
	var font := FontVariation.new()
	func _draw() -> void:
		var shape: FilmShape = job.shape
		if shape.format == 0: return  # too narrow for words
		var along := (shape.size.y if shape.upright else shape.size.x) * k
		var across := (shape.size.x if shape.upright else shape.size.y) * k
		if shape.upright: draw_set_transform(Vector2(shape.size.x * k, 0), PI / 2)
		font.base_font = Look.heavy
		font.spacing_glyph = roundi(0.08 * k)
		var size := roundi(1.62 * k)
		var top := 1.62 * k if shape.format == 1 else 1.95 * k
		var low := across - (0.5 if shape.format == 1 else 0.8) * k
		_say("%s %s" % [String(Look.films[job.film].name).to_upper(), ["8", "35", "120"][shape.format]], Vector2(1.6 * k, top), size)
		_say("DENSITY", Vector2(along * 0.62, top), size)
		_say(str(job.number), Vector2(along * 0.11, low), size)
		_say("%dA" % job.number, Vector2(along * 0.61, low), size)
		Spectrum.draw(self, job.film, Rect2(along * 0.24, low - 1.14 * k, along * 0.27, 1.16 * k), Color.WHITE)
	func _say(s: String, at: Vector2, size: int) -> void: draw_string(font, at, s, HORIZONTAL_ALIGNMENT_LEFT, -1, size)
