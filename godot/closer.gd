class_name Closer extends Node
## How you look at the piece in front of you: all of it, or closer, down to single crystals. It puts the eye in its
## place and gives the piece the sharpest picture there is of what can be seen.

signal moved                                  # another view
signal unable(reason: String)                 # why there are no crystals to see

const DEEPEST := 0.05                         # um of film on a pixel
const REST := 0.08                            # how long a view must rest before its crystals are asked for, seconds
const QUICK := 160000.0                       # points of the first, coarse answer

var room: Room
var darkroom: Node

var piece: Piece
var rest := Rect2()                           # the picture on the window when you look at all of it, in pixels
var part := Rect2(0, 0, 1, 1)                 # which part of the negative it shows
var negative := 0
var adjust: Variant = null                    # a print; null: the negative itself
var film_um := Vector2.ONE                    # the whole negative
var pixel := 1.0                              # um to one of its own pixels
var deep := false                             # there are crystals to see
var whole := Callable()                       # (channel, long side) asks for the whole picture
var whole_part := false                       # .. which shows `part` only
var flat := false                             # on the easel, without its clip

var _place := Rect2()                         # the picture, in the room's units from the clip
var _z := Motion.Follow.new(0.0, 15.0)        # how much closer, in doublings
var _x := 0.0                                 # the corner of the whole negative on the window
var _y := 0.0
var _pin_at := Vector2.ZERO                   # what stays where it is while the scale changes: on the window ..
var _pin_x := 0.0                             # .. and on the negative, 0..1
var _pin_y := 0.0
var _rested := 0.0
var _asked := 0
var _views := {}                              # question -> where its answer belongs on the negative
var _close := Rect2()                         # what the close-up shows, 0..1 of the negative
var _close_k := 0.0
var _fine := false
var _whole_side := 0
var _whole_size := Vector2.ZERO

func _ready() -> void:
	darkroom.picture.connect(_on_picture)
	darkroom.grains.connect(_on_grains)
	grains.look.set_shader_parameter("traces", true)
	grains.show_behind_parent = true
	grains.hide()

# ---- the crystals: where developer has been only the outlines of those that became dye, for the real ones are dissolved

const CRYSTALS := 0.13                        # um on a pixel where they begin to show
var grains := Grains.new()
var _grains_at := Vector2.ZERO                # the corner of what is shown, 0..1 of the negative
var _grains_next := Vector2.ZERO
var _told := ""                               # what there is to say about them
func _want_grains(seen: Rect2) -> void:
	if adjust != null or um() > CRYSTALS: return
	var w := seen.size.x * um() + 4.0
	var h := seen.size.y * um() + 4.0
	var x := (seen.get_center().x - _x) / width()
	var y := (seen.get_center().y - _y) / height()
	_grains_next = Vector2(x - w / 2.0 / film_um.x, y - h / 2.0 / film_um.y)
	darkroom.ask_grains(&"front/crystals", negative, x, y, w, h, 1.1)
func _on_grains(channel: StringName, crystals: PackedFloat32Array, _trouble: String) -> void:
	if channel != &"front/crystals" or not piece: return
	_grains_at = _grains_next
	grains.wear(crystals)
	_told = ""
	for i in range(15, crystals.size(), Grains.EACH * maxi(1, crystals.size() / Grains.EACH / 500)):      # some of them will do
		var became := int(crystals[i])
		if became & 4 == 0: _told = "Not developed yet. A crystal with a bright speck has caught light"
		elif became & 2: _told = "The outlines are the crystals that caught light"; break
	_put_grains()
	grains.queue_redraw()      # or it keeps the empty extent it was first drawn with, and is never drawn
	Motion.wake()
func _put_grains() -> void:
	var k := smoothstep(CRYSTALS, CRYSTALS * 0.55, um()) if adjust == null and deep else 0.0
	grains.visible = k > 0.0
	grains.position = Vector2(_x + _grains_at.x * width(), _y + _grains_at.y * height())
	grains.scale = Vector2.ONE / um()
	grains.look.set_shader_parameter("shown", k)

# ---- the view

## A piece, or another picture on the same piece, inside `frame` on the window.
func look_at(p: Piece, frame: Rect2, now := false) -> void:
	piece = p
	var o := p.outline()
	_place = p.paper_picture() if p.state == Piece.State.PRINTED and p.lift < 0.5 else p.film_picture()
	# Whole pixels: a picture made as large as it is shown is then shown as it is.
	var k := minf(frame.size.x / o.size.x, frame.size.y / o.size.y)
	k = maxf(16.0, roundf(_place.size.x * k)) / _place.size.x
	var at := (frame.get_center() - o.get_center() * k + _place.position * k).round()
	rest = Rect2(at, _place.size * k)
	_z.set_now(0.0)
	_unpin()
	_aim(now)

## Starts from where the picture is now on the window.
func from(was: Rect2) -> void:
	var goal := rest
	rest = was
	_unpin()
	_aim(true)
	rest = goal
	_unpin()
	_aim(false)

func zoomed() -> bool: return _z.x > 0.02 or _z.goal > 0.0
func zoom() -> float: return pow(2.0, _z.x)
func width() -> float: return rest.size.x / part.size.x * zoom()
func height() -> float: return rest.size.y / part.size.y * zoom()
func um() -> float: return film_um.x / width()
func deepest() -> float:
	var most := film_um.x / (rest.size.x / part.size.x)
	return maxf(0.0, log(most / (DEEPEST if deep else pixel * 0.33)) / log(2.0))
## The picture on the window as it is seen now.
func picture() -> Rect2:
	return Rect2(_x + part.position.x * width(), _y + part.position.y * height(), part.size.x * width(), part.size.y * height())

## `by` doublings closer; what is at `at` stays there.
func go(at: Vector2, by: float) -> void:
	if not piece or room.flying(): return
	_pin(at)
	_z.goal = clampf(_z.goal + by, 0.0, deepest())
	_rested = 0.0
	_fine = false
	if _asked:                                            # nobody waits for a view that has been left
		darkroom.forget(StringName("front/close/%d" % _asked))
		_views.erase(_asked)
		_asked = 0
	if deep and _z.goal > 0.0 and _ready_for != negative:   # the first look into a film takes a second longer: it starts now
		_ready_for = negative
		darkroom.ask_closer(&"front/ahead", negative, 0.5, 0.5, pixel, 8, 8, null)
	Motion.wake()
## All of it, or as it is pixel for pixel.
func toggle(at: Vector2) -> void:
	if zoomed(): back()
	else: go(at, maxf(1.0, log(film_um.x / pixel / width()) / log(2.0)))
func back() -> void:
	_pin(rest.get_center() if not zoomed() else picture().get_center())
	_z.goal = 0.0
	Motion.wake()
func drag(by: Vector2) -> void:
	_x += by.x
	_y += by.y
	_z.goal = _z.x
	_z.speed = 0.0
	_clamp()
	_unpin()
	_aim(true)
	Motion.wake()

var _ready_for := 0

func _pin(at: Vector2) -> void:
	_pin_at = at
	_pin_x = (at.x - _x) / width()
	_pin_y = (at.y - _y) / height()
func _unpin() -> void:
	_x = rest.position.x - part.position.x * width() if _z.x == 0.0 else _x
	_y = rest.position.y - part.position.y * height() if _z.x == 0.0 else _y
	_rested = 0.0
	_fine = false

## The picture always covers at least the place where all of it is seen.
func _clamp() -> void:
	var w := width()
	var h := height()
	_x = clampf(_x, rest.end.x - part.end.x * w, rest.position.x - part.position.x * w)
	_y = clampf(_y, rest.end.y - part.end.y * h, rest.position.y - part.position.y * h)

func _aim(now: bool) -> void:
	var window := get_viewport().get_visible_rect().size
	var p := picture()
	var k := p.size.x / _place.size.x                    # pixels per unit
	var clip := p.position - _place.position * k         # where the clip is
	room.aim(piece.home() + Vector3((window.x / 2 - clip.x) / k, -(window.y / 2 - clip.y) / k, window.y / (2.0 * k * tan(deg_to_rad(Room.FOV / 2)))), now)
	piece.bare = 1.0 if flat else clampf((zoom() - 1.0) * 3.0, 0.0, 1.0)
	_put_close()
	moved.emit()

func step(dt: float) -> bool:
	if not piece: return false
	var moving := _z.step(dt, 1e-3)
	if moving:
		_hold()
		_aim(true)
		_want_whole()
	if deep and not _fine:
		var now := [_z.x, _x, _y]                          # what is asked for is what will be seen once this has come to rest
		if moving: _z.x = _z.goal; _hold()
		if um() < pixel * 0.7:
			_rested += dt
			moving = true
			if _rested > REST and _asked == 0: _ask()
		_z.x = now[0]; _x = now[1]; _y = now[2]
	_late = _late + dt if deep and um() < pixel * 0.7 and _close_k == 0.0 else 0.0
	if _close_k > 0.0 and _close_k < 1.0:
		_close_k = minf(1.0, _close_k + dt / Motion.time(0.16))
		_look().set_shader_parameter("close_k", _close_k)
		moving = true
	return moving

## What is pinned stays where it is.
func _hold() -> void:
	_x = _pin_at.x - _pin_x * width()
	_y = _pin_at.y - _pin_y * height()
	_clamp()

## What there is to say about what you see.
func word() -> String:
	if _late > 0.35: return "Finding the crystals"        # the film's own picture is all blur this close
	return _told if grains.visible and um() < CRYSTALS * 0.7 else ""
var _late := 0.0

## Another part of this film is developed. Where it can be seen, the close-up is out of date.
func news(newest: Rect2) -> void:
	if not deep or _z.goal <= 0.0 or not _fine: return
	if Rect2(_x + newest.position.x * width(), _y + newest.position.y * height(), newest.size.x * width(), newest.size.y * height()).intersects(get_viewport().get_visible_rect()):
		_fine = false
		_rested = REST - 0.4                               # they come quickly one after the other

# ---- pictures

func _look() -> ShaderMaterial: return piece.film_look if adjust == null else piece.paper_look

## The thing shown is another one, or looks different: all its pictures are made again. The old ones stay until then.
func renew(keep := false) -> void:
	if not keep: forget()
	_fine = false
	_rested = 0.0
	_asked = 0
	_whole_side = 0
	_want_whole()
func forget() -> void:
	darkroom.forget(&"front/whole")
	darkroom.forget(&"front/crystals")
	grains.wear(PackedFloat32Array())
	_told = ""
	for q: int in _views: darkroom.forget(StringName("front/close/%d" % q))
	_views.clear()
	_asked = 0
	_close_k = 0.0
	if piece:
		for l: ShaderMaterial in [piece.film_look, piece.paper_look]:
			l.set_shader_parameter("close_k", 0.0)
			l.set_shader_parameter("close", null)

func _want_whole() -> void:
	if not whole.is_valid(): return
	var seen := Vector2(width(), height()) if not whole_part else picture().size
	var side := roundi(maxf(seen.x, seen.y))
	if _z.goal > 0.0 or _z.x > 0.0:                      # closer: as large as it was made, once
		var own := film_um / pixel * (part.size if whole_part else Vector2.ONE)
		side = mini(roundi(maxf(own.x, own.y)), 8192)
		if side <= _whole_side: return
	if side == _whole_side: return
	_whole_side = side
	whole.call(&"front/whole", side)

## The crystals in view, quickly and coarse first, then point for pixel.
func _ask() -> void:
	var window := Rect2(Vector2.ZERO, get_viewport().get_visible_rect().size)
	var seen := picture().intersection(window)
	if seen.size.x < 2 or seen.size.y < 2: return
	var pitch := um()
	var coarse := sqrt(seen.get_area() / QUICK)
	var first := _close_k == 0.0 or not _covers(seen)
	if first and coarse > 1.5 and pitch * coarse < pixel * 0.7: pitch *= coarse
	else: _fine = true; _want_grains(seen)
	var w := ceili(seen.size.x * um() / pitch) + 2
	var h := ceili(seen.size.y * um() / pitch) + 2
	var x := (seen.get_center().x - _x) / width()
	var y := (seen.get_center().y - _y) / height()
	# Points lie on whole multiples of the pitch (latent/closer.h).
	var across := film_um.x / pitch
	var down := film_um.y / pitch
	_number += 1
	_asked = _number
	_views[_number] = [Rect2(roundf(x * across - w / 2.0) / across, roundf(y * down - h / 2.0) / down, w / across, h / down)]
	darkroom.ask_closer(StringName("front/close/%d" % _number), negative, x, y, pitch, w, h, adjust)
var _number := 0

func _covers(seen: Rect2) -> bool:
	var c := Rect2(_x + _close.position.x * width(), _y + _close.position.y * height(), _close.size.x * width(), _close.size.y * height())
	return c.grow(2).encloses(seen)

func _put_close() -> void:
	_put_grains()
	if _close_k <= 0.0: return
	piece.film_look.set_shader_parameter("close_all", smoothstep(3.0, 1.0, um()))      # the stain's edge is far wider than such a view
	_look().set_shader_parameter("close_at", Vector4(_x + _close.position.x * width(), _y + _close.position.y * height(), _close.size.x * width(), _close.size.y * height()))

func _on_picture(channel: StringName, image: Image, trouble: String) -> void:
	var s := String(channel)
	if s == "front/whole":
		if image and piece: _wear(image)
	elif s.begins_with("front/close/"):
		var q := int(s.get_slice("/", 2))
		if not _views.has(q): return
		var at: Rect2 = _views[q][0]
		_views.erase(q)
		if q == _asked: _asked = 0
		if not piece: return
		if not image:
			if trouble != "": deep = false; unable.emit(trouble)
			return
		_close = at
		var first := _close_k == 0.0
		_look().set_shader_parameter("close", ImageTexture.create_from_image(image))
		_close_k = 0.01 if first else 1.0
		_look().set_shader_parameter("close_k", _close_k)
		_put_close()
	Motion.wake()

func _wear(image: Image) -> void:
	var t := ImageTexture.create_from_image(image)
	_look().set_shader_parameter("now", t)
	if adjust == null and room.glow.get_parent() == piece: room.glow.around(piece, t)
	if adjust != null: piece.paper_look.set_shader_parameter("part", Vector4(0, 0, 1, 1) if whole_part else Vector4(part.position.x, part.position.y, part.size.x, part.size.y))
	_whole_size = image.get_size()
	Motion.wake()
