extends SceneTree
## The bridge to the engine, the whole way, without a window:
##   godot --headless --path godot --script res://tests/bridge.gd
## It makes its own pictures, and a room in a folder that goes away again. It needs a graphics card and half a minute, and
## exits with 0 when all is well, else with 1.

const SUPER8 := {"format": 0}
const CLIP := ["id", "day", "place", "photo", "negative", "print", "ready", "look", "width", "height", "binned"]
const PHOTO := ["id", "name", "file", "width", "height", "captured", "meter", "kelvin"]
const NEGATIVE := ["id", "photo", "recipe", "ready", "width", "height", "crystals", "developed", "made"]
const PRINT := ["id", "negative", "adjust", "file", "small", "width", "height", "made"]
const WORK := ["negative", "developing", "done", "crystals", "developed", "seconds_left", "finishing"]
const EMERGING := ["negative", "generation", "image", "newest"]

class Errors extends Logger:   # what goes wrong comes as a sentence, never as an error of the engine
	var count := 0
	func _log_error(_function: String, _file: String, _line: int, _code: String, _rationale: String, _notify: bool, _type: int, _traces: Array[ScriptBacktrace]) -> void:
		count += 1

var room: Node                 # a Darkroom. Its name is no type here: this script is read before the library
var temp := DirAccess.create_temp("density")
var base := temp.get_current_dir()
var errors := Errors.new()
var wrong := 0
var got := {}                  # signal -> the arguments of every time it came
var asked := 0
var took := 0.0                # ms, by the last ask()

func _initialize() -> void:
	OS.add_logger(errors)
	OS.low_processor_usage_mode_sleep_usec = 500   # frames without a window, short enough to time an answer
	if not ClassDB.class_exists(&"Darkroom"): GDExtensionManager.load_extension("res://density.gdextension")
	if "--check-renderer" in OS.get_cmdline_user_args():
		room = ClassDB.instantiate(&"Darkroom")
		var offered: Array = room.films().filter(func(f: Dictionary) -> bool: return f.offered)
		check(offered.map(func(f: Dictionary) -> String: return f.name) == ["Neon 640T", "Helium 640T", "Silver BW"], "bundled film names")
		check(offered.map(func(f: Dictionary) -> int: return f.film) == [2, 3, 4], "saved film IDs")
		room.free()
		quit(1 if wrong else 0)
		return
	await without_a_room()
	var clips := await hanging()
	await proofs(clips)
	await files(clips)
	if await developing(clips):
		await looking(clips[0])
		await crystals(clips)
		await hurrying(clips[0].negative)
		await printing(clips[0])
	await closing(clips)
	check(errors.count == 0, "%d errors of the engine or of this script" % errors.count)
	print("bridge ok" if not wrong else "bridge: %d wrong" % wrong)
	quit(1 if wrong else 0)    # with everything under way, as closing() left it

func _process(_delta: float) -> bool:
	if Time.get_ticks_msec() > 150000 or errors.count > 20:
		printerr("  WRONG: stuck")
		quit(1)
	return false

# ---- tools

func check(fine: bool, what: String) -> void:
	if fine: return
	wrong += 1
	printerr("  WRONG: ", what)

func until(done: Callable, seconds := 30.0) -> bool:
	var end := Time.get_ticks_msec() + seconds * 1000
	while not done.call():
		if Time.get_ticks_msec() > end: return false
		await process_frame
	return true

func arrive(what: String, count: int) -> void:   # the count-th signal of this name
	check(await until(func() -> bool: return got[what].size() >= count), "%s came %d times, not %d" % [what, got[what].size(), count])

func rest(seconds: float) -> void:
	await until(func() -> bool: return false, seconds)

func new_room() -> void:
	room = ClassDB.instantiate(&"Darkroom")
	root.add_child(room)
	for s: String in ["picture", "grains", "hung", "printed", "saved", "checked", "ended", "changed"]:
		got[s] = []
		room.connect(s, func(...with: Array) -> void: got[s].append(with + [Engine.get_process_frames()]))

func pictures(channel: StringName) -> Array:
	return got.picture.filter(func(p: Array) -> bool: return p[0] == channel)

## Asks on a channel of its own and waits: [image, trouble].
func ask(what: String, with: Array) -> Array:
	asked += 1
	var channel := StringName("test %d" % asked)
	var from := Time.get_ticks_usec()
	room.callv("ask_" + what, [channel] + with)
	if not await until(func() -> bool: return pictures(channel).size() > 0):
		check(false, "ask_%s has no answer" % what)
		return [Image.create_empty(1, 1, false, Image.FORMAT_RGBA8), "none"]
	took = (Time.get_ticks_usec() - from) / 1000.0
	return pictures(channel)[0].slice(1, 3)

## The picture asked for, which must be fine and of this size.
func see(what: String, with: Array, size: Vector2i) -> Image:
	var a := await ask(what, with)
	if a[0] == null or a[1] != "" or a[0].get_size() != size or a[0].get_format() != Image.FORMAT_RGBA8:
		check(false, "ask_%s gave %s, not %s: %s" % [what, a[0], size, a[1]])
		return Image.create_empty(size.x, size.y, false, Image.FORMAT_RGBA8)
	return a[0]

## A question that can't be answered: no picture, and a sentence.
func refuses(what: String, with: Array) -> void:
	var a := await ask(what, with)
	check(a[0] == null and a[1].length() > 10, "ask_%s %s should be refused: %s" % [what, with, a])

## Wherever the stain shows there is developed film, up to the cell's edges.
func inside(stain: Image, film: Image) -> bool:
	var k := Vector2(film.get_size()) / Vector2(stain.get_size())
	for y in stain.get_height():
		for x in stain.get_width():
			if stain.get_pixel(x, y).r == 0.0: continue
			for c: Vector2 in [Vector2(0.02, 0.02), Vector2(0.98, 0.02), Vector2(0.02, 0.98), Vector2(0.98, 0.98)]:
				if film.get_pixelv(Vector2i((Vector2(x, y) + c) * k)).a == 0.0: print("  cell ", x, " ", y, " shows ", stain.get_pixel(x, y).r); return false
	return true
func part(strip: Image, i: int, count: int) -> PackedByteArray:
	var w := strip.get_width() / count
	var one := strip.get_region(Rect2i(i * w, 0, w, strip.get_height()))
	one.generate_mipmaps()
	return one.get_data()

func paint(width: int, height: int, hue: float) -> Image:
	var i := Image.create_empty(12, 8, false, Image.FORMAT_RGB8)
	for y in 8: for x in 12: i.set_pixel(x, y, Color.from_hsv(fmod(hue + x / 24.0, 1), .5, .25 + y / 14.0))
	i.resize(width, height, Image.INTERPOLATE_CUBIC)
	return i

# ---- the way through

func without_a_room() -> void:
	new_room()
	check(not room.is_open() and room.lines() == [] and room.line("2026-01-01") == [] and room.bin() == [] and room.clip(1) == {} and room.work() == [] and room.emerging() == {} and room.pixel(1) == 0, "a closed room is empty")
	check(room.develop(1) != "" and room.choose([1], {}) != "" and room.take_down(1) != "" and room.hang_beside(1, {}).trouble != "", "a closed room says so")
	room.stop(1); room.busy(.1); room.forget(&"nothing"); room.close()
	room.hang(["a.jpg"], {}); room.print_clip(1, {}); room.save(1, base.path_join("a.jpg"), false)
	await arrive("saved", 1)
	check(got.hung[0][0] == "a.jpg" and got.hung[0][1] == {} and got.hung[0][2] != "" and got.printed[0][2] != "" and got.saved[0][2] != "", "jobs in a closed room")
	await refuses("proof", [1, {}, 100])
	check(room.films().map(func(f: Dictionary) -> int: return f.film) == [0, 1, 2, 3, 4, 5, 6] and room.films()[1].name != "" and room.films()[1].line != "", "the films")

func hanging() -> Array:
	var file := base.path_join("धूप.jpg")
	paint(1200, 800, .05).save_jpg(file, .95)
	paint(900, 600, .55).save_png(base.path_join("lamps.png"))
	paint(600, 900, .3).save_jpg(base.path_join("tall.jpeg"))
	FileAccess.open(base.path_join("not.jpg"), FileAccess.WRITE).store_string("hello")
	check(room.open("") != "" and room.open(file) != "" and not room.is_open(), "no folder, no room")
	var trouble: String = room.open(base.path_join("कमरा"))
	check(trouble == "" and room.is_open(), "open: " + trouble)
	got.hung.clear()
	var all := [file, base.path_join("not.jpg"), base.path_join("lamps.png"), base.path_join("tall.jpeg")]
	room.hang(all, SUPER8)
	await arrive("hung", 4)
	var clips := []
	for i in 4:
		var h: Array = got.hung[i]
		check(h[0] == all[i] and (h[2] == "") == (i != 1) and h[1].is_empty() == (i == 1), "hung: %s" % [h])
		if i == 1: print("  not a picture: ", h[2])
		elif h[1].has_all(CLIP): clips.append(h[1])
	var today := Time.get_date_string_from_system()
	check(clips.size() == 3 and room.lines() == [{"day": today, "clips": 3}] and room.line(today) == clips, "the line: %s" % [room.lines()])
	var clip: Dictionary = clips[0]
	check(clip.day == today and clip.width == 1200 and clip.height == 800 and not clip.ready and not clip.binned and clip.print == 0 and room.clip(clip.id) == clip, "a clip: %s" % clip)
	var photo: Dictionary = room.photo(clip.photo)
	check(photo.has_all(PHOTO) and photo.name == "धूप.jpg" and photo.width == 1200 and FileAccess.file_exists(photo.file), "a photo: %s" % photo)
	check(room.photo(99) == {} and room.negative(99) == {} and room.print(99) == {} and room.clip(99) == {}, "what is gone is empty")
	check(absf(room.pixel(clip.negative) - 5800.0 / 1200) < 1e-6, "um a pixel")

	var other := {"film": 1, "exposure": .5, "format": 0, "push": 1}
	check(room.negative(clip.negative).recipe == {"film": 0, "exposure": 0.0, "format": 0, "push": 0}, "the recipe it was hung with")
	check(room.choose([clip.negative, clips[1].negative], other) == "" and room.negative(clips[1].negative).recipe == other, "another recipe")
	for no: Dictionary in [{"film": 7}, {"film": 2, "push": 1}, {"film": 2, "format": 0}, {"film": .5}, {"format": 3}, {"push": 3}, {"push": -1}, {"exposure": 2.1}, {"exposure": NAN}, {"exposure": "bright"}]:
		check(room.choose([clip.negative], no) != "" and room.hang_beside(clip.id, no).trouble != "", "should be refused: %s" % no)
	check(room.choose([99], other) != "" and room.negative(clip.negative).recipe == other, "a refused recipe changes nothing")
	check(room.choose([clip.negative], SUPER8) == "", "and back")
	var beside: Dictionary = room.hang_beside(clip.id, other)
	check(beside.trouble == "" and beside.clip.photo == clip.photo and beside.clip.negative != clip.negative, "beside: %s" % beside)
	check(room.clips_of_photo(clip.photo).size() == 2 and room.clips_of_negative(clip.negative) == [clip], "clips of a photo and of a negative")
	return clips

func proofs(clips: Array) -> void:
	var n: int = clips[0].negative
	var recipes := range(9).map(func(i: int) -> Dictionary: return {"film": i % 2, "exposure": i / 4.0 - 1})
	await see("proof", [n, SUPER8, 640], Vector2i(640, 427))
	var first := took
	await see("proof", [n, {"exposure": 1}, 640], Vector2i(640, 427))
	var next := took
	await see("proof", [clips[2].negative, {}, 90], Vector2i(60, 90))
	var strip := await see("proofs", [n, recipes, 96], Vector2i(9 * 96, 64))
	print("  proof: %.1f ms, then %.1f; nine small ones: %.1f" % [first, next, took])
	for i: int in [0, 5, 8]:
		check((await see("proof", [n, recipes[i], 96], Vector2i(96, 64))).get_data() == part(strip, i, 9), "proof %d of the strip" % i)
	check(part(strip, 0, 9) != part(strip, 1, 9) and part(strip, 0, 9) != part(strip, 8, 9), "proofs of different recipes")
	for no: Array in [[99, {}, 100], [n, {"film": 9}, 100], [n, {}, 0], [n, {}, 1000000]]: await refuses("proof", no)
	for no: Array in [[n, [], 96], [n, [1, 2], 96], [n, recipes, 5000]]: await refuses("proofs", no)
	await refuses("preview", [n, {}, 100])   # there is no negative yet
	await refuses("negative", [n, 100])

func files(clips: Array) -> void:
	# Stored lying down, red to blue; its EXIF says to turn it a quarter clockwise.
	var i := Image.create_empty(400, 300, false, Image.FORMAT_RGB8)
	i.fill_rect(Rect2i(0, 0, 200, 300), Color.RED)
	i.fill_rect(Rect2i(200, 0, 200, 300), Color.BLUE)
	var jpeg := i.save_jpg_to_buffer(.95)
	var exif := "ffe10022457869660000" + "4d4d002a00000008" + "0001" + "011200030000000100060000" + "00000000"
	FileAccess.open(base.path_join("turned.jpg"), FileAccess.WRITE).store_buffer(jpeg.slice(0, 2) + exif.hex_decode() + jpeg.slice(2))
	var turned := await see("file", [base.path_join("turned.jpg"), 100], Vector2i(75, 100))
	check(turned.get_pixel(37, 5).r > .9 and turned.get_pixel(37, 5).b < .1 and turned.get_pixel(37, 95).b > .9 and turned.get_pixel(37, 95).r < .1, "a turned photo stands upright")
	await see("file", [base.path_join("turned.jpg"), 2000], Vector2i(300, 400))   # never enlarged
	await see("file", [room.photo(clips[0].photo).file, 160], Vector2i(160, 107))
	print("  file: %.1f ms" % took)
	for no: String in ["none.jpg", "not.jpg", "lamps.png"]: await refuses("file", [base.path_join(no), 100])

func developing(clips: Array) -> bool:
	room.check()
	await arrive("checked", 1)
	var card: Dictionary = got.checked[0][0]
	print("  %s: %s s" % [card.card, card.seconds])
	check(card.ok and card.reason == "" and card.card != "" and card.seconds.size() == 3 and card.seconds[0] > 0, "the graphics card: %s" % card)
	if not card.ok: return false

	var n: int = clips[0].negative
	got.changed.clear()
	check(room.develop(n) == "" and room.develop(99) != "", "develop")
	check(room.work().size() == 1 and room.work()[0].has_all(WORK) and room.work()[0].negative == n, "the queue: %s" % [room.work()])
	for later: Dictionary in clips.slice(1): check(room.develop(later.negative) == "", "develop more")
	room.stop(clips[2].negative)
	var tiles := 0
	var stain: Image
	var generation := 0
	var counted := 0
	var began := Time.get_ticks_usec()
	var slowest := 0
	while got.ended.size() < 2 and Time.get_ticks_usec() - began < 60e6:
		var from := Time.get_ticks_usec()
		var e: Dictionary = room.emerging()
		if e: slowest = maxi(slowest, Time.get_ticks_usec() - from)
		var work: Array = room.work()
		if work and work[0].negative == n:
			check(work[0].developed >= counted and work[0].done >= 0 and work[0].done <= 1, "counts only rise")
			counted = work[0].developed
		if e and e.negative == n:
			check(e.has_all(EMERGING) and e.generation > generation and Rect2i(0, 0, 1200, 800).encloses(e.newest), "a tile: %s" % e)
			check(e.image.get_format() == Image.FORMAT_RGBA8 and e.image.get_size() == Vector2i(1200, 800) and e.image.get_pixelv(e.newest.get_center()).a == 1, "the film so far")
			if tiles == 0:
				check(range(0, 1200, 100).any(func(x: int) -> bool: return e.image.get_pixel(x, 0).a == 0), "the rest is still blank")
				stain = room.soak(0.0)
				check(stain.get_format() == Image.FORMAT_L8 and stain.get_size() == Vector2i(128, 85) and stain.get_data().count(0) == 128 * 85, "it takes a moment to show")
			var soaked: Image = room.soak(9.0)
			if soaked: stain = soaked
			check(inside(stain, e.image), "and only on developed film")
			check(room.soak(9.0) == null, "and comes to rest")
			generation = e.generation
			tiles += 1
			check(room.emerging() == {}, "nothing new without a new tile")
			if tiles == 1:
				check(room.choose([n], {}) != "", "no other recipe in the bath")
				await see("closer", [n, .5, .5, 1, 300, 200, null], Vector2i(300, 200))   # what there is of it
		await process_frame
	print("  %d times news in %.2f s, %d crystals; emerging() at most %.1f ms" % [tiles, (Time.get_ticks_usec() - began) / 1e6, counted, slowest / 1000.0])
	# On a busy computer this script may get to look only once.
	check(tiles > 0 and counted > 0 and (tiles < 3 or stain.get_data().count(255) > 1000), "a film was seen developing")
	check(got.ended.size() == 2 and got.ended[0].slice(0, 3) == [clips[2].negative, 1, ""] and got.ended[1].slice(0, 3) == [n, 0, ""], "stopped while it waited, and ready: %s" % [got.ended])

	await until(func() -> bool: return room.work() and room.work()[0].developed > 0)
	room.stop(clips[1].negative)
	await arrive("ended", 3)
	check(got.ended[2].slice(0, 3) == [clips[1].negative, 1, ""] and room.work() == [] and room.emerging() == {}, "stopped in the bath: %s" % [got.ended])
	check(not room.negative(clips[1].negative).ready and room.develop(n) != "", "stopped film is blank, developed film stays")
	var frames: Array = got.changed.map(func(a: Array) -> int: return a[0])
	check(frames.size() > 2 and range(1, frames.size()).all(func(i: int) -> bool: return frames[i] > frames[i - 1]), "changed at most once a frame")
	var made: Dictionary = room.negative(n)
	check(made.has_all(NEGATIVE) and made.ready and made.width == 1200 and made.crystals > made.developed and made.developed >= counted, "a negative: %s" % made)
	check(room.clip(clips[0].id).ready and Image.load_from_file(room.clip(clips[0].id).look) != null, "and its look")
	return true

func looking(clip: Dictionary) -> void:
	var n: int = clip.negative
	var adjusts := range(9).map(func(i: int) -> Dictionary: return {"brightness": i / 5.0 - .8, "crop": Rect2(.1, .6, .9, .4)})
	var straight := await see("preview", [n, {}, 1600], Vector2i(1200, 800))
	var first := took
	check((await see("preview", [n, {"brightness": 0, "warmth": 0.0}, 1600], Vector2i(1200, 800))).get_data() == straight.get_data(), "defaults")
	var next := took
	var strip := await see("previews", [n, adjusts, 96], Vector2i(9 * 96, 64))
	print("  preview: %.1f ms, then %.1f; nine small ones: %.1f" % [first, next, took])
	for i: int in [0, 4, 8]:
		check((await see("preview", [n, adjusts[i], 96], Vector2i(96, 64))).get_data() == part(strip, i, 9), "preview %d of the strip" % i)
	check(strip.get_pixel(48, 32).get_luminance() + .2 < strip.get_pixel(8 * 96 + 48, 32).get_luminance(), "darker to brighter")
	var table := await see("negative", [n, 600], Vector2i(600, 400))
	check(table.get_pixel(300, 200) != straight.get_pixel(600, 400) and table.get_pixel(5, 5).a == 1, "the negative")
	for no: Dictionary in [{"brightness": 1.5}, {"warmth": NAN}, {"contrast": "much"}, {"crop": Rect2(.5, 0, .6, 1)}, {"crop": [0, 0, 1, 1]}]: await refuses("preview", [n, no, 100])

	var close := await see("closer", [n, .5, .5, .5, 1200, 800, null], Vector2i(1200, 800))
	first = took
	var paper := await see("closer", [n, .5, .5, .5, 1200, 800, {"brightness": .1}], Vector2i(1200, 800))
	print("  close-up: %.0f ms, then %.0f" % [first, took])
	check(close.get_data() != paper.get_data() and close.get_pixel(600, 400).a == 1, "on a light table and on paper")
	var corner := await see("closer", [n, 0, 0, 1, 40, 40, null], Vector2i(40, 40))
	check(corner.get_pixel(0, 0).a == 0 and corner.get_pixel(39, 39).a == 1, "nothing beside the film")
	for no: Array in [[99, .5, .5, 1, 40, 40, null], [n, .5, .5, 0, 40, 40, null], [n, NAN, .5, 1, 40, 40, null], [n, .5, .5, 1, 40, 0, null], [n, .5, .5, 1, 40, 40, 3], [n, .5, .5, 1, 40, 40, {"contrast": 9}]]: await refuses("closer", no)

func crystals(clips: Array) -> void:
	for clip: Dictionary in clips.slice(0, 2):            # developed, and blank
		got.grains.clear()
		room.ask_grains(&"crystals", clip.negative, .5, .5, 12, 8, 1.1)
		await arrive("grains", 1)
		var all: PackedFloat32Array = got.grains[0][1]
		var ready: bool = room.negative(clip.negative).ready
		var count := all.size() / 16
		check(got.grains[0][0] == &"crystals" and got.grains[0][2] == "" and count > 100 and all.size() % 16 == 0, "crystals: %d, %s" % [count, got.grains[0][2]])
		var developed := 0
		var last := 9.0
		for i in count:
			var c := all.slice(i * 16, i * 16 + 16)
			var became := int(c[15])
			developed += int(became & 2 != 0)
			if c[3] < -.01 or c[3] > 12.01 or c[7] < -.01 or c[7] > 8.01 or c[8] not in [0.0, .5, 1.0] or c[9] not in [0.0, 1.0] or c[12] <= 0 or c[12] > 5 or (became & 4 != 0) != ready or c[14] > last:
				check(false, "crystal %d of %d: %s" % [i, count, c])
				break
			last = c[14]
		check((developed > 0) == ready, "%d of %d developed" % [developed, count])
	got.grains.clear()
	room.ask_grains(&"crystals", 99, .5, .5, 12, 8, 1.1)
	await arrive("grains", 1)
	check(got.grains[0][1].is_empty() and got.grains[0][2].length() > 10, "no crystals of nothing: %s" % got.grains[0][2])

## What a hand on a slider does.
func hurrying(n: int) -> void:
	for i in 200: room.ask_preview(&"burst", n, {"brightness": i / 200.0}, 1600)
	var goal := await see("preview", [n, {"brightness": 199 / 200.0}, 1600], Vector2i(1200, 800))   # behind them all
	var came := pictures(&"burst")
	check(came.size() in [1, 2, 3] and came[-1][1].get_data() == goal.get_data(), "200 at once: %d came, the last one last" % came.size())
	# Asked anew every frame, at a screen's pace. The picture has to follow while the hand still moves.
	Engine.max_fps = 60
	for i in 60:
		room.busy(.4)
		room.ask_preview(&"slider", n, {"warmth": i / 100.0}, 1600)
		await process_frame
	var followed := pictures(&"slider").size()
	Engine.max_fps = 0
	await rest(.2)
	print("  200 at once: %d came. A slider for 60 frames: %d while it moved" % [came.size(), followed])
	check(followed > 10, "a slider is followed: %d" % followed)      # nearly all 60, when nothing else is going on
	check(pictures(&"slider")[-1][1].get_data() == (await see("preview", [n, {"warmth": .59}, 1600], Vector2i(1200, 800))).get_data(), "and comes to rest where the hand did")

	# A close-up takes its time: quick ones pass it, a newer one on its channel ends it, and nothing comes for who forgets.
	got.picture.clear()
	room.ask_closer(&"near", n, .4, .4, 1, 2400, 1600, null)
	await rest(.05)
	room.ask_preview(&"quick", n, {}, 1600)
	room.ask_proof(&"quicker", n, {}, 96)
	room.ask_file(&"small", base.path_join("turned.jpg"), 50)
	await arrive("picture", 4)
	check(got.picture[3][0] == &"near", "quick pictures wait for no close-up: %s" % [got.picture.map(func(p: Array) -> StringName: return p[0])])
	got.picture.clear()
	for i in 5:
		room.ask_closer(&"near", n, .3 + i / 10.0, .4, 1, 2400, 1600, null)
		room.ask_closer(&"never", n, .5, .5, 1, 2400, 1600, null)
		await rest(.05)
	room.forget(&"never")
	room.ask_closer(&"near", n, 0, 0, 1, 50, 40, null)
	await arrive("picture", 1)
	await rest(.5)
	check(got.picture.size() == 1 and got.picture[0][1].get_size() == Vector2i(50, 40), "only the last close-up came: %s" % [got.picture])
	room.ask_preview(&"near", n, {}, 1600)
	room.ask_proof(&"near", n, {}, 200)      # another subject: the one before it is not wanted any more
	await arrive("picture", 2)
	await rest(.1)
	check(got.picture.size() == 2 and got.picture[1][1].get_width() == 200, "one channel, two subjects")

func printing(clip: Dictionary) -> void:
	var adjust := {"brightness": .2, "contrast": -.1, "warmth": .3, "crop": Rect2(.25, .25, .5, .5)}
	got.printed.clear()
	got.saved.clear()
	var from := Time.get_ticks_usec()
	room.print_clip(clip.id, adjust)
	room.print_clip(clip.id, {})
	room.print_clip(clip.id, {"contrast": 2})
	room.print_clip(99, {})
	await arrive("printed", 1)
	print("  print: %.0f ms" % ((Time.get_ticks_usec() - from) / 1000.0))
	await arrive("printed", 4)
	var one: Dictionary = got.printed[0][1]
	var two: Dictionary = got.printed[1][1]
	check(got.printed[0][0] == clip.id and got.printed[0][2] == "" and one.has_all(CLIP) and one.id == clip.id and one.width == 600 and one.height == 400, "printed: %s" % [got.printed[0]])
	check(got.printed[1][2] == "" and two.id != clip.id and two.negative == clip.negative and two.width == 1200, "printed again: %s" % [got.printed[1]])
	check(got.printed[2].slice(0, 2) == [clip.id, {}] and got.printed[2][2] != "" and got.printed[3][0] == 99 and got.printed[3][2] != "", "not printed: %s" % [got.printed.slice(2)])
	var p: Dictionary = room.print(one.print)
	check(p.has_all(PRINT) and p.negative == clip.negative and FileAccess.file_exists(p.file) and FileAccess.file_exists(p.small), "a print: %s" % p)
	check(is_equal_approx(p.adjust.brightness, .2) and is_equal_approx(p.adjust.contrast, -.1) and is_equal_approx(p.adjust.warmth, .3) and p.adjust.crop == adjust.crop, "how it was printed: %s" % p.adjust)

	var jpeg := base.path_join("तस्वीर.jpg")
	var tiff := base.path_join("out.TIFF")
	room.save(one.print, jpeg, false)
	room.save(one.print, tiff, false)
	room.save(two.print, jpeg, false)
	room.save(99, base.path_join("none.jpg"), false)
	room.save(two.print, base.path_join("no such folder/a.jpg"), false)
	await arrive("saved", 5)
	print("  refused: ", got.saved[2][2])
	check(got.saved.map(func(s: Array) -> bool: return s[2] == "") == [true, true, false, false, false], "saved: %s" % [got.saved])
	check(got.saved[0].slice(0, 2) == [one.print, jpeg] and Image.load_from_file(jpeg).get_size() == Vector2i(600, 400), "the JPEG is still the first one")
	check(FileAccess.get_file_as_bytes(tiff).slice(0, 2).get_string_from_ascii() in ["II", "MM"] and FileAccess.get_file_as_bytes(tiff).size() > 600 * 400, "the TIFF")
	room.save(two.print, jpeg, true)
	await arrive("saved", 6)
	check(got.saved[5][2] == "" and Image.load_from_file(jpeg).get_size() == Vector2i(1200, 800), "replaced: %s" % [got.saved[5]])

	var there: int = room.line(clip.day).size()
	check(room.take_down(two.id) == "" and room.bin().size() == 1 and room.bin()[0].id == two.id and room.clip(two.id).binned and room.line(clip.day).size() == there - 1, "taken down")
	check(room.put_back(two.id) == "" and room.bin() == [] and room.line(clip.day).size() == there and room.take_down(99) != "" and room.put_back(99) != "", "and put back")

func closing(clips: Array) -> void:
	var n: int = clips[0].negative
	var blank: int = clips[1].negative
	var photo: String = base.path_join("धूप.jpg")
	var everything := func() -> void:
		room.develop(blank)
		room.hang([photo, photo, photo, photo, photo, photo, photo, photo], SUPER8)
		room.print_clip(clips[0].id, {})
		room.ask_closer(&"near", n, .5, .5, 1, 2400, 1600, null)
		for i in 9: room.ask_preview(StringName("p%d" % i), n, {}, 1600)
		room.ask_proof(&"proof", n, {}, 1600)
	for seconds: float in [0, .02, .3]:
		everything.call()
		if seconds: await rest(seconds)
		var from := Time.get_ticks_msec()
		room.close()
		var needed := Time.get_ticks_msec() - from
		for s: String in got: got[s].clear()
		await rest(.2)
		check(needed < 3000 and got.values().all(func(a: Array) -> bool: return a.is_empty()) and not room.is_open() and room.work() == [], "closed in the middle, in %d ms: %s" % [needed, got])
		check(room.open(base.path_join("कमरा")) == "" and room.work() == [], "open again")
		check(not room.negative(blank).ready or Image.load_from_file(room.clip(clips[1].id).look) != null, "the film is blank, or all there")
	# From an answer, and by leaving the tree.
	room.hung.connect(func(_file: String, _clip: Dictionary, _trouble: String) -> void: room.close(), CONNECT_ONE_SHOT)
	everything.call()
	await arrive("hung", 1)
	await rest(.1)
	check(got.hung.size() == 1 and not room.is_open(), "closed from an answer")
	check(room.open(base.path_join("कमरा")) == "", "open again")
	everything.call()
	await rest(.1)
	room.free()
	new_room()
	check(room.open(base.path_join("कमरा")) == "", "another one")
	everything.call()
