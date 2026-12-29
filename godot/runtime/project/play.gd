# The game in a normal window. play_in_godot.py starts it and writes the settings file (--config=...).
# F11 or Alt+Enter: full screen. Closing the window ends the game cleanly.
# Exit codes: 0 = ended as it should, 3 = the game did not stop within 20 s, 4 = it could not be started, 5 = it ended
# with an error of its own.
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
	var f := FileAccess.open(cfg.godot_log, FileAccess.READ_WRITE if FileAccess.file_exists(cfg.godot_log)
			else FileAccess.WRITE)
	if f == null:
		push_error("Cannot open " + str(cfg.godot_log))
		return
	f.seek_end()
	f.store_line("%7.1f s  %s" % [Time.get_ticks_msec() / 1000.0, s])

var start_failed := false

func start_failure(message: String) -> void:
	start_failed = true
	set_process(false)
	set_process_input(false)
	if player:
		player.stop()
	label.autowrap_mode = TextServer.AUTOWRAP_ARBITRARY
	label.text = message
	label.visible = true
	push_error(message)
	if cfg.has("godot_log"):
		say(message)
	await get_tree().create_timer(15.0).timeout
	get_tree().quit(4)

func _ready() -> void:
	get_tree().auto_accept_quit = false
	for a in OS.get_cmdline_user_args():
		if a.begins_with("--config="):
			cfg = JSON.parse_string(FileAccess.get_file_as_string(a.substr(9)))
	if cfg.is_empty():
		start_failure("No game settings. Start with play_in_godot.py.")
		return
	if not ClassDB.class_exists("JspGame"):
		start_failure("JspGame is missing. Check bin/jsp.dll and .godot/extension_list.cfg, then restart with play_in_godot.py.")
		return
	game = ClassDB.instantiate("JspGame")
	add_child(game)
	# Godot looks for a new picture every millisecond or two and draws only then. Drawing at the screen's own rate takes
	# the graphics card from the game.
	OS.low_processor_usage_mode = true
	OS.low_processor_usage_mode_sleep_usec = 1500
	# --limit: fewer looks and drawings a second, for windows nobody plays in
	Engine.max_fps = int(cfg.get("limit", 0))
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
	if cfg.background:   # started minimised: this opens it behind the other windows
		game.place_quiet(hwnd, p.x, p.y)
	else:
		game.place_play(hwnd, p.x, p.y, true)
	w.position = p   # Godot counts from the leftmost screen, Windows from the main one
	if cfg.fullscreen and not cfg.background:
		w.mode = Window.MODE_FULLSCREEN
	var dll: String = cfg.env.get("GODOT_RD_SHADERC", "")
	if cfg.env.get("GODOT_RD") == "1" and (dll.is_empty() or not FileAccess.file_exists(dll)):
		start_failure("Missing shaderc_shared.dll. Set shaderc to the 64-bit DLL in the settings file. "
				+ "--way bridge works without it.\n" + dll)
		return
	if cfg.env.get("GODOT_RD") == "1" and game.has_method("dll_loads") and not game.dll_loads(dll):
		start_failure("Windows cannot load this shaderc_shared.dll. It must be the 64-bit one, with the files it needs "
				+ "beside it. --way bridge works without it.\n" + dll)
		return
	await before_start()
	if stopping:
		if game.has_method("end_within"):
			game.end_within(8000, 0, "")
		await drain(get_tree(), jobs)
		get_tree().quit(0)
		return
	game.input_begin()
	game.input_focus(w.has_focus())
	if game.has_method("input_pads_need_focus"):
		game.input_pads_need_focus(cfg.get("pads", "always") == "focus")
	if cfg.env.get("GODOT_AUDIO", "0") == "1":
		sound_begin()
	if not game.start(PackedStringArray(cfg.args), cfg.env, cfg.run_dir, cfg.out_log, cfg.err_log):
		var why: String = game.start_error() if game.has_method("start_error") else ""
		start_failure(why if why != "" else "Game start failed. Check stderr.txt and godot_out.txt.")

func before_start() -> void:   # for scenes built on this one
	pass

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
	# Both the memory counters and the shader workers can wait on the driver.
	if game.has_method("end_within"):
		game.end_within(8000, code, str(cfg.err_log).get_base_dir() + "/close_hang.dmp")
	if player:
		player.stop()
	view.texture = null
	if game.has_method("input_end"):
		game.input_end()
	var s: Dictionary = game.bridge_stats()
	say("%d game pictures taken, %d shown" % [s.copied, s.shown])
	game.bridge_close()
	await drain(get_tree(), jobs)
	get_tree().quit(code)

var jobs := []   # background tasks started here

## Godot never ends when jobs of low priority are still queued at quit(): its worker threads go to sleep and it waits
## for them. So a last job is put behind them and waited for. Tasks made from a function without a name have to be
## waited for one by one, or the end crashes.
static func drain(tree: SceneTree, mine: Array) -> void:
	var last := WorkerThreadPool.add_task(Time.get_ticks_msec)
	while not WorkerThreadPool.is_task_completed(last):
		await tree.process_frame
	WorkerThreadPool.wait_for_task_completion(last)
	for j in mine:
		WorkerThreadPool.wait_for_task_completion(j)

func _process(_d: float) -> void:
	if cfg.is_empty() or not game or not game.has_started():
		return
	if game.has_ended():
		say("the game ended, code %d" % game.exit_code())
		leave(0 if game.exit_code() == 0 else 5)
		return
	if stopping and Time.get_ticks_msec() - stop_at > 20000 and not (game.has_method("saving") and game.saving()):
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
	var made := preparing()
	if made.y:
		label.text = ("Preparing the shaders, only this once: %d of %d\n"
				+ "Any key or button skips it. The rest is then made while you play.") % [made.x, made.y]
	elif was_preparing:
		label.text = "J-Stars Victory VS+ is starting..."
		say("shaders prepared or skipped")
	was_preparing = made.y > 0
	if game.cursor_hidden() != hidden:
		hidden = not hidden
		Input.mouse_mode = Input.MOUSE_MODE_HIDDEN if hidden else Input.MOUSE_MODE_VISIBLE

var was_preparing := false

func preparing() -> Vector2i:   # (made, all) while the game waits for its shaders at the first start, else (0, 0)
	return game.preparing() if game.has_method("preparing") else Vector2i.ZERO

func _input(event: InputEvent) -> void:
	# a window that was opened in the background has Godot's no_focus flag, and with it a click on the picture does not
	# bring it to the front. So the flag goes at the first click; earlier would bring the window to the front by itself
	if event is InputEventMouseButton and event.pressed and get_window().unfocusable:
		get_window().unfocusable = false
	if not game or not game.has_started():
		return
	if preparing().y:
		if (event is InputEventKey or event is InputEventJoypadButton) and event.pressed and not event.is_echo():
			game.prepare_skip()
		return
	# typing into the text panel
	if event is InputEventKey and event.pressed and event.unicode and game.has_method("input_char"):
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
	if start_failed:
		if what == NOTIFICATION_WM_CLOSE_REQUEST:
			get_tree().quit(4)
		return
	if game and what == NOTIFICATION_WM_CLOSE_REQUEST and not game.has_started():
		stopping = true
	if not game or not game.has_started():
		return
	if what == NOTIFICATION_WM_CLOSE_REQUEST:
		stop("window closed")
	elif what == NOTIFICATION_APPLICATION_FOCUS_IN:
		game.input_focus(true)
	elif what == NOTIFICATION_APPLICATION_FOCUS_OUT:
		game.input_focus(false)
