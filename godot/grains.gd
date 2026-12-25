class_name Grains extends MultiMeshInstance2D
## Single crystals of the film, where the engine says they are. In the developer the ones that caught enough light turn to
## silver and leave dye.

const EACH := 16                  # numbers for one crystal, as Darkroom.ask_grains() gives them (bridge/README.md)

var look := ShaderMaterial.new()
var t := 0.0:
	set(k): t = k; look.set_shader_parameter("t", k)

func _init() -> void:
	look.shader = preload("res://shaders/grain.gdshader")
	material = look
	var m := MultiMesh.new()
	m.transform_format = MultiMesh.TRANSFORM_2D
	m.use_colors = true
	m.use_custom_data = true
	m.mesh = QuadMesh.new()
	multimesh = m

## `crystals`: EACH numbers for every one, places in um from the corner of what is shown.
func wear(crystals: PackedFloat32Array) -> void:
	multimesh.instance_count = crystals.size() / EACH
	if multimesh.instance_count > 0: multimesh.buffer = crystals
