class_name Piece extends Node3D
## One clip on a line and what hangs from it: blank film, film that is developing, a negative, or a print with its
## negative tucked behind it. The clip holds it at this node's origin; y goes up, everything hangs below.

enum State { BLANK, QUEUED, DEVELOPING, READY, PRINTED }

const FILM_BOX := Vector2(1.0, 0.80)    # the largest a piece of film hangs, in the room's units
const PAPER_BOX := Vector2(1.0, 0.72)   # and a sheet of paper
const BORDER := 0.018
const PEEK := 0.042                     # how much of the negative shows under its print
const GRIP := 0.022                     # what the clip covers

var clip_data: Dictionary               # as the darkroom gives it
var recipe := {"film": 0, "exposure": 0.0, "format": 1, "push": 0}
var state := State.BLANK
var shape: FilmShape
var film_aspect := 1.5
var print_aspect := 1.5
var size := Vector2.ONE                 # of everything that hangs

var film := MeshInstance3D.new()
var paper := MeshInstance3D.new()
var clip := MeshInstance3D.new()
var film_look := ShaderMaterial.new()
var paper_look := ShaderMaterial.new()

var look_key := ""                      # which picture it wears, see Room
var film_side := 0                      # .. and how large the one of the negative behind a print is
var printed := false                    # there is, or soon will be, something printed on the film's edges
var swing := 0.0                        # radians
var swinging := 0.0

## How far the negative is behind its print: 0 in front, 1 tucked away.
var tuck := 0.0:
	set(k): tuck = k; _place_film()
## How far the print is lifted off, to see the negative.
var lift := 0.0:
	set(k):
		lift = k
		paper.position.y = -paper_size().y / 2 + GRIP + 0.16 * k - low
		paper.set_instance_shader_parameter("show", 1.0 - smoothstep(0.1, 0.9, k))
## Developed to its edges: they turn orange and what is printed there appears.
var done := 0.0:
	set(k): done = k; film_look.set_shader_parameter("done", k)
## The proof on blank film: whether light shines through at all.
var shine := 0.0:
	set(k): shine = k; film_look.set_shader_parameter("projected", k * lerpf(0.75, 0.92, mine))
var mine := 0.0:                        # 1 in front, where the dark leaves it alone
	set(k):
		mine = k
		shine = shine
		for m: MeshInstance3D in [film, paper, clip]: m.set_instance_shader_parameter("mine", k)

## Looked at so closely that its clip would be in the way.
var bare := 0.0:
	set(k): bare = k; clip.set_instance_shader_parameter("show", 1.0 - k)

static var _film_shader: Shader = preload("res://shaders/film.gdshader")
static var _paper_shader: Shader = preload("res://shaders/paper.gdshader")
static var _steel: ShaderMaterial

func _init() -> void:
	for m: MeshInstance3D in [film, paper, clip]:
		m.mesh = QuadMesh.new()
		m.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		m.sorting_use_aabb_center = false
		add_child(m)
	film_look.shader = _film_shader
	paper_look.shader = _paper_shader
	film.material_override = film_look
	paper.material_override = paper_look
	clip.material_override = steel()
	(clip.mesh as QuadMesh).size = Vector2(1.16, 2.5) * 0.031
	clip.position = Vector3(0, 0.026, 0)

static func steel() -> ShaderMaterial:
	if not _steel:
		_steel = ShaderMaterial.new()
		_steel.shader = preload("res://shaders/clip.gdshader")
	return _steel

## How bright the proof is while the film hangs, waits or develops: it steps back for what comes, and never leaves.
func shining() -> float: return [1.0, 0.45, 0.16, 0.0, 0.0][state]

## Takes on what the darkroom says hangs here. `s` is the state the queue gives it, if any.
func wear(data: Dictionary, recipe_: Dictionary, s: State, film_aspect_: float) -> void:
	clip_data = data
	recipe = recipe_
	film_aspect = film_aspect_
	if data.print != 0: s = State.PRINTED
	elif data.ready: s = State.READY
	print_aspect = float(data.width) / maxf(data.height, 1) if s == State.PRINTED else film_aspect
	state = s
	refilm()
	done = 1.0 if s >= State.READY else 0.0
	tuck = 1.0 if s == State.PRINTED else 0.0
	lift = 0.0
	paper.visible = s == State.PRINTED

## The film for the choices as they are.
func refilm() -> void:
	shape = FilmShape.new(film_aspect, recipe.format)
	var g := shape.gate
	film_look.set_shader_parameter("size", shape.size)
	film_look.set_shader_parameter("gate", Vector4(g.position.x, g.position.y, g.size.x, g.size.y))
	film_look.set_shader_parameter("format", int(recipe.format))
	film_look.set_shader_parameter("upright", shape.upright)
	film_look.set_shader_parameter("base", Look.clear(recipe.film))
	repaper(print_aspect)

## The sheet for a print of this shape.
func repaper(aspect: float) -> void:
	print_aspect = aspect
	var s := paper_size()
	(paper.mesh as QuadMesh).size = s
	paper_look.set_shader_parameter("size", s)
	paper_look.set_shader_parameter("border", BORDER)
	lift = lift
	size = Vector2(s.x, s.y + PEEK) if state == State.PRINTED else film_size()
	_place_film()

func print_edge(t: Texture2D) -> void: film_look.set_shader_parameter("edge", t)

func film_scale() -> float: return minf(FILM_BOX.x / shape.size.x, FILM_BOX.y / shape.size.y)
func film_size() -> Vector2: return shape.size * film_scale()
func paper_size() -> Vector2:
	var w := minf(PAPER_BOX.x - 2 * BORDER, (PAPER_BOX.y - 2 * BORDER) * print_aspect)
	return Vector2(w, w / print_aspect) + Vector2.ONE * 2 * BORDER

func _film_now() -> Rect2: # from the clip, y down
	var front := film_scale()
	var s := paper_size()
	var behind := minf((s.y + PEEK) / shape.size.y, 0.93 * s.x / shape.size.x)
	var k := lerpf(front, behind, tuck)
	var top := lerpf(-GRIP, s.y + PEEK - GRIP - shape.size.y * behind, tuck)
	return Rect2(-shape.size.x * k / 2, top, shape.size.x * k, shape.size.y * k)
func _place_film() -> void:
	if not shape: return
	var r := _film_now()
	(film.mesh as QuadMesh).size = r.size
	film_look.set_shader_parameter("paper_at", 1.0 - PEEK / r.size.y)
	film_look.set_shader_parameter("paper_shade", tuck * (1.0 - lift) if state == State.PRINTED else 0.0)
	film_look.set_shader_parameter("clip_at", Vector4(0.5 + 0.004 / r.size.x, 0.026 / r.size.y, 0.030 / r.size.x, 0.034 / r.size.y) if state != State.PRINTED or lift > 0.5 else Vector4(0.5, -9, 1e-3, 1e-3))
	film.position = Vector3(0, -r.get_center().y - low, 0)

func sheet() -> Rect2: return Rect2(-paper_size().x / 2, -GRIP, paper_size().x, paper_size().y)
## Where the picture is, from the clip, y down: on the paper, or on the film.
func paper_picture() -> Rect2:
	var s := paper_size()
	return Rect2(-s.x / 2 + BORDER, BORDER - GRIP, s.x - 2 * BORDER, s.y - 2 * BORDER)
func film_picture() -> Rect2:
	var r := _film_now()
	var k := r.size.x / shape.size.x
	return Rect2(r.position + shape.gate.position * k, shape.gate.size * k)
## Where it hangs once its line has stopped sliding.
func home() -> Vector3:
	var line := get_parent() as Node3D
	return line.global_position + Vector3(get_meta("x", position.x), DayLine.height(get_meta("x", position.x)), 0)
## All of it that you would look at in front.
func outline() -> Rect2:
	if state == State.PRINTED and lift < 0.5: return Rect2(-paper_size().x / 2, -GRIP, paper_size().x, paper_size().y + PEEK)
	return _film_now()

## How far it is still below its clip.
var low := 0.0:
	set(k): low = k; _place_film(); lift = lift
## It is brought up to its clip, the way it goes when it falls; the clip closes, and it swings a little.
func rise() -> void:
	if Motion.reduced: return
	low = 0.35
	film.set_instance_shader_parameter("show", 0.0)
	var t := create_tween().set_parallel()
	t.tween_property(self, "low", 0.0, Motion.time(0.30)).set_trans(Tween.TRANS_QUAD).set_ease(Tween.EASE_OUT)
	t.tween_method(func(k: float) -> void: film.set_instance_shader_parameter("show", k), 0.0, 1.0, Motion.time(0.22))
	t.chain().tween_callback(func() -> void: push(0.16))
	Motion.wake(0.5)

## Its clip opens: it falls out of the light and is gone.
func fall() -> void:
	var t := create_tween().set_parallel()
	t.tween_property(self, "position:y", position.y - 0.35, Motion.time(0.28)).set_trans(Tween.TRANS_QUAD).set_ease(Tween.EASE_IN)
	t.tween_method(func(k: float) -> void: for m: MeshInstance3D in [film, paper, clip]: m.set_instance_shader_parameter("show", k), 1.0, 0.0, Motion.time(0.24))
	t.chain().tween_callback(queue_free)
	Motion.wake(0.4)

## It is in the developer: what is done so far, and how far that has soaked in.
func develop(now: Texture2D, soak: Texture2D) -> void:
	state = State.DEVELOPING
	film_look.set_shader_parameter("now", now)
	film_look.set_shader_parameter("soak", soak)

func push(speed: float) -> void:
	if not Motion.reduced: swinging += speed

## What moves by itself. False once everything is still.
func settle(dt: float) -> bool:
	var moving := false
	# A print settles like a short pendulum with a lot of air around it.
	if absf(swing) + absf(swinging) > 1e-4:
		moving = true
		swinging += (-62.0 * swing - 4.2 * swinging) * dt
		swing += swinging * dt
		rotation.z = swing
	elif swing != 0.0:
		swing = 0.0; swinging = 0.0; rotation.z = 0.0
	return moving

## Everything here is see-through, so what is behind has to be drawn first. Godot sorts by the distance from the eye to
## each middle; what counts here is how deep in the room it hangs, and then film, paper, string, clip.
static func sort(m: MeshInstance3D, eye: Vector3, layer: int) -> void:
	m.sorting_offset = eye.distance_to(m.global_position) - (eye.z - m.global_position.z) + 0.01 * layer
func order(eye: Vector3) -> void:
	sort(film, eye, 0)
	sort(paper, eye, 1)
	sort(clip, eye, 3)
