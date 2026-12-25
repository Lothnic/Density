class_name Motion
## Springs without overshoot, and stillness for those who asked their system for less movement.

static var reduced := false
static var _awake := 0.0

## Moves x toward `goal`; returns [x, speed]. `w`: how quick, per second.
static func spring(x: float, speed: float, goal: float, w: float, dt: float) -> Array[float]:
	if reduced: return [goal, 0.0]
	var e := exp(-w * dt)
	var d := x - goal
	var t := (speed + w * d) * dt
	return [goal + (d + t) * e, (speed - w * t) * e]

## A value that follows its goal.
class Follow:
	var x := 0.0
	var speed := 0.0
	var goal := 0.0
	var w := 12.0
	func _init(at := 0.0, quick := 12.0) -> void:
		x = at; goal = at; w = quick
	func set_now(at: float) -> void:
		x = at; goal = at; speed = 0.0
	## False once it has arrived.
	func step(dt: float, near := 1e-4) -> bool:
		if x == goal and speed == 0.0: return false
		var r := Motion.spring(x, speed, goal, w, dt)
		x = r[0]; speed = r[1]
		if absf(x - goal) < near and absf(speed) < near * 10.0: x = goal; speed = 0.0
		return true

## The app draws only when something moves. Anything that starts to move says so here.
static func wake(seconds := 0.3) -> void: _awake = maxf(_awake, seconds)
static func still(dt: float) -> bool:
	_awake -= dt
	return _awake <= 0.0

static func time(seconds: float) -> float: return minf(seconds, 0.15) if reduced else seconds
