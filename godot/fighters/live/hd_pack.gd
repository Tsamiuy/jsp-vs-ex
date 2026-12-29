extends RefCounted
## One game and one choice of pictures for the life of the scene caches.
static var enabled := false
static var warned := {}
static var lock := Mutex.new()

## Files of different folders often hold the same picture: one texture for all of them, for as long as somebody has it.
static var _kept := {}   # mark -> a weak reference to the texture

## way = what is done to the picture after reading, where that differs
static func mark(bytes: PackedByteArray, way: String) -> String:
	if bytes.is_empty():
		return ""
	var h := HashingContext.new()
	h.start(HashingContext.HASH_MD5)
	h.update(bytes)
	return way + h.finish().hex_encode()

static func same(of: String) -> Texture2D:
	return _kept[of].get_ref() if _kept.has(of) else null

static func keep(of: String, t: Texture2D) -> Texture2D:
	if of != "":
		_kept[of] = weakref(t)
	return t

static func start(link: Variant) -> void:
	if enabled or not link is Callable or not link.is_valid():
		return
	var provider: Object = link.get_object()
	var game: Object = provider.get("game") if provider != null else null
	if game != null and game.has_method("has_hd_pack"):
		enabled = game.has_hd_pack()

## Only colour pictures have replacements. A numbered sampler alone does not tell us its use.
static func colour(name: String) -> bool:
	var file := name.get_file().to_lower()
	return not (file.begins_with("lm_") or file == "_waves.dds" or "_n_tex" in file or "_s_tex" in file
			or file.ends_with("_normal.dds") or file.ends_with("_shine.dds") or file.ends_with("_specular.dds"))

## Effect readers can run on workers. The lookup touches no scene nodes.
static func picture(original: PackedByteArray, path: String) -> Image:
	var data: PackedByteArray = ClassDB.class_call_static(&"JspGame", &"hd_picture", original)
	if data.is_empty():
		return null
	var im := Image.new()
	if im.load_dds_from_buffer(data) == OK and im.get_format() == Image.FORMAT_BPTC_RGBA and im.has_mipmaps():
		return im
	lock.lock()
	var first := not warned.has(path)
	warned[path] = true
	lock.unlock()
	if first:
		push_warning("HD picture could not be read, using the original: " + path)
	return null
