class_name DayLine extends Node3D
## One day: a string, and what was hung on it, in the order it was hung. Today's ends with an empty clip.

const GAP := 0.12
const HALF := 16.0         # the string goes on into the dark
const CURVE := 0.0016      # how it hangs
const LIGHT := 0.004       # and how much higher between two clips, where nothing pulls at it

var day := ""
var pieces: Array[Piece] = []
var free: Node3D           # the empty clip
var cord := Cord.new()
var _width := 0.0
var _from: Dictionary = {} # where pieces still slide from: piece -> x
var _slide := Motion.Follow.new(1.0, 14.0)

func _init(day_: String) -> void:
	day = day_
	add_child(cord)

func with_empty_clip() -> void:
	free = Node3D.new()
	var clip := MeshInstance3D.new()
	clip.mesh = QuadMesh.new()
	(clip.mesh as QuadMesh).size = Vector2(1.16, 2.5) * 0.031
	clip.material_override = Piece.steel()
	clip.position = Vector3(0, 0.026, 0)
	clip.sorting_use_aabb_center = false
	free.add_child(clip)
	add_child(free)

func without_empty_clip() -> void:
	if free: free.queue_free()
	free = null

## Puts everything in its place. With `slide`, what was already there moves along the string to make room.
func arrange(slide := false) -> void:
	var was := {}
	for p in pieces: was[p] = p.position.x
	_width = 0.0
	for p in pieces: _width += p.size.x + GAP
	if free: _width += 0.5 + GAP
	var x := -_width / 2.0
	var goal := {}
	for p in pieces:
		x += GAP / 2 + p.size.x / 2
		goal[p] = x
		x += GAP / 2 + p.size.x / 2
	if free: free.set_meta("x", x + GAP / 2 + 0.25)
	_from = {}
	for p in pieces:
		p.set_meta("x", goal[p])
		if slide and p.has_meta("hung"): _from[p] = was[p]
		p.set_meta("hung", true)
	_slide.set_now(1.0)
	if slide and not _from.is_empty(): _slide.x = 0.0
	_place()

## How high the string is at x: it hangs through, a little more under every piece.
static func height(x: float) -> float: return CURVE * x * x

func _place() -> void:
	var k := _slide.x
	var at: Array[float] = [-HALF, HALF]
	var hanging: Array[Node3D] = []
	hanging.append_array(pieces)
	if free: hanging.append(free)
	for n in hanging:
		var x: float = n.get_meta("x")
		if _from.has(n): x = lerpf(_from[n], x, k)
		n.position = Vector3(x, height(x), 0)
		at.append(x)
	at.sort()
	var points := PackedVector2Array()
	for i in at.size() - 1:
		var n := maxi(1, ceili((at[i + 1] - at[i]) / 0.25))
		for j in n:
			var x := lerpf(at[i], at[i + 1], float(j) / n)
			points.append(Vector2(x, height(x) + 0.043 + (0.0 if j == 0 and i > 0 else LIGHT * (1.0 - absf(2.0 * j / n - 1.0) * 0.4) if at.size() > 2 else 0.0)))
	points.append(Vector2(HALF, height(HALF)))
	cord.through(points)

## Goes on while anything here moves.
func step(dt: float) -> bool:
	var moving := _slide.step(dt)
	if moving: _place()
	for p in pieces: moving = p.settle(dt) or moving
	return moving

## Where the eye comes to rest on it at first: at its last piece.
func start() -> float: return pieces[-1].get_meta("x") if not pieces.is_empty() else free.get_meta("x") if free else 0.0
func ends() -> Vector2: return Vector2(-_width / 2.0, _width / 2.0)
## What hangs nearest to x: a piece, or the empty clip.
func nearest(x: float) -> Node3D:
	var best: Node3D = free
	var d := absf(free.get_meta("x") - x) if free else INF
	for p in pieces:
		var e := absf(p.get_meta("x") - x)
		if e < d: d = e; best = p
	return best

func order(eye: Vector3) -> void:
	Piece.sort(cord, eye, 2)
	for p in pieces: p.order(eye)
	if free: Piece.sort(free.get_child(0), eye, 3)
