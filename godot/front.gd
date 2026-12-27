class_name Front extends Control
## The photograph in front of you, and what can be done with it at this moment: choose, develop, print, keep.

signal closed
signal say(text: String, word: String, do: Callable)   # something to tell, and a word to press ("" for none)
signal moved_out                                       # something was taken down or put back

enum Mode { NONE, CHOOSE, WAIT, DEVELOP, READY, PRINT, HUNG, BIN }

const PLAIN := {"brightness": 0.0, "contrast": 0.0, "warmth": 0.0, "crop": Rect2(0, 0, 1, 1)}
const PICK := ["film", "exposure", "format", "push"]
const TUNE := ["brightness", "contrast", "warmth"]

var darkroom: Node
var room: Room
var mode := Mode.NONE
var piece: Piece
var negative := {}
var photo := {}
var adjust := PLAIN.duplicate()
var work := {}                       # the queue's news of this film
var before := 0                      # how many films develop before it

var closer := Closer.new()
var easel := Easel.new()
var loupe := Loupe.new()
var strips := {}                     # what it changes -> Strip
var shelf: Shelf                     # .. the one for the film
var words := {}                      # name -> Press
var _shown: Array[Control] = []
var _come := {}                      # what is still on its way in -> how far, 0..1; below 0 it waits
var last := {"film": 0, "exposure": 0.0, "format": 1, "push": 0}   # the choices the next photographs start with
var _all := true                     # a choice counts for every blank film on the line
var _only := false                   # .. unless you said it shall not
var _help := ""                      # about what is under the pointer
var _again := false                  # printing a negative that has a print already
var _up := 1.0                       # how far the picture has come up on the paper
var _printing := {}                  # clips whose print is being made -> whether they had one already
var _tried := {}                     # .. and with what: kept if it fails
var _waits := 0                      # the clip whose new print takes its place in front
var _told := 0                       # the film whose trouble was told
var _save_next := 0                  # .. and is to be saved as soon as it is there
var _saving := 0                     # files that are being written
var _unsaved := {}                   # choices the darkroom doesn't know yet: negative -> recipe
var _save_in := 0.0
var _parts := {}                     # photo -> where it has the most to see: [aspect] -> Rect2
var _press := Vector2.INF
var _moved := false
var _about := ""                     # .. what you see at this scale

func _ready() -> void:
	set_anchors_and_offsets_preset(PRESET_FULL_RECT)
	mouse_filter = MOUSE_FILTER_IGNORE
	mouse_force_pass_scroll_events = false
	closer.room = room
	closer.darkroom = darkroom
	loupe.darkroom = darkroom
	loupe.where = _on_film
	add_child(closer)
	add_child(closer.grains)
	add_child(loupe)
	add_child(easel)
	var on_shelf := Look.offered()
	shelf = Shelf.new(on_shelf.map(func(f: int) -> String: return Look.films[f].name), on_shelf.map(Look.use))
	shelf.turned.connect(func(now: bool) -> void: _choose_shown(0.0 if now else 0.15))   # the row is free again when they are together
	_add_strip("film", shelf, 126)
	_strip("exposure", Strip.Kind.BANDS, "Exposure", 9, "Darker or brighter, half a stop each. Double click for automatic", 42)
	_strip("format", Strip.Kind.SIZES, "Size", 3, "The smaller the film, the larger its grain", 0)
	_strip("push", Strip.Kind.FRAMES, "Push", 3, "Developed longer: more contrast, more grain", 84)
	shelf.about = func(i: int) -> String: return String(Look.films[Look.offered()[i]].line) if shelf.open or shelf.count < 2 else "Click for all %d films" % shelf.count
	strips.format.names = FilmShape.NAMES
	strips.push.names = ["Normal", "Push +1", "Push +2"]
	strips.exposure.normal = 4.0
	strips.exposure.say = func(v: float) -> String: return ("As taken" if piece and Look.is_guest(piece.recipe.film) else "Automatic") if v == 4.0 else Look.stops((v - 4.0) / 2.0)
	for t: String in TUNE:
		_strip(t, Strip.Kind.BANDS, t.capitalize(), 9, "Double click to put it back", 31)
		strips[t].normal = 4.0
		strips[t].fine = true
		strips[t].say = func(v: float) -> String: return "As it is" if v == 4.0 else "%+d" % roundi((v - 4.0) * 25.0)
	_word("develop", "Develop", develop, Look.clear(0))
	words.develop.mouse_entered.connect(func() -> void: _help = "Grain comes with developing. A developed film stays as it is"; queue_redraw())
	words.develop.mouse_exited.connect(func() -> void: _help = ""; queue_redraw())
	_word("all", "All", func() -> void: _all = true; _only = false; _choose_shown())
	_word("one", "Only this", func() -> void: _all = false; _only = true; _choose_shown())
	_word("shut", "Done", func() -> void: shelf.turn(false))
	_word("stop", "Stop", func() -> void: darkroom.stop(negative.id))
	_word("print", "Print", start_print.bind(false), Look.PAPER)
	_word("crop", "Crop", toggle_crop)
	_word("hang", "Hang it", hang_it, Look.PAPER)
	_word("save", "Save", save, Look.PAPER)
	_word("again", "Print again", start_print.bind(true))
	_word("negative", "Negative", toggle_negative)
	_word("compare", "Before and after", toggle_compare)
	_word("another", "Try another film", another)
	_word("other", "", _go_other)
	_word("down", "Take down", take_down)
	_word("put_back", "Put back", put_back, Look.PAPER)
	_word("back", "Back", go_back)
	easel.hide()
	easel.cropped.connect(func(c: Rect2) -> void: adjust.crop = c)
	easel.done.connect(toggle_crop)
	room.gone.connect(func(p: Piece) -> void: if p == piece: close())
	room.arranged.connect(func() -> void:
		if mode == Mode.NONE or not piece: return
		closer.look_at(piece, frame())
		if mode == Mode.CHOOSE: _choose_shown())
	closer.moved.connect(_view_moved)
	closer.unable.connect(func(why: String) -> void: say.emit(why, "", Callable()))
	darkroom.picture.connect(_on_picture)
	darkroom.printed.connect(_on_printed)
	darkroom.saved.connect(func(_p: int, _to: String, _trouble: String) -> void: _saving -= 1)
	for c: Control in strips.values() + words.values(): c.hide()
	loupe.hide()

func _strip(name_: String, kind: Strip.Kind, title: String, count: int, help: String, frame: float) -> void:
	_add_strip(name_, Strip.new(kind, title, count, help), frame)
func _add_strip(name_: String, s: Strip, frame: float) -> void:
	s.frame = frame
	s.full = frame
	s.picked.connect(_picked.bind(name_))
	s.over.connect(func(h: String) -> void: _help = h; queue_redraw())
	strips[name_] = s
	add_child(s)
func _word(name_: String, text: String, do: Callable, fill := Color.TRANSPARENT) -> void:
	words[name_] = Press.new(text, do, fill)
	add_child(words[name_])

# ---- coming and going

func open(p: Piece) -> void:
	if not p: return
	if mode == Mode.NONE: _only = false
	if piece and piece != p: _put_down()
	piece = p
	_waits = 0
	_all = not _only and group().all(func(q: Piece) -> bool: return q.recipe == p.recipe)
	negative = darkroom.negative(p.clip_data.negative)
	if photo.get("id") != p.clip_data.photo:
		photo = darkroom.photo(p.clip_data.photo)
		for s: Strip in strips.values(): s.looks = null
		shelf.pictures.clear()
		_strip_asked.clear()
	mouse_filter = MOUSE_FILTER_STOP
	room.face(p)
	closer.piece = p
	closer.pixel = maxf(darkroom.pixel(negative.id), 0.01)
	closer.film_um = Vector2(photo.width, photo.height) * closer.pixel
	work_changed(darkroom.work())
	_enter(_mode_of(p))

func close() -> void:
	if mode == Mode.NONE: return
	_put_down()
	mode = Mode.NONE
	_waits = 0
	mouse_filter = MOUSE_FILTER_IGNORE
	_show([])
	room.leave()
	piece = null
	closer.piece = null
	closed.emit()
	queue_redraw()

## One step, the same for the word and for Escape.
func go_back() -> void:
	if easel.visible: toggle_crop()
	elif closer.zoomed(): closer.back()
	elif shelf.open: shelf.turn(false)
	elif _comparing: toggle_compare()
	else: close()

## Everything about the piece in front that isn't settled yet is settled.
func _put_down() -> void:
	if easel.visible: toggle_crop()
	if mode == Mode.PRINT: hang_it()
	_save_choices()
	_end_compare()
	shelf.put_away()
	closer.forget()
	_up = 1.0
	if piece:
		piece.paper_look.set_shader_parameter("up", 1.0)
		piece.bare = 0.0
		if piece.lift > 0.0: _pose(1.0, 0.0)
		if not _printing.has(piece.clip_data.id):
			piece.remove_meta("held")
			piece.look_key = ""
	loupe.close()
	room.glow.shown = 0.0

func _mode_of(p: Piece) -> Mode:
	if p.clip_data.get("binned", 0): return Mode.BIN
	return [Mode.CHOOSE, Mode.WAIT, Mode.DEVELOP, Mode.READY, Mode.HUNG][p.state]

func _enter(m: Mode) -> void:
	mode = m
	_end_compare()
	if m != Mode.CHOOSE: shelf.put_away()
	_help = ""
	closer.forget()
	closer.adjust = null
	closer.whole = Callable()
	closer.whole_part = false
	closer.part = Rect2(0, 0, 1, 1)
	closer.deep = m in [Mode.DEVELOP, Mode.READY, Mode.PRINT, Mode.HUNG, Mode.BIN] and not Look.is_guest(negative.recipe.film)
	closer.negative = negative.id
	room.dim.goal = 0.0 if m in [Mode.DEVELOP, Mode.PRINT] else 0.07 if m == Mode.HUNG else 0.14
	room.backdrop(Look.ALONE if m == Mode.DEVELOP else Look.JUDGE if m in [Mode.PRINT, Mode.HUNG] else Look.DARK)
	match m:
		Mode.CHOOSE: _choose_shown()
		Mode.WAIT: _show(["stop"])
		Mode.DEVELOP:
			_show(["stop"])
			if not Look.is_guest(negative.recipe.film):
				loupe.open(negative.id, closer.film_um)
				_place_loupe()
		Mode.READY:
			_show(["print", "another", "down"])
			_show_negative()
			room.light(piece)
		Mode.HUNG, Mode.BIN:
			var p: Dictionary = darkroom.print(piece.clip_data.print) if piece.clip_data.print else {}
			adjust = _full(p.adjust) if not p.is_empty() else _full(_tried.get(piece.clip_data.id, {}))
			var others := _others()
			words.other.text = "" if others.is_empty() else "The other print" if others.size() == 1 else "%d other prints" % others.size()
			words.negative.text = "Negative"
			if m == Mode.BIN: _show(["put_back"])
			else: _show((["save", "another", "down"] if p.is_empty() else ["save", "again", "negative", "compare", "another", "down"]) + (["other"] if not others.is_empty() else []))
			if piece.state == Piece.State.PRINTED: _show_print(p)
			elif piece.state == Piece.State.READY: _show_negative()
	room.edge_print(piece)
	closer.look_at(piece, frame())
	if closer.whole.is_valid(): closer.renew(true)
	layout()

func _full(a: Dictionary) -> Dictionary:
	var r := PLAIN.duplicate()
	r.merge(a, true)
	return r

func _show_negative() -> void:
	var id: int = negative.id
	piece.set_meta("held", true)
	closer.adjust = null
	closer.whole_part = false
	closer.part = Rect2(0, 0, 1, 1)
	closer.whole = func(channel: StringName, side: int) -> void: darkroom.ask_negative(channel, id, side)
func _show_print(p: Dictionary) -> void:
	piece.set_meta("held", true)
	closer.adjust = adjust
	closer.part = adjust.crop
	if p.is_empty(): _show_draft(); return
	var file: String = p.file
	closer.whole_part = true
	closer.whole = func(channel: StringName, side: int) -> void: darkroom.ask_file(channel, file, side)
func _show_draft() -> void:
	var id: int = negative.id
	piece.set_meta("held", true)
	closer.adjust = adjust
	closer.whole_part = false
	closer.part = Rect2(0, 0, 1, 1) if easel.visible else adjust.crop
	closer.whole = func(channel: StringName, side: int) -> void: darkroom.ask_preview(channel, id, adjust, side)

# ---- what is on the window

## What wasn't there comes `after` so many seconds.
func _show(names: Array, after := 0.0) -> void:
	var now: Array[Control] = []
	for n: String in names: now.append(strips.get(n, words.get(n)))
	if mode != Mode.NONE: now.append(words.back)
	for c in _shown: if c not in now: c.hide(); _come.erase(c)
	for c in now:
		if not c.visible:
			c.show()
			_come[c] = -after / COMES if c != words.back else 0.0
	_shown = now
	_fade(0.0)
	layout()

const COMES := 0.25                  # seconds
## What comes, and what makes room for the picture when you go closer. What can't be seen can't be pressed.
func _fade(dt: float) -> bool:
	for c: Control in _come.keys():
		_come[c] += dt / COMES if not Motion.reduced else 2.0
		if _come[c] >= 1.0: _come.erase(c)
	for c in _shown:
		c.modulate.a = clampf(_come.get(c, 1.0), 0.0, 1.0) * (1.0 - _hidden() if c != words.back else 1.0)
		c.mouse_filter = MOUSE_FILTER_IGNORE if c.modulate.a < 0.5 else MOUSE_FILTER_STOP
	return not _come.is_empty()

## The part of the window the piece may fill.
func frame() -> Rect2:
	var u := Look.u
	var top := 64 * u
	var f := Rect2(64 * u, top, size.x - 128 * u, size.y - top - _low())
	if mode in [Mode.DEVELOP, Mode.WAIT] and not Look.is_guest(negative.recipe.film):
		# Room for the loupe on the right: around the middle if it fits there, else the film moves over.
		var o := piece.outline().size
		var w := minf(f.size.x, f.size.y * o.x / o.y)
		var need := 2 * _loupe_radius() + 90 * u
		if (size.x - w) / 2 < need: f.size.x = size.x - 64 * u - need
	return f
func _loupe_radius() -> float: return 150 * Look.u

func layout() -> void:
	if mode == Mode.NONE: return
	var u := Look.u
	var y := size.y - 198 * u
	shelf.room_ = size.x - 128 * u
	for s: Strip in strips.values(): s.fit()
	for w: Press in words.values(): w.fit()
	words.back.position = Vector2(20 * u, 14 * u).round()
	var gap := 44 * u
	if mode in [Mode.CHOOSE, Mode.PRINT]:
		var row: Array[Control] = []
		for n: String in (_picks() if mode == Mode.CHOOSE else TUNE): row.append(strips[n])
		if row[0] == shelf and shelf.open: shelf.frame = shelf.full; shelf.fit()
		else: _squeeze(row, size.x - (40 + 3 * 34) * u)
		_row(row, gap, y)
	# The words stand in the bottom right corner, the one that leads on always first.
	var x := size.x - 36 * u
	var middle := size.y - 52 * u
	for n: String in ["save", "hang", "print", "develop", "put_back", "stop", "one", "all", "shut", "crop", "again", "negative", "compare", "another", "other", "down"]:
		var w: Press = words[n]
		if not w.visible: continue
		x -= w.size.x
		w.position = Vector2(x, middle - w.size.y / 2).round()
		x -= (18 if w.fill.a > 0 else 2) * u
	if mode == Mode.DEVELOP: _place_loupe()
	leave_free(_note)
	queue_redraw()

## The others in the room stay clear of the words. `note`: where a notice begins, in the top right corner.
func leave_free(note: float) -> void:
	_note = note
	if mode != Mode.NONE: room.words = Vector4(size.y - _low() + 3 * Look.u, words.back.get_rect().end.x, note, 44 * Look.u)
	Motion.wake()
var _note := 1e5

## In a narrow window the strips are narrower.
func _squeeze(row: Array[Control], room_: float) -> void:
	var fixed := 0.0
	var soft := 0.0
	for c in row:
		if c is Strip and (c as Strip).kind != Strip.Kind.SIZES: soft += c.size.x / (c as Strip).frame * (c as Strip).full
		else: fixed += c.size.x
	var k := clampf((room_ - fixed) / soft, 0.6, 1.0)
	for c in row:
		if c is Strip:
			(c as Strip).frame = (c as Strip).full * k
			(c as Strip).fit()

func _row(row: Array[Control], gap: float, y: float) -> void:
	var w := 0.0
	for c in row: w += c.size.x
	gap = minf(gap, (size.x - 40 * Look.u - w) / maxi(1, row.size() - 1))
	w += gap * (row.size() - 1)
	var x := (size.x - w) / 2
	for c in row:
		c.position = Vector2(x, y).round()
		x += c.size.x + gap

func resized_() -> void:
	if mode == Mode.NONE: return
	closer.look_at(piece, frame(), true)
	if closer.whole.is_valid(): closer.renew(true)
	_ask_strips()
	layout()

func _draw() -> void:
	var u := Look.u
	if mode == Mode.NONE: return
	var low := size.y - 52 * u
	if closer.zoom() > 1.0: draw_rect(words.back.get_rect(), Color(0, 0, 0, 0.62 * _hidden()))
	match mode:
		Mode.CHOOSE:
			var y := shelf.position.y + shelf.size.y + Look.px(18) * 1.1
			Look.text(self, Vector2(shelf.position.x, y), _help if _help != "" else String(Look.films[Look.offered()[int(shelf.value)]].line), 18, Look.QUIET)
		Mode.PRINT:
			var y: float = strips.warmth.position.y + strips.warmth.size.y + Look.px(18) * 1.1
			var help := "Drag an edge or a corner. Shift keeps the shape, a double click takes all of it" if easel.visible else _help
			Look.text(self, Vector2(strips.brightness.position.x, y), help, 18, Look.QUIET)
		Mode.DEVELOP, Mode.WAIT:
			var f := room.rect_on_window(piece, piece.outline())
			var y := roundf(minf(f.end.y + 16 * u, low - 20 * u))
			var k := 1.0 - _hidden()
			if mode == Mode.DEVELOP:
				draw_rect(Rect2(f.position.x, y, f.size.x, 2), Color(1, 1, 1, 0.12 * k))
				draw_rect(Rect2(f.position.x, y, f.size.x * work.get("done", 0.0), 2), Color(Look.clear(negative.recipe.film), k))
				var n: int = work.get("developed", 0)
				Look.text(self, Vector2(f.position.x, y + 34 * u), "%s crystals developed" % Look.number(n) if n > 0 else "%d%% developed" % roundi(100.0 * work.get("done", 0.0)) if work.get("done", 0.0) > 0.0 else "Loading the film", 20, Color(Look.TEXT, k))
				var left: float = work.get("seconds_left", -1.0)
				var t := "Fixing" if work.get("finishing", false) else "" if left < 0 else "about %d s left" % maxi(1, roundi(left))
				Look.text(self, Vector2(f.end.x, y + 34 * u), t, 20, Color(Look.QUIET, k), 1.0)
			else:
				Look.text(self, Vector2(f.position.x, y + 34 * u), "%s. Waiting for %s" % [Look.choices(negative.recipe), "one other film" if before == 1 else "%d other films" % before], 20, Look.QUIET)
		Mode.READY, Mode.HUNG, Mode.BIN:
			var k := 1.0 - _hidden()
			Look.text(self, Vector2(36 * u, low - 5 * u), Look.choices(negative.recipe), 20, Color(Look.TEXT, k))
			var second := "%s. %s" % [Look.day(piece.clip_data.day), "%s crystals" % Look.number(negative.crystals) if mode == Mode.READY and negative.crystals > 0 else String(photo.name)]
			if mode == Mode.BIN: second = "Deleted for good " + _gone_in(piece.clip_data.binned)
			Look.text(self, Vector2(36 * u, low + 21 * u), second, 18, Color(Look.QUIET, k))
	_draw_line()
	if closer.zoomed() and closer.zoom() > 1.2:
		var um := Look.round_number(150 * u * closer.um())
		var w := um / closer.um()
		var r := Rect2(36 * u, size.y - 74 * u, w + 28 * u, 50 * u)
		draw_rect(r.grow_side(SIDE_RIGHT, Look.regular.get_string_size(_about, HORIZONTAL_ALIGNMENT_LEFT, -1, Look.px(18)).x + 20 * u if _about else 0.0), Color(0, 0, 0, 0.8 if _about else 0.62))
		Look.text(self, Vector2(r.end.x + 4 * u, r.end.y - 18 * u), _about, 18, Look.QUIET)
		draw_rect(Rect2(roundf(r.position.x + 14 * u), roundf(r.end.y - 14 * u), roundf(w), 2), Look.TEXT)
		Look.text(self, Vector2(r.get_center().x, r.end.y - 22 * u), Look.length(um), 18, Look.TEXT, 0.5)

static func _gone_in(since: int) -> String:
	var days := 30 - int((Time.get_unix_time_from_system() - since) / 86400.0)
	return "today" if days < 1 else "tomorrow" if days == 1 else "in %d days" % days

## How much of the window's bottom belongs to words and strips.
func _low() -> float: return (220 if mode in [Mode.CHOOSE, Mode.PRINT] else 104) * Look.u

func _hidden() -> float: return clampf((closer.zoom() - 1.0) * 5.0, 0.0, 1.0)
func _view_moved() -> void:
	_fade(0.0)
	loupe.shown = 1.0 - _hidden()
	queue_redraw()

func step(dt: float) -> bool:
	if mode == Mode.NONE: return false
	var moving := closer.step(dt)
	if closer.word() != _about: _about = closer.word(); queue_redraw()
	moving = _fade(dt) or moving
	moving = _step_compare(dt) or moving
	moving = shelf.step(dt) or moving
	if _up < 1.0:
		_up = minf(1.0, _up + dt / 1.75) if not Motion.reduced else 1.0
		piece.paper_look.set_shader_parameter("up", maxf(0.0, _up))
		moving = true
	if _save_in > 0.0:
		_save_in -= dt
		moving = true
		if _save_in <= 0.0: _save_choices()
	if easel.visible:
		var r := room.rect_on_window(piece, piece.paper_picture())
		if r != easel.paper:
			easel.sheet = room.rect_on_window(piece, piece.sheet())
			easel.paper = r
	if mode == Mode.WAIT or mode == Mode.DEVELOP:
		if room.flying(): _place_loupe(); queue_redraw()
		moving = loupe.step() or moving
	return moving

# ---- choosing

## Blank films on the same line: they can take their choices together.
func group() -> Array[Piece]:
	var r: Array[Piece] = []
	for p: Piece in (piece.get_parent() as DayLine).pieces: if p.state == Piece.State.BLANK: r.append(p)
	return r

## The choices this film has.
func _picks() -> Array:
	if shelf.open: return ["film"]
	return ["film", "exposure"] if piece and Look.is_guest(piece.recipe.film) else PICK

func _choose_shown(after := 0.0) -> void:
	var n := group().size()
	words.all.text = "All %d" % n
	words.all.chosen = _all
	words.one.chosen = not _all
	words.develop.text = "Develop all %d" % n if _all and n > 1 else "Develop"
	for p in group():  # hung before these were the films
		var before_ := p.recipe.duplicate()
		if Look.suit(p.recipe) != before_: _unsaved[p.clip_data.negative] = p.recipe; p.refilm(); _save_in = 0.4
	negative.recipe = piece.recipe
	words.develop.fill = Look.clear(negative.recipe.film)
	var r := piece.recipe
	shelf.value = Look.offered().find(int(r.film))
	_show(_picks() + ["develop", "shut" if shelf.open else "down"] + (["all", "one"] if n > 1 else []), after)
	strips.exposure.value = roundf(r.exposure * 2.0) + 4.0
	strips.format.value = r.format
	strips.push.value = r.push
	_ask_strips()

func _picked(v: float, name_: String) -> void:
	darkroom.busy(0.4)
	if name_ in TUNE:
		adjust[name_] = (v - 4.0) / 4.0
		_draft_changed()
		return
	var value: Variant = (v - 4.0) / 2.0 if name_ == "exposure" else Look.offered()[int(v)] if name_ == "film" else int(v)
	for p in (group() if _all else [piece] as Array[Piece]):
		p.recipe[name_] = value
		Look.suit(p.recipe)
		_unsaved[p.clip_data.negative] = p.recipe
		if name_ in ["film", "format"]: p.refilm()
	negative.recipe = piece.recipe
	if name_ == "format": closer.look_at(piece, frame())
	if name_ in ["film", "format"]: (piece.get_parent() as DayLine).arrange(true); closer.look_at(piece, frame())
	_save_in = 0.4
	words.develop.fill = Look.clear(piece.recipe.film)
	words.develop.fit()
	_ask_strips()
	Motion.wake()
	queue_redraw()

func _save_choices() -> void:
	_save_in = 0.0
	var alike := {}                      # however many films they are, the disk has one thing to do
	for n: int in _unsaved: alike.get_or_add(str(_unsaved[n]), []).append(n)
	for films: Array in alike.values():
		var trouble: String = darkroom.choose(PackedInt64Array(films), _unsaved[films[0]])
		if trouble != "": say.emit(trouble, "", Callable())
	_unsaved.clear()

func develop() -> void:
	_save_choices()
	var films: Array[Piece] = [piece]
	if _all: for p in group(): if p != piece: films.append(p)
	for p in films:
		var trouble: String = darkroom.develop(p.clip_data.negative)
		if trouble != "": say.emit(trouble, "", Callable()); break
	last = {"film": piece.recipe.film, "exposure": 0.0, "format": piece.recipe.format, "push": piece.recipe.push}

# ---- the strips' pictures

var _strip_asked := {}
func _ask_strips() -> void:
	var u := Look.u
	var id: int = negative.id
	var a: float = float(photo.width) / photo.height
	var names := _picks() if mode == Mode.CHOOSE else TUNE if mode == Mode.PRINT else []
	var side := Look.proof()
	if mode == Mode.CHOOSE: room.prove(piece)             # you see the film first, then its strips
	if not _parts.has(photo.id):
		var proof: Texture2D = piece.film_look.get_shader_parameter("proof") if mode == Mode.CHOOSE else null
		if proof: _parts[photo.id] = _busy_parts(proof.get_image())
		elif mode == Mode.PRINT: darkroom.ask_proof(StringName("front/part/%d" % photo.id), id, piece.recipe, side)
	# A wide photograph is cut into bands; of an upright one every band shows the same.
	var wide := func(s: Strip) -> float: return s.frame * (s.count if s.kind == Strip.Kind.BANDS and a >= 1.0 else 1)
	if mode == Mode.PRINT:
		side = 0                                           # as large as they are shown
		for n: String in names:
			var seen := _part(wide.call(strips[n]) / Strip.TALL).size
			side = maxi(side, ceili(maxf(wide.call(strips[n]) * u / seen.x * maxf(1.0, 1.0 / a), Strip.TALL * u / seen.y * maxf(1.0, a)) / 16.0) * 16)
	for n: String in names:
		var s: Strip = strips[n]
		s.aspect = a
		var shape: float = wide.call(s) / Strip.TALL
		if n == "format":
			s.looks = shelf.looks
			continue
		s.part = _part(shape)
		if n == "film":                                    # one by one, so that there may be any number of them
			for i: int in shelf.wanted():
				var on := piece.recipe.duplicate()
				on.film = Look.offered()[i]
				Look.suit(on)
				var asked := [id, side, on]
				if _strip_asked.get("film/%d" % i) == asked: continue
				_strip_asked["film/%d" % i] = asked
				darkroom.ask_proof(StringName("front/film/%d" % i), id, on, side)
			shelf.looks = shelf.pictures.get(roundi(shelf.value))
			strips.format.looks = shelf.looks
			continue
		var all := []
		for i in s.count:
			var r: Dictionary = (piece.recipe if n in PICK else adjust).duplicate()
			if n == "exposure": r.exposure = (i - 4) / 2.0
			elif n in PICK: r[n] = i
			else: r[n] = (i - 4) / 4.0
			r.erase("crop")
			all.append(r)
		var key := [id, side, all]
		if _strip_asked.get(n) == key: continue
		_strip_asked[n] = key
		if n in PICK: darkroom.ask_proofs(StringName("front/strip/" + n), id, all, side)
		else: darkroom.ask_previews(StringName("front/strip/" + n), id, all, side)

## Where a photograph has the most to see, in this shape.
func _part(shape: float) -> Rect2:
	var a: float = float(photo.width) / photo.height
	var s := Vector2(minf(1.0, shape / a), minf(1.0, a / shape))
	var k := 0.5
	if _parts.has(photo.id):
		var busy: PackedFloat32Array = _parts[photo.id][0 if s.x < 1.0 else 1]
		var n := busy.size()
		var w := maxi(1, roundi((s.x if s.x < 1.0 else s.y) * n))
		var best := -1.0
		for i in n - w + 1:
			var sum := 0.0
			for j in w: sum += busy[i + j]
			sum *= 1.0 - (0.5 if s.x < 1.0 else 0.9) * absf((i + w / 2.0) / n - (0.5 if s.x < 1.0 else 0.38))  # faces are seldom at the bottom
			if sum > best: best = sum; k = float(i) / maxi(1, n - w)
	return Rect2((Vector2.ONE - s) * k, s)
static func _busy_parts(image: Image) -> Array:
	var k := 120.0 / maxi(image.get_width(), image.get_height())
	image.resize(maxi(8, int(image.get_width() * k)), maxi(8, int(image.get_height() * k)), Image.INTERPOLATE_BILINEAR)
	image.convert(Image.FORMAT_L8)
	var light := image.get_data()
	var w := image.get_width()
	var h := image.get_height()
	var x_ := PackedFloat32Array(); x_.resize(w)
	var y_ := PackedFloat32Array(); y_.resize(h)
	for y in range(1, h):
		for x in range(1, w):
			var i := y * w + x
			var d := mini(absi(light[i] - light[i - 1]) + absi(light[i] - light[i - w]), 24)
			x_[x] += d
			y_[y] += d
	return [x_, y_]

func _on_picture(channel: StringName, image: Image, trouble: String) -> void:
	var s := String(channel)
	if not image:  # said once for every film, not for each of its pictures
		if trouble == "" or not piece or _told == negative.id: return
		var look: String = piece.clip_data.look
		if s == "front/whole" or s.begins_with("front/strip/") or s.begins_with("front/film/") or s.begins_with("look/proof/%d/" % negative.id) or (look != "" and s.begins_with("look/file/" + look)):
			_told = negative.id
			say.emit(trouble, "", Callable())
		return
	if s == "front/before": _wear_before(image)
	elif s.begins_with("front/part/"):
		_parts[int(s.get_slice("/", 2))] = _busy_parts(image)
		if mode == Mode.PRINT: _ask_strips()
	elif mode == Mode.CHOOSE and not _parts.has(photo.id) and s.begins_with("look/proof/%d/" % negative.id):
		_parts[photo.id] = _busy_parts(image)
		_ask_strips()
	elif s.begins_with("front/strip/"):
		var n := s.get_slice("/", 2)
		strips[n].looks = ImageTexture.create_from_image(image)
	elif s.begins_with("front/film/"):
		var i := int(s.get_slice("/", 2))
		shelf.pictures[i] = ImageTexture.create_from_image(image)
		shelf.queue_redraw()
		if i == roundi(shelf.value): shelf.looks = shelf.pictures[i]; strips.format.looks = shelf.looks
	Motion.wake()

# ---- developing

func work_changed(queue: Array) -> void:
	if not piece: return
	var was := work
	work = {}
	before = 0
	for w: Dictionary in queue:
		if w.negative == negative.id: work = w; break
		before += 1
	if mode in [Mode.CHOOSE, Mode.WAIT, Mode.DEVELOP] and not (work.is_empty() and was.is_empty()):
		var m := Mode.CHOOSE if work.is_empty() else Mode.DEVELOP if work.developing else Mode.WAIT
		if work.is_empty() and darkroom.negative(negative.id).get("ready", false): return  # `ended` says so in a moment
		if m != mode: _enter(m)
	queue_redraw()

## The newest tiles of the film in front.
func emerging(e: Dictionary) -> void:
	if mode != Mode.DEVELOP or e.negative != negative.id: return
	var s := Vector2(e.image.get_size())
	var newest := Rect2(Vector2(e.newest.position) / s, Vector2(e.newest.size) / s)
	loupe.news(e.image, newest)
	closer.news(newest)
	queue_redraw()

func _on_film(at: Vector2) -> Vector2:
	var r := room.rect_on_window(piece, piece.film_picture())
	return r.position + at * r.size
func _place_loupe() -> void:
	var f := room.rect_on_window(piece, piece.outline())
	var r := _loupe_radius()
	loupe.place(Vector2(minf((f.end.x + size.x) / 2 + 8 * Look.u, size.x - r - 28 * Look.u), size.y * 0.47), r)

func _look_through(at: Vector2) -> void:
	var r := room.rect_on_window(piece, piece.film_picture())
	loupe.point((at - r.position) / r.size if r.has_point(at) and not closer.zoomed() else Vector2(-1, -1))

## A film has left the queue.
func ended(id: int, how: int) -> void:
	if piece == null or id != negative.id: return
	negative = darkroom.negative(id)
	piece.clip_data = darkroom.clip(piece.clip_data.id)
	work = {}
	loupe.close()
	if how == 0:
		piece.state = Piece.State.READY
		create_tween().tween_property(piece, "done", 1.0, Motion.time(0.9))
		_enter(Mode.READY)
	else:
		piece.state = Piece.State.BLANK
		piece.film_look.set_shader_parameter("now", null)
		piece.shine = 1.0
		_enter(Mode.CHOOSE)

# ---- printing

## The negative goes behind a sheet of paper and the picture comes up.
func start_print(again := false) -> void:
	_end_compare()
	_again = again
	if again: darkroom.busy(1.0)
	adjust = _full(_tried.get(piece.clip_data.id, adjust if again else {}))
	piece.state = Piece.State.PRINTED
	piece.repaper(_print_aspect())
	piece.paper.visible = true
	piece.paper_look.set_shader_parameter("part", _vec(adjust.crop))
	mode = Mode.PRINT
	closer.forget()
	room.dim.goal = 0.0
	room.backdrop(Look.JUDGE)
	create_tween().tween_property(room.glow, "shown", 0.0, Motion.time(0.3))
	if not again:
		piece.paper_look.set_shader_parameter("now", null)
		_up = -0.2                       # the paper comes first
		piece.lift = 0.9
		piece.paper_look.set_shader_parameter("up", 0.0)
	_show(TUNE + ["crop", "hang"], 0.0 if again or Motion.reduced else 1.7)
	for t: String in TUNE: strips[t].value = adjust[t] * 4.0 + 4.0
	_show_draft()
	_pose(1.0, 0.0)
	closer.renew(true)
	_ask_strips()

func _print_aspect() -> float: return piece.film_aspect * adjust.crop.size.x / adjust.crop.size.y
static func _vec(r: Rect2) -> Vector4: return Vector4(r.position.x, r.position.y, r.size.x, r.size.y)

## Where the film and the paper go, and the eye with them.
func _pose(tuck: float, lift: float) -> void:
	var was := [piece.tuck, piece.lift]
	piece.tuck = tuck
	piece.lift = lift
	if mode != Mode.NONE: closer.look_at(piece, frame())
	piece.tuck = was[0]
	piece.lift = was[1]
	var t := create_tween().set_parallel().set_trans(Tween.TRANS_CUBIC).set_ease(Tween.EASE_OUT)
	t.tween_property(piece, "tuck", tuck, Motion.time(0.35))
	t.tween_property(piece, "lift", lift, Motion.time(0.35))
	Motion.wake(0.5)

func _draft_changed() -> void:
	closer.adjust = adjust
	closer.renew(true)
	_ask_strips()

func toggle_crop() -> void:
	var on := not easel.visible
	var was := closer.picture()
	words.crop.text = "Done" if on else "Crop"
	words.crop.chosen = on
	var crop: Rect2 = adjust.crop
	easel.visible = on
	easel.crop = crop
	closer.flat = on
	piece.film.set_instance_shader_parameter("show", 0.0 if on else 1.0)
	# What you see stays where it is; the sheet around it changes.
	if on:
		piece.repaper(piece.film_aspect)
		closer.part = Rect2(0, 0, 1, 1)
		was = Rect2(was.position - crop.position / crop.size * was.size, was.size / crop.size)
	else:
		piece.repaper(_print_aspect())
		closer.part = crop
		was = Rect2(was.position + crop.position * was.size, crop.size * was.size)
	piece.paper_look.set_shader_parameter("part", _vec(closer.part))
	closer.look_at(piece, frame())
	closer.from(was)
	closer.renew(true)
	layout()

## The print is made at full size and hangs; what you see is already it.
func hang_it() -> void:
	if mode != Mode.PRINT: return
	if easel.visible: toggle_crop()
	_up = 1.0
	piece.paper_look.set_shader_parameter("up", 1.0)
	var old: Dictionary = darkroom.print(piece.clip_data.print) if _again else {}
	if _again and _full(old.adjust) == adjust:  # nothing is different: there is no need for another one
		_enter(Mode.HUNG)
		return
	var id: int = piece.clip_data.id
	_printing[id] = _again
	_tried[id] = adjust.duplicate()
	darkroom.print_clip(id, adjust)
	if not _again: _enter(Mode.HUNG)
	else:
		mode = Mode.HUNG
		_waits = id
		_show([])
	piece.set_meta("held", true)

func _on_printed(asked: int, clip: Dictionary, trouble: String) -> void:
	var again: bool = _printing.get(asked, false)
	_printing.erase(asked)
	var p := room.find(asked)
	if p: p.remove_meta("held")
	if trouble != "":
		say.emit(trouble, "", Callable())
		if p: room.redress(p)
		if p and p == piece and mode != Mode.PRINT: _enter(_mode_of(p))
		return
	_tried.erase(asked)
	if clip.id != asked and p: room.redress(p)      # the old print stays as it was
	room.refresh(clip.day)
	if _waits == asked and piece:                   # its place in front of you is for the new one
		if not room.find(clip.id): room.go(room.line_of(clip.day), clip.id)
		open(room.find(clip.id))
	elif again: say.emit("The new print hangs at the end of today's line.", "Take down", take_down_clip.bind(clip))
	elif p:
		p.clip_data = clip
		if p == piece: _enter(Mode.HUNG)
		else: room.redress(p)
	if _save_next == asked:
		_save_next = 0
		_save(clip)

# ---- what is done

## Something is being made that must not be lost.
func at_work() -> bool: return not _printing.is_empty() or _saving > 0

func save() -> void: if piece: _save(piece.clip_data)
func _save(c: Dictionary) -> void:
	if c.print == 0: _save_next = c.id; return      # as soon as it is made, whatever is in front of you by then
	var name_ := "%s %s.jpg" % [String(darkroom.photo(c.photo).name).get_basename(), Look.films[darkroom.negative(c.negative).recipe.film].name]
	Files.save(name_, func(path: String, asked: bool) -> void: _saving += 1; darkroom.save(c.print, path, asked))

# ---- before and after: the photo as it was taken lies over the left of its print, up to a line you drag

var _comparing := false
var _split := Motion.Follow.new(0.0, 9.0)
var _before_side := 0
var _line_held := INF                # where on the line it was taken, in pixels

func toggle_compare() -> void:
	if _comparing:
		_comparing = false
		words.compare.chosen = false
		_split.goal = 0.0
	else:
		_comparing = true
		words.compare.chosen = true
		if _before_side > 0: _split.goal = 0.5
		else: _ask_before()
	Motion.wake()
	queue_redraw()
## As large as it is seen; closer, once as large as the print.
func _ask_before() -> void:
	var seen := closer.rest.size / (adjust.crop as Rect2).size
	var side := roundi(maxf(seen.x, seen.y))
	if closer.zoomed(): side = maxi(side, maxi(negative.width, negative.height))
	side = mini(side, 8192)
	if side <= _before_side: return
	_before_side = side
	darkroom.ask_original(&"front/before", photo.id, side)
func _wear_before(image: Image) -> void:
	if not _comparing or not piece: return
	piece.paper_look.set_shader_parameter("before", ImageTexture.create_from_image(image))
	piece.paper_look.set_shader_parameter("before_part", _vec(adjust.crop))
	if _split.goal == 0.0: _split.goal = 0.5
func _end_compare() -> void:
	darkroom.forget(&"front/before")
	_comparing = false
	_before_side = 0
	_line_held = INF
	words.compare.chosen = false
	_split.set_now(0.0)
	if piece:
		piece.paper_look.set_shader_parameter("split", 0.0)
		piece.paper_look.set_shader_parameter("before", null)
func _step_compare(dt: float) -> bool:
	if _before_side == 0: return false
	if _comparing and closer.zoomed(): _ask_before()
	var moving := _split.step(dt, 5e-4)
	piece.paper_look.set_shader_parameter("split", _split.x)
	if moving or room.flying() or closer.zoomed(): queue_redraw()
	if not _comparing and _split.x == 0.0: _end_compare()
	return moving
## Where the line is on the window; empty: nowhere.
func _line() -> Rect2:
	if _split.x <= 0.0: return Rect2()
	var r := room.rect_on_window(piece, piece.paper_picture())
	var seen := r.intersection(Rect2(Vector2.ZERO, size))
	return Rect2(r.position.x + r.size.x * _split.x, seen.position.y, 0, seen.size.y)
func _on_line(at: Vector2) -> bool:
	var l := _line()
	return _comparing and l.size.y > 0.0 and absf(at.x - l.position.x) < 16 * Look.u and at.y >= l.position.y and at.y <= l.end.y
func _move_line(x: float) -> void:
	var r := room.rect_on_window(piece, piece.paper_picture())
	_split.set_now(clampf((x - _line_held - r.position.x) / r.size.x, 0.002, 1.0))
	piece.paper_look.set_shader_parameter("split", _split.x)
	Motion.wake()
	queue_redraw()
func _draw_line() -> void:
	var l := _line()
	if l.size.y <= 0.0: return
	var u := Look.u
	var x := roundf(l.position.x)
	draw_rect(Rect2(x - 2, l.position.y, 4, l.size.y), Color(0, 0, 0, 0.25))
	draw_rect(Rect2(x - 1, l.position.y, 2, l.size.y), Look.PAPER)
	var grip := Rect2(x - 10 * u, roundf(l.get_center().y - 20 * u), 20 * u, 40 * u)
	draw_rect(grip.grow(1), Color(0, 0, 0, 0.35))
	draw_rect(grip, Look.PAPER)
	for side: float in [-3.0, 2.0]: draw_rect(Rect2(roundf(x + side * u), grip.position.y + 12 * u, maxf(1.0, u), 16 * u), Look.DARK)
	var y := l.end.y - 42 * u if closer.zoom() < 1.05 else l.position.y + 72 * u      # closer, its length in um stands below
	for word: String in ["Before", "After"]:
		var w := Look.regular.get_string_size(word, HORIZONTAL_ALIGNMENT_LEFT, -1, Look.px(18)).x + 20 * u
		var r := Rect2(x - 10 * u - w if word == "Before" else x + 10 * u, y, w, 30 * u)
		draw_rect(r, Color(0, 0, 0, 0.62))
		Look.text(self, Vector2(r.position.x + 10 * u, r.end.y - 9 * u), word, 18, Look.TEXT)

func toggle_negative() -> void:
	_end_compare()
	var up := piece.lift < 0.5
	words.negative.text = "Print" if up else "Negative"
	closer.forget()
	if up: _show_negative()
	else: _show_print(darkroom.print(piece.clip_data.print))
	_pose(0.0 if up else 1.0, 1.0 if up else 0.0)
	closer.renew(true)
	layout()

func another() -> void:
	var r: Dictionary = negative.recipe.duplicate()
	var all := Look.offered()
	r.film = all[(all.find(int(r.film)) + 1) % all.size()]
	Look.suit(r)
	var a: Dictionary = darkroom.hang_beside(piece.clip_data.id, r)
	if a.trouble != "": say.emit(a.trouble, "", Callable()); return
	room.refresh(a.clip.day)
	_only = true
	open(room.find(a.clip.id))
	shelf.turn(true)

func _others() -> Array:
	return darkroom.clips_of_negative(negative.id).filter(func(c: Dictionary) -> bool: return c.id != piece.clip_data.id and c.print != 0 and not c.binned)
func _go_other() -> void:
	var o := _others()
	var next: Dictionary = o[0]
	for c: Dictionary in o: if c.id > piece.clip_data.id: next = c; break
	var i := room.line_of(next.day)
	if i < 0: return
	room.go(i, next.id)
	var p := room.find(next.id)
	if p: open(p)

func take_down() -> void:
	var c := piece.clip_data
	close()
	take_down_clip(c)
func take_down_clip(c: Dictionary) -> void:
	var trouble: String = darkroom.take_down(c.id)
	if trouble != "": say.emit(trouble, "", Callable()); return
	_downs.append(c)
	room.refresh(c.day)
	say.emit("Taken down. It is kept for 30 days.", "Put back", undo)
	moved_out.emit()
var _downs: Array[Dictionary] = []   # taken down since the start, the last one last
func undo() -> void: if not _downs.is_empty(): put_back_clip(_downs[-1])
func put_back() -> void:
	var c := piece.clip_data
	close()
	put_back_clip(c)
func put_back_clip(c: Dictionary) -> void:
	_downs = _downs.filter(func(d: Dictionary) -> bool: return d.id != c.id)
	var trouble: String = darkroom.put_back(c.id)
	say.emit(trouble, "", Callable())
	if trouble != "": return
	if room.binned: room.show_bin(false)
	else: room.refresh(c.day)
	if mode == Mode.NONE: room.go(room.line_of(c.day), c.id)
	moved_out.emit()

# ---- hands

func key(e: InputEventKey) -> bool:
	if mode == Mode.NONE: return false
	match e.keycode:
		KEY_ESCAPE: go_back()
		KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN:
			var by := Vector2(int(e.keycode == KEY_RIGHT) - int(e.keycode == KEY_LEFT), int(e.keycode == KEY_DOWN) - int(e.keycode == KEY_UP))
			if easel.visible: easel.nudge(by, e.shift_pressed)
			elif by.x != 0.0 and mode != Mode.PRINT: browse(int(by.x))      # from a print you are making, only on purpose
			else: return false
		KEY_ENTER, KEY_KP_ENTER:
			if easel.visible: toggle_crop()
			else:
				for n: String in ["develop", "print", "hang", "save", "put_back"]:
					if words[n].visible and not words[n].disabled: words[n].pressed.emit(); break
		KEY_SPACE: if words.negative.visible: toggle_negative()
		KEY_C: if not e.ctrl_pressed and words.compare.visible: toggle_compare()
		KEY_DELETE, KEY_BACKSPACE: if words.down.visible: take_down()
		KEY_S: if e.ctrl_pressed and words.save.visible: save()
		KEY_PLUS, KEY_EQUAL, KEY_KP_ADD: closer.go(size / 2, 1.0)
		KEY_MINUS, KEY_KP_SUBTRACT: closer.go(size / 2, -1.0)
		KEY_0, KEY_KP_0: closer.back()
		_: return false
	return true

func browse(by: int) -> void:
	var line := piece.get_parent() as DayLine
	var i := line.pieces.find(piece) + by
	if i < 0 or i >= line.pieces.size(): return
	open(line.pieces[i])

func _gui_input(event: InputEvent) -> void:
	if event is InputEventMouseButton:
		var b := event as InputEventMouseButton
		var can := mode in [Mode.DEVELOP, Mode.READY, Mode.PRINT, Mode.HUNG, Mode.BIN]
		match b.button_index:
			MOUSE_BUTTON_WHEEL_UP: if b.pressed and can: closer.go(b.position, 0.5 * (b.factor if b.factor > 0 else 1.0))
			MOUSE_BUTTON_WHEEL_DOWN: if b.pressed and can: closer.go(b.position, -0.5 * (b.factor if b.factor > 0 else 1.0))
			MOUSE_BUTTON_LEFT:
				if b.pressed and _on_line(b.position): _line_held = b.position.x - _line().position.x
				elif not b.pressed and _line_held != INF: _line_held = INF
				elif b.pressed:
					_press = b.position
					_moved = false
					if _up < 1.0:                    # it is there at once, and so is what you do with it
						_up = 1.0
						piece.paper_look.set_shader_parameter("up", 1.0)
						for c: Control in _come: _come[c] = maxf(_come[c], 0.0)
						_press = Vector2.INF
					elif b.double_click and can and _on_piece(b.position): closer.toggle(b.position); _press = Vector2.INF
				elif _press != Vector2.INF:
					var at := _press
					_press = Vector2.INF
					if not _moved and not closer.zoomed(): _click(at)
	elif event is InputEventMouseMotion:
		var m := event as InputEventMouseMotion
		if _line_held != INF: _move_line(m.position.x); return
		if _press == Vector2.INF and _on_line(m.position): mouse_default_cursor_shape = CURSOR_HSIZE; return
		if _press != Vector2.INF and (_moved or m.position.distance_to(_press) > 5.0):
			_moved = true
			if closer.zoomed(): closer.drag(m.relative)
		mouse_default_cursor_shape = CURSOR_DRAG if closer.zoomed() else CURSOR_ARROW if _on_piece(m.position) else CURSOR_POINTING_HAND if room.under(m.position) is Piece else CURSOR_ARROW
		if mode == Mode.DEVELOP: _look_through(m.position)

func _on_piece(at: Vector2) -> bool: return room.rect_on_window(piece, piece.outline()).has_point(at)
func _click(at: Vector2) -> void:
	if _on_piece(at) or at.y > size.y - _low(): return     # beside a strip or a word you have missed it, and don't want to leave
	var n := room.under(at)
	if n is Piece and n != piece and mode != Mode.DEVELOP and n.get_parent() == piece.get_parent(): open(n)
	else: close()
