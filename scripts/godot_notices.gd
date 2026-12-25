extends SceneTree
## Write the notices from the same Godot build that exports the app.
func _initialize() -> void:
	var file := FileAccess.open(OS.get_cmdline_user_args()[0], FileAccess.WRITE)
	if file == null:
		quit(1)
		return
	file.store_line(Engine.get_license_text())
	for component in Engine.get_copyright_info():
		file.store_line("\n" + component.name)
		for part in component.parts:
			for holder in part.copyright:
				file.store_line(holder)
			file.store_line(part.license)
	var terms := Engine.get_license_info()
	for name in terms:
		file.store_line("\n" + name + "\n" + terms[name])
	file.close()
	quit()
