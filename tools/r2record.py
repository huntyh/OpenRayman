# r2record: records a whole playthrough of the real Rayman2.exe into one folder, a file per topic.
#
# Like r2live it only reads the game's memory, never writes it. Each file logs changes only, so an
# hour of play stays small. Start it before the game (or any time), play, Ctrl+C to stop:
#
#   python tools/r2record.py H:\r2export\live\run1
#
# Files (every line starts with the seconds since recording began, which never reset, then the
# game clock in ms, which restarts each level and stops while paused, and the level number):
#   session.txt    levels as they load (Rayman's super object changes), and what was recorded
#   story.txt      story bits turning on or off, with Rayman's position
#   rayman.txt     Rayman's behaviour, reflex and state changes, with position
#   actors.txt     every actor of the level: listed at load (index, super object, position), then
#                  behaviour/state changes, hiding/showing (super object flag 0x2, +0x30) and custom
#                  bit 14 (0x2000, the animation freeze), custom bit changes in general
#   camera.txt     the camera: position, where it looks, mode and projection, ten times a second
#                  while it moves and whenever its mode or behaviour changes
#   generated.txt  generated actors (shots, text actors) appearing and going
#   text.txt       text boxes (function 158's text actors, 30 slots at 0x4FF8C0): made by whom,
#                  the events their text returns (/E<n>:, Murfy's page end is 9), how far the reveal
#                  got, and when they go
#   text_draw.txt  text draw inputs and frame-sampled renderer state while text is visible
#   texts.txt      once: the current language's string table (id: text), to read text ids by
#   sound.txt      voices as they start and end (0x4B7470 list): event id (bank << 16 | index,
#                  as `ortool sound` takes it), channel, the actor it sounds from
#   music.txt      the music theme playing, its segment index and the one prepared next
#                  (0x4B95B8..), segment resource ids (bank:index)
#   slots.txt      the 50 screen-text slots (0x4E1080, 0x1C each: +0 text pointer, +0x10 alpha,
#                  +0x13 ramp flags): a slot as it gets text, its alpha and flags as they change,
#                  with the text (the Lum and cage counters are slots 15 and 16)
#   vars.txt       with --vars: chosen script variables of actors picked by their AI model (its
#                  behaviour/variable counts), every frame they change,
#                  plus each one's thought counter (3D data +0x100) and behaviour
#   order.txt      the active world's actors in the order the exe runs them (0x40AA10/0x40A7C0),
#                  each as its AI model's behaviour/variable counts (or "Rayman", "-" for none),
#                  whenever that order changes; the inactive world's count beside it
#   audio.txt      how loud the sound output is every 50 ms (RMS and peak, dBFS; r2audio.py, needs
#                  `pip install soundcard`): set against sound.txt and music.txt, it gives the game's
#                  mix. Mute other programs while recording
#
# Select topics with --only story,camera (default: all). The super object order of the dynamic
# world matches the level file, so actor indexes are the `node` numbers of `ortool brain` minus the
# nodes before the dynamic world; positions identify them either way.

import argparse
import math
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import r2live as live  # noqa: E402

TOPICS = ("session", "story", "rayman", "actors", "camera", "generated", "text", "text_draw", "sound", "music", "slots", "vars", "order", "audio")

LEVEL_NAME = 0x500381     # the level being played or loaded (0x404DA0), a character array
PENDING_LEVEL = 0x50039F  # the next level asked for (0x4054D0), empty when none
TEXT_ACTORS = 0x4FF8C0    # 30 text actors' super objects (0x409A20); 0 = none
TEXT_STATES = 0x4FFDC0    # 0x14 each: +4 timing, +8 last update, +0xC last event, +0x10 i16 reveal cursor
STRINGS = 0x50026C        # -> per language 8-byte records, first word -> string pointer array (0x494C70)
LANGUAGE = 0x500FA8       # low byte: the language index
VOICES = 0x4B7470         # first sound record (0x451B60); +0x34 next, +0x20 active, +8 emitter,
                          # +0xC channel, +0x10 event, +0x1C resource, +0x28 request serial
BANKS = 0x514D50          # loaded banks: +0x3C next, +4 number, +0x24 tables (+4 events, +8 count,
                          # +0xC resources, +0x10 count; 0x20 and 0x5C bytes each)
INACTIVE_WORLD = 0x500FC4  # -> the inactive world super object (0x40B620 wakes actors out of it)
SLOTS = 0x4E1080          # 50 screen-text slots of 0x1C bytes (0x465A50, drawn by 0x465C10)
THEME = 0x4B95B8          # active; +0x14 theme, +0x20 repeat state, +0x2C index, +0x38 prepared index,
                          # +0x40 asked theme (0x459760, 0x4595D0)


def c_string(m, at, limit=64):
	raw = m.read(at, limit) if at else None
	return raw.split(b"\0")[0].decode("latin-1") if raw else ""


def bank_map(m):
	"""Event and resource addresses of every loaded bank -> ids (events as (bank << 16) | index,
	resources as "bank:index")."""
	events, resources = {}, {}
	bank = m.u32(BANKS)
	for _ in range(512):
		if not bank:
			break
		number = m.u32(bank + 4)
		tables = m.u32(bank + 0x24)
		if tables:
			base, count = m.u32(tables + 4), m.u32(tables + 8)
			for i in range(min(count, 4096)):
				events[base + 0x20 * i] = (number << 16) | i
			base, count = m.u32(tables + 0xC), m.u32(tables + 0x10)
			for i in range(min(count, 4096)):
				resources[base + 0x5C * i] = f"{number}:{i}"
		bank = m.u32(bank + 0x3C)
	return events, resources


def mind_of(m, actor):
	brain = m.u32(actor + 0xC) if actor else 0
	return m.u32(brain) if brain else 0


def behaviour_of(m, actor):
	mind = mind_of(m, actor)
	if not mind:
		return "-", "-"
	model = m.u32(mind)
	normal, reflex = m.u32(mind + 4), m.u32(mind + 8)
	b = live.list_index(m, m.u32(model), m.u32(normal + 8), 0xC) if normal else -1
	r = live.list_index(m, m.u32(model + 4), m.u32(reflex + 8), 0xC) if reflex else -1
	return str(b), str(r)


def model_signature(m, actor):
	# "behaviours/variables" of the actor's AI model: model +0 behaviour list (array, u8 count at
	# +4), +8 variable declaration (u8 count at +0xC). Matches `ortool brain`'s node header.
	mind = mind_of(m, actor)
	model = m.u32(mind) if mind else 0
	if not model:
		return None
	behaviours = m.u32(model)
	declaration = m.u32(model + 8)
	return f"{m.u8(behaviours + 4) if behaviours else 0}/{m.u8(declaration + 0xC) if declaration else 0}"


def position(m, so):
	t = m.u32(so + 0x24) if so else 0
	return live.fmt(m.f32s(t + 4, 3)) if t else "-"


def dynamic_world(m):
	# Rayman's parent is the dynamic world; its children are the level's actors in file order.
	so = m.u32(live.MAIN_ACTOR)
	return m.u32(so + 0x1C) if so else 0


def actors_of(m, world):
	out, child = [], m.u32(world + 0x08) if world else 0
	while child and len(out) < 1024:
		out.append(child)
		child = m.u32(child + 0x14)
	return out


class recorder:
	def __init__(self, m, folder, topics, watched=()):
		self.m = m
		self.watched = watched  # (actor index, [(variable name, offset, kind)])
		self.files = {t: open(os.path.join(folder, f"{t}.txt"), "a", encoding="utf-8") for t in topics}
		self.level = 0
		self.started = time.monotonic()  # wall-clock seconds since recording began: never resets
		self.clock = 0
		self.strings_dumped = False
		self.reset()

	def reset(self):
		self.rayman = None
		self.story_at = None
		self.story = None
		self.story_missing = False
		self.rayman_last = None
		self.actors = {}
		self.camera_last = None
		self.camera_sampled = -1e9
		self.generated = {}
		self.texts = {}
		self.text_draw_last = {}
		self.voices = {}
		self.music_last = None
		self.banks = None
		self.banks_built = -1e9
		self.slots = {}
		self.vars = {}
		self.order = None
		self.extra_logged = set()

	def say(self, topic, line):
		f = self.files.get(topic)
		if f:
			f.write(f"{time.monotonic() - self.started:9.3f}s t {self.clock:>9} L{self.level}: {line}\n")
			f.flush()

	def close(self):
		for f in self.files.values():
			f.close()

	def frame(self, clock):
		m = self.m
		# A new level: Rayman's super object changes, or (Jail_20 into Learn_10) it keeps its address
		# and only the game clock starting again from 0 tells.
		restarted = clock < self.clock
		self.clock = clock
		so = m.u32(live.MAIN_ACTOR)
		if so != self.rayman or (so and restarted):
			if so:
				self.level += 1
			self.reset()
			self.rayman = so
			pending = c_string(m, PENDING_LEVEL, 32)
			self.say("session", f"level {'loaded' if so else 'unloaded'}: {c_string(m, LEVEL_NAME, 32) or '?'}"
				+ (f" (next: {pending})" if pending else "") + f" (Rayman's super object 0x{so:08X})")
			if so:
				self.list_actors()
				if "text" in self.files and not self.strings_dumped:
					self.dump_strings()
		if not so:
			return
		if "story" in self.files:
			self.poll_story(so)
		if "rayman" in self.files:
			self.poll_rayman(so)
		if "actors" in self.files:
			self.poll_actors()
		if "camera" in self.files:
			self.poll_camera(so)
		if "generated" in self.files:
			self.poll_generated()
		if "text" in self.files:
			self.poll_text()
		if "text_draw" in self.files:
			self.poll_text_draw()
		if "sound" in self.files:
			self.poll_sound()
		if "music" in self.files:
			self.poll_music()
		if "slots" in self.files:
			self.poll_slots()
		if "order" in self.files:
			self.poll_order()
		if "vars" in self.files and self.watched:
			self.poll_vars()

	def poll_order(self):
		m = self.m
		names = []
		for so in actors_of(m, dynamic_world(m)):
			if so == self.rayman:
				names.append("Rayman")
				continue
			actor = m.u32(so + 4) if m.u32(so) == 2 else 0
			# actor +0x10 non-zero keeps an actor in the active world on a zone change (0x40B930,
			# 0x40B290): marked with *, its first words once per actor in order.txt.
			extra = m.u32(actor + 0x10) if actor else 0
			names.append((model_signature(m, actor) or "-") + ("*" if extra else ""))
			if extra and so not in self.extra_logged:
				self.extra_logged.add(so)
				words = " ".join(f"{m.u32(extra + 4 * k):08X}" for k in range(8))
				self.say("order", f"{model_signature(m, actor)} at {position(m, so)}: actor +0x10 = 0x{extra:08X}: {words}")
		inactive = actors_of(m, m.u32(INACTIVE_WORLD))
		line = " ".join(names) + f" | inactive {len(inactive)}"
		if line != self.order:
			self.say("order", line)
			self.order = line

	def poll_slots(self):
		m = self.m
		table = m.read(SLOTS, 50 * 0x1C)
		if not table:
			return
		for i in range(50):
			text, alpha, flags = struct.unpack_from("<I", table, i * 0x1C)[0], table[i * 0x1C + 0x10], table[i * 0x1C + 0x13]
			now = (text, alpha, flags)
			if self.slots.get(i, (0, 0, 0)) != now:
				words = c_string(m, text, 48) if text else ""
				self.say("slots", f"slot {i}: alpha {alpha} flags 0x{flags:02X}" + (f" text '{words}'" if text else " no text"))
				self.slots[i] = now

	def poll_vars(self):
		# The active world is relinked as actors wake (0x40B4C0), so its order is not the file's:
		# actors are picked by their AI model's behaviour and variable counts instead.
		m = self.m
		found = {}
		for so in actors_of(m, dynamic_world(m)):
			actor = m.u32(so + 4) if m.u32(so) == 2 else 0
			key = model_signature(m, actor)
			if key and key not in found:
				found[key] = (so, actor)
		for index, variables in self.watched:
			if index not in found:
				continue
			so, actor = found[index]
			mind = mind_of(m, actor)
			# Variable memory: +0 declaration, +4 initial buffer, +8 current buffer.
			block = m.u32(mind + 0xC) if mind else 0
			memory = m.u32(block + 8) if block else 0
			if not memory:
				continue
			data = m.u32(actor)
			counter = m.read(data + 0x100, 2) if data else None
			values = [f"thought {struct.unpack('<H', counter)[0] if counter else '?'}", f"behaviour {behaviour_of(m, actor)[0]}"]
			for name, offset, kind in variables:
				if kind == "f":
					v = m.f32s(memory + offset, 1)[0]
					values.append(f"{name} {v:.2f}")
				elif kind == "i":
					values.append(f"{name} {struct.unpack('<i', struct.pack('<I', m.u32(memory + offset)))[0]}")
				else:
					values.append(f"{name} {m.u8(memory + offset)}")
			line = ", ".join(values)
			if self.vars.get(index) != line:
				self.say("vars", f"model {index} at {position(m, so)}: {line}")
				self.vars[index] = line

	def node_name(self, so):
		if so == self.rayman:
			return "Rayman"
		if so in self.actors:
			return f"actor {self.actors[so][0]}"
		return "none" if so in (0, 0xFFFFFFFF) else f"0x{so:08X}"

	def bank_ids(self, force=False):
		# Rebuilt at most once a second when something isn't found (banks load with levels).
		if self.banks is None or (force and self.clock - self.banks_built > 1000):
			self.banks = bank_map(self.m)
			self.banks_built = self.clock
		return self.banks

	def creator_of(self, so):
		m = self.m
		count, objects, creators = m.u32(live.POOL_COUNT), m.u32(live.POOL_SUPER_OBJECTS), m.u32(live.POOL_CREATORS)
		if objects and creators and objects <= so < objects + 0x48 * count and (so - objects) % 0x48 == 0:
			return self.node_name(m.u32(creators + 4 * ((so - objects) // 0x48)))
		return "?"

	def dump_strings(self):
		# The string table has no count: read ids until 64 in a row point nowhere.
		m = self.m
		records = m.u32(STRINGS)
		array = m.u32(records + (m.u8(LANGUAGE) & 0xFF) * 8) if records else 0
		if not array:
			return
		self.strings_dumped = True
		with open(os.path.join(os.path.dirname(self.files["text"].name), "texts.txt"), "w", encoding="utf-8") as f:
			f.write(f"language {m.u8(LANGUAGE)}, table 0x{array:08X}\n")
			misses = 0
			for i in range(20000):
				text = c_string(m, m.u32(array + 4 * i), 1024)
				if not text:
					misses += 1
					if misses >= 64:
						break
					continue
				misses = 0
				f.write(f"{i}: {text!r}\n")

	def poll_text(self):
		m = self.m
		raw = m.read(TEXT_ACTORS, 30 * 4)
		if not raw or len(raw) != 120:
			return
		now = {}
		for i, so in enumerate(struct.unpack("<30I", raw)):
			if so:
				state = TEXT_STATES + 0x14 * i
				cursor = struct.unpack("<h", m.read(state + 0x10, 2) or b"\0\0")[0]
				now[i] = (so, m.u32(state + 0xC), cursor, m.u32(state + 4))
		for i, (so, event, cursor, timing) in now.items():
			last = self.texts.get(i)
			if last is None or last[0] != so:
				self.say("text", f"slot {i} made by {self.creator_of(so)} at {position(m, so)} timing {timing}")
			elif event != last[1]:
				self.say("text", f"slot {i} event {event} (reveal at {cursor})")
		for i in self.texts.keys() - now.keys():
			self.say("text", f"slot {i} gone (reveal reached {self.texts[i][2]}, last event {self.texts[i][1]})")
		self.texts = now

	def poll_text_draw(self):
		m = self.m
		actors = m.read(TEXT_ACTORS, 30 * 4)
		slots = m.read(SLOTS, 50 * 0x1C)
		if not actors or len(actors) != 120 or not slots or len(slots) != 50 * 0x1C:
			return
		active = [(i, so) for i, so in enumerate(struct.unpack("<30I", actors)) if so]
		visible = any(struct.unpack_from("<I", slots, i * 0x1C)[0] and slots[i * 0x1C + 0x10] for i in range(50))
		if not active and not visible:
			self.text_draw_last.clear()
			return

		def emit(key, value):
			if self.text_draw_last.get(key) != value:
				self.say("text_draw", f"{key}: {value}")
				self.text_draw_last[key] = value

		def raw(at, size):
			data = m.read(at, size) if at else None
			return data.hex() if data and len(data) == size else "unreadable"

		def floats(at, count):
			data = m.read(at, count * 4) if at and count else None
			return repr(struct.unpack(f"<{count}f", data)) if data and len(data) == count * 4 else ("()" if count == 0 else "unreadable")

		for i in (15, 16, 26):
			data = slots[i * 0x1C:(i + 1) * 0x1C]
			ptr = struct.unpack_from("<I", data)[0]
			x, y, size = struct.unpack_from("<3f", data, 4)
			colour = struct.unpack_from("<I", data, 0x18)[0]
			emit(f"screen slot {i}", f"raw {data.hex()} text@0x{ptr:08X} {c_string(m, ptr, 4096)!r} x {x!r} y {y!r} size {size!r} alpha {data[0x10]} pulse {data[0x12]} flags 0x{data[0x13]:02X} colour 0x{colour:08X}")

		font = m.u32(0x4A727C)
		data = m.u32(font) if font else 0
		initial = m.u32(data + 0x10) if data else 0
		entries = m.u32(initial + 4) if initial else 0
		physical = [m.u32(entries + i * 0x14 + 4) if entries else 0 for i in (29, 33, 233, 433, 633)]
		emit("font", f"actor 0x{font:08X} data 0x{data:08X} list 0x{initial:08X} entries 0x{entries:08X} physical 29,33,233,433,633: " + " ".join(f"0x{p:08X}" for p in physical))
		emit("widths 0..255", floats(0x4FF940, 256))
		emit("defaults width,height,scale", floats(0x49F798, 3))
		count = m.u32(0x4A6BFC)
		# The scale array ends at the text actor pointer table; reject corrupt counts.
		emit("scales", f"count {count} values " + (floats(0x4FF7E0, count) if count <= 56 else "unreadable (count exceeds 56)"))
		camera = m.u32(0x50054C)
		context = m.u32(0x5036AC)
		viewport = m.u32(context) if context else 0
		# R[0] is the currently drawn viewport, whose +8/+C are integer dimensions.
		# 0x420450 selects the rendering device by the high bits of its display ID;
		# 0x420520 initializes that device's floating-point scales at +8/+C.
		display = m.u32(0x500454) & 0xffff
		device = m.u32(0x506B20 + (display >> 4) * 4) if display >> 4 < 16 else 0
		emit("camera", f"pointer 0x{camera:08X} angles {floats(camera + 0x64, 2) if camera else 'unreadable'} focal,projection {floats(camera + 0x74, 3) if camera else 'unreadable'} centre {floats(camera + 0x84, 2) if camera else 'unreadable'} viewport height,width {m.u32(0x5004DC)},{m.u32(0x5004E0)} renderer viewport 0x{viewport:08X} device 0x{device:08X} scales {floats(device + 8, 2) if device else 'unreadable'} language {m.u8(LANGUAGE)}")
		actor_keys = set()
		for i, so in active:
			key = f"text actor {i}"
			actor_keys.add(key)
			child = m.u32(so + 8)
			children, seen = [], set()
			while child and child not in seen and len(seen) < 1024:
				seen.add(child)
				transform = m.u32(child + 0x20)
				children.append(f"0x{child:08X} physical 0x{m.u32(child + 4):08X} transform@0x{transform:08X} {raw(transform, 0x58)}")
				child = m.u32(child + 0x14)
			transform = m.u32(so + 0x20)
			emit(key, f"S 0x{so:08X} transform@0x{transform:08X} {raw(transform, 0x58)} flags {raw(so + 0x2C, 4)} alpha {raw(so + 0x38, 4)} children [" + "; ".join(children) + "]" + (" (truncated or cycle)" if child else ""))
		for key in list(self.text_draw_last):
			if key.startswith("text actor ") and key not in actor_keys:
				self.say("text_draw", f"{key}: gone")
				del self.text_draw_last[key]
		# Polling cannot stop inside 0x42AA30/0x42D520/0x42D680. This shared context
		# may belong to a different draw; it cannot establish a narration glyph's colour.
		emit("renderer frame sample (not draw-synchronized)", f"R 0x{context:08X} flags +C,+10 {raw(context + 0xC, 8) if context else 'unreadable'} material 0x{m.u32(context + 0x2D3B8) if context else 0:08X} ambient,diffuse {floats(context + 0x2D2C4, 8) if context else 'unreadable'} light RGBA {floats(context + 0x14C14, 16) if context else 'unreadable'} packed colours " + (" ".join(raw(context + 0x9C78 + 0x10 * i, 4) for i in range(4)) if context else "unreadable") + f" luminosity {floats(0x4A0488, 1)} modes " + " ".join(raw(at, 1) for at in (0x4B98E8, 0x4B98EC, 0x4B98F0)))

	def poll_sound(self):
		m = self.m
		now = {}
		record = m.u32(VOICES)
		for _ in range(128):
			if not record:
				break
			if m.u32(record + 0x20):
				now[(record, m.u32(record + 0x28))] = (m.u32(record + 0x10), m.u32(record + 8), m.u32(record + 0xC), m.u32(record + 0x1C))
			record = m.u32(record + 0x34)
		events, resources = self.bank_ids()
		for key, (event, emitter, channel, resource) in now.items():
			if key in self.voices:
				continue
			if event not in events:
				events, resources = self.bank_ids(force=True)
			eid = events.get(event)
			name = f"0x{eid:08X}" if eid is not None else f"event@0x{event:08X}"
			self.say("sound", f"play {name} resource {resources.get(resource, f'@0x{resource:08X}')} channel {channel} from {self.node_name(emitter)}")
		for key in self.voices.keys() - now.keys():
			event = self.voices[key][0]
			eid = self.bank_ids()[0].get(event)
			self.say("sound", "end " + (f"0x{eid:08X}" if eid is not None else f"event@0x{event:08X}"))
		self.voices = now

	def poll_music(self):
		m = self.m
		raw = m.read(THEME, 0x44)
		if not raw or len(raw) < 0x44:
			return
		w = struct.unpack("<17I", raw)
		active, theme, repeat, index, prepared_index, asked = w[0], w[5], w[8], w[11], w[14], w[16]
		now = (active, theme, index, prepared_index, repeat, asked)
		if now == self.music_last:
			return
		resources = self.bank_ids()[1]
		if theme and theme not in resources:
			resources = self.bank_ids(force=True)[1]

		def rid(p):
			return resources.get(p, f"@0x{p:08X}") if p else "-"
		line = f"{'playing' if active else 'stopped'} theme {rid(theme)} segment {index} next {prepared_index} repeat {repeat}"
		if asked:
			line += f" asked {rid(asked)}"
		if theme and (self.music_last is None or self.music_last[1] != theme):
			count, entries = m.u32(theme + 0x1C), m.u32(theme + 0x2C)
			segments = [rid(m.u32(entries + 0x18 * k)) for k in range(min(count, 64))] if entries else []
			tail = m.u32(theme + 0x20)
			line += f" | segments {' '.join(segments)}" + (f" tail {rid(m.u32(tail))}" if tail else "")
		self.say("music", line)
		self.music_last = now

	def poll_story(self, so):
		m = self.m
		if self.story_at is None:
			self.story_at = live.story_address(m)
			if self.story_at is None:
				if not self.story_missing:
					self.say("story", "story bits not found yet")
					self.story_missing = True
				return
		bits = live.read_story(m, self.story_at)
		if bits is None:
			self.story_at = None
			return
		if bits == self.story:
			return
		where = position(m, so)
		if self.story is None:
			self.say("story", f"on ({len(bits)}), Rayman at {where}: {' '.join(map(str, sorted(bits)))}")
		else:
			added, removed = sorted(bits - self.story), sorted(self.story - bits)
			self.say("story", (f"+{' +'.join(map(str, added))} " if added else "") + (f"-{' -'.join(map(str, removed))} " if removed else "") + f"| Rayman at {where}")
		self.story = bits

	def poll_rayman(self, so):
		m = self.m
		actor = m.u32(so + 4)
		data = m.u32(actor) if actor else 0
		behaviour, reflex = behaviour_of(m, actor)
		now = (behaviour, reflex, m.u32(data + 4) if data else 0, m.u32(m.u32(actor + 4) + 0x24) if actor else 0)
		if now != self.rayman_last:
			self.say("rayman", f"behaviour {now[0]} reflex {now[1]} state 0x{now[2]:X} custom 0x{now[3]:08X} at {position(m, so)}")
			self.rayman_last = now

	def actor_state(self, so):
		m = self.m
		actor = m.u32(so + 4) if m.u32(so) == 2 else 0
		if not actor:
			return None
		data = m.u32(actor)
		behaviour, reflex = behaviour_of(m, actor)
		standard = m.u32(actor + 4)
		# Standard game +0x29 (bit 1 thinks, bit 2 drawn, bit 0 out of the world) and the parent
		# super object (+0x1C: the active world 0x500FD0, the inactive one 0x500FC4, or a sector).
		return (behaviour, reflex, m.u32(data + 4) if data else 0, m.u32(so + 0x30), m.u32(standard + 0x24), m.u8(standard + 0x29), m.u32(so + 0x1C))

	def list_actors(self):
		m = self.m
		if "actors" not in self.files:
			return
		# The active world's actors in file order, then the ones that start asleep in the inactive
		# world (0x40B620 wakes them later; their changes belong in actors.txt too).
		found = actors_of(m, dynamic_world(m))
		found += [so for so in actors_of(m, m.u32(INACTIVE_WORLD)) if so not in found]
		for i, so in enumerate(found):
			state = self.actor_state(so)
			if state is None:
				continue
			self.actors[so] = (i, state)
			self.say("actors", f"actor {i} so 0x{so:08X} at {position(m, so)}: behaviour {state[0]} state 0x{state[2]:X} flags 0x{state[3]:X} custom 0x{state[4]:08X} standard 0x{state[5]:02X} parent 0x{state[6]:08X}")

	def poll_actors(self):
		m = self.m
		for so, (i, last) in list(self.actors.items()):
			now = self.actor_state(so)
			if now is None or now == last:
				continue
			parts = []
			if now[0] != last[0] or now[1] != last[1]:
				parts.append(f"behaviour {last[0]}->{now[0]} reflex {now[1]}")
			if now[2] != last[2]:
				parts.append(f"state 0x{now[2]:X}")
			if (now[3] ^ last[3]) & 0x2:
				parts.append("hidden" if now[3] & 0x2 else "shown")
			if now[3] != last[3] and not (now[3] ^ last[3]) & 0x2:
				parts.append(f"flags 0x{now[3]:X}")
			if (now[4] ^ last[4]) & 0x2000:
				parts.append("frozen (bit 14)" if now[4] & 0x2000 else "unfrozen (bit 14)")
			if now[4] != last[4]:
				parts.append(f"custom 0x{last[4]:08X}->0x{now[4]:08X}")
			if now[5] != last[5]:
				parts.append(f"standard 0x{last[5]:02X}->0x{now[5]:02X}")
			if now[6] != last[6]:
				parts.append(f"parent 0x{last[6]:08X}->0x{now[6]:08X}")
			self.say("actors", f"actor {i} at {position(m, so)}: " + ", ".join(parts))
			self.actors[so] = (i, now)

	def poll_camera(self, so):
		m = self.m
		cam_actor = m.u32(live.FIX_CAMERA)
		cam_standard = m.u32(cam_actor + 4) if cam_actor else 0
		cam_super = m.u32(cam_standard + 0xC) if cam_standard else 0
		t = m.u32(cam_super + 0x24) if cam_super else 0
		if not t:
			return
		at = m.f32s(t + 4, 3)
		# All three axes (X, Y, Z), so where it looks can be worked out afterwards.
		axes = m.f32s(t + 0x10, 9)
		cam_object = m.u32(cam_actor + 0x10)
		mode = m.u32(cam_object + 0x60) if cam_object else 0
		behaviour, reflex = behaviour_of(m, cam_actor)
		projection = m.u32(live.PROJECTION)
		angles = m.f32s(projection + 0x64, 2) if projection else (0.0, 0.0)
		key = (mode, behaviour, reflex)
		moved = self.camera_last is None or math.dist(at, self.camera_last[1]) > 0.01
		if self.camera_last is None or key != self.camera_last[0] or (moved and self.clock - self.camera_sampled >= 100):
			self.say("camera", f"at {live.fmt(at)} axes {live.fmt(axes)} mode {mode} behaviour {behaviour} reflex {reflex} "
				f"fov {live.fmt(angles)} Rayman at {position(m, so)}")
			self.camera_last = (key, at)
			self.camera_sampled = self.clock

	def poll_generated(self):
		m = self.m
		count = m.u32(live.POOL_COUNT)
		objects = m.u32(live.POOL_SUPER_OBJECTS)
		creators = m.u32(live.POOL_CREATORS)
		if not count or not objects or not creators:
			return
		seen = {}
		for i in range(min(count, 256)):
			creator = m.u32(creators + 4 * i)
			so = objects + 0x48 * i
			actor = m.u32(so + 4)
			if creator and actor and m.u32(actor):
				seen[i] = (creator, m.u32(m.u32(actor) + 4))
		for i, (creator, state) in seen.items():
			if self.generated.get(i) != (creator, state):
				what = "made" if i not in self.generated else "state"
				self.say("generated", f"slot {i} {what} by 0x{creator:08X} state 0x{state:X} at {position(m, objects + 0x48 * i)}")
		for i in self.generated.keys() - seen.keys():
			self.say("generated", f"slot {i} gone")
		self.generated = seen


def main():
	parser = argparse.ArgumentParser(description="Record a playthrough of the running Rayman2.exe (read-only), a file per topic.")
	parser.add_argument("folder", help="where the files go (created if missing; appended to)")
	parser.add_argument("--only", default=",".join(TOPICS), help="topics, comma separated: " + ", ".join(TOPICS))
	parser.add_argument("--process", default="Rayman2.exe")
	parser.add_argument("--vars", default="", help="model:name@offset:kind,... with offsets from `ortool brain` "
		"(kind b byte, f float, i int); model = its behaviour/variable counts as `ortool brain` prints them, "
		"e.g. 3/58:var27@72:f,3/58:var36@151:b")
	args = parser.parse_args()
	watched = {}
	for item in filter(None, args.vars.split(",")):
		actor, rest = item.split(":", 1)
		name, rest = rest.split("@", 1)
		offset, kind = rest.split(":", 1)
		watched.setdefault(actor, []).append((name, int(offset, 0), kind))
	watched = sorted(watched.items())
	topics = [t for t in args.only.split(",") if t in TOPICS]
	if "session" not in topics:
		topics.insert(0, "session")
	os.makedirs(args.folder, exist_ok=True)
	print(f"waiting for {args.process}...", flush=True)
	pid = None
	while not pid:
		pid = live.find_process(args.process)
		if not pid:
			time.sleep(1)
	m = live.game_memory(pid)
	r = recorder(m, args.folder, topics, watched)
	r.say("session", f"recording {', '.join(topics)} from {args.process} (pid {pid})")
	print(f"recording into {args.folder}; Ctrl+C stops", flush=True)
	meter = None
	if "audio" in topics:
		try:
			import r2audio
			meter = r2audio.loudness_meter(r2audio.loudness_log(lambda line: r.say("audio", line)))
			meter.start()
		except ImportError:
			r.say("session", "no audio levels: pip install soundcard")
	last_clock = None
	try:
		while True:
			clock = m.u32(live.CLOCK)
			if clock == last_clock:
				time.sleep(0.002)
				continue
			last_clock = clock
			r.frame(clock)
	except KeyboardInterrupt:
		pass
	finally:
		if meter:
			meter.stop()
			meter.join(timeout=2)  # its last block (50 ms) must land before audio.txt closes
		r.say("session", "stopped")
		r.close()


if __name__ == "__main__":
	main()
