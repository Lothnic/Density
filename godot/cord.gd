class_name Cord extends MeshInstance3D
## A string through a number of points. It is a line; the shader gives it its thickness.

static var _look: ShaderMaterial
func _init() -> void:
	if not _look:
		_look = ShaderMaterial.new()
		_look.shader = preload("res://shaders/string.gdshader")
	material_override = _look
	cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	extra_cull_margin = 1.0
	sorting_use_aabb_center = false

func through(points: PackedVector2Array) -> void:
	var at := PackedVector3Array(); var side := PackedVector3Array(); var uv := PackedVector2Array(); var order := PackedInt32Array()
	var along := 0.0
	for i in points.size():
		var before := points[maxi(i - 1, 0)]
		var after := points[mini(i + 1, points.size() - 1)]
		var n := (after - before).normalized().orthogonal()
		if n.y < 0: n = -n
		along += before.distance_to(points[i])
		for s: float in [-1.0, 1.0]:
			at.append(Vector3(points[i].x, points[i].y, 0)); side.append(Vector3(n.x, n.y, 0)); uv.append(Vector2(along, s))
		if i > 0: order.append_array([i * 2 - 2, i * 2 - 1, i * 2, i * 2, i * 2 - 1, i * 2 + 1])
	var a := []
	a.resize(Mesh.ARRAY_MAX)
	a[Mesh.ARRAY_VERTEX] = at; a[Mesh.ARRAY_NORMAL] = side; a[Mesh.ARRAY_TEX_UV] = uv; a[Mesh.ARRAY_INDEX] = order
	var m := ArrayMesh.new()
	m.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, a)
	mesh = m
