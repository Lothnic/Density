extends Node
## Plays the app from a list of steps, one to a line, with the same events hands make, and takes pictures of it:
##   godot --path godot res://tests/play.tscn -- --play=<steps.txt> --out=<folder> [--folder=<room>] [--size=1440x900]
## Places are shares of the window (0..1). Steps:
##   wait s | shot name | click x y | double x y | right x y | move x y | drag x y x2 y2 s | wheel x y notches [shift]
##   press word | strip exposure 6 (its picture of that number) | pick 20 (opens that clip, wherever it hangs)
##   key Ctrl+S | hold Delete 1.2 | drop file|file | choose file|file (in the computer's window for files, which never opens here)
##   ended s (until a film is done) | hung s | printed s | saved s | until READY s | sharp s (until the close-up is all there) | forget (what has happened so far)
##   state text (prints how things stand) | focus (prints what has it) | frames s name | sh command ($R: the room, $O: the output)
##   monkey s number (hands without a plan, that look whether everything is still in order; the same ones for the same number)
##   lose (the graphics card, as far as the app knows) | leave (closes the app)

var out := "."
var app: Control
var at := Vector2.ZERO
var news := {}

## Stands first or last in the row of everything that works in a frame.
class Mark extends Node:
	signal done
	var at := 0
	func _process(_dt: float) -> void: at = Time.get_ticks_usec(); done.emit()
var _starts := Mark.new()
var _ends := Mark.new()

func _ready() -> void:
	Files.answer = []
	_starts.process_priority = -1000
	_ends.process_priority = 1000
	add_child(_starts)
	add_child(_ends)
	var steps := ""
	var window := get_window()
	window.borderless = true
	window.size = DisplayServer.screen_get_size()
	window.position = Vector2i.ZERO
	for a in OS.get_cmdline_user_args():
		if a.begins_with("--play="): steps = FileAccess.get_file_as_string(a.substr(7))
		elif a.begins_with("--out="): out = a.substr(6)
		elif a.begins_with("--size="):
			window.size = Vector2i(int(a.substr(7).get_slice("x", 0)), int(a.substr(7).get_slice("x", 1)))
	for i in 10: await get_tree().process_frame
	app = load("res://main.tscn").instantiate()
	app.settings_file = out.path_join("settings.cfg")
	get_tree().root.add_child(app)  # where it stands when it runs by itself: Tab starts at the window's first control
	if app.darkroom:
		app.darkroom.ended.connect(func(_n: int, how: int, text: String) -> void: news.ended = true; print("ended ", how, " ", text))
		app.darkroom.hung.connect(func(_f: String, _c: Dictionary, t: String) -> void: news.hung = true; if t != "": print("hung: ", t))
		app.darkroom.saved.connect(func(_p: int, path: String, t: String) -> void: news.saved = true; print("saved ", path, " ", t))
		app.darkroom.printed.connect(func(_c: int, _d: Dictionary, t: String) -> void: news.printed = true; if t != "": print("printed: ", t))
	for i in 5: await get_tree().process_frame
	for s in steps.split("\n"):
		s = s.get_slice("#", 0).strip_edges()
		if s != "": await _do(Array(s.split(" ", false)))
	get_tree().quit()

func _p(x: String, y: String) -> Vector2: return Vector2(float(x), float(y)) * get_viewport().get_visible_rect().size
func _wait(s: float) -> void: await get_tree().create_timer(s).timeout
func _until(what: String, s: float) -> void:
	var t := Time.get_ticks_msec()
	while not news.get(what, false) and Time.get_ticks_msec() - t < s * 1000: await get_tree().process_frame
	print("%s after %.1f s" % [what if news.get(what, false) else "NOT " + what, (Time.get_ticks_msec() - t) / 1000.0])
	news.erase(what)

func _move(to: Vector2, held := 0) -> void:
	var m := InputEventMouseMotion.new()
	m.position = to; m.global_position = to
	m.relative = to - at
	m.velocity = (to - at) * 60.0
	m.button_mask = held
	at = to
	Input.parse_input_event(m)
func _button(b: MouseButton, down: bool, double := false, shift := false) -> void:
	var e := InputEventMouseButton.new()
	e.position = at; e.global_position = at
	e.button_index = b; e.pressed = down; e.double_click = double; e.factor = 1.0; e.shift_pressed = shift
	e.button_mask = MOUSE_BUTTON_MASK_LEFT if down and b == MOUSE_BUTTON_LEFT else 0
	Input.parse_input_event(e)
func _click(p: Vector2, double := false) -> void:
	_move(p)
	await get_tree().process_frame
	_button(MOUSE_BUTTON_LEFT, true)
	await get_tree().process_frame
	_button(MOUSE_BUTTON_LEFT, false)
	if double:
		_button(MOUSE_BUTTON_LEFT, true, true)
		await get_tree().process_frame
		_button(MOUSE_BUTTON_LEFT, false)
	await get_tree().process_frame

func _find(word: String, n: Node) -> Press:
	if n is Press and n.is_visible_in_tree() and (n as Press).text.begins_with(word): return n
	for c in n.get_children():
		var r := _find(word, c)
		if r: return r
	return null

func _do(s: Array) -> void:
	match s[0]:
		"wait": await _wait(float(s[1]))
		"ended", "hung", "printed", "saved": await _until(s[0], float(s[1]))
		"move": _move(_p(s[1], s[2]))
		"click": await _click(_p(s[1], s[2]))
		"double": await _click(_p(s[1], s[2]), true)
		"wheel":
			_move(_p(s[1], s[2]))
			for i in absi(int(s[3])):
				var b := MOUSE_BUTTON_WHEEL_UP if int(s[3]) > 0 else MOUSE_BUTTON_WHEEL_DOWN
				_button(b, true, false, s.size() > 4)
				_button(b, false, false, s.size() > 4)
				await _wait(0.06)
		"drag":
			_move(_p(s[1], s[2]))
			_button(MOUSE_BUTTON_LEFT, true)
			var from := at
			var to := _p(s[3], s[4])
			var t := 0.0
			while t < 1.0:
				await get_tree().process_frame
				t = minf(1.0, t + get_process_delta_time() / maxf(0.01, float(s[5])))
				_move(from.lerp(to, t), MOUSE_BUTTON_MASK_LEFT)
			_button(MOUSE_BUTTON_LEFT, false)
		"press":
			var b := _find(" ".join(PackedStringArray(s.slice(1))), app)
			if not b: print("no word ", s[1]); return
			await _click(b.get_global_rect().get_center())
		"strip":
			var b: Strip = app.front.strips[s[1]]
			if not b.is_visible_in_tree(): print("no strip ", s[1]); return
			if b is Shelf and not b.open: await _click(b.global_position + b._rect(int(b.value)).get_center()); await _wait(0.6)
			await _click(b.global_position + b._rect(int(s[2])).get_center())
		"key":
			var e := InputEventKey.new()
			var k: String = s[1]
			e.ctrl_pressed = k.contains("Ctrl+"); e.shift_pressed = k.contains("Shift+")
			e.keycode = OS.find_keycode_from_string(k.get_slice("+", k.get_slice_count("+") - 1))
			e.pressed = true
			Input.parse_input_event(e)
			await get_tree().process_frame
			e = e.duplicate(); e.pressed = false
			Input.parse_input_event(e)
		"choose": Files.answer = Array(" ".join(PackedStringArray(s.slice(1))).split("|"))  # .. in the next window for files
		"drop": get_window().files_dropped.emit(PackedStringArray(Array(" ".join(PackedStringArray(s.slice(1))).split("|"))))
		"frames":  # The app's own work for each frame: scripts, drawing, and the graphics card. On a virtual screen the time between frames is mostly the screen's.
			var all := {"apart": [], "scripts": [], "drawing": [], "card": []}
			var view := get_viewport().get_viewport_rid()
			RenderingServer.viewport_set_measure_render_time(view, true)
			var last := Time.get_ticks_usec()
			var end := last + int(float(s[1]) * 1e6)
			while last < end:
				await get_tree().process_frame
				Motion.wake()
				app.hud.queue_redraw()
				await _ends.done
				var now := Time.get_ticks_usec()
				all.apart.append((now - last) / 1000.0)
				last = now
				all.scripts.append((now - _starts.at) / 1000.0)
				all.drawing.append(RenderingServer.viewport_get_measured_render_time_cpu(view) + RenderingServer.get_frame_setup_time_cpu())
				all.card.append(RenderingServer.viewport_get_measured_render_time_gpu(view))
			var line := "frames %-12s %4d" % [s[2] if s.size() > 2 else "", all.apart.size()]
			for what: String in all:
				var l: Array = all[what]
				l.sort()
				line += " | %s %.1f, 9 of 10 %.1f, most %.1f" % [what, l[l.size() / 2], l[int(l.size() * 0.9)], l[-1]]
			print(line, " ms")
		"shot":
			app.hud.queue_redraw()  # nothing is drawn while nothing changes
			await RenderingServer.frame_post_draw
			var i := get_viewport().get_texture().get_image()
			i.convert(Image.FORMAT_RGB8)
			i.save_png(out.path_join(s[1] + ".png"))
		"hold":  # a key held down, as a keyboard repeats it: hold Delete 1.2
			var h := InputEventKey.new()
			h.keycode = OS.find_keycode_from_string(s[1])
			h.pressed = true
			Input.parse_input_event(h)
			await _wait(0.5)
			var end := Time.get_ticks_msec() + int((float(s[2]) - 0.5) * 1000)
			while Time.get_ticks_msec() < end:
				h = h.duplicate(); h.echo = true
				Input.parse_input_event(h)
				await _wait(0.033)
			h = h.duplicate(); h.pressed = false; h.echo = false
			Input.parse_input_event(h)
		"until":
			var since := Time.get_ticks_msec()
			while Front.Mode.keys()[app.front.mode] != s[1] and Time.get_ticks_msec() - since < float(s[2]) * 1000: await get_tree().process_frame
			print("%s %s after %.1f s" % ["mode" if Front.Mode.keys()[app.front.mode] == s[1] else "NOT YET mode", s[1], (Time.get_ticks_msec() - since) / 1000.0])
		"sharp":
			var from_ := Time.get_ticks_msec()
			var c: Closer = app.front.closer
			var first := -1
			while not (c._fine and c._asked == 0) and Time.get_ticks_msec() - from_ < float(s[1]) * 1000:
				await get_tree().process_frame
				if first < 0 and c._close_k > 0.0: first = Time.get_ticks_msec() - from_
			print("%s after %.2f s, the first of it after %.2f; %.2f um a pixel" % ["sharp" if c._fine and c._asked == 0 else "NOT sharp", (Time.get_ticks_msec() - from_) / 1000.0, first / 1000.0, c.um()])
		"pick":
			var c: Dictionary = app.darkroom.clip(int(s[1]))
			app.room.go(app.room.line_of(c.day), c.id)
			await _wait(0.6)
			app.open(app.room.find(c.id))
		"state": _state(" ".join(PackedStringArray(s.slice(1))))
		"forget": news.clear()
		"sh":
			var said := []
			var code := OS.execute("sh", ["-c", " ".join(PackedStringArray(s.slice(1))).replace("$R", app.folder).replace("$O", out)], said, true)
			print("sh ", code, " ", "".join(said).strip_edges())
		"monkey": await _monkey(float(s[1]), int(s[2]))
		"focus":
			var c := get_viewport().gui_get_focus_owner()
			print("focus: ", "none" if c == null else (c as Button).text if c is Button else (c as Strip).title if c is Strip else str(c))
		"lose": app.darkroom.stop(app.front.negative.id); app.darkroom.ended.emit(app.front.negative.id, 3, "The graphics card stopped answering. Density has to start again to go on.")
		"leave":  # as with the window's own button; the app ends by itself, unless something has gone wrong
			get_window().mode = Window.MODE_WINDOWED
			app._leave()
			while app._leaving: await get_tree().process_frame
		_: print("unknown step ", s[0])

# ---- how things stand

func _state(what: String) -> void:
	var f: Front = app.front
	var r: Room = app.room
	print("STATE %s: %s, %s, line %d of %d, date %s" % [what, Front.Mode.keys()[f.mode] + (" with the easel" if f.easel.visible else ""), "what was taken down" if r.binned else "the days", r.at(), r.lines.size(), app.date.text])
	for l: Dictionary in r.lines.slice(0, 4):
		print("   %s: %d clips %s" % [l.day, l.clips, l.node.pieces.map(func(p: Piece) -> String: return "%d %s" % [p.clip_data.id, Piece.State.keys()[p.state].to_lower()]) if l.node else "(not built)"])
	if f.piece:
		var at := r.rect_on_window(f.piece, f.piece.outline()).get_center() / app.size
		print("   in front: clip %d, print %d, %s, its middle at %.2f %.2f, %s" % [f.piece.clip_data.id, f.piece.clip_data.print, Piece.State.keys()[f.piece.state], at.x, at.y, f.adjust])
	var words := app.find_children("*", "Press", true, false).filter(func(b: Press) -> bool: return b.is_visible_in_tree() and (f.mode == Front.Mode.NONE or not app.hud.is_ancestor_of(b))).map(func(b: Press) -> String: return b.text)
	print("   words: ", ", ".join(PackedStringArray(words)), "; strips: ", ", ".join(PackedStringArray(f.strips.keys().filter(func(n: String) -> bool: return f.strips[n].visible).map(func(n: String) -> String: return n + ("" if f.strips[n].looks else " (empty)")))))
	print("   notice: ", app.note_text.text if app.note.visible else "none", "; prints being made ", f._printing.keys(), ", files being saved ", f._saving)

# ---- hands without a plan

var _did: Array[String] = []
var _told := {}

func _monkey(seconds: float, number: int) -> void:
	var random := RandomNumberGenerator.new()
	random.seed = number
	var keys := ["Left", "Right", "Up", "Down", "Enter", "Escape", "Space", "Delete", "Ctrl+Z", "Tab", "Plus", "Minus", "0", "PageUp", "PageDown", "Home", "Ctrl+S", "Ctrl+O", "F11"]
	var end := Time.get_ticks_msec() + int(seconds * 1000)
	var count := 0
	while Time.get_ticks_msec() < end:
		var x := "%.3f" % random.randf()
		var y := "%.3f" % random.randf()
		var what := []
		match random.randi() % 14:
			0, 1: what = ["click", x, y]
			2: what = ["double", x, y]
			3: what = ["wheel", x, y, str(random.randi_range(-3, 3))] + (["shift"] if random.randf() < 0.3 else [])
			4: what = ["drag", x, y, "%.3f" % random.randf(), "%.3f" % random.randf(), "0.15"]
			5, 6, 7: what = ["key", keys[random.randi() % keys.size()]]
			13: what = ["wait", "%.2f" % (random.randf() * 0.5)]
			_:
				var all := app.find_children("*", "Press", true, false).filter(func(b: Press) -> bool: return b.is_visible_in_tree() and not b.disabled)
				if not all.is_empty():
					var b: Press = all[random.randi() % all.size()]
					_did.append("press " + b.text)
					await _click(b.get_global_rect().get_center())
		if not what.is_empty():
			_did.append(" ".join(PackedStringArray(what)))
			await _do(what)
		_order()
		count += 1
		if count % 12 == 0:
			await _wait(1.3)
			_did.append("(rest)")
			_at_rest()
	await _wait(3.0)
	_at_rest()
	print("monkey %d: %d things done, in front %s, line %d of %d, films waiting %d, nodes %d, orphans %d, memory %d MB" % [number, count, Front.Mode.keys()[app.front.mode], app.room.at(), app.room.lines.size(), app.darkroom.work().size(), get_tree().get_node_count(), Performance.get_monitor(Performance.OBJECT_ORPHAN_NODE_COUNT), OS.get_static_memory_usage() / 1048576])

func _wrong(kind: String, text := "") -> void:
	_told[kind] = _told.get(kind, 0) + 1
	if _told[kind] > 2: return
	print("WRONG ", kind, ": ", text)
	print("   did: ", " / ".join(PackedStringArray(_did.slice(-14))))
	_state("then")

## True at every moment.
func _order() -> void:
	var f: Front = app.front
	var r: Room = app.room
	if (f.mode == Front.Mode.NONE) != (f.piece == null): _wrong("piece and mode")
	if f.piece and not is_instance_valid(f.piece): _wrong("a piece that is gone is in front"); return
	if r.binned and r.lines.size() != 1: _wrong("what was taken down has lines", str(r.lines.size()))
	if r.lines.is_empty(): _wrong("no lines"); return
	for i in range(1, r.lines.size()): if r.lines[i].day >= r.lines[i - 1].day: _wrong("order of the days"); break
	if not r.binned and r.lines[0].day != r.today: _wrong("the first line is not today")

## True once everything has come to rest.
func _at_rest() -> void:
	_order()
	var f: Front = app.front
	var r: Room = app.room
	var work: Array = app.darkroom.work()
	for l: Dictionary in r.lines:
		if r.binned:
			if l.node and l.node.pieces.size() != app.darkroom.bin().size(): _wrong("pieces that were taken down")
			continue
		var there: Array = app.darkroom.line(l.day).map(func(c: Dictionary) -> int: return c.id)
		if l.clips != there.size(): _wrong("count of a line", "%s says %d, has %d" % [l.day, l.clips, there.size()])
		if not l.node: continue
		var ids: Array = l.node.pieces.map(func(p: Piece) -> int: return p.clip_data.id)
		if ids != there: _wrong("pieces of a line", "%s shows %s, has %s" % [l.day, ids, there])
		for p: Piece in l.node.pieces:
			if p == f.piece or f._printing.has(p.clip_data.id): continue
			var c: Dictionary = app.darkroom.clip(p.clip_data.id)
			var w: Array = work.filter(func(q: Dictionary) -> bool: return q.negative == c.negative)
			var s := Piece.State.PRINTED if c.print != 0 else Piece.State.READY if c.ready else Piece.State.BLANK if w.is_empty() else Piece.State.DEVELOPING if w[0].developing else Piece.State.QUEUED
			if p.state != s: _wrong("state of a piece", "clip %d is %s, shown %s" % [c.id, Piece.State.keys()[s], Piece.State.keys()[p.state]])
			if p.has_meta("held"): _wrong("a piece keeps the picture it had in front", "clip %d" % c.id)
	var window := get_viewport().get_visible_rect().grow(-20)
	for i in range(r.at(), mini(r.at() + 3, r.lines.size())):
		if not r.lines[i].node: continue
		for p: Piece in r.lines[i].node.pieces:
			if p.state in [Piece.State.DEVELOPING, Piece.State.QUEUED] or not window.intersects(r.rect_on_window(p, p.outline())): continue
			if (p.film_look.get_shader_parameter("proof") if p.state == Piece.State.BLANK else p.film_look.get_shader_parameter("now") if p.state == Piece.State.READY else p.paper_look.get_shader_parameter("now")) == null:
				_wrong("a piece without its picture", "clip %d %s, look_key '%s', asked %d" % [p.clip_data.id, Piece.State.keys()[p.state], p.look_key, r._asked.size()])
	if work.is_empty() and app._hanging != 0: _wrong("photographs on their way", str(app._hanging))
	if (f.mode == Front.Mode.NONE) != (app.hud.modulate.a > 0.5): _wrong("the room's words", "%.2f" % app.hud.modulate.a)
	if f.mode == Front.Mode.NONE: return
	if r.lines[r.at()].node != f.piece.get_parent(): _wrong("the room is not at the line of the piece in front", str(r.at()))
	if f.words.values().filter(func(w: Press) -> bool: return w.visible).size() <= 1 and f._printing.is_empty(): _wrong("no words")
	var c := f.piece.clip_data
	var want := Front.Mode.BIN if c.get("binned", 0) else Front.Mode.HUNG if c.print else Front.Mode.READY if c.ready else f.mode
	if f.mode != want and f.mode != Front.Mode.PRINT and f._printing.is_empty(): _wrong("what can be done with the piece", "clip %d print %d ready %s" % [c.id, c.print, c.ready])
	if f.easel.visible and f.mode != Front.Mode.PRINT: _wrong("easel")
	if not f.closer.zoomed() and not f.easel.visible and f.mode not in [Front.Mode.DEVELOP, Front.Mode.WAIT]:
		var x := r.rect_on_window(f.piece, f.piece.outline()).get_center().x / app.size.x
		if absf(x - 0.5) > 0.12: _wrong("the piece is not in the middle", "%.2f" % x)
	if f.mode == Front.Mode.CHOOSE and f.words.all.visible and f.words.all.text != "All %d" % f.group().size(): _wrong("how many it says", "%s for %d" % [f.words.all.text, f.group().size()])
