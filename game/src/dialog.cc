// OpenRayman is free software: you can redistribute it and/or modify it under the terms of the
// GNU General Public License, version 3. See LICENSE_openrayman for the full license.
#include <openrayman/game/dialog.h>
#include <openrayman/game/menu.h>
#include <openrayman/game/screen_text.h>
#include <openrayman/game/interpreter.h>
#include <openrayman/pointer_stream.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <map>
#include <memory>

namespace openrayman::game
{
	dialog_screen_projection project_dialog_screen(float x, float y, float depth)
	{
		// 0x475680 truncates the position, then 0x422940 unprojects with reciprocal depth.
		// The -1 at 0x49C490 makes distance = focal_length * (1 + d) / d. On projection
		// this pulls the anchor towards the centre by 1/(1+d). The viewport scale is
		// 1/3200 (0x420520), and the fixed camera angles are 1.5 and 1.125 (0x4052C0).
		float d = std::trunc(depth) * 0.001f;
		float reciprocal = 1.0f / (1.0f + d);
		return {320 + (std::trunc(x) * 0.64f - 320) * reciprocal,
			240 + (std::trunc(y) * 0.48f - 240) * reciprocal,
			3200 * d * reciprocal,
			2400 * std::tan(0.75f) / std::tan(0.5625f) * d * reciprocal};
	}

	std::optional<int> dialog_glyph_index(std::uint8_t byte, int offset)
	{
		if(byte < 0x20) return std::nullopt;
		int base = byte - ((byte >= 0x61 && byte <= 0x7a) || byte > 0x9f ? 0x40 : 0x20);
		return base + offset;
	}

	dialog_layout layout_dialog(const dialog_text& dialog)
	{
		dialog_layout result;
		float x = 0, y = 0, height = dialog.line_height, width = 0, scale = dialog.default_scale;
		int offset = 0, count = 0, screen_colour = -1;
		bool has_device_glyph = false;
		const auto& text = dialog.prepared;
		struct authored_line
		{
			std::size_t start = 0;
			std::size_t end = 0;
			float y = 0;
			float width = 0;
			float line_height = 0;
			bool blank_before = false;
		};
		std::vector<authored_line> lines;
		lines.push_back({0, 0, 0, 0, height, false});
		for(std::size_t i = 0; i < text.size();)
		{
			if(text[i] == '/')
			{
				auto end = text.find(':', i + 1);
				if(end == std::string::npos || i + 1 >= text.size()) break;
				char code = char(std::tolower(static_cast<unsigned char>(text[i + 1])));
				int n = std::atoi(text.c_str() + i + 2);
				switch(code)
				{
				case 'h': height = n * 0.001f; break;
				case 'w': width = n * 0.001f; break;
				case 'z': scale = n * 0.001f; break;
				case 'o':
					// Ours: /O-1: returns to the text's own tint (the game's strings never use it).
					if(n < 0)
					{
						screen_colour = -1;
						offset = 0;
						break;
					}
					if(dialog.screen && dialog.tint)
					{
						if(n == 0 || n == 200 || n == 400 || n == 600) screen_colour = n;
					}
					// 0x4660B0 uses /O for both the texture-list offset and gradient colour.
					offset = n;
					break;
				case 'c': result.centred = true; break;
				case 'l':
				{
					lines.back().end = result.glyphs.size();
					lines.back().width = x;
					lines.back().line_height = height;
					const bool was_empty = (lines.back().start == lines.back().end);
					result.width = std::max(result.width, x);
					x = 0;
					y += height;
					lines.push_back({result.glyphs.size(), result.glyphs.size(), y, 0, height, was_empty});
					break;
				}
				case 'g':
					if(n >= 0 && n < int(glyph_icon::count))
					{
						const auto icon = glyph_icon(n);
						const float size = scale != 0 ? scale : dialog.scales.empty() ? 1.0f : dialog.scales[std::size_t(count) % dialog.scales.size()];
						float advance = 0;
						if(dialog.screen && dialog.tint)
						{
							const float glyph_h = dialog.z > 0 ? float(screen_slot_metrics(dialog.z).height)
								: (dialog.line_height > 0 ? dialog.line_height : 38.0f);
							advance = slot_glyph_advance(dialog.device, icon, glyph_h) * size;
						}
						else
						{
							advance = dialog_glyph_advance(dialog.device, icon) * size;
						}
						result.glyphs.push_back({-1, 0, x, y, size, advance, count < dialog.revealed, 200,
							dialog.flash_character != 0 && unsigned(count + 1) == dialog.flash_character, icon});
						x += advance;
						has_device_glyph = true;
						++count;
					}
					break;
				}
				i = end + 1;
				continue;
			}
			auto byte = static_cast<std::uint8_t>(text[i++]);
			auto base = dialog.screen && dialog.tint ? screen_slot_glyph_index(byte) : dialog_glyph_index(byte);
			float size = scale != 0 ? scale : dialog.scales.empty() ? 1.0f : dialog.scales[std::size_t(count) % dialog.scales.size()];
			if(base)
			{
				float advance = width != 0 ? width : dialog.widths[std::size_t(*base)];
				result.glyphs.push_back({*base + offset, byte, x, y, size, advance * size, count < dialog.revealed, screen_colour,
					dialog.flash_character != 0 && unsigned(count + 1) == dialog.flash_character});
				x += advance * size;
			}
			++count;
		}
		lines.back().end = result.glyphs.size();
		lines.back().width = x;
		lines.back().line_height = height;
		result.width = std::max(result.width, x);

		// Re-wrap or shrink lines that overflow dialog.max_width because device glyphs are wider
		// than the text they replaced (card #224).
		if(dialog.max_width > 0 && has_device_glyph && result.width > dialog.max_width + 1e-4f)
		{
			const int authored_lines = int(lines.size());
			const int max_lines = dialog.max_lines > 0 ? std::max(dialog.max_lines, authored_lines) : 0;
			const float step_y = dialog.line_height > 0 ? dialog.line_height : 0.45f;
			auto is_space = [](const dialog_glyph& g) { return !g.icon && g.byte == ' '; };

			// Wrap a stream of tokens (preserving blank lines and optional hard breaks) into lines
			// bounded by max_width. Returns the wrapped glyphs and line count, plus whether every
			// single line fits within max_width.
			struct wrap_result
			{
				std::vector<dialog_glyph> glyphs;
				int line_count = 0;
				float max_line_w = 0;
				bool all_fit = true;
			};

			auto try_wrap = [&](bool keep_single_breaks) -> wrap_result {
				wrap_result w;
				w.glyphs.reserve(result.glyphs.size());
				float cur_x = 0;
				float cur_y = 0;
				int line_num = 1;
				bool line_has_content = false;

				auto start_new_line = [&](float dy) {
					w.max_line_w = std::max(w.max_line_w, cur_x);
					if(cur_x > dialog.max_width + 1e-4f) w.all_fit = false;
					cur_x = 0;
					cur_y += dy;
					++line_num;
					line_has_content = false;
				};

				// Collect word tokens across a range of glyphs [start, end)
				auto emit_words = [&](std::size_t start, std::size_t end, float dy, bool need_join_space, const dialog_glyph* join_space_tpl) {
					std::size_t idx = start;
					while(idx < end && is_space(result.glyphs[idx])) ++idx;
					bool prepend_space = need_join_space && line_has_content;
					while(idx < end)
					{
						// Gather leading space (if any) before this word
						const dialog_glyph* sp = nullptr;
						if(prepend_space)
						{
							sp = join_space_tpl;
							prepend_space = false;
						}
						std::size_t wstart = idx;
						while(idx < end && !is_space(result.glyphs[idx])) ++idx;
						std::size_t wend = idx;
						float word_w = 0;
						for(std::size_t k = wstart; k < wend; ++k) word_w += result.glyphs[k].advance;
						const float sp_w = sp ? sp->advance : 0.0f;
						if(line_has_content && cur_x + sp_w + word_w > dialog.max_width + 1e-4f)
						{
							start_new_line(dy);
							sp = nullptr;
						}
						if(sp)
						{
							dialog_glyph g = *sp;
							g.x = cur_x; g.y = cur_y;
							cur_x += g.advance;
							w.glyphs.push_back(g);
						}
						for(std::size_t k = wstart; k < wend; ++k)
						{
							dialog_glyph g = result.glyphs[k];
							g.x = cur_x; g.y = cur_y;
							cur_x += g.advance;
							w.glyphs.push_back(g);
						}
						line_has_content = true;
						// Remember the first space following this word for the next word on this line.
						if(idx < end && is_space(result.glyphs[idx]))
						{
							join_space_tpl = &result.glyphs[idx];
							while(idx < end && is_space(result.glyphs[idx])) ++idx;
							if(idx < end) prepend_space = true;
						}
					}
				};

				// Build a synthetic space template in case reflow joins two lines without a trailing space.
				dialog_glyph synth_space{};
				if(dialog.screen && dialog.tint)
				{
					auto m = screen_slot_metrics(dialog.z > 0 ? dialog.z : 15.0f);
					synth_space.index = 0;
					synth_space.byte = ' ';
					synth_space.scale = 1.0f;
					synth_space.advance = float(m.space);
				}
				else
				{
					synth_space.index = 0;
					synth_space.byte = ' ';
					synth_space.scale = dialog.default_scale != 0 ? dialog.default_scale : 1.0f;
					synth_space.advance = dialog.widths[0] * synth_space.scale;
				}
				synth_space.revealed = true;

				for(std::size_t li = 0; li < lines.size(); ++li)
				{
					const auto& ln = lines[li];
					const float dy = ln.line_height > 0 ? ln.line_height : step_y;
					// A blank line needs both the break entering it and the one leaving it.
					if(li > 0 && (keep_single_breaks || ln.start == ln.end || ln.blank_before))
						start_new_line(dy);
					if(ln.start == ln.end) continue;
					const dialog_glyph* space_tpl = &synth_space;
					for(std::size_t k = ln.start; k < ln.end; ++k)
						if(is_space(result.glyphs[k])) { space_tpl = &result.glyphs[k]; break; }
					emit_words(ln.start, ln.end, dy, li > 0 && !keep_single_breaks && !ln.blank_before, space_tpl);
				}
				w.max_line_w = std::max(w.max_line_w, cur_x);
				if(cur_x > dialog.max_width + 1e-4f) w.all_fit = false;
				w.line_count = line_num;
				return w;
			};

			auto accept_wrap = [&](wrap_result&& w) {
				result.glyphs = std::move(w.glyphs);
				result.width = w.max_line_w;
			};

			// Pass A1: wrap within each authored line (keeps authored /L: breaks when vertical room exists).
			auto a1 = try_wrap(true);
			if(a1.all_fit && (max_lines == 0 || a1.line_count <= max_lines))
			{
				accept_wrap(std::move(a1));
			}
			else
			{
				// Pass A2: reflow words across single /L: breaks (preserving /L:/L: blank lines).
				auto a2 = try_wrap(false);
				if(a2.all_fit && (max_lines == 0 || a2.line_count <= max_lines))
				{
					accept_wrap(std::move(a2));
				}
				else
				{
					// Pass B: page would exceed box line limit — shrink overflowing lines in place so
					// every line stays within max_width without adding extra lines.
					float new_max_w = 0;
					for(const auto& ln : lines)
					{
						if(ln.start == ln.end) continue;
						// Ignore trailing spaces when checking overflow width.
						std::size_t trim_end = ln.end;
						while(trim_end > ln.start && is_space(result.glyphs[trim_end - 1])) --trim_end;
						float line_w = 0;
						for(std::size_t k = ln.start; k < trim_end; ++k) line_w += result.glyphs[k].advance;
						if(line_w > dialog.max_width + 1e-4f)
						{
							const float factor = dialog.max_width / line_w;
							float cur_x = 0;
							for(std::size_t k = ln.start; k < ln.end; ++k)
							{
								auto& g = result.glyphs[k];
								g.scale *= factor;
								g.advance *= factor;
								g.x = cur_x;
								cur_x += g.advance;
							}
							line_w = dialog.max_width;
						}
						new_max_w = std::max(new_max_w, line_w);
					}
					result.width = new_max_w;
				}
			}
		}
		return result;
	}

	void fit_dialog_to_boxes(dialog_text& text, std::span<const particles::screen_rectangle> boxes)
	{
		if(!text.screen) return;
		bool centred = false;
		for(std::size_t i = 0; i + 2 < text.prepared.size(); ++i)
			if(text.prepared[i] == '/' && (text.prepared[i + 1] == 'c' || text.prepared[i + 1] == 'C') && text.prepared[i + 2] == ':')
			{
				centred = true;
				break;
			}
		if(text.tint)
		{
			text.max_width = centred ? 960.0f : std::max(0.0f, 980.0f - text.x);
			const float lh = text.line_height > 0 ? text.line_height : 46.0f;
			text.max_lines = std::max(1, int((980.0f - text.y) / lh));
			return;
		}
		const auto p = project_dialog_screen(text.x, text.y, text.z);
		if(p.unit_x <= 0 || p.unit_y <= 0) return;

		const particles::screen_rectangle* enclosing = nullptr;
		float best_area = 1e30f;
		for(const auto& b : boxes)
		{
			if(b.alpha <= 0) continue;
			if(b.first[0] <= 0.5f && b.second[0] >= 99.5f && b.first[1] <= 0.5f && b.second[1] >= 99.5f) continue;
			const float bx0 = b.first[0] * 6.4f, bx1 = b.second[0] * 6.4f;
			const float by0 = b.first[1] * 4.8f, by1 = b.second[1] * 4.8f;
			if(bx1 <= bx0 || by1 <= by0) continue;
			if(p.x >= bx0 - 12.0f && p.x < bx1 && p.y >= by0 - 12.0f && p.y <= by1 + 12.0f)
			{
				const float area = (bx1 - bx0) * (by1 - by0);
				if(area < best_area) { best_area = area; enclosing = &b; }
			}
		}
		if(enclosing)
		{
			const float bx0 = enclosing->first[0] * 6.4f, bx1 = enclosing->second[0] * 6.4f;
			const float by1 = enclosing->second[1] * 4.8f;
			text.max_width = centred ? std::max(0.0f, (bx1 - bx0 - 12.0f) / p.unit_x)
				: std::max(0.0f, (bx1 - 6.0f - p.x) / p.unit_x);
			const float step_px = std::max(0.1f, text.line_height) * p.unit_y;
			const float half_h = 0.22f * p.unit_y;
			int lines_fit = 1;
			while(p.y + float(lines_fit) * step_px + half_h <= by1 + 2.0f && lines_fit < 32)
				++lines_fit;
			text.max_lines = lines_fit;
		}
		else
		{
			text.max_width = centred ? (624.0f / p.unit_x) : std::max(0.0f, (632.0f - p.x) / p.unit_x);
			text.max_lines = 0;
		}
	}

	namespace
	{
		struct entry
		{
			dialog_text visible;
			std::size_t cursor = 0;
			std::uint32_t last = 0;
			int delay = 0, event = 0;
		};
		struct dialog_state
		{
			dialog_state() { widths.fill(1.0f); }
			dialog_resolver resolver;
			std::map<std::int32_t, std::string> changed;
			std::map<std::uint32_t, entry> actors;
			// Initial value of the placement byte at 0x4A40B4 in Rayman2.exe.
			bool screen = true;
			unsigned language = 0;
			std::array<float, 256> widths;
			std::vector<float> scales;
			float line_height = 2, default_scale = 0;
			// The string each screen text slot shows (procedure 505): the exe's slot keeps a pointer to
			// it, so procedure 507's letters land in the string itself (0x465BE0).
			std::map<std::size_t, value> slot_sources;
			// The text a composed one was made from. Murfy's hints copy each page into the blank text 286
			// (procedure 430, with "/e9:" after it) before showing it; which button a hint's Space means
			// goes by the page's own id (device_glyphs.cc). -1: made from several.
			std::map<std::int32_t, std::int32_t> origins;
		};
		std::map<interpreter*, std::weak_ptr<dialog_state>> systems;

		void argument(call& c, value& v) { c.args = c.vm.eval(c.self, c.args, v); }

		std::optional<std::string> resolve(interpreter& vm, dialog_state& state, const value& v)
		{
			// Script typing caches localized IDs. A language switch must discard those
			// copies, while keeping composed common buffers (save names, numbers, etc.).
			if(state.language != vm.language) {
				std::erase_if(state.changed, [](const auto& item) { return item.first < 20000; });
				state.language = vm.language;
			}
			if(v.type == value_type::id)
			{
				auto it = state.changed.find(v.as_int());
				if(it != state.changed.end()) return it->second;
				return state.resolver ? state.resolver(v.as_int()) : std::nullopt;
			}
			if(v.type != value_type::text || !v.word()) return std::nullopt;
			std::string text;
			auto& m = vm.memory();
			for(std::uint32_t p = v.word(); m.contains(p) && text.size() < 65536; ++p)
			{
				char ch = char(m.u8(p));
				if(!ch) return text;
				text.push_back(ch);
			}
			return std::nullopt;
		}

		void store(interpreter& vm, dialog_state& state, const value& destination, const std::string& text)
		{
			if(destination.type == value_type::id)
			{
				state.changed[destination.as_int()] = text;
				return;
			}
			// The memory API does not expose destination capacity; do not overrun a text buffer.
			auto old = resolve(vm, state, destination);
			if(!old || text.size() > old->size()) return;
			auto bytes = vm.memory().span(destination.word(), text.size() + 1);
			std::copy(text.begin(), text.end(), reinterpret_cast<char*>(bytes.data()));
			bytes[text.size()] = std::byte{};
		}

		// The id a text's words come from: its own, or the page a script composed it from.
		std::int32_t origin_of(const dialog_state& state, const value& v)
		{
			if(v.type != value_type::id) return -1;
			const auto it = state.origins.find(v.as_int());
			return it != state.origins.end() ? it->second : v.as_int();
		}

		// 430 (0x470560): concatenate two resolved strings into the third destination.
		std::uint32_t concatenate(call& c, dialog_state& state)
		{
			value a, b, dest;
			argument(c, a); argument(c, b); argument(c, dest);
			auto left = resolve(c.vm, state, a), right = resolve(c.vm, state, b);
			if(left && right)
			{
				if(dest.type == value_type::id)
				{
					const bool one = (a.type == value_type::id) != (b.type == value_type::id);
					state.origins[dest.as_int()] = !one ? -1 : origin_of(state, a.type == value_type::id ? a : b);
				}
				store(c.vm, state, dest, *left + *right);
			}
			return c.args;
		}

		// 239 (0x469960 case 0xEF): insert a byte before an existing character.
		std::uint32_t insert_character(call& c, dialog_state& state)
		{
			value dest, index; argument(c, dest); argument(c, index);
			auto text = resolve(c.vm, state, dest);
			// Values, not raw words: our scripts can hand over a real where the exe has an integer.
			auto at = std::int16_t(index.as_int());
			if(!text || at < 0 || at >= std::int16_t(text->size()))
				return c.vm.skip(c.args);
			value character; argument(c, character);
			text->insert(text->begin() + at, char(character.as_int()));
			// Through store(), like every other write: a text in the level's memory can't grow past its
			// terminator (the byte after it belongs to something else), so there the insert is dropped.
			store(c.vm, state, dest, *text);
			return c.args;
		}

		// 243 (0x469AC0): format an integer into the resolved text destination.
		std::uint32_t format_integer(call& c, dialog_state& state)
		{
			value dest, number;
			argument(c, dest); argument(c, number);
			store(c.vm, state, dest, std::to_string(number.as_int()));
			return c.args;
		}

		// 158 (0x475680, parser 0x409060): create a generated text actor and advance its cursor.
		std::uint32_t dialog(call& c, value& out, dialog_state& state)
		{
			std::uint32_t actor_node = c.args;
			value actor, model, pos, source, timing;
			argument(c, actor); argument(c, model); argument(c, pos); argument(c, source);
			std::uint32_t timing_node = c.args;
			argument(c, timing);
			out = value::integer(0);
			auto text = resolve(c.vm, state, source);
			if(!text) return c.args;
			// 0x475680: these special strings configure global tables and create no actor.
			if(text->size() >= 3 && (*text)[0] == '/' && (*text)[1] == '-')
			{
				char kind = char(std::tolower(static_cast<unsigned char>((*text)[2])));
				if(kind == 'w' || kind == 'z')
				{
					std::vector<float> values;
					const char* p = text->c_str() + 3;
					while(*p)
					{
						char* end = nullptr;
						long n = std::strtol(p, &end, 10);
						if(end == p) { ++p; continue; }
						values.push_back(float(n) * 0.001f);
						p = end;
					}
					if(kind == 'w') for(std::size_t i = 0; i < values.size() && i < state.widths.size(); ++i) state.widths[i] = values[i];
					else state.scales = std::move(values);
					return c.args;
				}
			}
			std::uint32_t so = actor.type == value_type::super_object ? actor.word() : c.vm.super_object_of(actor.word());
			if(!so || c.vm.removed(so))
			{
				std::uint32_t template_actor = model.type == value_type::super_object ? c.vm.actor_of(model.word()) : model.word();
				so = c.vm.generated().create(c.vm.memory(), template_actor, c.self,
					{pos.component(0), pos.component(1), pos.component(2)}, c.vm.clock());
				if(!so) return c.args;
				c.vm.restore(so);
				c.vm.assign(c.self, actor_node, value::of(value_type::actor, c.vm.actor_of(so)));
				auto& e = state.actors[so];
				e = {};
				e.visible.creator = c.self;
				e.visible.template_actor = template_actor;
				e.visible.widths = state.widths;
				e.visible.scales = state.scales;
				e.visible.line_height = state.line_height;
				e.visible.default_scale = state.default_scale;
				e.visible.screen = state.screen;
				e.visible.x = pos.component(0); e.visible.y = pos.component(1); e.visible.z = pos.component(2);
				e.visible.text_id = origin_of(state, source);
				e.delay = std::max(0, timing.as_int());
				e.last = c.vm.clock() - std::uint32_t(e.delay);
			}
			auto it = state.actors.find(so);
			if(it == state.actors.end()) return c.args;
			auto& e = it->second;
			e.visible.prepared = *text;
			e.visible.text_id = origin_of(state, source);
			e.visible.widths = state.widths;
			e.visible.scales = state.scales;
			e.visible.line_height = state.line_height;
			e.visible.default_scale = state.default_scale;
			if(e.cursor >= text->size()) { out = value::integer(e.event); return c.args; }
			// Inside the delay the cursor waits, except right after an event: then the next control is
			// read at once without restarting the delay (0x475680), so back-to-back cues (a camera cut,
			// then the actors it shows) land on consecutive frames, not a delay apart.
			if(c.vm.clock() - e.last < std::uint32_t(std::max(0, timing.as_int())))
			{
				if(!e.event) return c.args;
			}
			else
			{
				e.last = c.vm.clock();
				if(timing.as_int() != e.delay)
					c.vm.assign(c.self, timing_node, value::integer(e.delay));
			}
			e.event = 0;
			bool timed_control = false;
			do
			{
				while(e.cursor < text->size() && (*text)[e.cursor] == '/')
				{
					auto end = text->find(':', e.cursor + 1);
					if(end == std::string::npos) { e.cursor = text->size(); break; }
					char code = char(std::tolower(static_cast<unsigned char>((*text)[e.cursor + 1])));
					int n = std::atoi(text->c_str() + e.cursor + 2);
					e.cursor = end + 1;
					if(code == 'e')
					{
						e.event = n;
						if(std::getenv("ORTOOL_TEXT"))
							std::printf("dialog clock %u creator 0x%08X id %d event %d cursor %zu\n",
								c.vm.clock(), c.self, source.type == value_type::id ? source.as_int() : -1, n, e.cursor);
						break;
					}
					if(code == 'd' || code == 'p')
					{
						if(code == 'd') e.delay = std::max(0, n);
						c.vm.assign(c.self, timing_node, value::integer(std::max(0, n)));
						timed_control = true;
						break;
					}
					if(code == 'l') e.visible.text.push_back('\n');
				}
				if(e.event || timed_control || e.cursor >= text->size() || (*text)[e.cursor] == '/') break;
				e.visible.text.push_back((*text)[e.cursor++]);
				++e.visible.revealed;
			} while(e.delay == 0);
			out = value::integer(e.event);
			return c.args;
		}
	}

	void register_dialog_handlers(interpreter& vm)
	{
		auto state = std::make_shared<dialog_state>();
		systems[&vm] = state;
		vm.on_function(158, [state](call& c, value& out) { return dialog(c, out, *state); });
		// 443 (0x470270) selects placement for subsequent function 158 calls.
		vm.on_procedure(443, [state](call& c) { value v; argument(c, v); state->screen = v.as_int() != 0; return c.args; });
		// 352 (0x46FD70 / 0x408590): reset the glyph widths and select default
		// line height and size. Negative height or size leaves that default alone.
		vm.on_procedure(352, [state](call& c) {
			value width, height, scale;
			argument(c, width); argument(c, height); argument(c, scale);
			state->widths.fill(width.as_float());
			if(height.as_float() >= 0) state->line_height = height.as_float();
			if(scale.as_float() >= 0) state->default_scale = scale.as_float();
			return c.args;
		});
		vm.on_procedure(430, [state](call& c) { return concatenate(c, *state); });
		vm.on_procedure(239, [state](call& c) { return insert_character(c, *state); });
		vm.on_procedure(243, [state](call& c) { return format_integer(c, *state); });
		// 218 (0x478E10 case 0xDA): the character at an index of a text, counted after its leading
		// /x: codes; 0 outside it. The menu's name entry reads the letter it is changing with it.
		vm.on_function(218, [state](call& c, value& out) {
			value text, index;
			argument(c, text); argument(c, index);
			out = value::integer(0);
			auto s = resolve(c.vm, *state, text);
			if(!s) return c.args;
			std::size_t prefix = 0;
			while(prefix < s->size() && (*s)[prefix] == '/')
			{
				auto end = s->find(':', prefix + 1);
				if(end == std::string::npos) return c.args;
				prefix = end + 1;
			}
			auto at = std::int64_t(prefix) + std::int16_t(index.as_int());
			if(at >= 0 && at < std::int64_t(s->size())) out = value::integer(static_cast<signed char>((*s)[std::size_t(at)]));
			return c.args;
		});
	}

	void remember_text_slot_source(interpreter& vm, std::size_t slot, const value& text)
	{
		auto it = systems.find(&vm);
		if(it != systems.end()) if(auto state = it->second.lock()) state->slot_sources[slot] = text;
	}

	void put_text_slot_source_char(interpreter& vm, std::size_t slot, std::size_t at, char c)
	{
		auto it = systems.find(&vm);
		if(it == systems.end()) return;
		auto state = it->second.lock();
		if(!state) return;
		auto source = state->slot_sources.find(slot);
		if(source == state->slot_sources.end()) return;
		auto text = resolve(vm, *state, source->second);
		if(!text || at >= text->size()) return;
		(*text)[at] = c;
		store(vm, *state, source->second, *text);
	}

	bool has_line_break(std::string_view text)
	{
		return text.find("/l:") != std::string_view::npos || text.find("/L:") != std::string_view::npos;
	}

	dialog_text screen_slot_dialog(const screen_text::slot& slot)
	{
		dialog_text text;
		text.prepared = slot.text;
		text.revealed = int(slot.text.size());
		text.screen = true;
		text.tint = std::array<float, 4>{1, 1, 1, 1};
		text.z = slot.display_size();
		// 0x465DD0 computes one shared advance from the slot size.
		const auto metrics = screen_slot_metrics(text.z);
		text.widths.fill(float(metrics.advance));
		text.widths[0] = float(metrics.space);
		text.line_height = float(metrics.line_height);
		text.default_scale = 1;
		text.x = slot.x;
		text.y = slot.y;
		return text;
	}

	void prepare_dialog_prompts(dialog_text& text, std::span<const particles::screen_rectangle> boxes,
		glyph_device device, unsigned language, bool enabled)
	{
		if(!enabled) return;
		apply_device_glyphs(text, device, language);
		fit_dialog_to_boxes(text, boxes);
	}

	menu_rectangle screen_slot_rectangle(const screen_text::slot& slot, int width, int height,
		glyph_device device, unsigned language, bool use_glyphs)
	{
		if(!slot.used || !slot.alpha || slot.text.empty() || width <= 0 || height <= 0) return {};
		auto text = screen_slot_dialog(slot);
		prepare_dialog_prompts(text, {}, device, language, use_glyphs);
		const auto metrics = screen_slot_metrics(text.z);
		auto layout = layout_dialog(text);
		float left = layout.centred ? (1000 - layout.width) / 2 : slot.x;
		float x0 = 100000, x1 = -100000, y0 = 100000, y1 = -100000;
		const float pulse = slot.wobble ? 7.0f : 0;
		for(const auto& glyph : layout.glyphs) {
			if(!glyph.icon && glyph.byte == ' ') continue;
			x0 = std::min(x0, left + glyph.x); x1 = std::max(x1, left + glyph.x + glyph.advance);
			float y = slot.y + glyph.y + (glyph.icon ? 0.0f : float(screen_slot_punctuation_offset(glyph.byte, metrics.height)));
			y0 = std::min(y0, y - pulse); y1 = std::max(y1, y + metrics.height + pulse);
		}
		if(x1 <= x0 || y1 <= y0) return {};
		float area = std::min(1.0f, (4.0f / 3.0f) * float(height) / float(width));
		return {(0.5f + (x0 / 1000 - 0.5f) * area) * width, y0 * height / 1000,
			(x1 - x0) * area * width / 1000, (y1 - y0) * height / 1000};
	}

	std::optional<menu_hit> hit_test_menu(std::span<const menu_target> targets, float x, float y)
	{
		for(std::size_t i = 0; i < targets.size(); ++i) {
			const auto& r = targets[i].bounds;
			if(r.width > 0 && r.height > 0 && x >= r.x && y >= r.y && x < r.x + r.width && y < r.y + r.height)
				return menu_hit{i, x >= r.x + r.width / 2};
		}
		return std::nullopt;
	}

	namespace {
		int menu_array(interpreter& vm, std::uint32_t owner, int variable, int entry) {
			auto array = vm.get_variable(owner, unsigned(variable)); auto& m = vm.memory();
			if(array.type != value_type::buffer || !m.contains(array.word(),8) || entry < 0 || entry >= m.u8(array.word()+4)) return 0;
			return int(m.u32(array.word() + 8 + unsigned(entry) * 4));
		}
	}
	bool script_menu_entry(interpreter& vm, std::uint32_t owner, int entry, bool pause)
	{
		if(!owner || entry < 0 || entry >= vm.get_variable(owner, pause ? 17 : 21).as_int()) return false;
		if(pause && pause_knowledge_open(vm, owner)) return false;
		int flag = menu_array(vm, owner, pause ? 12 : 14, entry);
		return flag == 2 || flag == 3;
	}
	bool select_script_menu_entry(interpreter& vm, std::uint32_t owner, int entry, bool pause)
	{
		if(!script_menu_entry(vm, owner, entry, pause)) return false;
		const unsigned selection = pause ? 16 : 17;
		int previous = vm.get_variable(owner, selection).as_int();
		if(previous == entry) return false;
		if(previous >= 0 && previous < int(screen_text::slot_count)) {
			vm.screen_text().set_field(std::size_t(previous), 7, menu_array(vm,owner,pause ? 12 : 14,previous) == 3 ? 2.0f : 1.0f);
			vm.screen_text().set_field(std::size_t(previous), 1, 0);
		}
		vm.set_variable(owner, selection, value::integer(entry));
		vm.set_variable(owner, pause ? 46 : 53, value::integer(menu_array(vm,owner,pause ? 13 : 15,entry)));
		vm.set_variable(owner, pause ? 47 : 54, value::integer(menu_array(vm,owner,pause ? 14 : 16,entry)));
		vm.screen_text().set_field(std::size_t(entry), 7, 3);
		vm.screen_text().set_field(std::size_t(entry), 1, 1);
		return true;
	}

	bool menu_name_screen(interpreter& vm, std::uint32_t controller)
	{
		auto& m = vm.memory();
		// Any missing link (not the Menu's controller, or no brain yet) reads as 0 and answers no.
		auto word = [&](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
		auto field = [&](std::uint32_t base, std::uint32_t offset) { return base ? word(base + offset) : 0u; };
		const auto actor = field(controller, 4), brain = field(actor, 0xC), mind = word(brain), model = word(mind);
		if(!model) return false;
		const auto list = word(word(model)), reflexes = word(field(model, 4));
		const auto normal = field(field(mind, 4), 8), reflex = field(field(mind, 8), 8);
		if(!list || !reflexes) return false;
		// Behaviours 7 and 8 are New Game's name screen; 11 is the same screen reached from a failed
		// Load: it writes the stock name and turns on the letter reflex 200 ms before moving on to 8.
		return (normal == list + 7 * 12 || normal == list + 8 * 12 || normal == list + 11 * 12) && reflex == reflexes + 2 * 12;
	}

	void append_menu_name(std::string& draft, std::string_view text, std::size_t limit)
	{
		bool previous_appended = !draft.empty();
		for(std::size_t i = 0; i < text.size(); ++i) {
			const bool adjacent = previous_appended;
			previous_appended = false;
			unsigned char byte = text[i];
			// Every supported non-ASCII character or combining mark is two UTF-8 bytes.
			if((byte == 0xC3 || byte == 0xCC) && i + 1 < text.size()) {
				const unsigned char next = text[i + 1];
				if((next & 0xC0) != 0x80) continue;
				++i;
				if(byte == 0xCC) {
					if(!adjacent) continue;
					std::string_view bases, accents;
					switch(next) {
					case 0x80: bases = "AEIOU"; accents = "\xe0\xe8\xec\xf2\xf9"; break;
					case 0x81: bases = "AEIOU"; accents = "\xe1\xe9\xed\xf3\xfa"; break;
					case 0x83: bases = "NO"; accents = "\xf1\xf5"; break;
					case 0x88: bases = "AOU"; accents = "\xe4\xf6\xfc"; break;
					case 0xA7: bases = "C"; accents = "\xe7"; break;
					}
					if(auto at = bases.find(draft.back()); at != std::string_view::npos) draft.back() = accents[at];
					continue;
				}
				byte = next | 0x40;
				// Capitals (Shift, Caps Lock) as the font's small letters: 0xC0..0xDE but not 0xD7 (the
				// multiplication sign); 0xDF (sharp s) has no capital.
				if(byte >= 0xC0 && byte <= 0xDE && byte != 0xD7) byte += 0x20;
				if(menu_name_accents.find(char(byte)) == std::string_view::npos) continue;
			} else if(byte >= 0x80) {
				continue;
			} else {
				if(byte >= 'a' && byte <= 'z') byte -= 'a' - 'A';
				const bool letter = byte >= 'A' && byte <= 'Z';
				const bool digit = byte >= '0' && byte <= '9';
				if(!letter && !digit && byte != '-' && byte != '\'' && (byte != ' ' || draft.empty())) continue;
			}
			if(draft.size() < limit) {
				draft += char(byte);
				previous_appended = true;
			}
		}
	}

	std::string_view trim_menu_name(std::string_view name)
	{
		const auto first = name.find_first_not_of(' ');
		if(first == std::string_view::npos) return {};
		return name.substr(first, name.find_last_not_of(' ') - first + 1);
	}

	std::string filter_menu_name(std::string_view utf8, std::size_t limit)
	{
		std::string result;
		append_menu_name(result, utf8, limit);
		return std::string(trim_menu_name(result));
	}

	std::string menu_name_utf8(std::string_view name)
	{
		std::string result;
		for(unsigned char byte : name) {
			if(byte >= 0x80) {
				result += char(0xC0 | (byte >> 6));
				byte = 0x80 | (byte & 0x3F);
			}
			result += char(byte);
		}
		return result;
	}

	bool write_menu_name(interpreter& vm, std::uint32_t controller, std::string_view name)
	{
		if(!menu_name_screen(vm, controller) || name.size() > menu_name_limit) return false;
		const int row = vm.get_variable(controller, 17).as_int();
		if(row < 0 || row >= int(screen_text::slot_count)) return false;
		auto it = systems.find(&vm);
		auto state = it == systems.end() ? nullptr : it->second.lock();
		if(!state) return false;
		auto source = state->slot_sources.find(std::size_t(row));
		if(source == state->slot_sources.end() || source->second.type != value_type::id) return false;
		const auto text = "/c:" + std::string(trim_menu_name(name));
		store(vm, *state, source->second, text);
		return vm.screen_text().set_text(std::size_t(row), text);
	}

	void set_dialog_resolver(interpreter& vm, dialog_resolver resolver)
	{
		auto it = systems.find(&vm);
		if(it != systems.end()) if(auto state = it->second.lock()) state->resolver = std::move(resolver);
	}

	std::optional<std::string> resolve_dialog_value(interpreter& vm, const value& v)
	{
		auto it = systems.find(&vm);
		if(it != systems.end()) if(auto state = it->second.lock()) return resolve(vm, *state, v);
		return std::nullopt;
	}

	namespace
	{
		constexpr std::int32_t site_entry_id = 0x16A;

		// The NUL-terminated string a table's entry points at.
		std::optional<std::string> resolve_text(live_memory& memory, std::uint32_t table, std::int32_t index)
		{
			if(!table || !memory.contains(table + std::uint32_t(index) * 4, 4)) return std::nullopt;
			std::uint32_t p = memory.u32(table + std::uint32_t(index) * 4);
			std::string text;
			while(p && memory.contains(p) && text.size() < 65536)
			{
				char c = char(memory.u8(p++));
				if(!c) return text;
				text.push_back(c);
			}
			return std::nullopt;
		}

		// Typos in the game's own text, corrected (docs/IMPROVEMENTS.md). English 390..392 read
		// "Err. The gale can't be Saved/Loaded/Deleted" (user, 2026-11-30).
		std::string fix_text(std::string text)
		{
			if(const auto at = text.find("The gale can't"); at != std::string::npos) text.replace(at + 4, 4, "game");
			return text;
		}
	}

	dialog_resolver make_dialog_resolver(live_memory& memory, const level_files& files, unsigned language)
	{
		// Fix loader 0x402960 reads these roots from its GPT; 0x494C70 selects the table.
		pointer_stream fix(files.fix_gpt, files.fix_gpt_table, files.memory, 0);
		fix.skip_to(0xCB8);
		auto languages = fix.pointer();
		auto shared = fix.pointer();
		std::uint32_t record = languages ? languages->address() + language * 8 : 0;
		std::uint32_t general = memory.contains(record, 8) ? memory.u32(record) : 0;
		std::uint32_t count = memory.contains(record, 8) ? memory.u32(record + 4) >> 16 : 0;
		std::uint32_t common = shared && memory.contains(shared->address(), 4) ? memory.u32(shared->address()) : 0;
		return [&memory, general, common, count](std::int32_t id) -> std::optional<std::string>
		{
			if(id < 0 || (id < 20000 && std::uint32_t(id) >= count)) return std::nullopt;
			// The main menu's "Site Rayman2" entry (id 0x16A, docs/formats/menu.md) names us and our
			// version instead, the way Ray2Fix renames it; it opens the project page (procedure 369).
			// The text's leading format codes (/o200: and the like) are kept.
			if(id == site_entry_id)
			{
				auto text = resolve_text(memory, general, id);
				// Only the site entry ("Site Rayman2" in every language) is renamed.
				if(!text || text->find("Rayman") == std::string::npos) return text;
				std::size_t start = 0;
				while(start < text->size() && (*text)[start] == '/')
				{
					std::size_t colon = text->find(':', start);
					if(colon == std::string::npos) break;
					start = colon + 1;
				}
				return text->substr(0, start) + "OpenRayman " OPENRAYMAN_VERSION;
			}
			std::uint32_t index = id >= 20000 ? std::uint32_t(id - 20000) : std::uint32_t(id);
			std::uint32_t table = id >= 20000 ? common : general;
			if(index > 100000 || !table || !memory.contains(table + index * 4, 4)) return std::nullopt;
			std::uint32_t p = memory.u32(table + index * 4);
			std::string text;
			while(p && memory.contains(p) && text.size() < 65536)
			{
				char c = char(memory.u8(p++));
				if(!c) return fix_text(std::move(text));
				text.push_back(c);
			}
			return std::nullopt;
		};
	}

	void set_dialog_resolver(interpreter& vm, const level_files& files, unsigned language)
	{
		vm.language = static_cast<std::uint8_t>(language);
		std::array<dialog_resolver, 5> resolvers;
		for(unsigned i = 0; i < resolvers.size(); ++i)
			resolvers[i] = make_dialog_resolver(vm.memory(), files, i);
		set_dialog_resolver(vm, [&vm, resolvers = std::move(resolvers)](std::int32_t id) {
			return vm.language < resolvers.size() ? resolvers[vm.language](id) : std::nullopt;
		});
	}

	dialog_page dialog_page_state(interpreter& vm, std::uint32_t creator)
	{
		const auto it = systems.find(&vm);
		const auto state = it == systems.end() ? nullptr : it->second.lock();
		if(!state) return dialog_page::absent;
		bool showing = false;
		for(const auto& [actor, page] : state->actors)
			if(page.visible.creator == creator && !page.visible.text.empty() && !vm.removed(actor))
			{
				if(page.event == 9 && page.cursor >= page.visible.prepared.size()) return dialog_page::ready;
				showing = true;
			}
		return showing ? dialog_page::showing : dialog_page::absent;
	}

	bool dialog_showing(interpreter& vm)
	{
		const auto it = systems.find(&vm);
		const auto state = it == systems.end() ? nullptr : it->second.lock();
		if(!state) return false;
		for(const auto& [actor, page] : state->actors)
			// The whole time a page shows: shoot (button 10) also speeds up the typing, so the pad's A does
			// what B does from the first letter, not only at the blue arrow (user, 2026-11-25).
			if(!page.visible.text.empty() && !vm.removed(actor))
				return true;
		return false;
	}

	bool page_holds_player(interpreter& vm)
	{
		const auto rayman = vm.main_actor();
		return vm.page_waits() || (dialog_showing(vm) && !vm.jump_read_elsewhere() && rayman && vm.get_variable(rayman, 16).as_int() == 0);
	}

	bool page_takes_jump(interpreter& vm)
	{
		return vm.pages_take_jump && !vm.jump_read_elsewhere() && page_holds_player(vm);
	}

	std::uint32_t ridden_jump_action(std::string_view level, std::uint32_t jump)
	{
		constexpr std::string_view hall = "mapmonde";
		return std::ranges::equal(level, hall, [](char x, char y) { return std::tolower(static_cast<unsigned char>(x)) == y; }) ? 0 : jump;
	}

	std::vector<dialog_text> visible_dialogs(interpreter& vm)
	{
		std::vector<dialog_text> result;
		auto it = systems.find(&vm);
		if(it == systems.end()) return result;
		auto state = it->second.lock();
		if(!state) { systems.erase(it); return result; }
		for(auto actor = state->actors.begin(); actor != state->actors.end();)
		{
			if(vm.removed(actor->first)) { actor = state->actors.erase(actor); continue; }
			// Cue strings can contain only controls; they have no characters to draw.
			const std::string& text = actor->second.visible.text;
			if(!text.empty())
			{
				dialog_text shown = actor->second.visible;
				// Draw flag 8 at +0x2C clear = transparent, at the level in +0x38 (0x472450 cases
				// 0xB/0xC). The template's script ramps it (0d/00 +0x5242C in Jail_10).
				std::uint32_t so = actor->first;
				auto& m = vm.memory();
				if(m.contains(so + 0x2C, 0x10) && !(m.u32(so + 0x2C) & 8))
					shown.alpha = std::clamp(m.f32(so + 0x38) / 255.0f, 0.0f, 1.0f);
				if(shown.alpha > 0)
					result.push_back(std::move(shown));
			}
			++actor;
		}
		return result;
	}
}
