class_name Files
## The computer's own windows for choosing files.

const PICTURES := "*.jpg,*.jpeg,*.png,*.tif,*.tiff,*.webp,*.heic,*.heif,*.avif,*.dng,*.cr2,*.cr3,*.nef,*.arw,*.raf,*.orf,*.rw2,*.pef,*.srw;Photographs"
static var _last := {}
static var answer: Variant = null   # in tests: what was chosen, so that no window opens

static func open(then: Callable) -> void:
	_ask("Hang photographs", "", DisplayServer.FILE_DIALOG_MODE_OPEN_FILES, PackedStringArray([PICTURES]), "open",
		func(files: PackedStringArray, _kind: int) -> void: then.call(files))
## `then` gets the file, and whether the window has asked about one of that name: not when the ending comes from here.
static func save(name: String, then: Callable) -> void:
	_ask("Save the print", name, DisplayServer.FILE_DIALOG_MODE_SAVE_FILE, PackedStringArray(["*.jpg;JPEG", "*.tif;TIFF, 16 bit"]), "save",
		func(files: PackedStringArray, kind: int) -> void:
			var to := files[0]
			var end := to.get_extension().to_lower()
			if end not in ["jpg", "jpeg", "tif", "tiff"]: to += ".tif" if kind == 1 else ".jpg"
			elif kind == 1 and end.begins_with("j"): to = to.get_basename() + ".tif"
			then.call(to, to == files[0]))

static func _ask(title: String, name: String, mode: DisplayServer.FileDialogMode, filters: PackedStringArray, kind: String, then: Callable) -> void:
	var folder: String = _last.get(kind, OS.get_system_dir(OS.SYSTEM_DIR_PICTURES))
	var chosen := func(files: PackedStringArray, filter: int) -> void:
		if files.is_empty(): return
		_last[kind] = files[0].get_base_dir()
		then.call(files, filter)
	if answer != null:
		chosen.call(PackedStringArray(answer), 0)
		return
	if DisplayServer.has_feature(DisplayServer.FEATURE_NATIVE_DIALOG_FILE):
		if DisplayServer.file_dialog_show(title, folder, name, false, mode, filters, func(ok: bool, files: PackedStringArray, filter: int) -> void: if ok: chosen.call(files, filter)) == OK: return
	# A desktop without such windows: Godot's own.
	var d := FileDialog.new()
	d.title = title
	d.access = FileDialog.ACCESS_FILESYSTEM
	d.file_mode = FileDialog.FILE_MODE_OPEN_FILES if mode == DisplayServer.FILE_DIALOG_MODE_OPEN_FILES else FileDialog.FILE_MODE_SAVE_FILE
	d.filters = filters
	d.current_dir = folder
	d.current_file = name
	d.files_selected.connect(func(files: PackedStringArray) -> void: chosen.call(files, 0))
	d.file_selected.connect(func(file: String) -> void: chosen.call(PackedStringArray([file]), 0))
	d.visibility_changed.connect(func() -> void: if not d.visible: d.queue_free.call_deferred())
	(Engine.get_main_loop() as SceneTree).root.add_child(d)
	d.popup_centered_ratio(0.7)

## What was dropped or chosen, with folders opened up. Only what looks like a photograph is taken from a folder.
static func pictures(dropped: PackedStringArray) -> PackedStringArray:
	var r := PackedStringArray()
	var kinds := PICTURES.get_slice(";", 0).replace("*.", "").split(",")
	for f in dropped:
		if DirAccess.dir_exists_absolute(f):
			var names := DirAccess.get_files_at(f)
			names.sort()
			for n in names: if n.get_extension().to_lower() in kinds: r.append(f.path_join(n))
		else: r.append(f)
	return r
