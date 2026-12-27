class_name Shelf extends Strip
## The films. Closed, the chosen one lies on top of the others and takes the same little room however many there are; pressed,
## all lie side by side, those for the same light together. More than fit in the window move along with the choice.

signal turned(open: bool)

var open := false
var pictures := {}                 # film's place in the row -> your photograph on it
var groups: Array = []             # .. -> what the film is for
var room_ := 1e5                   # the widest it may be
var _slide := Motion.Follow.new(0.0, 14.0)
var _turn := Motion.Follow.new(1.0, 13.0)
var _was: Array[Rect2] = []        # where they lay before it was opened or closed, on the window

const BEHIND := 3                  # that many show from under the chosen one

func _init(names_: Array, groups_: Array) -> void:
	super(Kind.FRAMES, "Film", names_.size(), "")
	names = names_
	groups = groups_

## The ones to show first: the chosen film, then those that lie behind it, in this order.
func wanted() -> Array:
	return range(count if open else mini(count, BEHIND + 1)).map(func(k: int) -> int: return (roundi(value) + k) % count)

func turn(on: bool) -> void:
	if on == open or count < 2: return
	_was.assign(range(count).map(func(i: int) -> Rect2: return Rect2(global_position + _now(i).position, _now(i).size)))
	open = on
	_over = -1.0
	turned.emit(on)                  # .. which gives it its new place
	_slide.set_now(_far())
	_turn.set_now(0.0)
	_turn.goal = 1.0
	Motion.wake()

## Closed and still, for the next photograph.
func put_away() -> void:
	open = false
	_turn.set_now(1.0)

func fit() -> void:
	super()
	var w := roundf(frame * Look.u) + mini(count - 1, BEHIND) * _step()
	if open: w = minf(_left(count - 1) + roundf(frame * Look.u), room_)
	size.x = w
	clip_contents = open and w >= room_ and _turn.x == 1.0
	_slide.goal = _far()

func _step() -> float: return roundf(8 * Look.u)
## Where the open row has film i, and how far it has moved to show the chosen one with something of its neighbours.
func _left(i: int) -> float:
	var x := i * _pitch()
	for j in range(1, i + 1): if groups[j] != groups[j - 1]: x += roundf(26 * Look.u)
	return x
func _far() -> float:
	if not open: return 0.0
	var most := maxf(0.0, _left(count - 1) + roundf(frame * Look.u) - size.x)
	var x := _left(roundi(value))
	return clampf(clampf(_slide.goal, x + 1.6 * _pitch() - size.x, x - 0.6 * _pitch()), 0.0, most)

func _rect(i: int) -> Rect2:
	if open: return Rect2(_left(i) - roundf(_slide.x), 0, roundf(frame * Look.u), _tall())
	var k := mini((i - roundi(value) + count) % count, BEHIND)
	return Rect2(k * _step(), k * _step() / 2, roundf(frame * Look.u), _tall() - k * _step())
## .. and on the way there.
func _now(i: int) -> Rect2:
	var r := _rect(i)
	if _turn.x >= 1.0 or _was.size() != count: return r
	var from := Rect2(_was[i].position - global_position, _was[i].size)
	return Rect2(from.position.lerp(r.position, _turn.x), from.size.lerp(r.size, _turn.x))

func step(dt: float) -> bool:
	var moving := _slide.step(dt, 0.3)
	if _turn.step(dt, 2e-3):
		moving = true
		if _turn.x == 1.0: fit()
	if moving: queue_redraw()
	return moving

func _at(x: float) -> float:
	if not open: return value
	for i in count: if x < _rect(i).end.x + 3 * Look.u: return i
	return count - 1

func _choose(v: float) -> void:
	super(v)
	_slide.goal = _far()
	Motion.wake()

func _gui_input(event: InputEvent) -> void:
	var b := event as InputEventMouseButton
	if b and b.button_index == MOUSE_BUTTON_LEFT:
		_held = b.pressed and open
		if b.pressed:
			if open and _at(b.position.x) != value: _choose(_at(b.position.x))
			else: _held = false; turn(not open)
		elif _by_hand: release_focus()
		accept_event()
	elif event.is_action_pressed("ui_accept"): turn(not open); accept_event()
	else: super(event)

func _draw() -> void:
	var u := Look.u
	var here := roundi(value)
	var y := _tall() + 9 * u + Look.px(20)
	var out := _turn.x if open else 1.0 - _turn.x       # how far it is open
	for n in range(count - 1, -1, -1):                  # the chosen one last: it lies on top
		var i := (here + n) % count
		var r := _now(i)
		if r.end.x < 0 or r.position.x > size.x and clip_contents: continue
		draw_rect(r.grow(1), Look.DARK)
		var k := 1.0 if n == 0 else lerpf(0.75 - 0.15 * mini(n, BEHIND), 0.95 if i == roundi(_over) else 0.7, out)
		var t: Texture2D = pictures.get(i)
		if t: draw_texture_rect_region(t, r, Rect2(part.position * t.get_size(), part.size * t.get_size()), Color(k, k, k))
		else: draw_rect(r, Color(1, 1, 1, 0.03))
		if n == 0: draw_rect(r.grow(-1) if clip_contents else r.grow(3), Look.TEXT, false, 2)
		var ink := Color(Look.TEXT if n == 0 else Look.QUIET, 1.0 if n == 0 else smoothstep(0.7, 1.0, out))
		var w := Look.text(self, Vector2(r.position.x, y), names[i], 20, ink)
		if n == 0 or out == 1.0: Spectrum.draw(self, Look.offered()[i], Rect2(r.position.x + w + 8 * u, _tall() + 13 * u, r.size.x - w - 8 * u, 13 * u), Color.TRANSPARENT, 1.0 if n == 0 else 0.5)
	if has_focus() and not _by_hand: draw_rect(Rect2(0, size.y - 2, size.x, 2), Look.TEXT)
