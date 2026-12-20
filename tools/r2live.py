# r2live: watches the real Rayman2.exe while it runs, to compare it with OpenRayman.
#
# It only reads the game's memory (ReadProcessMemory), never writes it. Every game frame it prints
# what changed of Rayman's: behaviour and reflex index, state, script variables, the dynamics base
# block (flags, script speeds, speed, limits, inertia), position and axes. Windows only.
#
#   python tools/r2live.py                     watch until Ctrl+C
#   python tools/r2live.py --vars 22,31,87     also these script variables (indexes as in ortool brain)
#   python tools/r2live.py --log run.txt       write to a file as well
#
# Where things are (Rayman2.exe, GOG):
#   0x500578  Rayman's super object (made with the level's other world pointers, 0x403730)
#   0x5003EC  the game clock (ms), one value per engine frame
#   super object +4 actor, +0x24 global transform (+4 position, +0x10 X, Y, Z axes)
#   actor +0 3D data (+4 current state), +8 dynamics (+0 base block), +0xC brain (+0 mind)
#   mind +0 model (+0 -> behaviours list, +4 -> reflexes list; a list is array, u8 count), +4 intelligence, +8 reflex intelligence,
#   +0xC variable memory (+0 -> declaration: +4 info (0x10 each: offset, type), +0xC u8 count;
#   +8 current buffer); intelligence +8 current behaviour. See docs/formats/scripts.md, dynamics.md.

import argparse
import ctypes
import ctypes.wintypes as wt
import math
import os
import struct
import sys
import time

MAIN_ACTOR = 0x500578
CLOCK = 0x5003EC
FIX_CAMERA = 0x4B7308  # second Fix entry: camera actor (0x403730)
SCREEN_RECTS = 0x4E0F20  # screen rectangles, 0x20 each, written by 0x460530 (kind 120)
SCREEN_SPRITES = 0x4E1638  # screen sprites (0x466530); layout unknown, logged raw
WORLD_DISPLAY = 0x500458  # the world view's display record (cutscene bars, Sol 2026-11-04)
BAR_ACTOR = 0x4B730C  # pointer to Fix actor 6, the bar controller
DISPLAY = 0x5004D4  # the display record: viewport and letterbox (docs/ROADMAP_LOG 2026-11-02)
FIX_ACTORS = 0x4B7300  # u32 count, then the Fix actors (0x403730)
PROJECTION = 0x4A723C  # current renderer projection record (0x4228D0)

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
PROCESS_VM_READ = 0x10
PROCESS_QUERY_INFORMATION = 0x400
TH32CS_SNAPPROCESS = 0x2


class PROCESSENTRY32(ctypes.Structure):
	_fields_ = [("dwSize", wt.DWORD), ("cntUsage", wt.DWORD), ("th32ProcessID", wt.DWORD),
		("th32DefaultHeapID", ctypes.c_size_t), ("th32ModuleID", wt.DWORD), ("cntThreads", wt.DWORD),
		("th32ParentProcessID", wt.DWORD), ("pcPriClassBase", ctypes.c_long), ("dwFlags", wt.DWORD),
		("szExeFile", ctypes.c_char * 260)]


def find_process(name):
	snap = kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)
	entry = PROCESSENTRY32()
	entry.dwSize = ctypes.sizeof(entry)
	found = None
	ok = kernel32.Process32First(snap, ctypes.byref(entry))
	while ok:
		if entry.szExeFile.decode(errors="replace").lower() == name.lower():
			found = entry.th32ProcessID
			break
		ok = kernel32.Process32Next(snap, ctypes.byref(entry))
	kernel32.CloseHandle(snap)
	return found


class game_memory:
	def __init__(self, pid):
		self.handle = kernel32.OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, False, pid)
		if not self.handle:
			raise OSError(f"can't open process {pid} (error {ctypes.get_last_error()})")

	def read(self, address, size):
		buffer = ctypes.create_string_buffer(size)
		done = ctypes.c_size_t()
		if not address or not kernel32.ReadProcessMemory(self.handle, ctypes.c_void_p(address), buffer, size, ctypes.byref(done)):
			return None
		return buffer.raw[:done.value]

	def u32(self, address):
		b = self.read(address, 4)
		return struct.unpack("<I", b)[0] if b and len(b) == 4 else 0

	def u8(self, address):
		b = self.read(address, 1)
		return b[0] if b else 0

	def f32s(self, address, count):
		b = self.read(address, 4 * count)
		return struct.unpack(f"<{count}f", b) if b and len(b) == 4 * count else (float("nan"),) * count


def fmt(values):
	return " ".join(f"{v:.3f}" for v in values)


def list_index(m, list_at, pointer, size):
	# A script list: array pointer, u8 count. Returns the entry's index, or -1.
	array = m.u32(list_at)
	if not array or not pointer or pointer < array:
		return -1
	index, rest = divmod(pointer - array, size)
	return index if rest == 0 and index < m.u8(list_at + 4) else -1


def variable(m, mind, index):
	memory = m.u32(mind + 0xC)
	declaration = m.u32(m.u32(memory))
	if not declaration or index >= m.u8(declaration + 0xC):
		return "-"
	info = m.u32(declaration + 4) + index * 0x10
	at = m.u32(memory + 8) + m.u32(info)
	kind = m.u32(info + 4)
	if kind in (0, 1):
		return str(struct.unpack("<b", m.read(at, 1) or b"\0")[0])
	if kind == 2:
		return str(m.u8(at))
	if kind == 5:
		return str(struct.unpack("<i", m.read(at, 4) or b"\0\0\0\0")[0])
	if kind == 7:
		return f"{m.f32s(at, 1)[0]:.3f}"
	if kind == 11:
		return fmt(m.f32s(at, 3))
	return f"0x{m.u32(at):X} (type {kind})"


def collide_flags(m, material):
	# A game material's collide flags: +0xC collide material, its u16 at +2 (0x42DB30, 0x42DDD0).
	collide = m.u32(material + 0xC) if material and material != 0xCDCDCDCD else 0
	b = m.read(collide + 2, 2) if collide else None
	return struct.unpack("<H", b)[0] if b and len(b) == 2 else 0


def contact_report(m, base):
	# The dynamics contact report (base +0x150): +4 the word scripts read; six 0x28-byte slots from
	# +8: +4 normal, +0x10 point, +0x1C the actor's own zone material, +0x20 the touched surface's
	# (condition 34 reads slot 1's +0x1C, 35 slot 2's; 0x48A4F0).
	s = {}
	report = m.u32(base + 0x150)
	if not report:
		return s
	word = m.u32(report + 4)
	s["contact"] = f"0x{word:X}"
	for slot in range(6):
		entry = report + 8 + slot * 0x28
		own, touched = m.u32(entry + 0x1C), m.u32(entry + 0x20)
		if own or touched:
			s[f"slot{slot}"] = (f"n {fmt(m.f32s(entry + 4, 3))} p {fmt(m.f32s(entry + 0x10, 3))} "
				f"mine 0x{collide_flags(m, own):X} surface 0x{collide_flags(m, touched):X}")
	return s


def active_zones(m, actor):
	# Kind 1's zones (collide set +8, what the physics' sphere cast gathers: 0x494290) and which are
	# on: the set's group list for kind 1 (+0x28: nodes of next, u16 zone index; +8 count) and its
	# states (+0x3C, a byte per zone: 1 on, 0 only if the group names it; 0x40C700).
	s = {}
	collide = m.u32(actor + 0x14)
	if not collide:
		return s
	group = m.u32(collide + 0x28)
	names = []
	count = m.u32(group + 8) if group else 0
	node = m.u32(group) if group else 0
	while node and len(names) < min(count, 32):
		b = m.read(node + 4, 2)
		names.append(str(struct.unpack("<H", b)[0]) if b else "?")
		node = m.u32(node)
	states = m.u32(collide + 0x3C)
	raw = m.read(states, 12) if states else None
	s["zones"] = "group " + (",".join(names) or "-") + " | states " + (" ".join(str(x) for x in raw) if raw else "-")
	return s


# The pool of generated actors (function 66, 0x40BCC0): slot count, super objects (0x48 each), and
# per slot the super object of whoever made it (0 = free). See docs/formats/generated.md. "draw" is the
# super object's draw mask (+0x2C): ANDed with the material flags (0x42A410), its bit 0x40000000 says
# whether the shot is depth-tested.
POOL_COUNT = 0x4A6B18
POOL_SUPER_OBJECTS = 0x4A6B28
POOL_CREATORS = 0x4A6B30


def generated_actors(m):
	s = {}
	count = m.u32(POOL_COUNT)
	objects = m.u32(POOL_SUPER_OBJECTS)
	creators = m.u32(POOL_CREATORS)
	if not count or not objects or not creators:
		return s
	s["pool"] = str(count)
	live = 0
	for i in range(min(count, 256)):
		creator = m.u32(creators + 4 * i)
		so = objects + 0x48 * i
		actor = m.u32(so + 4)
		if not creator or not actor or not m.u32(actor):
			continue
		live += 1
		t = m.u32(so + 0x24)
		mind = m.u32(m.u32(actor + 0xC)) if m.u32(actor + 0xC) else 0
		line = f"by 0x{creator:X} at " + (fmt(m.f32s(t + 4, 3)) if t else "-") + f" state 0x{m.u32(m.u32(actor) + 4):X} draw 0x{m.u32(so + 0x2C):X}"
		# Its part as drawn: 3D data +0x90 lists the parts by channel id (0x14 each, +0 the part's
		# super object; the shot's one channel is id 22). The part's local transform (+0x20) carries
		# the animation's scale in its matrix (+0x34), its +0x38 the opacity (255 opaque).
		parts = m.u32(m.u32(actor) + 0x90)
		part = m.u32(parts + 22 * 0x14) if parts else 0
		pt = m.u32(part + 0x20) if part else 0
		if pt:
			column = m.f32s(pt + 0x34, 3)
			line += f" part scale {math.sqrt(sum(v * v for v in column)):.3f} opacity {m.f32s(part + 0x38, 1)[0]:.0f} frame {m.u32(m.u32(actor) + 0x74) & 0xFFFF}"
		if mind:
			# The shot's timers: var1 its rank among Rayman's shots, var3 bounces left, var16 when it fades.
			line += " var1 " + variable(m, mind, 1) + " var3 " + variable(m, mind, 3) + " var16 " + variable(m, mind, 16)
		s[f"gen{i}"] = line
	s["generated"] = str(live)
	return s


def snapshot(m, variables, contacts=False, zones=False, camera=False, generated=False, parts=False, screen=False):
	s = {}
	super_object = m.u32(MAIN_ACTOR)
	actor = m.u32(super_object + 4) if super_object else 0
	if not actor:
		return s
	s["super"] = f"0x{super_object:X}"
	t = m.u32(super_object + 0x24)
	if t:
		s["at"] = fmt(m.f32s(t + 4, 3))
		s["axes"] = "X " + fmt(m.f32s(t + 0x10, 3)) + " Y " + fmt(m.f32s(t + 0x1C, 3)) + " Z " + fmt(m.f32s(t + 0x28, 3))
	if camera:
		cam_actor = m.u32(FIX_CAMERA)
		cam_standard = m.u32(cam_actor + 4) if cam_actor else 0
		cam_super = m.u32(cam_standard + 0xC) if cam_standard else 0
		cam_transform = m.u32(cam_super + 0x24) if cam_super else 0
		if cam_transform and t:
			cam_pos = m.f32s(cam_transform + 4, 3)
			player_pos = m.f32s(t + 4, 3)
			s["camera_at"] = " ".join(f"{v:.6f}" for v in cam_pos)
			s["camera_distance"] = f"{math.dist(cam_pos, player_pos):.3f}"
			cam_object = m.u32(cam_actor + 0x10) if cam_actor else 0
			if cam_object:
				s["camera_mode"] = str(m.u32(cam_object + 0x60))
		projection = m.u32(PROJECTION)
		if projection:
			# 0x422AB0 computes these angles and the focal factor used by 0x42C8A0.
			s["projection"] = f"kind {m.u32(projection + 8)} angles " + fmt(m.f32s(projection + 0x64, 2)) + " focal " + fmt(m.f32s(projection + 0x74, 1))
		# The display record (0x419A30 passes it to the renderer). Procedures 313/314 write the
		# letterbox size at +0x30/+0x34 and bands at +0x48..+0x54; 0x420660 turns them into the
		# viewport at +0x38..+0x44. Raw words, to see which ones move as a cutscene's bars come in.
		if screen:
			# Two corners (floats), two more words, a float and the last word, per rectangle slot.
			for i in range(16):
				words = [m.u32(SCREEN_RECTS + i * 0x20 + k * 4) for k in range(8)]
				if any(words):
					corners = m.f32s(SCREEN_RECTS + i * 0x20, 4)
					s[f"rect{i}"] = fmt(corners) + " " + " ".join(f"{w:X}" for w in words[4:])
			s["screen_sprites"] = " ".join(f"{m.u32(SCREEN_SPRITES + k * 4):X}" for k in range(64))
		s["display"] = " ".join(str(m.u32(DISPLAY + offset)) for offset in range(0x30, 0x58, 4))
		# The world view's own display record (Sol, 2026-11-04: 0x40AF56 hands 0x500458 to the world
		# render; 0x5004D4 above is the overlay view). Bars: +0x48/+0x4C top/bottom in thousandths,
		# +0x38/+0x3C their pixel rows. Fix actor 6 (pointer at 0x4B730C) animates them: variables
		# 57/58/59 request large/small/withdraw (bytes +0x2E9/+0x2E8/+0x2E7), 60 the amount (+0x160).
		s["world_display"] = " ".join(str(m.u32(WORLD_DISPLAY + offset)) for offset in range(0x30, 0x58, 4))
		bars = m.u32(BAR_ACTOR)
		buffer = 0
		if bars:
			brain = m.u32(bars + 0x0C)
			mind = m.u32(brain) if brain else 0
			memory = m.u32(mind + 0x0C) if mind else 0
			buffer = m.u32(memory + 8) if memory else 0
		if buffer:
			s["bar_controller"] = f"large {m.u8(buffer + 0x2E9)} small {m.u8(buffer + 0x2E8)} out {m.u8(buffer + 0x2E7)} amount " + fmt(m.f32s(buffer + 0x160, 1))
	data = m.u32(actor)
	if data:
		s["state"] = f"0x{m.u32(data + 4):X}"
		if parts:
			s["anim_frame"] = str(m.u32(data + 0x74) & 0xFFFF)
			part_list = m.u32(data + 0x90)
			# The parts list is indexed by channel id (0x14 each); Rayman's go up to 11 (the shot's
			# launch marker), so look a little past that.
			for index in range(16):
				part = m.u32(part_list + index * 0x14) if part_list else 0
				local = m.u32(part + 0x20) if part else 0
				world = m.u32(part + 0x24) if part else 0
				if local and world:
					s[f"part{index}"] = "local " + fmt(m.f32s(local + 4, 3)) + " world " + fmt(m.f32s(world + 4, 3))
	dynamics = m.u32(actor + 8)
	base = m.u32(dynamics) if dynamics else 0
	if base:
		s["flags"] = f"0x{m.u32(base + 8):X} end 0x{m.u32(base + 0xC):X}"
		s["imposed"] = fmt(m.f32s(base + 0x24, 3))
		s["proposed"] = fmt(m.f32s(base + 0x30, 3))
		s["speed"] = fmt(m.f32s(base + 0x3C, 3))
		# The gravity in use (+0x10; Rayman's slide sets it every tick with procedure 263).
		s["gravity"] = fmt(m.f32s(base + 0x10, 1))
		s["inertia"] = fmt(m.f32s(base + 0x154, 3))
		s["limit"] = fmt(m.f32s(base + 0x178, 3))
		# The second inertia (procedure 292's factors, used with end flag 0x20000) and the contact coefficient.
		s["inertia2"] = fmt(m.f32s(base + 0x168, 4))
		if contacts:
			s.update(contact_report(m, base))
	# The movement input globals procedure 346 fills (fields 11..16): the stick vector, the key
	# axes, and the eased length, raw length and turn angle.
	keys = m.u32(0x4B9B74)
	h, v = keys & 0xFFFF, keys >> 16
	s["stick"] = fmt(m.f32s(0x4B9B68, 3)) + f" keys {h - 0x10000 if h & 0x8000 else h} {v - 0x10000 if v & 0x8000 else v} lengths " + fmt(m.f32s(0x4B9B78, 3))
	if zones:
		s.update(active_zones(m, actor))
	if generated:
		s.update(generated_actors(m))
	brain = m.u32(actor + 0xC)
	mind = m.u32(brain) if brain else 0
	if mind:
		model = m.u32(mind)
		normal = m.u32(mind + 4)
		reflex = m.u32(mind + 8)
		s["behaviour"] = str(list_index(m, m.u32(model), m.u32(normal + 8), 0xC)) if normal else "-"
		s["reflex"] = str(list_index(m, m.u32(model + 4), m.u32(reflex + 8), 0xC)) if reflex else "-"
		for v in variables:
			s[f"var{v}"] = variable(m, mind, v)
	return s


def story_array(m, actor):
	"""The actor's variable 42 when it is the story bit array (variable type 21: u8 count of 32-bit
	words at +4, the words from +8), else None."""
	brain = m.u32(actor + 0xC) if actor else 0
	mind = m.u32(brain) if brain else 0
	memory = m.u32(mind + 0xC) if mind else 0
	declaration = m.u32(m.u32(memory)) if memory else 0
	if not declaration or m.u8(declaration + 0xC) <= 42:
		return None
	info = m.u32(declaration + 4) + 42 * 0x10
	if m.u32(info + 4) != 21:
		return None
	at = m.u32(memory + 8) + m.u32(info)
	return at if 36 <= m.u8(at + 4) <= 255 else None


def story_address(m):
	"""Where the story bits live: variable 42 of one actor (Learn_10's node 6, a Fix actor). Fix's
	actors are listed at 0x4B7304 (count at 0x4B7300, filled at 0x403730); failing that the whole
	scene is searched, from Rayman's super object up to the root (+0x1C parent) and down every
	child list (+0x08 first child, +0x14 next)."""
	for i in range(min(m.u32(FIX_ACTORS), 32)):
		at = story_array(m, m.u32(FIX_ACTORS + 4 + 4 * i))
		if at:
			return at
	node = m.u32(MAIN_ACTOR)
	for _ in range(16):
		parent = m.u32(node + 0x1C) if node else 0
		if not parent:
			break
		node = parent
	stack, seen = [node], set()
	while stack and len(seen) < 4096:
		so = stack.pop()
		if not so or so in seen:
			continue
		seen.add(so)
		child = m.u32(so + 0x08)
		while child and child not in seen:
			stack.append(child)
			child = m.u32(child + 0x14)
		at = story_array(m, m.u32(so + 4) if m.u32(so) == 2 else 0)
		if at:
			return at
	return None


def read_story(m, at):
	"""The story bits that are on at `at` (numbered from 1, as the scripts' function 248 counts them),
	or None when the array can't be read (the level is being unloaded)."""
	words = m.u8(at + 4)
	raw = m.read(at + 8, 4 * words) if 36 <= words <= 255 else None
	if not raw or len(raw) != 4 * words:
		return None
	on = set()
	for w, value in enumerate(struct.unpack(f"<{words}I", raw)):
		for b in range(32):
			if value >> b & 1:
				on.add(w * 32 + b + 1)
	return on


def story_bits(m):
	at = story_address(m)
	return read_story(m, at) if at else None


def watch_story(m, say):
	"""Only the story bits, cheap enough for a whole playthrough: the bit array is found once per
	level (when Rayman's super object changes) and then read directly. Each change is logged with the
	game clock and where Rayman stands; which script set it can't be seen from outside, the place
	and moment say it."""
	rayman, at, last, last_clock, missing = None, None, None, None, False
	while True:
		time.sleep(0.005)
		clock = m.u32(CLOCK)
		if clock == last_clock:
			continue
		last_clock = clock
		so = m.u32(MAIN_ACTOR)
		if so != rayman:
			rayman, at = so, None
			say(f"t {clock:>9}: level changed (Rayman's super object 0x{so:08X})")
		if not so:
			continue
		if at is None:
			at = story_address(m)
			if at is None:
				if not missing:
					say(f"t {clock:>9}: story bits not found yet (searching each frame)")
					missing = True
				continue
			missing = False
		bits = read_story(m, at)
		if bits is None:
			at = None
			continue
		if bits == last:
			continue
		t = m.u32(so + 0x24)
		where = fmt(m.f32s(t + 4, 3)) if t else "?"
		if last is None:
			say(f"t {clock:>9}: story bits on ({len(bits)}), Rayman at {where}: {' '.join(str(b) for b in sorted(bits))}")
		else:
			added, removed = sorted(bits - last), sorted(last - bits)
			say(f"t {clock:>9}: story bits" + (f" +{' +'.join(map(str, added))}" if added else "")
				+ (f" -{' -'.join(map(str, removed))}" if removed else "") + f" | Rayman at {where}")
		last = bits


FRAME_COUNTER = 0x5003E4  # advanced with the clock (0x409DD0); standard +0x18 holds it once an actor is updated (0x40A5C0)
DYNAMIC_WORLD = 0x500FD0  # its children are the actors the moving pass (0x40AA10) and the world walk (0x40A7C0) update


def update_order(m, limit=12):
	# The dynamic world's children in list order (first child +8, next sibling +0x14): super object, '*' when its
	# standard block's moving byte (+0x28) is set, its update stamp (+0x18) minus the frame counter (0 = updated this
	# frame, -1 = last frame), and its position. Read between frames, so it shows the order the next frame will use.
	frame = m.u32(FRAME_COUNTER)
	so = m.u32(m.u32(DYNAMIC_WORLD) + 8)
	items = []
	while so and len(items) < limit:
		actor = m.u32(so + 4)
		standard = m.u32(actor + 4) if actor else 0
		moving = "*" if standard and m.u8(standard + 0x28) else ""
		stamp = (m.u32(standard + 0x18) - frame) if standard else 0
		placed = m.u32(so + 0x24)
		at = m.f32s(placed + 4, 3) if placed else (float("nan"),) * 3
		items.append(f"{so:X}{moving}[{stamp:+d}]({at[0]:.0f},{at[1]:.0f},{at[2]:.0f})")
		so = m.u32(so + 0x14)
	return " ".join(items)


def watch_animation_parts(m, animation, say):
	# Every actor of the dynamic world playing this animation (3D data +4 state, state +4 animation reference,
	# u16 index at +0x18): on each new animation frame (3D data +0x74), its parts by channel id (3D data +0x90,
	# 0x14 each, +0 the channel's super object) with the local transform the pose wrote (super object +0x20:
	# type +0, position +4, rotation-and-scale matrix +0x34) and the world transform (+0x24: position, matrix, type). Compare with
	# `ortool anim <level> <animation> <frame>` (local) and ORTOOL_WORLD=1 (actor space). Card 98.
	last = {}
	while True:
		clock = m.u32(CLOCK)
		so = m.u32(m.u32(DYNAMIC_WORLD) + 8)
		while so:
			actor = m.u32(so + 4)
			data = m.u32(actor) if actor else 0
			state = m.u32(data + 4) if data else 0
			reference = m.u32(state + 4) if state else 0
			if reference and (m.u32(reference + 0x18) & 0xFFFF) == animation:
				frame = m.u32(data + 0x74) & 0xFFFF
				if last.get(so) != frame:
					last[so] = frame
					placed = m.u32(so + 0x24)
					at = m.f32s(placed + 4, 3) if placed else (float("nan"),) * 3
					say(f"t {clock:>9}: actor {so:X} at {fmt(at)} animation {animation} frame {frame}")
					parts = m.u32(data + 0x90)
					# Only the actor's own parts (count at +0x94): past them lies other data.
					count = min(m.u32(data + 0x94) & 0xFFFF, 128) if parts else 0
					for index in range(count):
						part = m.u32(parts + index * 0x14) if parts else 0
						local = m.u32(part + 0x20) if part else 0
						world = m.u32(part + 0x24) if part else 0
						if not local or not world:
							continue
						say(f"  channel {index:>3} local {fmt(m.f32s(local + 4, 3))} matrix {fmt(m.f32s(local + 0x34, 9))} world {fmt(m.f32s(world + 4, 3))} world_matrix {fmt(m.f32s(world + 0x34, 9))} type {m.u32(local)}/{m.u32(world)}")
			so = m.u32(so + 0x14)
		while m.u32(CLOCK) == clock:
			time.sleep(0.0005)


def light_list(m, first, count):
	# A sector light list: elements (light, next); a light: +0 on, +8 type, +0x94 colour, +0xA4 send,
	# +0xA5 targets (bit 1 scenery, bit 2 actors), +0xA6 painting (docs/formats/lighting.md).
	out = []
	element = first
	for _ in range(min(count, 64)):
		if not element:
			break
		light = m.u32(element)
		if light:
			colour = m.f32s(light + 0x94, 3)
			out.append(f"{light:X} type {m.u32(light + 8)} on {m.u8(light)} send {m.u8(light + 0xA4)} targets {m.u8(light + 0xA5)} colour {fmt(colour)}")
		element = m.u32(element + 4)
	return out


def light_list_one(m, light):
	# One light, as light_list prints it, plus where it is and how far it reaches.
	colour = m.f32s(light + 0x94, 3)
	return [f"{light:X} type {m.u32(light + 8)} on {m.u8(light)} send {m.u8(light + 0xA4)} targets {m.u8(light + 0xA5)} colour {fmt(colour)} far {m.f32s(light + 0xC, 1)[0]:.3f} near {m.f32s(light + 0x10, 1)[0]:.3f}"]


def watch_sector_lights(m, point, radius, say):
	# Card 244: for every dynamic-world actor within `radius` of `point`, the sector the exe files it
	# under (actor +0x20 -> first word, kept by 0x4128D0) with that sector's box, its static light list
	# (+0x0C first, +0x14 count) and its dynamic light list (+0x18 first, +0x20 count), which
	# 0x44B1B0 / 0x44ADF0 push when the sector's actors are drawn. Printed whenever any of it changes.
	last = {}
	while True:
		clock = m.u32(CLOCK)
		so = m.u32(m.u32(DYNAMIC_WORLD) + 8)
		seen = set()
		while so:
			placed = m.u32(so + 0x24)
			at = m.f32s(placed + 4, 3) if placed else None
			if at and not any(math.isnan(v) for v in at) and math.dist(at, point) <= radius:
				seen.add(so)
				actor = m.u32(so + 4)
				info = m.u32(actor + 0x20) if actor else 0
				sector = m.u32(info) if info else 0
				data = m.u32(sector + 4) if sector else 0
				lines = [f"actor {so:X} at {fmt(at)} sector {sector:X}"]
				if data:
					lines.append(f"  box {fmt(m.f32s(data + 0x60, 3))} .. {fmt(m.f32s(data + 0x6C, 3))} virtual {m.u8(data + 0x7C)} priority {m.u8(data + 0x7F)}")
					for line in light_list(m, m.u32(data + 0x0C), m.u32(data + 0x14)):
						lines.append("  static " + line)
					for line in light_list(m, m.u32(data + 0x18), m.u32(data + 0x20)):
						lines.append("  dynamic " + line)
				# The actor's own light, pushed for it and its child super objects while they are drawn
				# (0x45C450 / 0x45C360 -> 0x416DB0: actor +0x1C holder, +0 on, +0x2C light).
				holder = m.u32(actor + 0x1C) if actor else 0
				if holder:
					own = m.u32(holder + 0x2C)
					lines.append(f"  own holder {holder:X} on {m.u8(holder)} light {own:X} bytes {m.u32(holder):08X} {m.u32(holder + 0x38):08X} {m.u32(holder + 0x3C):08X}")
					if own and m.u8(holder):
						lines.extend("  own " + line for line in light_list_one(m, own))
				text = "\n".join(lines)
				if last.get(so) != text:
					last[so] = text
					say(f"t {clock:>9}: " + text)
			so = m.u32(so + 0x14)
		for gone in [s for s in last if s not in seen]:
			del last[gone]
			say(f"t {clock:>9}: actor {gone:X} left the radius")
		while m.u32(CLOCK) == clock:
			time.sleep(0.002)


def main():
	parser = argparse.ArgumentParser(description="Watch Rayman in the running Rayman2.exe (read-only).")
	parser.add_argument("--sector-lights", help="x,y,z[,radius]: log only the sector and its light lists of every actor near that point (card 244)")
	parser.add_argument("--vars", default="", help="script variable indexes, comma separated")
	parser.add_argument("--log", help="also write the output to this file")
	parser.add_argument("--process", default="Rayman2.exe")
	parser.add_argument("--quiet", default="at,axes,speed,slot0,slot1,slot2,slot3,slot4,slot5", help="fields printed only with another change")
	parser.add_argument("--contacts", action="store_true", help="also the contact report: word and slots with both materials' flags")
	parser.add_argument("--zones", action="store_true", help="also which of Rayman's kind-1 collision zones are switched on")
	parser.add_argument("--screen", action="store_true", help="with --camera: the screen rectangles and screen sprites (the cutscene bars hunt)")
	parser.add_argument("--camera", action="store_true", help="also camera position, distance, mode and renderer projection")
	parser.add_argument("--story", action="store_true", help="also the story bits as they turn on or off (numbered as function 248 counts them)")
	parser.add_argument("--story-only", action="store_true", help="log only the story bits, each change with the clock and Rayman's position (for a whole playthrough)")
	parser.add_argument("--generated", action="store_true", help="also the generated actors (Rayman's shots): slot, maker, position, state, timers")
	parser.add_argument("--animation-parts", type=int, help="log only the parts of every actor playing this animation, each new frame (card 98)")
	parser.add_argument("--parts", action="store_true", help="log animation frame and Rayman's part positions")
	parser.add_argument("--order", action="store_true", help="also the frame counter (0x5003E4) and the dynamic world's actors in update order (0x500FD0): super object, moving byte +0x28 (*), update stamp +0x18 relative to the counter, position")
	args = parser.parse_args()
	variables = [int(v) for v in args.vars.split(",") if v.strip()]
	quiet = set(f for f in args.quiet.split(",") if f)

	pid = find_process(args.process)
	if not pid:
		sys.exit(f"{args.process} isn't running")
	m = game_memory(pid)
	if args.log:
		os.makedirs(os.path.dirname(os.path.abspath(args.log)), exist_ok=True)
	log = open(args.log, "w", encoding="utf-8") if args.log else None

	def say(line):
		print(line, flush=True)
		if log:
			log.write(line + "\n")
			log.flush()

	say(f"watching {args.process} (pid {pid}); Ctrl+C stops")
	if args.sector_lights:
		values = [float(v) for v in args.sector_lights.split(",")]
		try:
			watch_sector_lights(m, tuple(values[:3]), values[3] if len(values) > 3 else 3.0, say)
		except KeyboardInterrupt:
			pass
		finally:
			if log:
				log.close()
		return
	if args.animation_parts is not None:
		try:
			watch_animation_parts(m, args.animation_parts, say)
		except KeyboardInterrupt:
			pass
		finally:
			if log:
				log.close()
		return
	if args.story_only:
		try:
			watch_story(m, say)
		except KeyboardInterrupt:
			pass
		finally:
			if log:
				log.close()
		return
	last_clock = None
	last_story = None
	last = {}
	try:
		while True:
			clock = m.u32(CLOCK)
			if clock == last_clock:
				time.sleep(0.0005)
				continue
			now = snapshot(m, variables, args.contacts, args.zones, args.camera, args.generated, args.parts, args.screen)
			# Average world-space movement between observed game frames, in units per game second.
			# If frames are missed this is their net displacement, not the exact path travelled.
			if args.camera and last_clock is not None and clock > last_clock and "camera_at" in now and "camera_at" in last:
				position = tuple(map(float, now["camera_at"].split()))
				previous = tuple(map(float, last["camera_at"].split()))
				now["camera_speed"] = f"{math.dist(position, previous) * 1000 / (clock - last_clock):.3f}"
			if args.story:
				bits = story_bits(m)
				if bits is not None and bits != last_story:
					if last_story is None:
						say(f"t {clock:>9}: story bits on: {' '.join(str(b) for b in sorted(bits))}")
					else:
						added = sorted(bits - last_story)
						removed = sorted(last_story - bits)
						say(f"t {clock:>9}: story bits" + (f" +{' +'.join(map(str, added))}" if added else "") + (f" -{' -'.join(map(str, removed))}" if removed else ""))
					last_story = bits
			if args.order:
				now["frame"] = str(m.u32(FRAME_COUNTER))
				now["order"] = update_order(m)
			last_clock = clock
			changed = {k: v for k, v in now.items() if last.get(k) != v}
			if any(k not in quiet for k in changed):
				say(f"t {clock:>9}: " + " | ".join(f"{k} {now[k]}" for k in now if k in changed or k in quiet))
			last = now
	except KeyboardInterrupt:
		pass
	finally:
		if log:
			log.close()


if __name__ == "__main__":
	main()
