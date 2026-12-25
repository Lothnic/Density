class_name Easel extends Control
## Cropping, on the print itself, between the dark blades of an enlarger's easel: drag an edge, a corner, or all of it. It
## holds on gently to the shapes people use; Shift keeps the shape it has.

signal cropped(crop: Rect2)
signal done

const SHAPES := { 1.0: "1:1", 1.25: "5:4", 1.33333: "4:3", 1.5: "3:2", 1.77778: "16:9" }
const LEAST := 0.06

var paper := Rect2():              # the whole picture on the window
	set(r): paper = r; queue_redraw()
var sheet := Rect2()               # .. and the paper it is on
var crop := Rect2(0, 0, 1, 1):
	set(r): crop = r; queue_redraw()
var _side := Vector2i.ZERO         # which edges are held: -1 left or top, 1 right or bottom
var _held := false
var _from := Vector2.ZERO
var _was := Rect2()
var _shape := ""

func _init() -> void:
	set_anchors_and_offsets_preset(PRESET_FULL_RECT)
	focus_mode = FOCUS_NONE

func frame() -> Rect2: return Rect2(paper.position + crop.position * paper.size, crop.size * paper.size)

func _grip(at: Vector2) -> Vector2i:
	var f := frame()
	var near := 18 * Look.u
	if not f.grow(near).has_point(at): return Vector2i.ZERO
	var s := Vector2i.ZERO
	if absf(at.x - f.position.x) < near: s.x = -1
	elif absf(at.x - f.end.x) < near: s.x = 1
	if absf(at.y - f.position.y) < near: s.y = -1
	elif absf(at.y - f.end.y) < near: s.y = 1
	return s

func _gui_input(event: InputEvent) -> void:
	if event is InputEventMouseButton and event.button_index == MOUSE_BUTTON_LEFT:
		if event.pressed:
			_side = _grip(event.position)
			if _side == Vector2i.ZERO and not frame().has_point(event.position): done.emit(); return
			if event.double_click and _side == Vector2i.ZERO: crop = Rect2(0, 0, 1, 1); cropped.emit(crop); return
			_held = true
			_from = event.position
			_was = crop
		else:
			_held = false
			_shape = ""
		queue_redraw()
	elif event is InputEventMouseMotion:
		if _held: _drag((event.position - _from) / paper.size, event.shift_pressed)
		else:
			var s := _grip(event.position)
			mouse_default_cursor_shape = [CURSOR_ARROW, CURSOR_MOVE][int(frame().has_point(event.position))] if s == Vector2i.ZERO \
				else CURSOR_HSIZE if s.y == 0 else CURSOR_VSIZE if s.x == 0 else CURSOR_FDIAGSIZE if s.x == s.y else CURSOR_BDIAGSIZE

func _drag(by: Vector2, keep: bool) -> void:
	var c := _was
	if _side == Vector2i.ZERO:
		c.position = (c.position + by).clamp(Vector2.ZERO, Vector2.ONE - c.size)
	else:
		if _side.x < 0: c.position.x = clampf(_was.position.x + by.x, 0, _was.end.x - LEAST); c.size.x = _was.end.x - c.position.x
		elif _side.x > 0: c.size.x = clampf(_was.size.x + by.x, LEAST, 1 - _was.position.x)
		if _side.y < 0: c.position.y = clampf(_was.position.y + by.y, 0, _was.end.y - LEAST); c.size.y = _was.end.y - c.position.y
		elif _side.y > 0: c.size.y = clampf(_was.size.y + by.y, LEAST, 1 - _was.position.y)
		c = _shaped(c, keep)
	crop = c
	cropped.emit(c)

## By the arrow keys: all of it a little further, or with `grow` its right and lower edge.
func nudge(by: Vector2, grow: bool) -> void:
	by *= 0.01
	if grow: crop = Rect2(crop.position, (crop.size + by).clamp(Vector2.ONE * LEAST, Vector2.ONE - crop.position))
	else: crop = Rect2((crop.position + by).clamp(Vector2.ZERO, Vector2.ONE - crop.size), crop.size)
	cropped.emit(crop)

## Close to a shape people use, it is that shape.
func _shaped(c: Rect2, keep: bool) -> Rect2:
	var whole := paper.size.x / paper.size.y
	var is_ := c.size.x / c.size.y * whole
	var to := 0.0
	_shape = ""
	if keep:
		to = _was.size.x / _was.size.y * whole
	else:
		var near := 0.018
		var all := {}
		for s: float in SHAPES: all[s] = SHAPES[s]; all[1.0 / s] = ":".join(Array((SHAPES[s] as String).split(":")).map(func(x: String) -> String: return x).slice(1) + [(SHAPES[s] as String).get_slice(":", 0)])
		for s: float in all:
			if absf(is_ / s - 1.0) < near: near = absf(is_ / s - 1.0); to = s; _shape = all[s]
		if absf(is_ / whole - 1.0) < 0.018: to = whole; _shape = "as taken" if _shape == "" else _shape
	if to == 0.0: return c
	# The side that is held gives way; from a corner the longer way wins.
	var w := c.size.y * to / whole
	var h := c.size.x * whole / to
	if _side.x == 0 or (_side.y != 0 and w <= c.size.x):  # only the height is held, or the corner is too wide
		if _side.x == 0:
			var m := c.get_center().x
			w = minf(w, 1.0)
			c.position.x = clampf(m - w / 2, 0, 1 - w)
		elif _side.x < 0: c.position.x = c.end.x - w
		c.size.x = w
		c.size.y = w * whole / to
	else:
		if _side.y == 0:
			var m := c.get_center().y
			h = minf(h, 1.0)
			c.position.y = clampf(m - h / 2, 0, 1 - h)
			c.size.x = h * to / whole
		elif _side.y < 0: c.position.y = c.end.y - h
		c.size.y = h
	return c.intersection(Rect2(0, 0, 1, 1))

func _draw() -> void:
	var f := frame().abs()
	var s := sheet.grow(1)
	draw_rect(Rect2(s.position, Vector2(s.size.x, paper.position.y - s.position.y)), Look.JUDGE)
	draw_rect(Rect2(s.position.x, paper.end.y, s.size.x, s.end.y - paper.end.y), Look.JUDGE)
	draw_rect(Rect2(s.position.x, paper.position.y, paper.position.x - s.position.x, paper.size.y), Look.JUDGE)
	draw_rect(Rect2(paper.end.x, paper.position.y, s.end.x - paper.end.x, paper.size.y), Look.JUDGE)
	var veil := Color(Look.JUDGE, 0.8)
	draw_rect(Rect2(paper.position, Vector2(paper.size.x, f.position.y - paper.position.y)), veil)
	draw_rect(Rect2(paper.position.x, f.end.y, paper.size.x, paper.end.y - f.end.y), veil)
	draw_rect(Rect2(paper.position.x, f.position.y, f.position.x - paper.position.x, f.size.y), veil)
	draw_rect(Rect2(f.end.x, f.position.y, paper.end.x - f.end.x, f.size.y), veil)
	draw_rect(f, Look.TEXT, false, 1)
	if _held:
		for i in [1, 2]:
			draw_rect(Rect2(roundf(f.position.x + f.size.x * i / 3), f.position.y, 1, f.size.y), Color(Look.TEXT, 0.35))
			draw_rect(Rect2(f.position.x, roundf(f.position.y + f.size.y * i / 3), f.size.x, 1), Color(Look.TEXT, 0.35))
	var l := roundf(26 * Look.u)
	var t := maxf(3.0, roundf(4 * Look.u))
	for x: float in [0.0, 0.5, 1.0]:
		for y: float in [0.0, 0.5, 1.0]:
			if x == 0.5 and y == 0.5: continue
			var p := (f.position + f.size * Vector2(x, y)).round()
			if y != 0.5: draw_rect(Rect2(p.x - l * x - (t if x == 0 else 0.0), p.y - (t if y == 0 else 0.0), l + (0.0 if x == 0.5 else t), t), Look.TEXT)
			if x != 0.5: draw_rect(Rect2(p.x - (t if x == 0 else 0.0), p.y - l * y, t, l), Look.TEXT)
	if _shape != "": Look.text(self, Vector2(f.get_center().x, f.end.y - 14 * Look.u), _shape, 20, Look.TEXT, 0.5, Look.medium)
