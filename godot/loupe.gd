class_name Loupe extends Control
## A magnified spot of the film in the developer, tied to it by a fine line. First its crystals, as the engine has them:
## those that caught enough light turn to silver, and dye forms around them. Then the film itself, with light behind it.

const WIDE := 15.0                    # um of film across it
const SLICE := 1.1                    # .. and what is shown of each layer's 3 um: in all of it no crystal could be told from the next
const EDGE := 1.0                     # crystals centred this far outside it still reach into it, um
# The story of a spot, in seconds:
const SEEN := 0.35                    # its crystals are there
const GROWS := 0.7                    # development begins ..
const GROWN := 2.5                    # .. and is over
const LIT := 3.2                      # the silver is gone and the light is on
const OVER := 4.4                     # time for another spot

var darkroom: Node
var negative := 0
var film_um := Vector2.ONE            # the whole negative
var where := Callable()               # a place on the negative, 0..1 -> on the window
var developed: Image                  # clear where nothing is developed yet

var shown := 1.0:                      # not `modulate`: that would change what the crystals' colours say
	set(k): shown = k; disc.modulate.a = k * _in; grains.look.set_shader_parameter("shown", k * _in); queue_redraw()
var _in := 0.0                         # it comes with its first crystals
var disc := ColorRect.new()
var grains := Grains.new()
var _look: ShaderMaterial
var _newest := Rect2()                # the tile that was developed last, 0..1
var _spot := Vector2(-1, -1)          # what it shows, 0..1
var _next := Vector2(-1, -1)          # .. and will show as soon as its crystals are known
var _by_hand := false
var _t := 0.0                         # into the story
var _clock := 0
var _reached := false                 # development has been at the spot
var _mark := Motion.Follow.new(0.0, 14.0)  # the marker's way from the last spot, 1 .. 0
var _mark_from := Vector2.ZERO
var _said := ""

func _init() -> void:
	mouse_filter = MOUSE_FILTER_IGNORE
	disc.mouse_filter = MOUSE_FILTER_IGNORE
	_look = ShaderMaterial.new()
	_look.shader = preload("res://shaders/disc.gdshader")
	disc.material = _look
	add_child(disc)
	add_child(grains)

func _ready() -> void:
	darkroom.picture.connect(_on_picture)
	darkroom.grains.connect(_on_grains)

var _open := false
func open(negative_: int, film_um_: Vector2) -> void:
	_open = true
	negative = negative_
	film_um = film_um_
	developed = null
	_spot = Vector2(-1, -1)
	_next = _spot
	_by_hand = false
	_said = ""
	grains.wear(PackedFloat32Array())
	_look.set_shader_parameter("look", null)
	_look.set_shader_parameter("lit", 0.0)
	hide()
func close() -> void:
	_open = false
	hide()
	darkroom.forget(&"loupe/film")
	darkroom.forget(&"loupe/grains")

func place(centre: Vector2, radius: float) -> void:
	position = (centre - Vector2.ONE * radius).round()
	size = Vector2.ONE * roundf(radius * 2)
	disc.position = -Vector2.ONE
	disc.size = size + Vector2.ONE * 2
	_look.set_shader_parameter("radius", size.x / 2)
	grains.scale = size / WIDE
	grains.position = -grains.scale * EDGE
	grains.look.set_shader_parameter("disc", Vector3(position.x + size.x / 2, position.y + size.y / 2, size.x / 2 - 1.5))
	queue_redraw()

## More of the film is developed.
func news(developed_: Image, newest: Rect2) -> void:
	if not _open: return                    # a film whose crystals can't be shown
	developed = developed_
	_newest = newest
	if not _by_hand and _next.x < 0.0 and (_spot.x < 0.0 or _t >= OVER): _wander()
func _wander() -> void: _go(_newest.position + _newest.size * Vector2(randf_range(0.2, 0.8), randf_range(0.2, 0.8)))

## The hand points at a place on the negative, or at none.
func point(at: Vector2) -> void:
	if not _open: return
	if at.x < 0.0:
		if _by_hand: _by_hand = false; _t = maxf(_t, OVER) if _spot.x >= 0.0 else _t; if _newest.has_area(): _wander()
		return
	_by_hand = true
	_go(at)

func _go(at: Vector2) -> void:
	_next = at
	_ask_grains(at)
func _ask_grains(at: Vector2) -> void: darkroom.ask_grains(&"loupe/grains", negative, at.x, at.y, WIDE + 2 * EDGE, WIDE + 2 * EDGE, SLICE)

func _on_grains(channel: StringName, crystals: PackedFloat32Array, trouble: String) -> void:
	if channel != &"loupe/grains" or not _open: return
	if _next.x < 0.0:                          # the same ones, after the developer has been there
		if not crystals.is_empty(): grains.wear(crystals)
		return
	_mark_from = _marker()
	_mark.set_now(1.0 if _spot.x >= 0.0 else 0.0)
	_mark.goal = 0.0
	_spot = _next
	_next = Vector2(-1, -1)
	_t = 0.0
	_clock = Time.get_ticks_msec()
	_reached = false
	if not visible: _in = 0.0; show()
	_was_there = _developed(_spot)
	grains.wear(crystals)
	var n := 0
	var caught := 0
	for i in range(0, crystals.size(), Grains.EACH):
		if Vector2(crystals[i + 3] - EDGE - WIDE / 2, crystals[i + 7] - EDGE - WIDE / 2).length() > WIDE / 2: continue
		n += 1
		caught += int(crystals[i + 15]) & 1
	_said = "" if trouble != "" else "%s crystals, %s caught enough light" % [Look.number(n), Look.number(caught)]
	Motion.wake()
var _was_there := false

func _on_picture(channel: StringName, image: Image, _trouble: String) -> void:
	if channel != &"loupe/film" or not image or not _reached: return
	_look.set_shader_parameter("look", ImageTexture.create_from_image(image))

func _developed(at: Vector2) -> bool:
	if not developed: return false
	var s := developed.get_size()
	return developed.get_pixel(clampi(int(at.x * s.x), 0, s.x - 1), clampi(int(at.y * s.y), 0, s.y - 1)).a > 0.5

func step() -> bool:
	if not visible: return false
	# By the clock, however long the frames take while the card is at work.
	var now := Time.get_ticks_msec()
	var dt := minf((now - _clock) / 1000.0, 0.25)
	_clock = now
	var moving := _mark.step(dt, 1e-3)
	if _in < 1.0:
		_in = minf(1.0, _in + dt / Motion.time(0.3))
		shown = shown
		moving = true
	# Crystals the developer hasn't reached stay as they are.
	if _t < OVER and (_t < GROWS or _developed(_spot)):
		_t += dt
		moving = true
		if _t >= GROWS and not _reached:
			_reached = true
			if not _was_there: _ask_grains(_spot)
			var pitch := maxf(0.05, WIDE / size.x)
			var n := ceili(WIDE / pitch)
			darkroom.ask_closer(&"loupe/film", negative, _spot.x, _spot.y, pitch, n, n, null)
		var lit := smoothstep(GROWN, LIT, _t) if _t > GROWN else 1.0 - smoothstep(0.0, SEEN, _t)
		_look.set_shader_parameter("lit", lit)
		grains.t = clampf((_t - GROWS) / (GROWN - GROWS), 0.0, 1.0)
		grains.look.set_shader_parameter("crystals", smoothstep(0.0, SEEN, _t) * (1.0 - smoothstep(GROWN, LIT, _t)))
		grains.look.set_shader_parameter("clouds", 1.0 - smoothstep(GROWN + 0.2, LIT, _t))
		if _t >= OVER and not _by_hand and _next.x < 0.0: _wander()
	if moving: queue_redraw()
	return moving

func _marker() -> Vector2: return where.call(_spot).lerp(_mark_from, _mark.x) if _spot.x >= 0.0 else Vector2.ZERO

func _draw() -> void:
	if _spot.x < 0.0: return
	var u := Look.u
	var r := size.x / 2
	var middle := Vector2(r, r)
	var p := _marker() - position
	draw_arc(p, 5, 0, TAU, 24, Color(Look.TEXT, shown * _in), 1.0, true)
	var from := p + (middle - p).normalized() * 5.5
	draw_line(from, middle + (from - middle).normalized() * r, Color(Look.TEXT, 0.55 * shown * _in), 1.0, true)
	# The scale: a round number of micrometres.
	var quiet := Color(Look.QUIET, shown * _in)
	var um := Look.round_number(WIDE * 90 * u / size.x)
	var w := um * size.x / WIDE
	var y := size.y + 26 * u
	draw_rect(Rect2(roundf(r - w / 2), roundf(y), roundf(w), 2), quiet)
	Look.text(self, Vector2(r, y + 6 * u + Look.px(18)), Look.length(um), 18, quiet, 0.5)
	Look.text(self, Vector2(r, y + 40 * u + Look.px(18)), _said, 18, quiet, 0.5)
