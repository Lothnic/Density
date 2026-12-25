extends Control
## Density. Puts the room, the photograph in front of you and the darkroom together, and passes on what hands do.
## Options, after `--`: --folder=<where the room is kept>.

const DAY := 30.0       # the size of the date

var darkroom: Node
var room := Room.new()
var front := Front.new()
var years := Years.new()
var hud := Control.new()

var date := Press.new("", func() -> void: _toggle_days())
var days := Press.new("All days", func() -> void: _toggle_days())
var home := Press.new("Back to today", func() -> void: go_home())
var down := Press.new("", func() -> void: _show_bin())   # what was taken down
var add := Press.new("Hang photographs", func() -> void: Files.open(hang))
var queue := Press.new("", func() -> void: _go_to_queue())
var place := Press.new("", func() -> void: OS.shell_open(folder))     # where the room is, while it can't be opened
var note := HBoxContainer.new()
var note_text := Label.new()
var note_word: Press
var _note_do := Callable()
var _note_left := 0.0

var settings := ConfigFile.new()
var _hanging := 0
var _hung: Array[Dictionary] = []
var _refused: Array[String] = []
var _seen := {}                      # films since the queue was last empty
var _working := {}                   # what is known of the one that develops
var _light: ImageTexture             # the film that is developing, and how far that has soaked in
var _soak: ImageTexture
var _light_of := 0
var _lost: Array[int] = []           # films that the graphics card left alone
var _press := Vector2.INF
var _dragging := false
var _speed := 0.0
var _wheel := 0.0
var _ready_ := false
var _downs := 0
var settings_file := "user://settings.cfg"
var folder := OS.get_system_dir(OS.SYSTEM_DIR_PICTURES).path_join("Density")   # where the room is kept
var _leaving := false
var _stay := false                  # something failed while the app was ending: it has to be read first
var _trouble := ""                  # why there is no room

func _ready() -> void:
	set_anchors_and_offsets_preset(PRESET_FULL_RECT)
	mouse_filter = MOUSE_FILTER_STOP
	settings.load(settings_file)
	if get_tree().current_scene == self:
		get_tree().auto_accept_quit = false
		_place_window()
	Motion.reduced = DisplayServer.accessibility_should_reduce_animation() == 1 or "--still" in OS.get_cmdline_user_args()
	darkroom = ClassDB.instantiate(&"Darkroom")
	if not darkroom:
		add_child(_missing())
		return
	add_child(darkroom)
	Look.films = darkroom.films()
	room.darkroom = darkroom
	front.darkroom = darkroom
	front.room = room
	years.room = room
	add_child(room)
	add_child(hud)
	add_child(front)
	hud.set_anchors_and_offsets_preset(PRESET_FULL_RECT)
	hud.mouse_filter = MOUSE_FILTER_IGNORE
	hud.draw.connect(_draw_hud)
	note_word = Press.new("", func() -> void: _note_left = 0.01; _note_do.call())
	note.add_child(note_text)
	note.add_child(note_word)
	for c: Control in [years, date, days, home, down, add, queue, place]: hud.add_child(c)
	add_child(note)
	for c: Control in [note, days, home, queue, down, place]: c.hide()
	date.focus_mode = FOCUS_NONE        # "All days" beside it is for the keys
	room.looked.connect(_looked)
	front.closed.connect(func() -> void: _fade_hud(1.0))
	front.say.connect(func(text: String, word: String, do: Callable) -> void:
		if text != "" and word == "": _stay = _leaving      # trouble
		tell(text, word, do))
	front.moved_out.connect(func() -> void: _count_bin(); years.renew(); _looked())
	darkroom.hung.connect(_on_hung)
	darkroom.changed.connect(_on_changed)
	darkroom.ended.connect(_on_ended)
	darkroom.saved.connect(func(_p: int, path: String, trouble: String) -> void:
		if trouble != "": _stay = _leaving; tell(trouble)
		else: tell("Saved as %s" % path.get_file(), "Show", func() -> void: OS.shell_show_in_file_manager(path)))
	get_window().files_dropped.connect(_on_dropped)
	resized.connect(_resized)
	darkroom.checked.connect(_on_checked)
	for a in OS.get_cmdline_user_args(): if a.begins_with("--folder="): folder = a.substr(9)
	front.last = Look.fresh(_setting("photographs", "last", front.last))
	_resized()
	_ready_ = true
	_open_room()
	var clock := Timer.new()
	clock.wait_time = 20.0
	clock.autostart = true
	clock.timeout.connect(func() -> void:
		if darkroom.is_open(): _new_day()     # it began while the app is open
		else: _open_room())                   # the disk may be there by now, or the other window closed
	add_child(clock)

func _open_room() -> void:
	_trouble = darkroom.open(folder)
	_count_bin()
	room.open()
	# In the evening of a day, or on the morning after: what you see first is what you hung last.
	room.start(1 if room.lines[0].clips == 0 and room.lines.size() > 1 else 0)
	years.renew()
	_looked()
	var kept: Variant = _setting("photographs", "developing", {}).get(folder)
	var on: Array = kept.filter(func(n: Variant) -> bool: return n is int) if kept is Array and _trouble == "" else []
	for n: int in on: darkroom.develop(n)      # what was in hand goes on
	var its: Array = darkroom.clips_of_negative(on[0]) if not on.is_empty() else []
	if not its.is_empty() and not its[0].binned: room.go(room.line_of(its[0].day), its[0].id)

## What was kept, unless it makes no sense: that file can be damaged like any other.
func _setting(section: String, key: String, otherwise: Variant) -> Variant:
	var v: Variant = settings.get_value(section, key, otherwise)
	return v if typeof(v) == typeof(otherwise) else otherwise

## The films in hand are written down whenever they change, so that the next start goes on with them, however this one ends.
func _remember() -> void:
	if not darkroom.is_open(): return
	var now: Array = _lost + darkroom.work().map(func(w: Dictionary) -> int: return w.negative)
	var all: Dictionary = _setting("photographs", "developing", {}).duplicate()
	if all.get(folder, []) == now: return
	all[folder] = now
	settings.set_value("photographs", "developing", all)
	settings.save(settings_file)

## Whether this computer can develop film at all: found out while the first photograph is being chosen for.
func _on_checked(result: Dictionary) -> void:
	settings.set_value("computer", "able", result.ok)
	settings.save(settings_file)
	if result.ok: return
	tell("This computer can't develop film. %s" % result.reason)
	_note_left = INF

func _new_day() -> void:
	if room.today == Time.get_date_string_from_system(): return
	room.new_day()
	years.renew()
	_looked()

## Without its library Density can only say so.
func _missing() -> Label:
	var file := "density.dll" if OS.has_feature("windows") else "libdensity.so"
	var label := Label.new()
	label.text = "Density has to be built first: godot/bridge/README.md" if OS.has_feature("editor") \
		else "%s doesn't work on this computer. Started from a terminal, Density says why." % file if FileAccess.file_exists(OS.get_executable_path().get_base_dir().path_join(file)) \
		else "A part of Density is missing: %s belongs in the folder of the app." % file
	label.theme = Look.theme()
	label.set_anchors_and_offsets_preset(PRESET_FULL_RECT)
	label.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	label.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	return label

func _place_window() -> void:
	var w := get_window()
	w.min_size = Vector2i(1000, 640)
	var most := DisplayServer.screen_get_usable_rect(w.current_screen).size
	var s: Vector2i = _setting("window", "size", Vector2i(1440, 900))
	w.size = s.min(Vector2i(Vector2(most) * 0.96)).max(w.min_size)
	w.move_to_center()
	if _setting("window", "full", false): w.mode = Window.MODE_MAXIMIZED

func _notification(what: int) -> void:
	if what != NOTIFICATION_WM_CLOSE_REQUEST: return
	if not _ready_: get_tree().quit()
	elif not _leaving: _leave()

## Whatever is in hand is settled first. Prints, saved files and photographs on their way are waited for; films that are
## developing go on the next time.
func _leave() -> void:
	_leaving = true
	front.close()
	_remember()
	settings.set_value("photographs", "last", front.last)
	var w := get_window()
	settings.set_value("window", "full", w.mode != Window.MODE_WINDOWED)
	if w.mode == Window.MODE_WINDOWED: settings.set_value("window", "size", w.size)
	settings.save(settings_file)
	w.mode = Window.MODE_MINIMIZED
	var since := Time.get_ticks_msec()
	while (front.at_work() or _hanging > 0) and Time.get_ticks_msec() - since < 60000: await get_tree().process_frame
	if _stay:
		_stay = false
		_leaving = false
		w.mode = Window.MODE_MAXIMIZED if _setting("window", "full", false) else Window.MODE_WINDOWED
		return
	get_tree().quit()

func _process(dt: float) -> void:
	if not _ready_: return
	var soaked: Image = darkroom.soak(dt)
	if soaked: _soak.update(soaked); Motion.wake()
	if front.step(minf(dt, 0.05)): Motion.wake()
	if (room.by_keys or _working) and not room.still(): hud.queue_redraw()
	if _note_left > 0.0 and _note_left < INF:
		_note_left -= dt
		if _note_left <= 0.0: note.hide(); _place()
	var still := Motion.still(dt)
	OS.low_processor_usage_mode = true
	OS.low_processor_usage_mode_sleep_usec = 15000 if still else 500

# ---- the window

func _resized() -> void:
	Look.fit(size)
	theme = Look.theme()
	for p: Press in [date, days, home, down, add, queue, place, note_word]: p.fit()
	note_text.add_theme_font_size_override("font_size", Look.px(20))
	note_text.add_theme_color_override("font_color", Look.QUIET)
	note_text.custom_minimum_size.y = add.size.y
	note_text.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
	date.add_theme_font_size_override("font_size", Look.px(DAY))
	date.add_theme_color_override("font_color", Look.TEXT)
	date.add_theme_color_override("font_hover_color", Look.PAPER if days.visible else Look.TEXT)
	_place()
	front.resized_()
	room.resized()
	years.fit()
	Motion.wake()

func _place() -> void:
	var u := Look.u
	date.position = Vector2(24 * u, size.y - 58 * u - date.size.y / 2 - 6 * u).round()
	var x := date.position.x + date.size.x + 6 * u
	for p: Press in [days, home, down]:
		if not p.visible: continue
		p.position = Vector2(x, date.position.y + date.size.y - p.size.y - 2 * u).round()
		x += p.size.x
	add.position = Vector2(size.x - 24 * u - add.size.x, size.y - 58 * u - add.size.y / 2 - 6 * u).round()
	queue.position = Vector2(add.position.x - queue.size.x - 8 * u, add.position.y).round()
	place.position = Vector2((size.x - place.size.x) / 2, size.y * 0.52 + 54 * u).round()
	note.reset_size()
	# Below the photographs in the room; with one in front of you, in the corner that is always free.
	if front.mode == Front.Mode.NONE: note.position = Vector2((size.x - note.size.x) / 2, size.y - 118 * u).round()
	else: note.position = Vector2(size.x - (24 if note_word.visible else 36) * u - note.size.x, 14 * u).round()
	front.leave_free(note.position.x if note.visible else 1e5)
	hud.queue_redraw()

func _fade_hud(k: float) -> void:
	create_tween().tween_property(hud, "modulate:a", k, Motion.time(0.2))
	# Out of sight, out of reach: Godot offers the first Tab to the first word there is, seen or not.
	hud.focus_behavior_recursive = FOCUS_BEHAVIOR_INHERITED if k > 0.5 else FOCUS_BEHAVIOR_DISABLED
	hud.mouse_behavior_recursive = MOUSE_BEHAVIOR_INHERITED if k > 0.5 else MOUSE_BEHAVIOR_DISABLED
	if k < 0.5: years.close()
	_place()
	Motion.wake()

func _looked() -> void:
	if not _ready_: return
	var i := room.at()
	var l := room.lines[i]
	date.text = "Taken down" if room.binned else "Today" if i == 0 else Look.date(l.day)
	days.visible = not room.binned and room.lines.size() > 3
	date.mouse_default_cursor_shape = CURSOR_POINTING_HAND if days.visible else CURSOR_ARROW
	home.visible = i > 0 or room.binned
	down.visible = not room.binned and _downs > 0
	down.text = "Taken down, %d" % _downs
	add.visible = not room.binned and not _invites()
	place.visible = _trouble != "" and _invites()
	place.text = folder
	for p: Press in [date, home, down, place]: p.reset_size()
	_place()
	years.looked()

func _draw_hud() -> void:
	var u := Look.u
	if not _ready_: return
	var to := room.middle()
	if room.by_keys and to and front.mode == Front.Mode.NONE:
		var r := room.rect_on_window(to, to.outline()) if to is Piece else room.rect_on_window_free(room.here())
		var there := 1.0 - 3.0 * absf(room.depth.x - room.depth.goal)      # on the way, nearer lines pass in front of it
		hud.draw_rect(r.grow(8 * u), Color(Look.TEXT, 0.8 * maxf(0.0, there)), false, 2)
	# How far the film that develops has come, as a thin line under it.
	if _working and front.mode == Front.Mode.NONE:
		for p in room.pieces_of(_working.negative):
			if p.get_parent() != room.here(): continue
			var r := room.rect_on_window(p, p.outline())
			var y := roundf(r.end.y + 12 * u)
			hud.draw_rect(Rect2(r.position.x, y, r.size.x, 2), Color(1, 1, 1, 0.12))
			hud.draw_rect(Rect2(r.position.x, y, r.size.x * float(_working.done), 2), Look.clear(darkroom.negative(_working.negative).recipe.film))
	var n: int = room.lines[room.at()].clips
	if room.binned: Look.text(hud, Vector2(date.position.x + 12 * u, size.y - 19 * u), "Kept for 30 days, then deleted for good" if n > 0 else "Nothing", 18, Look.QUIET)
	elif n > 0: Look.text(hud, Vector2(date.position.x + 12 * u, size.y - 19 * u), "1 photograph" if n == 1 else "%d photographs" % n, 18, Look.QUIET)
	if _invites():
		Look.text(hud, Vector2(size.x / 2, size.y * 0.52), "Hang a photograph" if _trouble == "" else "The room is closed", 34, Look.TEXT, 0.5)
		Look.text(hud, Vector2(size.x / 2, size.y * 0.52 + 38 * u), "Drop it here, or click" if _trouble == "" else _trouble, 20, Look.QUIET, 0.5)

## Nothing hangs here yet: the middle of the window says what to do.
func _invites() -> bool: return room.at() == 0 and room.lines[0].clips == 0 and _hanging == 0 and not room.binned
func _invited(at: Vector2) -> bool: return _invites() and _trouble == "" and Rect2(size.x / 2 - 170 * Look.u, size.y * 0.52 - 44 * Look.u, 340 * Look.u, 100 * Look.u).has_point(at)

## One quiet line, for a while.
func tell(text: String, word := "", do := Callable()) -> void:
	Motion.wake()
	if text == "": _note_left = 0.0; note.hide(); _place(); return
	note_text.text = text
	note_word.text = word
	note_word.visible = word != ""
	note_word.chosen = true
	_note_do = do
	_note_left = 8.0
	note.show()
	_place()

func _count_bin() -> void: _downs = darkroom.bin().size()

# ---- photographs come in

func _on_dropped(files: PackedStringArray) -> void:
	var found := Files.pictures(files)
	if found.is_empty(): tell("There are no photographs in that folder.")
	hang(found)

func hang(files: PackedStringArray) -> void:
	if files.is_empty() or _trouble != "": return
	if _hanging == 0: _hung.clear(); _refused.clear()
	_hanging += files.size()
	front.close()
	_new_day()
	go_home()
	darkroom.hang(files, front.last)
	_status()

func _on_hung(file: String, clip: Dictionary, trouble: String) -> void:
	_hanging -= 1
	if trouble != "": _refused.append("%s: %s" % [file.get_file(), trouble])
	else:
		_hung.append(clip)
		room.refresh(clip.day)
		if _hung.size() == 1 and front.mode == Front.Mode.NONE: room.go(room.line_of(clip.day), clip.id)
		years.renew()
	_status()
	_looked()
	if _hanging > 0: return
	if not _refused.is_empty(): tell(_refused[0] if _refused.size() == 1 else "%d files couldn't be hung. %s" % [_refused.size(), _refused[0]])
	if not _hung.is_empty():
		if front.mode == Front.Mode.NONE: open(room.find(_hung[0].id))
		if not _setting("computer", "able", false): darkroom.check()

func open(p: Piece) -> void:
	if not p: return
	years.close()
	_fade_hud(0.0)
	front.open(p)
	_place()

# ---- the queue

func _on_changed() -> void:
	var work: Array = darkroom.work()
	room.work_changed(work)
	front.work_changed(work)
	if work.is_empty(): _seen.clear()
	_working = work[0] if not work.is_empty() and work[0].developing else {}
	for w: Dictionary in work: _seen[w.negative] = true
	_remember()
	var e: Dictionary = darkroom.emerging()
	if not e.is_empty():
		if _light_of == e.negative: _light.update(e.image)
		else:
			_light_of = e.negative
			_light = ImageTexture.create_from_image(e.image)
			_soak = ImageTexture.create_from_image(darkroom.soak(0.0))
		room.emerging(e.negative, _light, _soak)
		front.emerging(e)
	_status(work)
	Motion.wake()

func _on_ended(negative: int, how: int, text: String) -> void:
	if negative == _light_of: _light_of = 0
	if how != 0: _seen.erase(negative)      # it isn't one of those that get done
	room.ended(negative, how)
	front.ended(negative, how)
	if how == 3:
		_lost.append(negative)
		tell(text, "Start again", _start_again)
		_note_left = INF
	elif how == 2: tell(text)

## The graphics card doesn't answer this program any more. It does answer the next one, which goes on with the film.
func _start_again() -> void:
	var with := PackedStringArray() if OS.has_feature("template") else PackedStringArray(["--path", ProjectSettings.globalize_path("res://")])
	with.append("--")
	with.append_array(OS.get_cmdline_user_args())
	OS.set_restart_on_exit(true, with)
	_leave()

func _status(work: Array = darkroom.work()) -> void:
	var s := ""
	if _hanging > 0: s = "Hanging %d of %d" % [_hung.size() + _refused.size() + 1, _hung.size() + _refused.size() + _hanging]
	elif not work.is_empty():
		s = "Developing" if _seen.size() < 2 else "Developing %d of %d" % [_seen.size() - work.size() + 1, _seen.size()]
	if s != queue.text:
		queue.text = s
		queue.visible = s != ""
		queue.reset_size()
		_place()
	hud.queue_redraw()

func _go_to_queue() -> void:
	var work: Array = darkroom.work()
	if work.is_empty(): return
	var clips: Array = darkroom.clips_of_negative(work[0].negative)
	if clips.is_empty(): return
	if room.binned: room.show_bin(false)
	room.go(room.line_of(clips[0].day), clips[0].id)
	open(room.find(clips[0].id))

# ---- hands

func go_home() -> void:
	if room.binned: room.show_bin(false)
	room.go(0)
	years.close()
func _show_bin() -> void:
	tell("")
	years.close()
	room.show_bin(true)
func _toggle_days() -> void:
	if not days.visible: return
	years.toggle()
	days.release_focus()                      # the arrow keys are the room's

func _input(event: InputEvent) -> void:
	var keys: bool = event is InputEventKey and event.pressed and event.keycode in [KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN, KEY_PAGEUP, KEY_PAGEDOWN, KEY_HOME]
	if keys != room.by_keys and (keys or event is InputEventMouse):
		room.by_keys = keys
		hud.queue_redraw()
	if _ready_ and (event is InputEventMouseButton or (event is InputEventMouseMotion and event.button_mask != 0)): darkroom.busy(0.4)

func _gui_input(event: InputEvent) -> void:
	if not _ready_: return
	if event is InputEventMouseButton:
		var b := event as InputEventMouseButton
		var by := b.factor if b.factor > 0 else 1.0
		match b.button_index:
			MOUSE_BUTTON_LEFT:
				if b.pressed:
					_press = b.position
					_dragging = false
					_speed = 0.0
				elif _press != Vector2.INF:
					_press = Vector2.INF
					if _dragging: room.release(_speed)
					else: _click(b.position)
					_dragging = false
			MOUSE_BUTTON_WHEEL_UP: if b.pressed: _scroll(by, b.shift_pressed)
			MOUSE_BUTTON_WHEEL_DOWN: if b.pressed: _scroll(-by, b.shift_pressed)
			MOUSE_BUTTON_WHEEL_LEFT: if b.pressed: _scroll(by, true)
			MOUSE_BUTTON_WHEEL_RIGHT: if b.pressed: _scroll(-by, true)
	elif event is InputEventPanGesture:
		var g := event as InputEventPanGesture
		_scroll(-(g.delta.x if absf(g.delta.x) > absf(g.delta.y) else g.delta.y), absf(g.delta.x) > absf(g.delta.y))
	elif event is InputEventMouseMotion:
		var m := event as InputEventMouseMotion
		if _press != Vector2.INF:
			if not _dragging and absf(m.position.x - _press.x) > 6.0: _dragging = true
			if _dragging:
				room.drag(m.relative.x)
				_speed = lerpf(_speed, m.velocity.x, 0.5)
		mouse_default_cursor_shape = CURSOR_DRAG if _dragging else CURSOR_POINTING_HAND if room.under(m.position) or _invited(m.position) else CURSOR_ARROW

## One line, or one photograph, for every notch.
func _scroll(by: float, along: bool) -> void:
	years.close()
	_wheel += by
	while absf(_wheel) >= 1.0:
		if along: room.step_along(-int(signf(_wheel)))
		else: room.step_back(int(signf(_wheel)))
		_wheel -= signf(_wheel)

func _click(at: Vector2) -> void:
	years.close()
	var n := room.under(at)
	if n is Piece: open(n)
	elif n or _invited(at): Files.open(hang)

func _unhandled_key_input(event: InputEvent) -> void:
	var e := event as InputEventKey
	if not _ready_ or not e.pressed: return
	if e.echo and e.keycode in [KEY_ENTER, KEY_KP_ENTER, KEY_SPACE, KEY_DELETE, KEY_BACKSPACE, KEY_ESCAPE, KEY_S, KEY_O]: accept_event(); return
	Motion.wake()
	if e.keycode == KEY_F11 and not e.echo:
		get_window().mode = Window.MODE_WINDOWED if get_window().mode == Window.MODE_FULLSCREEN else Window.MODE_FULLSCREEN
	elif e.keycode == KEY_Z and e.ctrl_pressed: front.undo()
	elif e.keycode == KEY_O and e.ctrl_pressed: Files.open(hang)
	elif front.key(e): pass
	elif front.mode != Front.Mode.NONE: return
	else:
		match e.keycode:
			KEY_LEFT: room.step_along(-1)
			KEY_RIGHT: room.step_along(1)
			KEY_UP: room.step_back(1)
			KEY_DOWN: room.step_back(-1)
			KEY_PAGEUP: room.step_back(5)
			KEY_PAGEDOWN: room.step_back(-5)
			KEY_HOME: go_home()
			KEY_ENTER, KEY_KP_ENTER, KEY_SPACE:
				var n := room.middle()
				if n is Piece: open(n)
				elif n: Files.open(hang)
			KEY_DELETE, KEY_BACKSPACE: if room.middle() is Piece and not room.binned: front.take_down_clip((room.middle() as Piece).clip_data)
			KEY_ESCAPE:
				var word := get_viewport().gui_get_focus_owner()
				if word: word.release_focus()    # the arrow keys are the room's again
				elif years.is_open(): years.close()
				elif room.binned: go_home()
			_: return
	accept_event()
