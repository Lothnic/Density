class_name Room extends Node3D
## The room: every day a line, today nearest, older days further back and higher. This moves the eye through it, keeps
## the lines around it built and gives every piece its picture.

signal arrived                     # the eye has stopped somewhere else
signal looked                      # the line or the piece in the middle changed
signal arranged                    # the line of the piece in front has moved
signal gone(piece: Piece)          # it is about to leave the room: calling it later would crash the app

const BACK := 2.5                  # each older day hangs this much further away
const RISE := 0.8                  # and this much higher
const EYE := 2.5                   # how far the eye stays from the line it looks at
const LOW := 0.30                  # and how far below the string
const FOV := 30.0
const NEAREST := 0.0005            # closer than any crystal is looked at from
const AHEAD := 5                   # lines built behind the one in view
const KEEP := 200 << 20            # bytes of pictures kept for when you come back to them
const EACH := Vector3(0, RISE, -BACK)

var darkroom: Node                 # the Darkroom of the bridge
var eye := Camera3D.new()
var lines: Array[Dictionary] = []  # {day, clips, node: DayLine or null}, newest first; the first is always today
var today := ""
var binned := false                # showing what was taken down instead of the days

var along := Motion.Follow.new(0.0, 16.0)
var depth := Motion.Follow.new(0.0, 12.0)    # in lines
var front: Piece                              # the piece in front of you, if any
var lean := Motion.Follow.new(0.0, 13.0)      # 0 in the room, 1 in front of that piece
var dim := Motion.Follow.new(1.0, 7.0)        # the room's light
var _away := false                            # in front of a piece, or on the way there or back
var _deep := 0.0                              # how deep in the room that piece hangs
var _goal := Vector3(0, -LOW, EYE)            # where the eye belongs in front of it
var _hold := Vector3.ZERO                     # where it is on the way there or back
var _hold_speed := Vector3.ZERO
var _focus := Motion.Follow.new(EYE, 11.0)    # how far from it is what it looks at; as quick as the eye
var held := false                             # a hand is moving the eye along the line
var halo := Halo.new()                        # around the film that develops
var glow := Halo.new()                        # around the negative in front of you
var edge := Edge.new()
var _working := {}                            # negative -> work, from the queue
var _kept := {}                               # looks: key -> texture
var _order: Array[String] = []
var _bytes := 0
var _asked := {}
var _seen_line := -1
var _seen: Node3D
var _was := Vector3.INF

func _ready() -> void:
	_air.background_mode = Environment.BG_COLOR
	_air.background_color = Look.DARK
	_air.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	var w := WorldEnvironment.new()
	w.environment = _air
	add_child(w)
	eye.fov = FOV
	eye.far = 60.0                                 # or its nearest and farthest are too far apart for the numbers it is made of
	add_child(eye)
	add_child(edge)
	add_child(halo)
	add_child(glow)
	darkroom.picture.connect(_on_picture)

func backdrop(c: Color) -> void:
	if _back == c: return
	_back = c
	create_tween().tween_property(_air, "background_color", c, Motion.time(0.35))
	Motion.wake(0.5)
var _air := Environment.new()
var _back := Look.DARK

# ---- what hangs where

## The lights around film are moved to where they are needed. What they hang on is about to go: they stay. null: all of it.
func _save_light(from: Node) -> void:
	for h: Halo in [halo, glow]:
		if h.get_parent() != self and (from == null or from == h.get_parent() or from.is_ancestor_of(h)):
			h.reparent(self, false)
			h.shown = 0.0
## A negative lies before you: light around it. If it has just developed, that light only calms down.
func light(p: Piece) -> void:
	glow.reparent(p, false)
	glow.around(p, p.film_look.get_shader_parameter("now"))
	if halo.get_parent() == p: glow.shown = halo.shown; halo.shown = 0.0
	create_tween().tween_property(glow, "shown", 0.55, Motion.time(0.5))

func open() -> void:
	for l in lines: if l.node: for p: Piece in l.node.pieces: gone.emit(p)
	today = Time.get_date_string_from_system()
	front = null
	_away = false
	_focus.set_now(EYE)
	lean.set_now(0.0)
	_save_light(null)
	for l in lines:
		if l.node: l.node.queue_free()
	depth.set_now(0.0)
	_was = Vector3.INF
	lines = [{"day": "" if binned else today, "clips": darkroom.bin().size() if binned else 0, "node": null}]
	if not binned:
		for l: Dictionary in darkroom.lines():
			if l.day == today: lines[0].clips = l.clips
			else: lines.append({"day": l.day, "clips": l.clips, "node": null})
	_build()

## Stands in front of line i at once, at its last photograph.
func start(i: int) -> void:
	depth.set_now(i)
	_build()
	_chosen = null
	along.set_now(_rest(lines[i].node, lines[i].node.start()))
	_seen_line = -1
	Motion.wake()

## Shows what was taken down, or the days again.
func show_bin(on: bool) -> void:
	if binned == on: return
	binned = on
	open()
	start(0)

## It is another day: it starts with an empty line in front of all the others. What you were doing stays before you.
func new_day() -> void:
	var now := Time.get_date_string_from_system()
	if now == today or binned: return
	today = now
	if lines[0].clips == 0:
		lines[0].day = now
		if lines[0].node: lines[0].node.day = now
	else:
		if lines[0].node:
			lines[0].node.without_empty_clip()
			lines[0].node.arrange(true)
		lines.push_front({"day": now, "clips": 0, "node": null})
		_shift(1)
		_build()
	_seen_line = -1
	Motion.wake()

## Lines came or went between the eye and today: it stays where it was among the others.
func _shift(by: int) -> void:
	depth.x += by
	depth.goal += by
	_goal += EACH * by
	_hold += EACH * by
	_deep += EACH.z * by

func line_of(day: String) -> int:
	for i in lines.size():
		if lines[i].day == day: return i
	return -1

func at() -> int: return clampi(roundi(depth.goal), 0, lines.size() - 1)
func here() -> DayLine: return lines[at()].node

func find(clip: int) -> Piece:
	for l in lines:
		if l.node:
			for p: Piece in l.node.pieces:
				if p.clip_data.id == clip: return p
	return null
func pieces_of(negative: int) -> Array[Piece]:
	var r: Array[Piece] = []
	for l in lines:
		if l.node:
			for p: Piece in l.node.pieces:
				if p.clip_data.negative == negative: r.append(p)
	return r

func _build() -> void:
	var i0 := int(floorf(minf(depth.x, depth.goal))) - 1
	var i1 := int(ceilf(maxf(depth.x, depth.goal))) + AHEAD
	for i in lines.size():
		var l := lines[i]
		var near := i >= i0 and i <= i1
		if near and not l.node:
			l.node = DayLine.new(l.day)
			add_child(l.node)
			if i == 0 and not binned: l.node.with_empty_clip()
			_fill(l.node)
			l.node.arrange()
		elif not near and l.node and not (front and front.get_parent() == l.node):
			_save_light(l.node)
			l.node.queue_free()
			l.node = null
		if l.node: l.node.position = EACH * i
	# Days nothing was hung on: their strings are there all the same, so that a new room is a room.
	for b in _bare: b.queue_free()
	_bare.clear()
	if not binned:
		for i in range(lines.size(), maxi(lines.size(), i1)):
			var b := DayLine.new("")
			add_child(b)
			b.arrange()
			b.position = EACH * i
			_bare.append(b)

var _bare: Array[DayLine] = []

func _fill(line: DayLine) -> void:
	for c: Dictionary in (darkroom.bin() if binned else darkroom.line(line.day)):
		var p := Piece.new()
		line.pieces.append(p)
		line.add_child(p)
		_dress(p, c)

func _dress(p: Piece, c: Dictionary) -> void:
	var n: Dictionary = darkroom.negative(c.negative)
	var f: Dictionary = darkroom.photo(c.photo)
	var s := Piece.State.BLANK
	if _working.has(c.negative): s = Piece.State.DEVELOPING if _working[c.negative].developing else Piece.State.QUEUED
	var w: float = n.width if n.width > 0 else f.width
	var h: float = n.height if n.height > 0 else f.height
	p.wear(c, n.recipe, s, w / maxf(h, 1.0))
	p.shine = p.shining() if p.film_look.get_shader_parameter("proof") else 0.0
	p.look_key = ""
	p.film_side = 0
	p.printed = false

## What is printed on the film's edges comes with developing. Behind a print in the room nobody would see it.
func edge_print(p: Piece) -> void:
	if p.printed or p.state < Piece.State.READY: return
	p.printed = true
	edge.make(p.shape, p.recipe.film, p.clip_data.negative, p.print_edge)

## A line has changed: something was hung, printed or taken down. What stays keeps its place, or slides to make room.
func refresh(day: String) -> void:
	if binned: return
	if day > today: new_day()  # it hangs on the first line of a day nobody has told us about yet
	var i := line_of(day)
	if i < 0:
		open_day(day)
		return
	var line: DayLine = lines[i].node
	if not line: lines[i].clips = darkroom.line(day).size(); return
	var old := {}
	for p in line.pieces: old[p.clip_data.id] = p
	line.pieces.clear()
	for c: Dictionary in darkroom.line(day):
		var p: Piece = old.get(c.id)
		if p:
			old.erase(c.id)
			var same: bool = p.clip_data.print == c.print and p.clip_data.ready == c.ready and p != front
			if not same and p != front: _dress(p, c)
			else: p.clip_data = c
		else:
			p = Piece.new()
			line.add_child(p)
			_dress(p, c)
			p.set_meta("new", true)
		line.pieces.append(p)
	for p: Piece in old.values():
		gone.emit(p)
		_save_light(p)
		if p == front: front = null
		p.reparent(self)  # it hangs on no line any more
		p.fall()
	lines[i].clips = line.pieces.size()
	line.arrange(true)
	if i == at() and not held: along.goal = _rest(line, _chosen.get_meta("x") if is_instance_valid(_chosen) and _chosen.get_parent() == line else along.goal)
	if line.pieces.is_empty() and i > 0:  # a day with nothing left on it goes, and the older ones come forward
		create_tween().tween_callback(line.queue_free).set_delay(0.4)
		lines.remove_at(i)
		if i < depth.goal: _shift(-1)
		elif i < lines.size(): depth.x -= 1
		else: depth.goal -= 1
		_build()
	for p in line.pieces:
		if p.has_meta("new"):
			p.remove_meta("new")
			p.rise()
	if front and front.get_parent() == line: arranged.emit()
	looked.emit()
	Motion.wake()

## A day that had disappeared is back.
func open_day(day: String) -> void:
	var i := 0
	while i < lines.size() and lines[i].day > day: i += 1
	lines.insert(i, {"day": day, "clips": darkroom.line(day).size(), "node": null})
	if depth.goal >= i: _shift(1)
	_build()

## A piece looks different now, though it hangs where it hung.
func redress(p: Piece) -> void:
	var c: Dictionary = darkroom.clip(p.clip_data.id)
	if c.is_empty(): return
	_dress(p, c)
	(p.get_parent() as DayLine).arrange(true)
	if front and front != p and front.get_parent() == p.get_parent(): arranged.emit()
	Motion.wake()

# ---- the queue

func work_changed(work: Array) -> void:
	var before := _working
	_working = {}
	for w: Dictionary in work: _working[w.negative] = w
	for l in lines:
		if not l.node: continue
		for p: Piece in l.node.pieces:
			if p.state > Piece.State.DEVELOPING: continue
			var w: Dictionary = _working.get(p.clip_data.negative, {})
			var s := Piece.State.BLANK if w.is_empty() else Piece.State.DEVELOPING if w.developing else Piece.State.QUEUED
			if s == p.state: continue
			if w.is_empty() and before.has(p.clip_data.negative) and darkroom.negative(p.clip_data.negative).get("ready", false): continue # `ended` follows
			p.state = s
			if s == Piece.State.BLANK:
				p.film_look.set_shader_parameter("now", null)
			p.create_tween().tween_property(p, "shine", p.shining(), Motion.time(0.4))
			Motion.wake(0.6)

func emerging(negative: int, now: Texture2D, soak: Texture2D) -> void:
	for p in pieces_of(negative):
		if p.state > Piece.State.DEVELOPING: continue
		p.develop(now, soak)
		if halo.get_parent() != p: halo.reparent(p, false)
		halo.around(p, now)
		halo.shown = 1.0
	Motion.wake(0.5)

## A film has left the queue. The one in front is looked after there.
func ended(negative: int, how: int) -> void:
	for p in pieces_of(negative):
		if halo.get_parent() == p and (p != front or how != 0): halo.shown = 0.0  # else light() takes over
		if p == front: continue
		if how == 0:
			p.clip_data = darkroom.clip(p.clip_data.id)
			p.state = Piece.State.READY
			p.look_key = ""
			create_tween().tween_property(p, "done", 1.0, Motion.time(0.9))
		else:
			p.state = Piece.State.BLANK
			p.look_key = ""
			p.shine = 1.0
			p.film_look.set_shader_parameter("now", null)
	Motion.wake(1.2)

## What Enter would open: the piece the arrow keys went to, else the one in the middle; or the empty clip.
func middle() -> Node3D:
	if not here(): return null
	return _chosen if is_instance_valid(_chosen) and _chosen.get_parent() == here() else here().nearest(along.goal)
var _chosen: Node3D
var by_keys := false               # the arrow keys are being used: show where they are

# ---- moving

## Where the eye comes to rest to look at x: in the middle of a line that fits the window, and never with much
## emptiness beside a longer one.
func _rest(line: DayLine, x: float) -> float:
	var half := EYE * tan(deg_to_rad(FOV / 2)) * get_viewport().get_visible_rect().size.aspect() - 0.12
	var e := line.ends()
	if e.y - e.x <= 2.0 * half: return (e.x + e.y) / 2.0
	return clampf(x, e.x + half, e.y - half)
func resized() -> void: if not lines.is_empty() and here(): along.goal = _rest(here(), along.goal)

func px_per_unit() -> float: return get_viewport().get_visible_rect().size.y / (2.0 * EYE * tan(deg_to_rad(FOV / 2)))

## Along the line, by hand: `by` in pixels.
func drag(by: float) -> void:
	held = true
	_chosen = null
	var x := along.x - by / px_per_unit()
	if x != _rest(here(), x): x = along.x - 0.35 * by / px_per_unit()
	along.x = x
	along.goal = x
	along.speed = 0.0
	Motion.wake()
## Letting go carries the speed to the nearest piece.
func release(speed: float) -> void:
	held = false
	var v := -speed / px_per_unit()
	var to := here().nearest(along.x + v * 0.18)
	along.speed = v
	if to: along.goal = _rest(here(), to.get_meta("x"))
	for p in here().pieces: p.push(clampf(v * 0.06, -0.25, 0.25))
	Motion.wake()

func step_along(by: int) -> void:
	var line := here()
	var all: Array[Node3D] = []
	all.append_array(line.pieces)
	if line.free: all.append(line.free)
	if all.is_empty(): return
	_chosen = all[clampi(all.find(middle()) + by, 0, all.size() - 1)]
	along.goal = _rest(line, _chosen.get_meta("x"))
	Motion.wake()

func step_back(by: int) -> void: go(at() + by)

func go(i: int, clip := 0) -> void:
	i = clampi(i, 0, lines.size() - 1)
	if absf(i - depth.x) > 4.0:  # far away: only the end of the way is flown
		depth.x = i - 3.0 * signf(i - depth.x)
		depth.speed = 0.0
	depth.goal = i
	if Motion.reduced: depth.x = i
	_build()
	var line: DayLine = lines[i].node
	var to: Node3D = line.nearest(along.goal)
	_chosen = null
	if clip: for p in line.pieces: if p.clip_data.id == clip: to = p; _chosen = p
	if to: along.goal = _rest(line, to.get_meta("x"))
	Motion.wake()

## Goes in front of a piece; aim() says where exactly.
func face(p: Piece) -> void:
	if front and front != p: front.mine = 0.0
	front = p
	depth.goal = lines.find_custom(func(l: Dictionary) -> bool: return l.node == p.get_parent())
	_chosen = p
	along.goal = _rest(p.get_parent(), p.get_meta("x"))
	if not _away:
		_hold = _room_eye()
		_hold_speed = Vector3.ZERO
		_focus.set_now(EYE)
	_away = true
	_deep = p.home().z
	lean.goal = 1.0
	Motion.wake()
func aim(at_: Vector3, now := false) -> void:
	_goal = at_
	if now: _hold = at_; _hold_speed = Vector3.ZERO; _focus.set_now(_from_piece())
	Motion.wake()
func _from_piece() -> float: return maxf(NEAREST, _goal.z - _deep)
## Still on its way to or from a piece.
func flying() -> bool: return _hold_speed.length() > 0.05 * absf(_hold.z - _deep) or lean.x < 0.5
func leave() -> void:
	lean.goal = 0.0
	dim.goal = 1.0
	backdrop(Look.DARK)
	Motion.wake()

func _room_eye() -> Vector3:
	return Vector3(along.x, depth.x * RISE - LOW + DayLine.height(along.x), EYE - depth.x * BACK)

## Where a part of a piece is on the window.
func rect_on_window(p: Piece, r: Rect2) -> Rect2:
	var o := p.global_position
	if eye.position.z - o.z < eye.near: return Rect2(-1e6, -1e6, 0, 0)  # behind you
	var a := eye.unproject_position(o + Vector3(r.position.x, -r.position.y, 0))
	var b := eye.unproject_position(o + Vector3(r.end.x, -r.end.y, 0))
	return Rect2(a, b - a)

## The nearest thing under the pointer: a piece, or the empty clip.
func under(at_: Vector2) -> Node3D:
	for i in lines.size():
		var line: DayLine = lines[i].node
		if not line: continue
		var d := eye.position.z - line.position.z
		if d < 0.6 * EYE: continue
		for p in line.pieces:
			if rect_on_window(p, p.outline()).has_point(at_): return p
		if line.free and rect_on_window_free(line).has_point(at_): return line.free
	return null
func rect_on_window_free(line: DayLine) -> Rect2:
	var o := line.free.global_position
	var a := eye.unproject_position(o + Vector3(-0.22, 0.07, 0))
	return Rect2(a, eye.unproject_position(o + Vector3(0.22, -0.42, 0)) - a)

func _process(dt: float) -> void:
	dt = minf(dt, 0.05)
	var moving := false
	var was_depth := depth.x
	if not held: moving = along.step(dt) or moving
	moving = depth.step(dt, 1e-3) or moving
	if floorf(depth.x) != floorf(was_depth): _build()
	moving = lean.step(dt, 1e-3) or moving
	moving = dim.step(dt, 1e-3) or moving
	for l in lines:
		if l.node: moving = l.node.step(dt) or moving
	# The eye: in the room, or on its way to the piece in front.
	var pos := _room_eye()
	if _away:
		var goal := _goal if lean.goal > 0.5 else pos
		_focus.goal = _from_piece() if lean.goal > 0.5 else EYE
		moving = _focus.step(dt) or moving
		for i in 3:
			var r := Motion.spring(_hold[i], _hold_speed[i], goal[i], _focus.w, dt)
			_hold[i] = r[0]; _hold_speed[i] = r[1]
		if _hold.distance_to(goal) < 2e-4 and _hold_speed.length() < 2e-3: _hold = goal; _hold_speed = Vector3.ZERO
		else: moving = true
		pos = _hold
		if front: front.mine = clampf(lean.x * 1.5, 0.0, 1.0)
		if lean.goal < 0.5 and lean.x == 0.0 and _hold.is_equal_approx(goal):
			if front: front.mine = 0.0
			front = null
			_away = false
			_focus.set_now(EYE)
			arrived.emit()
	if moving or pos != _was:
		_was = pos
		eye.position = pos
		eye.near = minf(_focus.x * 0.2, 0.4)
		RenderingServer.global_shader_parameter_set("room_focus", _focus.x)
		RenderingServer.global_shader_parameter_set("room_dim", dim.x)
		for l in lines: if l.node: l.node.order(eye.position)
		for h: Halo in [halo, glow]:
			if not h.visible: continue
			Piece.sort(h, eye.position, -1)
			h.set_instance_shader_parameter("mine", front.mine if front and h.get_parent() == front else 0.0)
		_give_looks()
		Motion.wake(0.1)
	_leave_words_free()
	var i := at()
	var n := middle()
	if i != _seen_line or n != _seen:
		_seen_line = i
		_seen = n
		looked.emit()

## Where words stand around the piece in front, in pixels: below .x; and above .w, left of .y or right of .z. Nothing else
## hangs there.
var words := Vector4(1e5, -1e5, 1e5, 0)
var _free := Vector4.ZERO
func _leave_words_free() -> void:
	var s := get_viewport().get_visible_rect().size
	var k := smoothstep(0.0, 1.0, lean.x)
	var w := Vector4(lerpf(s.y + 40, words.x, k), lerpf(-60, words.y, k), lerpf(s.x + 60, minf(words.z, s.x + 60), k), words.w)
	if w == _free: return
	_free = w
	RenderingServer.global_shader_parameter_set("room_words", w)

func still() -> bool: return not held and along.x == along.goal and depth.x == depth.goal and lean.x == lean.goal

# ---- pictures

## Every piece you can see wears its picture, in the size it is seen. What is far out of sight lets go of its own.
func _give_looks() -> void:
	var window := get_viewport().get_visible_rect()
	var wanted := {}
	for line: DayLine in lines.map(func(l: Dictionary) -> DayLine: return l.node):
		if not line: continue
		var d := eye.position.z - line.position.z
		var lit := d > 0.3 and d <= EYE + AHEAD * BACK
		for p in line.pieces:
			if p == front and p.clip_data.print: _dress_film(p, 1280, wanted)
			if p.has_meta("held"): continue
			var at_ := rect_on_window(p, p.outline()) if lit else Rect2()
			if p == front or (lit and window.grow(80).intersects(at_)):
				_dress_with(p, Look.proof() if p.state <= Piece.State.DEVELOPING else 1280 if d < EYE * 1.6 else 512 if d < EYE * 2.6 else 256, wanted)
				if p.state == Piece.State.PRINTED and d < EYE * 1.6: _dress_film(p, 256, wanted)
				elif p.state == Piece.State.READY and d < EYE * 2.6: edge_print(p)
			elif not (lit and window.grow(window.size.x).intersects(at_)): _undress(p)
	for key: String in _asked.keys():
		if not wanted.has(key):
			_asked.erase(key)
			darkroom.forget(StringName("look/" + key))

## The proof on blank film, asked for before anything that is asked for after this.
func prove(p: Piece) -> void: _dress_with(p, Look.proof(), {})

func _dress_with(p: Piece, side: int, wanted: Dictionary) -> void:
	var c := p.clip_data
	var blank := p.state <= Piece.State.DEVELOPING
	if not blank and c.look == "": return
	var what := "proof/%d/%s" % [c.negative, JSON.stringify(p.recipe)] if blank else "file/%s" % c.look
	var key := "%s@%d" % [what, side]
	if p.look_key == key: return
	if _kept.has(key):
		_put(p, _kept[key])
		p.look_key = key
		return
	wanted[key] = true
	if p.look_key == "":  # the same picture in another size, until then
		for s: int in [1280, 900, 640, 512, 256]:
			var other := "%s@%d" % [what, s]
			if _kept.has(other):
				_put(p, _kept[other])
				p.look_key = other
				break
	if _asked.has(key): return
	_asked[key] = true
	var channel := StringName("look/" + key)
	if blank: darkroom.ask_proof(channel, c.negative, p.recipe, side)
	else: darkroom.ask_file(channel, c.look, side)

## The negative that looks out from behind its print.
func _dress_film(p: Piece, side: int, wanted: Dictionary) -> void:
	if p.film_side >= side: return
	var key := "film/%d@%d" % [p.clip_data.negative, side]
	if _kept.has(key):
		p.film_look.set_shader_parameter("now", _kept[key])
		p.film_side = side
		return
	wanted[key] = true
	if _asked.has(key): return
	_asked[key] = true
	darkroom.ask_negative(StringName("look/" + key), p.clip_data.negative, side)

func _undress(p: Piece) -> void:
	if p.look_key == "" and p.film_side == 0: return
	if p.state == Piece.State.DEVELOPING: return
	p.look_key = ""
	p.film_side = 0
	for what: String in ["proof", "now"]: p.film_look.set_shader_parameter(what, null)
	p.paper_look.set_shader_parameter("now", null)
	p.shine = 0.0

func _put(p: Piece, t: Texture2D) -> void:
	if p.state <= Piece.State.DEVELOPING:
		var dark := p.film_look.get_shader_parameter("proof") == null
		p.film_look.set_shader_parameter("proof", t)
		if dark: p.create_tween().tween_property(p, "shine", p.shining(), Motion.time(0.25)).from(0.0)
	elif p.state == Piece.State.READY: p.film_look.set_shader_parameter("now", t)
	elif p.state == Piece.State.PRINTED:
		var look := p.paper_look
		var dark := look.get_shader_parameter("now") == null
		look.set_shader_parameter("now", t)
		look.set_shader_parameter("part", Vector4(0, 0, 1, 1))
		if dark: p.create_tween().tween_method(func(k: float) -> void: look.set_shader_parameter("lit", k), 0.0, 1.0, Motion.time(0.2))
	Motion.wake(0.4)

func _on_picture(channel: StringName, image: Image, _trouble: String) -> void:
	var name_ := String(channel)
	if not name_.begins_with("look/"): return
	var key := name_.substr(5)
	_asked.erase(key)
	if not image or _kept.has(key): return
	_kept[key] = ImageTexture.create_from_image(image)
	_kept[key].set_meta("bytes", image.get_data_size())
	_order.append(key)
	_bytes += image.get_data_size()
	while _bytes > KEEP and _order.size() > 1:
		var old: String = _order.pop_front()
		_bytes -= int(_kept[old].get_meta("bytes"))
		_kept.erase(old)
	_give_looks()
	Motion.wake()
