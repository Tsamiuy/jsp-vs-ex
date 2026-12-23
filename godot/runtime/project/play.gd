# The game in a normal window. play_in_godot.py starts it and writes the settings file (--config=...).
# F11 or Alt+Enter: full screen. Closing the window ends the game cleanly.
extends Node

var cfg := {}
var game: Node
var stopping := false
var stop_at := 0
var hidden := false
var fresh := false   # a new picture from the game came in this pass
@onready var view: TextureRect = $View
@onready var label: Label = $Label

func say(s: String) -> void:
	var f := FileAccess.open(cfg.godot_log, FileAccess.READ_WRITE if FileAccess.file_exists(cfg.godot_log) else FileAccess.WRITE)
	f.seek_end()
	f.store_line("%7.1f s  %s" % [Time.get_ticks_msec() / 1000.0, s])

func _ready() -> void:
	get_tree().auto_accept_quit = false
	for a in OS.get_cmdline_user_args():
		if a.begins_with("--config="):
			cfg = JSON.parse_string(FileAccess.get_file_as_string(a.substr(9)))
	if cfg.is_empty() or not ClassDB.class_exists("JspGame"):
		get_tree().quit(4)
		return
	game = ClassDB.instantiate("JspGame")
	add_child(game)
	# Godot looks for a new picture every millisecond or two and draws only then. Drawing at the screen's own rate takes
	# the graphics card from the game.
	OS.low_processor_usage_mode = true
	OS.low_processor_usage_mode_sleep_usec = 1500
	var w := get_window()
	w.title = "J-Stars Victory VS+ (in Godot)"
	var r := DisplayServer.screen_get_usable_rect(DisplayServer.get_primary_screen())
	var h := int(r.size.y * 0.75)
	if cfg.background:
		h = 720
	else:
		w.size = Vector2i(h * 16 / 9, h)
	var p := r.position + (r.size - Vector2i(h * 16 / 9, h)) / 2
	if cfg.has("window_at"):
		p = Vector2i(cfg.window_at[0], cfg.window_at[1])
	var hwnd := DisplayServer.window_get_native_handle(DisplayServer.WINDOW_HANDLE)
	if cfg.background: game.place_quiet(hwnd, p.x, p.y)      # it was started minimised: this opens it behind the other windows
	else: game.place_play(hwnd, p.x, p.y, true)
	w.position = p          # Godot counts from the leftmost screen, Windows from the main one
	if cfg.fullscreen and not cfg.background:
		w.mode = Window.MODE_FULLSCREEN
	game.input_begin()
	game.input_focus(w.has_focus())
	if cfg.env.get("GODOT_AUDIO", "0") == "1":
		sound_begin()
	if not game.start(PackedStringArray(cfg.args), cfg.env, cfg.run_dir, cfg.out_log, cfg.err_log):
		get_tree().quit(4)

var player: AudioStreamPlayer

func sound_begin() -> void:   # the game's sound through Godot (off by default: the game then plays it itself)
	if cfg.env.get("PS3_MUTE", "") != "":
		AudioServer.set_bus_volume_db(0, -200.0)
	player = AudioStreamPlayer.new()
	player.stream = game.audio_stream()
	add_child(player)
	player.play()

func stop(why: String) -> void:
	if stopping:
		return
	stopping = true
	stop_at = Time.get_ticks_msec()
	say("stop asked: " + why)
	game.request_stop(why)

func leave(code: int) -> void:
	set_process(false)
	if player:
		player.stop()
	view.texture = null
	var s: Dictionary = game.bridge_stats()
	say("%d game pictures taken, %d shown" % [s.copied, s.shown])
	game.bridge_close()
	get_tree().quit(code)

func _process(_d: float) -> void:
	if cfg.is_empty() or not game or not game.has_started():
		return
	if game.has_ended():
		say("the game ended, code %d" % game.exit_code())
		leave(0 if game.exit_code() == 0 else 5)
		return
	if stopping and Time.get_ticks_msec() - stop_at > 20000:
		say("no clean stop after 20 s")
		leave(3)
		return
	game.input_poll(0)
	fresh = false
	var tex: Texture2D = game.bridge_texture()
	if tex:
		view.texture = tex
		fresh = game.bridge_new()
		if fresh:
			view.queue_redraw()
	label.visible = view.texture == null
	if game.cursor_hidden() != hidden:
		hidden = not hidden
		Input.mouse_mode = Input.MOUSE_MODE_HIDDEN if hidden else Input.MOUSE_MODE_VISIBLE

func _input(event: InputEvent) -> void:
	if not game or not game.has_started():
		return
	if event is InputEventKey and event.pressed and event.unicode and game.has_method("input_char"):      # typing into the text panel
		game.input_char(event.unicode)
	if event is InputEventKey and not event.echo:
		if event.pressed and (event.keycode == KEY_F11 or (event.keycode == KEY_ENTER and event.alt_pressed)):
			var w := get_window()
			w.mode = Window.MODE_WINDOWED if w.mode == Window.MODE_FULLSCREEN else Window.MODE_FULLSCREEN
			return
		game.input_key(event.keycode, event.location, event.pressed)
	elif event is InputEventMouseButton:
		game.input_mouse(event.button_index, event.pressed)

func _notification(what: int) -> void:
	if not game or not game.has_started():
		return
	if what == NOTIFICATION_WM_CLOSE_REQUEST:
		stop("window closed")
	elif what == NOTIFICATION_APPLICATION_FOCUS_IN:
		game.input_focus(true)
	elif what == NOTIFICATION_APPLICATION_FOCUS_OUT:
		game.input_focus(false)
