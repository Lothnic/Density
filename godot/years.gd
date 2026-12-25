class_name Years extends Control
## Every line of the room along a scale of months and years. Slide along it and the room follows.

const TALL := 96.0
var room: Room
var _open := false
var _k := 0.0
var _days: Array[int] = []           # for every line, days since 1970
var _most := 1
var _held := false
var _over := -1

func _init() -> void:
	mouse_filter = MOUSE_FILTER_IGNORE
	mouse_default_cursor_shape = CURSOR_POINTING_HAND
	accessibility_name = "Years"
	hide()
	mouse_exited.connect(func() -> void: _over = -1; queue_redraw())

func is_open() -> bool: return _open
func toggle() -> void:
	if _open: close()
	else:
		_open = true
		renew()
		_slide(1.0)
func close() -> void:
	if not _open: return
	_open = false
	_held = false
	_slide(0.0)
func _slide(k: float) -> void:
	show()
	mouse_filter = MOUSE_FILTER_STOP if _open else MOUSE_FILTER_IGNORE
	var t := create_tween()
	t.tween_property(self, "modulate:a", k, Motion.time(0.16)).from(1.0 - k)
	if k == 0.0: t.tween_callback(hide)
	Motion.wake(0.4)

func fit() -> void:
	var u := Look.u
	var window := get_viewport_rect().size
	size = Vector2(window.x - 72 * u, (TALL + 40) * u).round()
	position = Vector2(36 * u, window.y - (TALL + 40 + 112) * u).round()
	queue_redraw()

func renew() -> void:
	if room.binned: return
	_days.clear()
	_most = 1
	for l in room.lines:
		_days.append(int(Time.get_unix_time_from_datetime_string(l.day) / 86400.0))
		_most = maxi(_most, l.clips)
	queue_redraw()
func looked() -> void: queue_redraw()

## From the first day to today, and four weeks at least.
func _ends() -> Vector2:
	var b := _days[0] + 1.0
	return Vector2(minf(_days[-1] - 1.0, b - 28.0), b)
func _x(day: float) -> float:
	var e := _ends()
	return (day - e.x) / (e.y - e.x) * size.x
func _line_at(x: float) -> int:
	var best := 0
	for i in _days.size(): if absf(_x(_days[i]) - x) < absf(_x(_days[best]) - x): best = i
	return best

func _gui_input(event: InputEvent) -> void:
	if event is InputEventMouseButton and event.button_index == MOUSE_BUTTON_LEFT:
		_held = event.pressed
		if event.pressed: room.go(_line_at(event.position.x))
		accept_event()
	elif event is InputEventMouseMotion:
		_over = _line_at(event.position.x)
		if _held and _over != room.at(): room.go(_over)
		queue_redraw()

func _draw() -> void:
	if _days.is_empty(): return
	if _days.size() != room.lines.size(): return      # it is another room by now, and this is on its way out
	var u := Look.u
	var low := size.y - 34 * u
	var back := Color(Look.DARK, 0.92)
	draw_rect(Rect2(Vector2(-36 * u, 0), Vector2(size.x + 72 * u, size.y)), back)
	draw_polygon(PackedVector2Array([Vector2(-36 * u, -60 * u), Vector2(size.x + 36 * u, -60 * u), Vector2(size.x + 36 * u, 0), Vector2(-36 * u, 0)]), PackedColorArray([Color(back, 0), Color(back, 0), back, back]))
	draw_rect(Rect2(0, roundf(low), size.x, 1), Look.FAINT)
	# Months and years along the bottom, as many words as fit.
	var e := _ends()
	var t := Time.get_date_dict_from_unix_time(int(e.x) * 86400)
	var year: bool = t.month == 1 or t.year != Time.get_date_dict_from_system().year   # what the scale begins with, else a month
	var x := 0.0
	var last := -INF
	while x < size.x - 30 * u:
		var s := str(t.year) if year else String(Look.MONTHS[t.month - 1]).left(3)
		var here := x
		t.month += 1
		if t.month > 12: t.month = 1; t.year += 1
		x = roundf(_x(Time.get_unix_time_from_datetime_dict({"year": t.year, "month": t.month, "day": 1}) / 86400.0))
		if here > 0.0: draw_rect(Rect2(here, low, 1, (10 if year else 5) * u), Look.QUIET if year else Look.FAINT)
		if here - last > 44 * u and (year or x - here > 44 * u):
			Look.text(self, Vector2(here + 5 * u, low + 24 * u), s, 17, Look.TEXT if year else Look.QUIET)
			last = here
		year = t.month == 1
	# A line for every line, as tall as it is full.
	var w := clampf(size.x / (e.y - e.x) * 0.72, 2.0, 12 * u)
	for i in _days.size():
		var tall := (0.16 + 0.84 * sqrt(float(room.lines[i].clips) / _most)) * TALL * 0.62 * u
		var c := Look.TEXT if i == room.at() else Look.QUIET if i == _over else Color(Look.QUIET, 0.45)
		draw_rect(Rect2(roundf(_x(_days[i]) - w / 2), roundf(low - tall), maxf(2.0, roundf(w)), roundf(tall)), c)
	if _over < 0 or _over == room.at(): return        # that one stands below
	var i := _over
	var n: int = room.lines[i].clips
	var s := ("Today" if i == 0 else Look.date(room.lines[i].day)) + ("" if n == 0 else ": 1 photograph" if n == 1 else ": %d photographs" % n)
	var half := Look.regular.get_string_size(s, HORIZONTAL_ALIGNMENT_LEFT, -1, Look.px(18)).x / 2
	Look.text(self, Vector2(clampf(_x(_days[i]), half, size.x - half), 8 * u), s, 18, Look.TEXT, 0.5)
