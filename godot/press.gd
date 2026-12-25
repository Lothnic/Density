class_name Press extends Button
## Something to press. Filled, it has the colour of what it makes: film for Develop, paper for a print. Otherwise it is
## only a word.

var fill: Color
var _by_hand := false
var chosen := false:
	set(k): chosen = k; fit()

func _init(word: String, do: Callable, fill_ := Color.TRANSPARENT) -> void:
	text = word
	fill = fill_
	pressed.connect(do)
	mouse_default_cursor_shape = CURSOR_POINTING_HAND
	# Whoever uses the mouse keeps the arrow keys for moving about; Tab comes here all the same.
	focus_entered.connect(func() -> void: _by_hand = Input.is_mouse_button_pressed(MOUSE_BUTTON_LEFT))
	button_up.connect(func() -> void: if _by_hand: release_focus())
	fit()

## With the frame of the Tab key around it, Enter and the space bar are for this word and no other.
func _gui_input(event: InputEvent) -> void:
	if event.is_action_pressed("ui_accept") and not disabled: accept_event(); pressed.emit()

func fit() -> void:
	var full := fill.a > 0.0
	add_theme_font_override("font", Look.medium if full else Look.regular)
	add_theme_font_size_override("font_size", Look.px(20))
	var ink := Look.DARK if full else Look.TEXT if chosen else Look.QUIET
	for s: String in ["font_color", "font_focus_color"]: add_theme_color_override(s, ink)
	for s: String in ["font_hover_color", "font_pressed_color", "font_hover_pressed_color"]: add_theme_color_override(s, Look.DARK if full else Look.TEXT)
	add_theme_color_override("font_disabled_color", Look.FAINT)
	for s: String in ["normal", "hover", "pressed", "hover_pressed", "disabled", "focus"]:
		var b := StyleBoxFlat.new()
		b.bg_color = fill
		if full and s.begins_with("hover"): b.bg_color = fill.lightened(0.25)
		elif full and s == "pressed": b.bg_color = fill.darkened(0.12)
		elif full and s == "disabled": b.bg_color = Color(fill, 0.12)
		b.set_corner_radius_all(roundi(3 * Look.u))
		b.content_margin_left = (30 if full else 12) * Look.u
		b.content_margin_right = b.content_margin_left
		b.content_margin_top = (12 if full else 11) * Look.u
		b.content_margin_bottom = (13 if full else 12) * Look.u
		if s == "focus":
			b.draw_center = false
			b.set_border_width_all(2)
			b.border_color = Look.TEXT
			b.set_expand_margin_all(3 if full else 0)
		add_theme_stylebox_override(s, b)
	reset_size()
