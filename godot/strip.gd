class_name Strip extends Control
## A row of small prints of your own photograph, one for every setting: the test strip of a darkroom. Press the one you
## like or drag across; the wheel and the arrow keys go one further, a double click puts it back.

signal picked(value: float)
signal over(help: String)

enum Kind { FRAMES, BANDS, SIZES } # a frame for each, one picture cut into bands, one on three sizes of film
const TALL := 84.0
const WIDE := { Kind.FRAMES: 126.0, Kind.BANDS: 42.0, Kind.SIZES: 0.0 }

var kind: Kind
var count := 0
var title := ""
var names: Array = []
var help := ""
var about := Callable()            # .. or what to say about the picture under the pointer
var fine := false                  # may rest between two of its pictures
var normal := 0.0
var value := 0.0:
	set(v): value = v; queue_redraw(); queue_accessibility_update()
var say := Callable()              # value -> text, when there are no names
var looks: Texture2D:              # `count` pictures side by side
	set(t): looks = t; queue_redraw()
var which := 0                     # .. for SIZES: the one to show
var part := Rect2(0, 0, 1, 1)      # what is shown of each
var aspect := 1.5                  # of the photograph
var frame := 126.0                 # width of one frame
var full := 126.0                  # .. where there is room
var _held := false
var _by_hand := false
var _over := -1.0

func _init(kind_: Kind, title_: String, count_: int, help_: String) -> void:
	kind = kind_; title = title_; count = count_; help = help_
	focus_mode = FOCUS_ALL
	mouse_default_cursor_shape = CURSOR_POINTING_HAND
	accessibility_name = title
	focus_entered.connect(func() -> void:
		_by_hand = Input.is_mouse_button_pressed(MOUSE_BUTTON_LEFT)
		over.emit(help); queue_redraw())
	focus_exited.connect(func() -> void: over.emit(""); queue_redraw())
	mouse_entered.connect(func() -> void: over.emit(help))
	mouse_exited.connect(func() -> void: _over = -1.0; over.emit(""); queue_redraw())

func fit() -> void:
	var u := Look.u
	var w := count * frame * u
	if kind == Kind.FRAMES: w = count * roundf(frame * u) + (count - 1) * roundf(6 * u)
	elif kind == Kind.SIZES: w = roundf(290 * u)
	size = Vector2(roundf(w), roundf(TALL * u) + Look.px(20) * 1.5 + 10 * u)

func _tall() -> float: return roundf(TALL * Look.u)
func _pitch() -> float: return roundf(frame * Look.u) + roundf(6 * Look.u)

## The place of picture i.
func _rect(i: int) -> Rect2:
	match kind:
		Kind.FRAMES: return Rect2(i * _pitch(), 0, roundf(frame * Look.u), _tall())
		Kind.BANDS:
			var a := roundf(size.x * i / count)
			return Rect2(a, 0, roundf(size.x * (i + 1) / count) - a, _tall())
	# Super 8 is a tenth of medium format: to scale it would be a speck.
	var long: float = sqrt(FilmShape.LONG[i] / FilmShape.LONG[2]) * minf(_tall() * maxf(aspect, 1.0), 100 * Look.u if aspect >= 1.0 else _tall())
	var s := (Vector2(long * minf(aspect, 1.0), long / maxf(aspect, 1.0))).round()
	return Rect2(_column(i).get_center().x - roundf(s.x / 2), _tall() - s.y, s.x, s.y)
func _column(i: int) -> Rect2:
	if kind != Kind.SIZES: return _rect(i)
	var ends: Array = [0.0, 0.22, 0.54, 1.0]
	return Rect2(size.x * ends[i], 0, size.x * (ends[i + 1] - ends[i]), size.y)

func _at(x: float) -> float:
	if fine:
		var v := clampf(x / size.x * count - 0.5, 0, count - 1)
		return normal if absf(v - normal) < 0.16 else v
	for i in count:
		if x < _column(i).end.x + (3 * Look.u if kind == Kind.FRAMES else 0.0): return i
	return count - 1

func _choose(v: float) -> void:
	v = clampf(v, 0, count - 1)
	if not fine: v = roundf(v)
	if v == value: return
	value = v
	picked.emit(v)

func _gui_input(event: InputEvent) -> void:
	if event is InputEventMouseButton:
		var b := event as InputEventMouseButton
		if b.button_index == MOUSE_BUTTON_LEFT:
			_held = b.pressed
			if not _held and _by_hand: release_focus()
			if b.pressed and b.double_click: _choose(normal)
			elif b.pressed: _choose(_at(b.position.x))
			accept_event()
		elif b.pressed and b.button_index in [MOUSE_BUTTON_WHEEL_UP, MOUSE_BUTTON_WHEEL_DOWN, MOUSE_BUTTON_WHEEL_LEFT, MOUSE_BUTTON_WHEEL_RIGHT]:
			_wheel += (1.0 if b.button_index in [MOUSE_BUTTON_WHEEL_UP, MOUSE_BUTTON_WHEEL_RIGHT] else -1.0) * (b.factor if b.factor > 0 else 1.0)
			while absf(_wheel) >= 1.0:
				_choose(value + signf(_wheel) * (0.2 if fine else 1.0))
				_wheel -= signf(_wheel)
			accept_event()
	elif event is InputEventMouseMotion:
		var m := event as InputEventMouseMotion
		if _held: _choose(_at(m.position.x))
		var o := _at(m.position.x)
		if o != _over:
			_over = o
			queue_redraw()
			if about.is_valid(): over.emit(about.call(roundi(o)))
	elif event.is_action_pressed("ui_left", true): _choose(value - (0.2 if fine else 1.0)); accept_event()
	elif event.is_action_pressed("ui_right", true): _choose(value + (0.2 if fine else 1.0)); accept_event()
	elif event.is_action_pressed("ui_home"): _choose(normal); accept_event()
var _wheel := 0.0

func _draw() -> void:
	var u := Look.u
	var y := _tall() + 9 * u + Look.px(20)
	var here := roundi(value)
	for i in count:
		var r := _rect(i)
		var k := 1.0 if kind == Kind.BANDS or i == here else 0.8 if i == roundi(_over) else 0.5
		if looks: _picture(i, r, k)
		else: draw_rect(r, Color(1, 1, 1, 0.03))
	if fine:
		var x := roundf(clampf((value + 0.5) / count, 0, 1) * size.x)
		draw_rect(Rect2(x - 2, -5 * u, 4, _tall() + 10 * u), Look.DARK)
		draw_rect(Rect2(x - 1, -5 * u, 2, _tall() + 10 * u), Look.TEXT)
	else:
		draw_rect(_rect(here).grow(3), Look.TEXT, false, 2)
	if names.is_empty():
		Look.text(self, Vector2(0, y), title, 20, Look.QUIET)
		Look.text(self, Vector2(size.x, y), say.call(value), 20, Look.TEXT, 1.0)
	else:
		for i in count:
			var c := _column(i)
			var s: String = names[i]
			if kind == Kind.SIZES: Look.text(self, Vector2(c.get_center().x, y), s, 20, Look.TEXT if i == here else Look.QUIET, 0.5)
			else: Look.text(self, Vector2(c.position.x, y), s, 20, Look.TEXT if i == here else Look.QUIET)
	if has_focus() and not _by_hand: draw_rect(Rect2(0, size.y - 2, size.x, 2), Look.TEXT)

func _picture(i: int, r: Rect2, k: float) -> void:
	var n := 2 if kind == Kind.SIZES else count
	var one := Vector2(looks.get_width() / float(n), looks.get_height())
	var from := part
	if kind == Kind.BANDS and aspect >= 1.0: from = Rect2(part.position.x + part.size.x * i / count, part.position.y, part.size.x / count, part.size.y)
	elif kind == Kind.SIZES: from = Rect2(0, 0, 1, 1)
	var j := which if kind == Kind.SIZES else i
	draw_texture_rect_region(looks, r, Rect2(from.position * one + Vector2(j * one.x, 0), from.size * one), Color(k, k, k))

func _notification(what: int) -> void:
	if what == NOTIFICATION_ACCESSIBILITY_UPDATE:
		var e := get_accessibility_element()
		AccessibilityServer.update_set_role(e, AccessibilityServer.ROLE_SLIDER)
		AccessibilityServer.update_set_num_value(e, value)
		AccessibilityServer.update_set_num_range(e, 0, count - 1)
		AccessibilityServer.update_set_value(e, str(names[roundi(value)]) if not names.is_empty() else str(say.call(value)) if say.is_valid() else "")
		AccessibilityServer.update_add_action(e, AccessibilityServer.ACTION_INCREMENT, func(_d: Variant) -> void: _choose(value + (0.2 if fine else 1.0)))
		AccessibilityServer.update_add_action(e, AccessibilityServer.ACTION_DECREMENT, func(_d: Variant) -> void: _choose(value - (0.2 if fine else 1.0)))
