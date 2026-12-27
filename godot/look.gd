class_name Look
## Every colour, typeface and measure of the interface. Photographs are the only bright thing on screen.

const DARK := Color("0b0b0b")    # the room
const JUDGE := Color("161616")   # behind a print you are judging
const ALONE := Color("050505")   # around film that is developing
const TEXT := Color("dbd8d2")
const QUIET := Color("918d87")
const FAINT := Color("4b4844")
const PAPER := Color("e9e7e3")
const FILM: Array[Color] = [Color8(206, 145, 102), Color8(210, 139, 106)]  # clear film on a light table (lightTable() in latent/emulsion.cpp): Helium, and all other colour film
const GREY := Color8(178, 178, 178)  # and black-and-white film

## The films as the darkroom names them, by their number. Only the `offered` ones can be chosen.
static var films: Array = [{"film": 0, "name": "Helium", "line": "For sun and open shade", "offered": true, "guest": false}, {"film": 1, "name": "Neon", "line": "For night and lamps, with a red glow", "offered": true, "guest": false}]

## In the order they lie on the shelf: those for the same light together, black and white last.
static func offered() -> Array:
	var all := films.filter(func(f: Dictionary) -> bool: return f.offered)
	var kinds := []
	for grey: bool in [false, true]: for f: Dictionary in all: if f.get("grey", false) == grey and use(f.film) not in kinds: kinds.append(use(f.film))
	var r := []
	for k: String in kinds: r.append_array(all.filter(func(f: Dictionary) -> bool: return use(f.film) == k).map(func(f: Dictionary) -> int: return f.film))
	return r
## "For night and lamps, with a red glow": what it is for, without what is special about it.
static func use(film: int) -> String: return String(films[film].line).get_slice(",", 0)
## The colour of the film itself.
static func clear(film: int) -> Color: return GREY if films[film].get("grey", false) else FILM[mini(film, 1)]
## A film from another program: 35 mm, never pushed, and nothing to see of its crystals.
static func is_guest(film: int) -> bool: return films[film].guest
## The choices, as far as this film allows them; a film that isn't offered any more becomes the first that is.
static func suit(recipe: Dictionary) -> Dictionary:
	if not films[recipe.film].offered: recipe.film = offered()[0]
	if is_guest(recipe.film): recipe.format = 1; recipe.push = 0
	return recipe
## Choices for new photographs out of what was kept, whatever that is by now.
static func fresh(kept: Dictionary) -> Dictionary:
	var number := func(key: String, most: int, otherwise: int) -> int: return clampi(kept[key], 0, most) if kept.get(key) is int else otherwise
	return suit({"film": number.call("film", films.size() - 1, 0), "exposure": 0.0, "format": number.call("format", 2, 1), "push": number.call("push", 2, 0)})

static var regular: Font = preload("res://fonts/BarlowSemiCondensed-Regular.ttf")
static var medium: Font = preload("res://fonts/BarlowSemiCondensed-Medium.ttf")
static var heavy: Font = preload("res://fonts/BarlowSemiCondensed-SemiBold.ttf")

## How large the interface is drawn: it follows the window, 1 at 1680 x 1000. Text never gets smaller than 14 pixels.
static var u := 1.0
static func fit(window: Vector2) -> void: u = clampf(minf(window.x / 1680.0, window.y / 1000.0), 0.72, 2.4)
## The long side of every proof, on the film and in the strips: another size means reading the photograph again. Nine of
## them side by side may be 8192 pixels long.
static func proof() -> int: return 640 if u < 1.2 else 900
static func px(size: float) -> int: return maxi(14, roundi(size * u))

static func theme() -> Theme:
	var t := Theme.new()
	t.default_font = regular
	t.default_font_size = px(19)
	t.set_color("font_color", "Label", TEXT)
	return t

static func text(on: CanvasItem, at: Vector2, s: String, size := 19.0, color := TEXT, align := 0.0, font: Font = regular) -> float:
	var w := font.get_string_size(s, HORIZONTAL_ALIGNMENT_LEFT, -1, px(size)).x
	on.draw_string(font, (at - Vector2(w * align, 0)).round(), s, HORIZONTAL_ALIGNMENT_LEFT, -1, px(size), color)
	return w

const MONTHS := ["January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"]
const DAYS := ["Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"]
## "2026-12-24" as people say it; the year only when it isn't this one.
static func date(day: String) -> String:
	var t := Time.get_datetime_dict_from_datetime_string(day, true)
	var now := Time.get_date_dict_from_system()
	return "%s, %d %s" % [DAYS[t.weekday], t.day, MONTHS[t.month - 1]] + ("" if t.year == now.year else " %d" % t.year)
static func day(d: String) -> String: return "Today" if d == Time.get_date_string_from_system() else date(d)
static func number(n: int) -> String:
	var s := str(n)
	for i in range(s.length() - 3, 0, -3): s = s.insert(i, ",")
	return s
## The largest of 1, 2, 5, 10, 20 .. up to x.
static func round_number(x: float) -> float:
	var ten := pow(10.0, floorf(log(x) / log(10.0)))
	return ten * (5.0 if x >= 5.0 * ten else 2.0 if x >= 2.0 * ten else 1.0)
static func length(um: float) -> String:
	return "%s mm" % String.num(um / 1000.0, 3).trim_suffix(".0") if um >= 1000.0 else "%s \u00b5m" % String.num(um, 2).trim_suffix(".0")
## Half stops as photographers write them.
static func stops(x: float) -> String:
	if absf(x) < 0.01: return "0"
	var n := int(absf(x))
	return ("+" if x > 0 else "\u2212") + (str(n) if n > 0 else "") + ("\u00bd" if absf(x) - n > 0.25 else "")
static func choices(recipe: Dictionary) -> String:
	var s: String = films[recipe.film].name + ", " + FilmShape.NAMES[recipe.format]
	if absf(recipe.exposure) > 0.01: s += ", exposed " + stops(recipe.exposure)
	if recipe.push > 0: s += ", pushed +%d" % recipe.push
	return s
