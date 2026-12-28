#include <openrayman/game/interpreter.h>
#include <openrayman/game/level_name.h>
#include <openrayman/game/animation_player.h>
#include <openrayman/brain.h>
#include <openrayman/error.h>

#include <bit>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <limits>

namespace openrayman::game
{
	namespace
	{
		namespace super_object_field
		{
			constexpr std::uint32_t type = 0x00, data = 0x04, global_transform = 0x24;
		}
		namespace actor_field
		{
			constexpr std::uint32_t data_3d = 0x00, dynamics = 0x08, brain = 0x0C;
		}
		namespace data_3d_field
		{
			constexpr std::uint32_t brain_period = 0xFE, brain_counter = 0xFF; // u8: think every period+1 frames
			constexpr std::uint32_t frame = 0x100;                            // u16: frames thought so far
			constexpr std::uint32_t shadow_size = 0xD4;                       // 2 floats
		}
		namespace mind_field
		{
			constexpr std::uint32_t model = 0x00, normal = 0x04, reflex = 0x08, variables = 0x0C;
			constexpr std::uint32_t running_normal = 0x10; // u8
		}
		namespace intelligence_field
		{
			constexpr std::uint32_t schedule_at = 0x04, behaviour = 0x08, previous = 0x0C, actions = 0x10;
		}
		namespace behaviour_field
		{
			constexpr std::uint32_t rules = 0x00, schedule = 0x04, rule_count = 0x08;
		}
		// The table of actions in progress: entries, u8 capacity, u8 used, u8 current.
		namespace actions_field
		{
			constexpr std::uint32_t entries = 0x00, capacity = 0x04, used = 0x05, current = 0x06;
		}
		// An action in progress: 0x60 bytes of scratch, then where it is and its signal state.
		namespace action_field
		{
			constexpr std::uint32_t node = 0x60, used = 0x64, script = 0x65, pending = 0x66, signal = 0x67;
			constexpr std::uint32_t size = 0x68, scratch = 0x60;
		}
		// Variable memory: model's declaration (through a pointer), initial buffer, current buffer.
		constexpr std::uint32_t variables_current = 0x08;
		constexpr std::uint32_t declaration_info = 0x04, declaration_count = 0x0C; // u8 count
		constexpr std::uint32_t variable_info_size = 0x10;
		constexpr std::uint32_t node_size = 8;

		bool is_float_math(value& a, value& b)
		{
			// Mixed integer and float arithmetic happens in floats (0x482F10).
			if(a.is_real() || b.is_real())
			{
				a = value::real(a.as_float());
				b = value::real(b.as_float());
				return true;
			}
			return false;
		}
	}

	value value::real(float v)
	{
		return { { std::bit_cast<std::uint32_t>(v), 0, 0 }, value_type::real };
	}

	value value::vector(float x, float y, float z)
	{
		return { { std::bit_cast<std::uint32_t>(x), std::bit_cast<std::uint32_t>(y), std::bit_cast<std::uint32_t>(z) }, value_type::vector };
	}

	float value::as_float() const
	{
		return is_real() ? std::bit_cast<float>(words[0]) : float(std::int32_t(words[0]));
	}

	std::int32_t value::as_int() const
	{
		return is_real() ? std::int32_t(std::bit_cast<float>(words[0])) : std::int32_t(words[0]);
	}

	float value::component(int i) const
	{
		return std::bit_cast<float>(words[std::size_t(i)]);
	}

	void interpreter::set_actors(std::vector<std::uint32_t> actors)
	{
		run_order_source = 0;
		run_order_sector = 0xFFFFFFFF;
		main_actor_carried = main_region_deferred = false;
		run_order.clear();
		m_sector_members.clear();
		m_actor_sectors.clear();
		m_wake_sectors.clear();
		m_actors = std::move(actors);
		// A camera object's current block is empty in the file: the game copies the default block into
		// it when it makes the camera (0x413DB0). It has to happen before any script runs. Water_10's
		// camera controller edits its shot before the first commit (procedure 444), so the override was
		// a copy of the empty block, and the height limits of 0 put the camera above the cave.
		for(std::uint32_t so : m_actors)
		{
			const auto actor = actor_of(so);
			const auto camera = actor && m_memory.contains(actor + 0x10, 4) ? m_memory.u32(actor + 0x10) : 0;
			if(!camera || !m_memory.contains(camera, 0x180))
				continue;
			const auto defaults = m_memory.u32(camera), current = m_memory.u32(camera + 4);
			if(!defaults || !current || defaults == current || !m_memory.contains(defaults, 0x7C) || !m_memory.contains(current, 0x7C))
				continue;
			if(std::ranges::all_of(m_memory.span(current, 0x7C), [](std::byte b) { return b == std::byte{}; }))
				std::memcpy(m_memory.span(current, 0x7C).data(), m_memory.span(defaults, 0x7C).data(), 0x7C);
		}
		// An actor's super object without a bounding volume of its own (+0x34) gets its family's
		// (+0x2C), as the exe hands it on when it sets an actor up (0x40BCC0 via 0x407AA0). Rayman's
		// is empty in the data: function 10 then measured his distances from his feet, not from his
		// family's sphere 1.4 up, and the Learn_31 cave's red Lums he slides under were out of reach.
		for(std::uint32_t so : m_actors)
			inherit_family_bounding_sphere(m_memory, so, actor_of(so));
		inherit_family_bounding_sphere(m_memory, m_main_actor, actor_of(m_main_actor));
		m_supports.clear();
		m_attachments.clear();
		m_sectors.clear();
		std::vector<std::uint32_t> pending = m_actors;
		std::set<std::uint32_t> seen;
		while(!pending.empty())
		{
			std::uint32_t so = pending.back();
			pending.pop_back();
			if(!so || !m_memory.contains(so, 0x24) || !seen.insert(so).second)
				continue;
			if(m_memory.u32(so) == 4)
				m_sectors.push_back(so);
			// First child, next sibling and parent reach the sector tree even though Fix's
			// own scene links may be supplied by the level header instead of its saved memory.
			for(std::uint32_t offset : { 0x08u, 0x14u, 0x1Cu })
				pending.push_back(m_memory.u32(so + offset));
		}
		m_native_checks.clear();
		for(std::uint32_t self : m_actors)
		{
			initialize_native_check(self);
			select_zone_groups(m_memory, actor_of(self));
		}
	}

	bool interpreter::active(std::uint32_t self, bool player) const
	{
		auto actor = actor_of(self);
		auto standard = actor ? m_memory.u32(actor + 4) : 0;
		return standard && !removed(self) && (m_memory.u8(standard + 0x29) & (player ? 2 : 4));
	}

	bool interpreter::screen_object_stacked(std::uint32_t self) const
	{
		return !m_screen.objects.contains(self) && std::ranges::any_of(m_screen_stack,
			[self](const auto& layer) { return layer.objects.contains(self); });
	}

	void interpreter::stack_screen_objects(bool push)
	{
		if(push)
		{
			m_screen_stack.push_back(std::move(m_screen));
			m_screen = {};
		}
		else if(!m_screen_stack.empty())
		{
			// 0x45BA60 leaves the current table alone if no entries were saved.
			if(std::ranges::none_of(m_screen_stack, [](const auto& layer) { return !layer.order.empty(); }))
			{
				m_screen_stack.pop_back();
				return;
			}
			// Drop any remaining menu entries before restoring the saved table.
			while(!m_screen.order.empty()) leave_screen_pass(m_screen.order.back(), false);
			// 0x45BA60 pops saved entries from the end of the stack.
			m_screen = std::move(m_screen_stack.back());
			m_screen_stack.pop_back();
			std::ranges::reverse(m_screen.order);
		}
	}

	screen_object* interpreter::enter_screen_pass(std::uint32_t self)
	{
		if(!self || !m_memory.contains(self + 0x30, 4)) return nullptr;
		if(auto it = m_screen.objects.find(self); it != m_screen.objects.end()) return &it->second;
		const auto flags = m_memory.u32(self + 0x30);
		if(flags & 0x20u) return nullptr; // Already stacked or beyond the table limit.
		m_memory.write<std::uint32_t>(self + 0x30, flags | 0x21u);
		// 0x412810: unlink from its sector's member list.
		if(auto it = m_actor_sectors.find(self); it != m_actor_sectors.end())
			std::erase(m_sector_members[it->second], self);
		if(m_screen.order.size() >= 32) return nullptr;
		m_screen.order.push_back(self);
		return &m_screen.objects[self];
	}

	void interpreter::leave_screen_pass(std::uint32_t self, bool reattach_sector)
	{
		if(!self) return;
		m_screen.objects.erase(self);
		auto& order = m_screen.order;
		if(auto it = std::ranges::find(order, self); it != order.end())
		{
			*it = order.back(); // 0x45B9F0
			order.pop_back();
		}
		for(auto& layer : m_screen_stack)
		{
			layer.objects.erase(self);
			std::erase(layer.order, self);
		}
		if(m_memory.contains(self + 0x30, 4))
		{
			const auto flags = m_memory.u32(self + 0x30);
			if(flags & 0x20u)
				m_memory.write<std::uint32_t>(self + 0x30, flags & ~0x21u);
		}
		// 0x4710C0 case 0x19B: reattach to the main actor's sector (0x42DB20 + 0x412740).
		if(reattach_sector)
		{
			if(const auto owner = actor_sector(m_main_actor))
			{
				if(auto it = m_actor_sectors.find(self); it != m_actor_sectors.end())
					std::erase(m_sector_members[it->second], self);
				auto& members = m_sector_members[owner];
				if(std::ranges::find(members, self) == members.end())
				{
					const auto actor = actor_of(self), standard = actor ? m_memory.u32(actor + 4) : 0;
					if(standard && m_memory.u8(standard + 0x28)) members.insert(members.begin(), self);
					else members.push_back(self);
				}
				remember_sector(self, owner);
			}
		}
	}

	void interpreter::remove(std::uint32_t self, bool mark_removed)
	{
		m_removed.insert(self);
		clear_channel_overrides(self);
		leave_screen_pass(self, false);
		auto actor = actor_of(self);
		auto standard = actor ? m_memory.u32(actor + 4) : 0;
		if(mark_removed && standard)
		{
			auto flags = std::uint8_t((m_memory.u8(standard + 0x29) | 1) & ~4);
			flags = std::uint8_t(m_memory.u32(standard + 0x14) == 5 ? flags & ~2 : flags | 2);
			m_memory.write<std::uint8_t>(standard + 0x29, flags);
		}
	}

	void interpreter::initialize_generated_sector(std::uint32_t self, std::uint32_t creator)
	{
		// 0x40BCC0 starts in the creator's sector when it contains the spawn point;
		// otherwise 0x44BE50 selects a sector from the world.
		auto p = global_placement(m_memory, self);
		if(!p || m_sectors.empty()) return;
		const std::array<float, 3> position{p->m[0][3], p->m[1][3], p->m[2][3]};
		std::uint32_t owner = 0;
		auto found = m_actor_sectors.find(creator);
		if(found != m_actor_sectors.end())
		{
			auto i = std::ranges::find(m_sectors, found->second);
			if(i != m_sectors.end() && m_activation_sectors.sectors[i - m_sectors.begin()].contains(position))
				owner = *i;
		}
		if(!owner)
			if(auto i = m_activation_sectors.follow({}, position, true)) owner = m_sectors[*i];
		if(auto previous = m_actor_sectors.find(self); previous != m_actor_sectors.end())
			std::erase(m_sector_members[previous->second], self);
		remember_sector(self, owner);
		auto actor = actor_of(self);
		auto standard = actor ? m_memory.u32(actor + 4) : 0;
		auto& members = m_sector_members[owner];
		if(standard && m_memory.u8(standard + 0x28)) members.insert(members.begin(), self);
		else members.push_back(self);
	}

	void interpreter::remember_sector(std::uint32_t self, std::uint32_t owner)
	{
		m_actor_sectors[self] = owner;
		const auto actor = actor_of(self), info = actor ? m_memory.u32(actor + 0x20) : 0;
		if(info && m_memory.contains(info, 4)) m_memory.write(info, owner);
	}

	bool interpreter::follow_actor_sector(std::uint32_t self, const vec3& point, bool use_world_fallback)
	{
		if(m_sectors.empty()) return false;
		const auto old = actor_sector(self);
		const auto it = std::ranges::find(m_sectors, old);
		std::optional<std::size_t> current;
		if(it != m_sectors.end()) current = it - m_sectors.begin();
		const auto i = m_activation_sectors.follow(current, point, use_world_fallback);
		const auto owner = i ? m_sectors[*i] : 0;
		if(owner == old) return false;
		std::erase(m_sector_members[old], self);
		auto& members = m_sector_members[owner];
		const auto actor = actor_of(self), standard = actor ? m_memory.u32(actor + 4) : 0;
		if(standard && m_memory.u8(standard + 0x28)) members.insert(members.begin(), self);
		else members.push_back(self);
		remember_sector(self, owner);
		return true;
	}

	void interpreter::sleep_outside_wake_region(std::uint32_t self)
	{
		const auto actor = actor_of(self), standard = actor ? m_memory.u32(actor + 4) : 0;
		if(standard && !(m_memory.u8(standard + 0x29) & 0x50) &&
			std::ranges::find(m_always_wake, self) == m_always_wake.end() &&
			std::ranges::find(m_wake_sectors, actor_sector(self)) == m_wake_sectors.end())
		{
			m_memory.write<std::uint8_t>(standard + 0x29, m_memory.u8(standard + 0x29) & ~4);
			rearm_animation_events(m_memory, actor);
			std::erase(run_order, self);
		}
	}

	bool interpreter::follows_sector_after_update(std::uint32_t self) const
	{
		if(self == m_main_actor) return false;
		const auto actor = actor_of(self);
		if(!actor || m_memory.u32(actor + 0x10)) return false;
		const auto dynamics = m_memory.u32(actor + 8), base = dynamics ? m_memory.u32(dynamics) : 0;
		// Apply the post-move schedule to ordinary basic dynamics.
		return base && m_memory.contains(base + 0xC, 4) && (m_memory.u32(base + 0xC) & 0x206) == 2;
	}

	void interpreter::update_moved_actor_sector(std::uint32_t self)
	{
		if(!follows_sector_after_update(self) || (m_memory.u32(self + 0x30) & 0x20)) return;
		const auto actor = actor_of(self), base = m_memory.u32(m_memory.u32(actor + 8));
		if((m_memory.u32(base + 8) & 2) && m_memory.contains(base + 0x1D8) &&
			m_memory.u8(base + 0x1D8)) return; // 0x40A5C0
		const auto matrix = m_memory.u32(self + 0x24);
		if(!matrix || !m_memory.contains(matrix, 0x58)) return;
		vec3 point{};
		for(std::uint32_t axis = 0; axis < point.size(); ++axis)
			point[axis] = m_memory.f32(matrix + 4 + axis * 4) + 0.2f * m_memory.f32(matrix + 0x28 + axis * 4);
		if(follow_actor_sector(self, point, true)) sleep_outside_wake_region(self);
	}

	void interpreter::update_activation(std::span<const std::uint32_t> actors)
	{
		auto& m = m_memory;
		auto standard_of = [&](std::uint32_t self) { auto a = actor_of(self); return a ? m.u32(a + 4) : 0; };
		auto camera = [&](std::uint32_t self) { auto a = actor_of(self); return a && m.u32(a + 0x10); };
		auto insert = [&](std::vector<std::uint32_t>& list, std::uint32_t self) {
			if(std::ranges::find(list, self) != list.end()) return;
			auto s = standard_of(self);
			if(s && m.u8(s + 0x28)) list.insert(list.begin(), self);
			else list.push_back(self);
		};
		if(!run_order_source)
		{
			if(m_actors.empty()) set_actors({ actors.begin(), actors.end() });
			run_order_source = actors.size();
			// Restore sector file order (the discovery walk reaches these from either end).
			if(!m_sectors.empty())
			{
				auto parent = m.u32(m_sectors.front() + 0x1C);
				std::vector<std::uint32_t> ordered;
				for(auto so = parent ? m.u32(parent + 8) : 0; so && ordered.size() < m_sectors.size(); so = m.u32(so + 0x14))
					if(std::ranges::find(m_sectors, so) != m_sectors.end()) ordered.push_back(so);
				if(ordered.size() == m_sectors.size()) m_sectors = std::move(ordered);
			}
			m_activation_sectors = {};
			auto index_of = [&](std::uint32_t so) -> std::optional<std::size_t> {
				auto i = std::ranges::find(m_sectors, so);
				return i == m_sectors.end() ? std::nullopt : std::optional<std::size_t>(i - m_sectors.begin());
			};
			for(auto so : m_sectors)
			{
				auto d = m.u32(so + 4);
				sector s;
				s.is_virtual = m.u8(d + 0x7C) != 0;
				s.priority = std::int8_t(m.u8(d + 0x7F));
				for(std::uint32_t axis = 0; axis < 3; ++axis)
				{
					s.min[axis] = m.f32(d + 0x60 + axis * 4);
					s.max[axis] = m.f32(d + 0x6C + axis * 4);
				}
				for(auto [offset, list] : { std::pair{0x30u, &s.neighbours}, {0x3Cu, &s.wake_with} })
				{
					auto entry = m.u32(d + offset), count = m.u32(d + offset + 8);
					for(std::uint32_t n = 0; entry && n < count; ++n, entry = m.u32(entry + 4))
						if(auto i = index_of(m.u32(entry))) list->push_back(*i);
				}
				// The rooms drawn with this one (0x44B2E0): a byte at +2 of the entry (2: not drawn), the
				// sector at +4, the next entry at +8, as libopenrayman's lights read them.
				auto drawn = m.u32(d + 0x24);
				for(int guard = 0; drawn && guard < 256 && m.contains(drawn, 0xC); ++guard, drawn = m.u32(drawn + 8))
					if(auto i = index_of(m.u32(drawn + 4)); i && m.u8(drawn + 2) != 2) s.drawn_with.push_back(*i);
				m_activation_sectors.sectors.push_back(std::move(s));
				// The saved actor list preserves wake order, including moving actors at its head.
				auto entry = m.u32(d), count = m.u32(d + 8);
				for(std::uint32_t n = 0; entry && n < count; ++n, entry = m.u32(entry + 4))
				{
					auto self = m.u32(entry);
					if(std::ranges::find(actors, self) != actors.end())
					{
						m_sector_members[so].push_back(self);
						remember_sector(self, so);
					}
				}
			}
			for(auto self : actors)
			{
				// Capture the loaded world placement even for actors whose brain is
				// disabled: their entry reset still restores it (0x418340, mode 4).
				if(!m_start_placements.contains(self))
					if(auto p = global_placement(m, self)) m_start_placements.emplace(self, *p);
				auto s = standard_of(self);
				if(!s) continue;
				if(camera(self)) { insert(run_order, self); m.write<std::uint8_t>(s + 0x29, m.u8(s + 0x29) | 4); }
				if(m_actor_sectors.contains(self)) continue;
				// Fix has no saved level membership. The loader appends its placements; the
				// actors with flag 8 use the fallback sector, whose box is deliberately empty.
				std::uint32_t owner = 0;
				if(!m_sectors.empty())
				{
					if(self != m_main_actor && (m.u32(self + 0x30) & 8)) owner = m_sectors.back();
					else if(auto p = global_placement(m, self))
						if(auto i = m_activation_sectors.follow({}, {p->m[0][3], p->m[1][3], p->m[2][3]})) owner = m_sectors[*i];
				}
				remember_sector(self, owner);
				insert(m_sector_members[owner], self);
			}
		}
		// Initialise new actors and update actors that still follow at the wake pass.
		std::vector<std::uint32_t> live_actors(actors.begin(), actors.end()), changed;
		for(auto self : m_generated.alive()) live_actors.push_back(self);
		for(auto self : live_actors)
		{
			// On tick 0 (before the initial wake pass), saved actors and Fix placements keep their
			// loaded sector membership so initial wake order matches 0x40B620; only main_actor
			// follows immediately (for start/hand-over placements). From tick 1 onward, 0x40A5C0
			// skips sector following only for detached screen-pass actors (so +0x30 mask 0x20,
			// set by procedures 409/410 via 0x45B9B0) and cameras, never mask 8.
			if((self != m_main_actor && (run_order_sector == 0xFFFFFFFF || (m.u32(self + 0x30) & 0x20u))) || camera(self)) continue;
			if(actor_sector(self) && follows_sector_after_update(self)) continue;
			auto p = global_placement(m, self);
			if(p && follow_actor_sector(self, {p->m[0][3], p->m[1][3], p->m[2][3]}, false))
				changed.push_back(self);
		}
		// The exe moves the main actor into his new sector in his own update (0x40A5C0 ->
		// 0x4128D0) and acts on it at the next frame's start (0x40B7B0). A script that carries him
		// (Ly's cutscene in Bast_22 puts him at her side) does so after his update, so the game
		// sees the new region a frame later, when actors moved along with him (her director, its
		// subtitle speaker, node 38) have entered it too and wake there instead of sleeping for
		// good (card #213). So a change a script caused takes effect on the next pass; his own
		// moves keep the immediate change.
		auto sector = m_actor_sectors[m_main_actor];
		if(main_actor_carried && run_order_sector != 0xFFFFFFFF && sector != run_order_sector && !main_region_deferred)
		{
			main_region_deferred = true;
			sector = run_order_sector;
		}
		else
		{
			main_region_deferred = false;
			main_actor_carried = false;
		}
		if(run_order_sector == sector)
		{
			// 0x4128D0: an actor that moves out of the wake region leaves the active
			// world, unless standard mask 0x10/0x40 exempts it from spatial sleeping.
			for(auto self : changed)
				sleep_outside_wake_region(self);
			wake_seen_lums();
			return;
		}
		const bool first = run_order_sector == 0xFFFFFFFF;
		run_order_sector = sector;
		std::erase_if(run_order, [&](auto self) { return !camera(self); });
		std::vector<std::uint32_t> wake_sectors;
		if(m_sectors.empty()) wake_sectors.push_back(0); // isolated VM fixtures have no sector tree
		if(sector)
		{
			wake_sectors.push_back(sector);
			auto i = std::ranges::find(m_sectors, sector) - m_sectors.begin();
			for(auto other : m_activation_sectors.sectors[i].wake_with) wake_sectors.push_back(m_sectors[other]);
		}
		auto fresh = [&](std::uint32_t so) { return first || std::ranges::find(m_wake_sectors, so) == m_wake_sectors.end(); };
		// 0x4128D0 -> 0x4063E0 -> 0x406360: entry into a new wake region resets
		// its eligible residents BEFORE 0x40B620/0x40B4C0 activate them. Shared
		// sectors and initial level activation do not take this path. The reset
		// dispatcher (0x405E50, table 0x49F4D8) calls each actor part with mode 4.
		if(!first)
			for(auto so : wake_sectors)
				if(fresh(so))
					for(auto self : m_sector_members[so])
					{
						auto s = standard_of(self);
						if(!s || m_seen_lums.contains(self)) continue; // awake already, in view: carry on
						auto flags = m.u8(s + 0x29);
						auto type = m.u32(s + 0x14);
						if((flags & 0x10) || ((flags & 1) ? type > 1 : m.u32(s + 0x10) != 0)) continue;
						reset_actor(self);
						// 0x4132A0 mode 4 restores presence for resettable actors;
						// explicitly absent actors and pooled actors keep their flags.
						if(m.u32(s + 8) <= 0xFFFF && !((flags & 1) && !(flags & 2)))
							m.write<std::uint8_t>(s + 0x29, (flags & ~1u) | 2u);
						reset_dynamics(m, actor_of(self));
						reinstall_state_mechanics(m, actor_of(self));
					}
		auto wake = [&](std::uint32_t self, bool new_sector) {
			if(std::ranges::find(live_actors, self) == live_actors.end()) return;
			auto s = standard_of(self);
			if(!s || std::ranges::find(run_order, self) != run_order.end()) return;
			auto flags = m.u8(s + 0x29);
			if(!(flags & 2) || ((flags & 1) && !(new_sector && m.read<std::int32_t>(s + 0x14) < 2))) return;
			insert(run_order, self);
			m_removed.erase(self);
			m.write<std::uint8_t>(s + 0x29, flags | 4);
			if(new_sector) m.write<std::uint32_t>(s + 0x24, m.u32(s + 0x24) | 0x800);
		};
		for(auto so : wake_sectors)
			for(auto self : m_sector_members[so]) wake(self, fresh(so));
		// 0x419BC0's always-wake list (0x50056C from the level GPT), walked in list order by
		// 0x40B620. Includes Fix actors whose shared Fix standard +0x29 does not set bit 0x40
		// (e.g. Rayman and Global in Ski_10). Retain the flag-0x40 scan for synthetic tests
		// constructed without a GPT header.
		for(auto self : m_always_wake) wake(self, first);
		for(auto self : actors)
			if(auto s = standard_of(self); s && (m.u8(s + 0x29) & 0x40)) wake(self, first);
		for(auto self : m_generated.alive())
		{
			auto owner = m_actor_sectors[self];
			wake(self, first || (owner && fresh(owner)));
		}
		// Attached actors travel with an active carrier, even across sector changes.
		for(std::size_t pass = 0; pass < m_attachments.size(); ++pass)
			for(const auto& [child, parent] : m_attachments)
				if(std::ranges::find(run_order, parent.actor) != run_order.end()) wake(child, first);
		// 0x40B620 -> 0x45B990: wake actors in the active (unstacked) screen-object pass.
		for(auto self : m_screen.order) wake(self, first);
		for(auto self : actors)
			if(auto s = standard_of(self); s && std::ranges::find(run_order, self) == run_order.end())
			{
				m.write<std::uint8_t>(s + 0x29, m.u8(s + 0x29) & ~4);
				rearm_animation_events(m, actor_of(self));
			}
		for(auto self : m_generated.alive())
			if(auto s = standard_of(self); s && std::ranges::find(run_order, self) == run_order.end())
			{
				m.write<std::uint8_t>(s + 0x29, m.u8(s + 0x29) & ~4);
				rearm_animation_events(m, actor_of(self));
			}
		m_wake_sectors = std::move(wake_sectors);
		wake_seen_lums();
	}

	bool interpreter::is_plain_lum(std::uint32_t self) const
	{
		// By its script and its family: six behaviours, no reflexes and eleven variables, in the Fix
		// family whose first state plays animation 276. All levels' Lums that fly about share it; the
		// ones scripts hand out (timed, caged, along a chute) have others.
		const auto& m = m_memory;
		auto word = [&](std::uint32_t at) { return at && m.contains(at, 4) ? m.u32(at) : 0u; };
		const std::uint32_t actor = actor_of(self), data = word(actor), family = word(data ? data + 0x14 : 0);
		const std::uint32_t state = word(family ? family + 0x10 : 0), animation = word(state ? state + 4 : 0);
		if(!animation || !m.contains(animation + 0x18, 2) || m.read<std::uint16_t>(animation + 0x18) != 276) return false;
		const std::uint32_t model = word(word(word(actor + 0x0C)));
		if(!model || !m.contains(model, 0x10)) return false;
		const std::uint32_t behaviours = m.u32(model), reflexes = m.u32(model + 4), variables = m.u32(model + 8);
		return behaviours && m.contains(behaviours, 5) && m.u8(behaviours + 4) == 6 &&
			(!reflexes || (m.contains(reflexes, 5) && m.u8(reflexes + 4) == 0)) &&
			variables && m.contains(variables + declaration_count, 1) && m.u8(variables + declaration_count) == 11;
	}

	void interpreter::wake_seen_lums()
	{
		if(!seen_from || !run_far || m_sectors.empty())
		{
			for(auto self : m_seen_lums) sleep_outside_wake_region(self);
			m_seen_lums.clear();
			return;
		}
		auto& m = m_memory;
		m_seen_sector = m_activation_sectors.follow(m_seen_sector, *seen_from);
		std::set<std::uint32_t> seen;
		auto look = [&](std::size_t sector) {
			for(auto self : m_sector_members[m_sectors[sector]])
				if(is_plain_lum(self)) seen.insert(self);
		};
		if(m_seen_sector)
		{
			look(*m_seen_sector);
			for(auto other : m_activation_sectors.sectors[*m_seen_sector].drawn_with) look(other);
		}
		for(auto self : m_seen_lums)
			if(!seen.contains(self)) sleep_outside_wake_region(self);
		std::erase_if(seen, [&](std::uint32_t self) {
			const auto actor = actor_of(self), standard = actor ? m.u32(actor + 4) : 0;
			const auto flags = standard ? m.u8(standard + 0x29) : std::uint8_t(0);
			if(!(flags & 2) || (flags & 1)) return true; // collected, or not there yet
			if(std::ranges::find(run_order, self) != run_order.end()) return false;
			// As on entering its region (update_activation), unless it was awake until now.
			if(!m_seen_lums.contains(self) && !(flags & 0x10) && !m.u32(standard + 0x10))
			{
				reset_actor(self);
				reset_dynamics(m, actor);
				reinstall_state_mechanics(m, actor);
			}
			if(m.u8(standard + 0x28)) run_order.insert(run_order.begin(), self);
			else run_order.push_back(self);
			m.write<std::uint8_t>(standard + 0x29, m.u8(standard + 0x29) | 4);
			m.write<std::uint32_t>(standard + 0x24, m.u32(standard + 0x24) | 0x800);
			return false;
		});
		m_seen_lums = std::move(seen);
	}

	std::uint32_t interpreter::sector_at(const std::array<float, 3>& position) const
	{
		// Same smallest-containing-box / nearest-box rule as level_lights::sector_at. Virtual
		// sectors light scenery only and never own actors (0x412850, 0x44BDC0, 0x44BE50).
		std::uint32_t best = 0;
		float best_distance = 0, best_volume = 0;
		for(std::uint32_t so : m_sectors)
		{
			std::uint32_t data = m_memory.u32(so + 4);
			if(!data || !m_memory.contains(data, 0x7D) || m_memory.u8(data + 0x7C))
				continue;
			float distance = 0, volume = 1;
			for(std::uint32_t axis = 0; axis < 3; axis++)
			{
				float low = m_memory.f32(data + 0x60 + axis * 4);
				float high = m_memory.f32(data + 0x6C + axis * 4);
				float outside = std::max({ low - position[axis], position[axis] - high, 0.0f });
				distance += outside * outside;
				volume *= high - low;
			}
			if(!best || distance < best_distance || (distance == best_distance && volume < best_volume))
				best = so, best_distance = distance, best_volume = volume;
		}
		return best;
	}

	std::vector<std::uint32_t> interpreter::collision_sectors(std::uint32_t self, bool camera_ray) const
	{
		std::vector<std::uint32_t> sectors;
		auto placement = global_placement(m_memory, self);
		if(!placement) return sectors;
		auto owner = m_actor_sectors.find(self);
		auto sector = owner != m_actor_sectors.end() ? owner->second
			: sector_at({ placement->m[0][3], placement->m[1][3], placement->m[2][3] });
		if(!sector) return sectors;
		sectors.push_back(sector);
		auto actor = actor_of(self), set = actor ? m_memory.u32(actor + 0x14) : 0;
		if(!camera_ray && set && (m_memory.u8(set + 0x42) & 0x20)) return sectors; // 0x4179A0: own sector only
		auto data = m_memory.u32(sector + 4);
		auto entry = m_memory.u32(data + 0x30), count = m_memory.u32(data + 0x38);
		// 0x494610: the current sector and its collision list, not the drawn-with list.
		for(std::uint32_t n = 0; entry && n < count; ++n, entry = m_memory.u32(entry + 4))
			sectors.push_back(m_memory.u32(entry));
		return sectors;
	}

	void interpreter::initialize_native_check(std::uint32_t self)
	{
		// 0x404550 runs startup probes for custom bit 25 before variables are restored (0x466A60).
		std::uint32_t actor = actor_of(self);
		std::uint32_t standard = actor ? m_memory.u32(actor + 4) : 0;
		if(!standard || !(m_memory.u32(standard + 0x24) & 0x01000000))
			return;
		m_native_checks.push_back({ self, false });
		std::uint32_t brain = m_memory.u32(actor + actor_field::brain);
		std::uint32_t mind = brain ? m_memory.u32(brain) : 0;
		std::uint32_t variables = mind ? m_memory.u32(mind + mind_field::variables) : 0;
		if(!variables)
			return;
		std::uint32_t declaration = m_memory.u32(m_memory.u32(variables));
		std::uint32_t initial = m_memory.u32(variables + 4);
		if(!initial || m_memory.u8(declaration + declaration_count) < 6)
			return;
		std::uint32_t info = m_memory.u32(declaration + declaration_info);
		auto initial_slot = [&](std::uint32_t index) {
			return variable_slot{ initial + m_memory.u32(info + index * variable_info_size),
				m_memory.u32(info + index * variable_info_size + 4) };
		};
		// Mode 2 (0x467350): arrays 1/3 contain a native probe and its argument, result in var4.
		// These are the copy protection's CD checks (64 actors in 25 levels, all with this layout):
		// the code gets a path (var3) and a table of file functions (0x467130) and measures the disc:
		// the drive type, whether a file can be written or made writable, a file's size or times, each
		// folded into a number the actor's script compares with var2 (equal: passed; else Learn_10's
		// sets actor 6's var63, the pirate flag). The GOG release swaps that table's Windows
		// functions for stubs at 0x448xxx that answer as the CD would (0x448EC4, the drive type,
		// returns 5), so every probe passes there. We don't run the embedded x86; we give each probe
		// the answer it expects, as the GOG release does (docs/formats/scripts.md).
		native_check& check = m_native_checks.back();
		for(std::uint32_t index = 0; index < 6; index++)
			check.types[index] = initial_slot(index).type;
		check.mode = initial_slot(0).type == 5 ? read_variable(initial_slot(0)).as_int() : -1;
		check.expected = initial_slot(2).type == 5 ? read_variable(initial_slot(2)).as_int() : -1;
		if(initial_slot(1).type != 21)
			return;
		check.code_size = m_memory.u8(initial_slot(1).address + 4);
		// Decode the probe's words as 0x467350 does, for `ortool run` to list (the fingerprint tells
		// the kinds apart: 0xB5546264 is the drive-type probe).
		std::uint32_t code = initial_slot(1).address + 8;
		std::uint32_t previous = m_memory.u32(code);
		previous ^= previous | 0x00EC8B55;
		std::uint32_t fingerprint = 2166136261u;
		for(std::uint32_t offset = 0; offset < check.code_size && m_memory.contains(code + offset, 4); offset += 4)
		{
			std::uint32_t encrypted = m_memory.u32(code + offset);
			std::uint32_t decoded = encrypted ^ previous;
			previous = encrypted;
			for(std::uint32_t byte = 0; byte < 4; byte++)
			{
				check.code.push_back(std::uint8_t(decoded >> (8 * byte)));
				if(offset + byte < 47)
					fingerprint = (fingerprint ^ ((decoded >> (8 * byte)) & 0xFF)) * 16777619u;
			}
		}
		check.fingerprint = fingerprint;
		if(initial_slot(0).type != 5 || initial_slot(2).type != 5 || initial_slot(3).type != 21 ||
			initial_slot(4).type != 5 || initial_slot(5).type != 5 || check.mode != 2 ||
			m_memory.u32(initial_slot(1).address) != 5 || check.code_size != 200 ||
			m_memory.u32(initial_slot(3).address) != 5 || m_memory.u8(initial_slot(3).address + 4) != 50)
			return;
		write_variable(initial_slot(4), value::integer(check.expected));
		check.recognised = true;
		// The saved current buffer has stale mode/expected/result values (100/1/0 in Learn_10).
		// Restore the probe's scalar inputs/results where the declaration requests initialization.
		for(std::uint32_t index : { 0u, 2u, 4u, 5u })
		{
			if(m_memory.u32(info + index * variable_info_size + 0x0C))
				write_variable(variable(self, index), read_variable(initial_slot(index)));
		}
	}

	interpreter::interpreter(live_memory& memory, std::uint32_t main_actor)
		: m_memory(memory), m_main_actor(main_actor), m_rayman(main_actor)
	{
		// OPENRAYMAN_FIRST_LOOK=0 restores the game's rule: no step at all while far (card 149).
		if(const char* look = std::getenv("OPENRAYMAN_FIRST_LOOK"); look && std::strcmp(look, "0") == 0)
			first_look = false;
		// How long a game material's animated texture runs: its visual material (+0) lists frames
		// from +0x64 (+0x6C of them; a frame is texture, f32 seconds, next).
		m_particles.set_animation_lengths([&memory](std::uint32_t material) {
			try
			{
				std::uint32_t visual = material ? memory.u32(material) : 0;
				std::uint32_t count = visual ? memory.u32(visual + 0x6C) : 0;
				if(count < 2)
					return 0.0f;
				float length = 0;
				std::uint32_t frame = memory.u32(visual + 0x64);
				for(std::uint32_t i = 0; frame && i < count; i++, frame = memory.u32(frame + 8))
					length += memory.f32(frame + 4);
				return length;
			}
			catch(const std::exception&)
			{
				return 0.0f;
			}
		});
		// The camera settings the exe sets up at 0x4138C0..0x413A06 (offsets from 0x4FF62C).
		auto real = [&](std::size_t at, float f) { std::memcpy(&m_camera.values[at], &f, 4); };
		auto word = [&](std::size_t at, std::uint16_t w) { std::memcpy(&m_camera.values[at], &w, 2); };
		real(0x34, 0.35f); real(0x38, 0.35f); real(0x3C, 0.1f); real(0x40, 0.1f); real(0x44, 0.785398185f); real(0x48, 0.785398185f);
		real(0x4C, 0.4f); real(0x50, 0.4f); real(0x54, 0.005f); real(0x58, 0.01f); real(0x5C, 0.01f);
		real(0x60, 0.785398185f); real(0x64, 0.196349546f); real(0x68, 0.5f); real(0x6C, 0.05f); real(0x70, 5.0f);
		word(0x74, 3); word(0x76, 1); word(0x78, 4); word(0x7A, 20);
		word(0x7C, 60); word(0x7E, 60); // 0x4138B0/0x413983: stationary and blocked-route frame counts
		real(0x80, 3.0f); real(0x84, 10.0f); real(0x88, 1.5f); real(0x8C, 3.0f); real(0x90, 3.0f);
		real(0x94, 0.0f); real(0x98, 4.0f); real(0x9C, 10.0f); real(0xA0, 1.0f); real(0xA4, 0.392699093f);
		real(0xA8, 1.0f); real(0xAC, 1.0f); word(0xB0, 0);
		m_camera.saved = m_camera.values;
	}

	interpreter::node_view interpreter::node(std::uint32_t address) const
	{
		node_view n;
		n.param = m_memory.u32(address);
		n.cache = m_memory.read<std::uint16_t>(address + 4);
		n.indent = m_memory.u8(address + 6);
		n.type = m_memory.u8(address + 7);
		return n;
	}

	std::uint32_t interpreter::skip(std::uint32_t at) const
	{
		std::uint8_t indent = node(at).indent;
		at += node_size;
		while(node(at).indent > indent)
			at += node_size;
		return at;
	}

	std::uint32_t interpreter::actor_of(std::uint32_t super_object) const
	{
		if(!super_object || !m_memory.contains(super_object, 8) || m_memory.u32(super_object + super_object_field::type) != 2)
			return 0;
		return m_memory.u32(super_object + super_object_field::data);
	}

	std::uint32_t interpreter::super_object_of(std::uint32_t actor) const
	{
		// The game keeps a back pointer in the actor's standard game structure (0x4136D0).
		// Scripts can hold stale or not-yet-set references (while handlers are missing): read those
		// as "nobody" instead of failing.
		if(!actor || !m_memory.contains(actor + 0x04, 4))
			return 0;
		std::uint32_t standard = m_memory.u32(actor + 0x04);
		return standard && m_memory.contains(standard + 0x0C, 4) ? m_memory.u32(standard + 0x0C) : 0;
	}

	std::uint32_t interpreter::target(std::uint32_t self, bool allow_override)
	{
		// 0x4825B0: an "actor: ..." operator before this call names someone else.
		if(m_acting)
		{
			if(!allow_override)
				return self;
			std::uint32_t other = m_acting;
			m_acting = 0;
			return other;
		}
		return self;
	}

	bool interpreter::running_normal(std::uint32_t self) const
	{
		std::uint32_t mind = m_memory.u32(m_memory.u32(actor_of(self) + actor_field::brain));
		return m_memory.u8(mind + mind_field::running_normal) != 0;
	}

	void interpreter::note_missing(const char* kind, std::uint32_t index)
	{
		missing[{ kind, index }]++;
		missing_by_actor[m_running][{ kind, index }]++;
	}

	// --- Evaluation ----------------------------------------------------------------------------

	std::uint32_t interpreter::eval(std::uint32_t self, std::uint32_t at, value& out)
	{
		m_last_node = at;
		node_view n = node(at);
		std::uint32_t next = at + node_size;
		switch(n.type)
		{
		case std::uint8_t(node_type::keyword):
			return keyword(self, at, out);
		case std::uint8_t(node_type::condition):
		{
			bool result = false;
			auto h = m_conditions.find(n.param);
			call c{ *this, self, next, n.param };
			if(h == m_conditions.end())
			{
				note_missing("condition", n.param);
				next = skip(at);
			}
			else
				next = h->second(c, result);
			out = value::integer(result ? 1 : 0);
			return next;
		}
		case std::uint8_t(node_type::operator_):
			return operation(self, at, out);
		case std::uint8_t(node_type::function):
		{
			auto h = m_functions.find(n.param);
			call c{ *this, self, next, n.param };
			out = value::integer(0);
			if(h == m_functions.end())
			{
				note_missing("function", n.param);
				return skip(at);
			}
			return h->second(c, out);
		}
		case std::uint8_t(node_type::procedure):
		{
			auto h = m_procedures.find(n.param);
			call c{ *this, self, next, n.param };
			m_procedure_flags = 0;
			if(h == m_procedures.end())
			{
				note_missing("procedure", n.param);
				next = skip(at);
			}
			else
				next = h->second(c);
			out = value::of(value_type::nothing, m_procedure_flags & ~flow::done);
			return next;
		}
		case std::uint8_t(node_type::meta_action):
			return meta_action(self, at, out);
		case 6: case 7:
			out = value::of(value_type::nothing, 0);
			return next;
		case std::uint8_t(node_type::end):
			out = value::of(value_type::nothing, flow::end);
			return at;
		case std::uint8_t(node_type::field):
		{
			std::uint32_t actor = actor_of(self);
			switch(n.param)
			{
			case 0:
			{
				std::uint32_t t = m_memory.u32(self + super_object_field::global_transform);
				out = value::vector(m_memory.f32(t + 4), m_memory.f32(t + 8), m_memory.f32(t + 12));
				break;
			}
			case 1:
			{
				// 0x48CF30: where the actor's -Y points (its global transform applied to (0, -1, 0),
				// less its position), as a unit vector. The pause menu turns its swirl with it.
				std::uint32_t t = m_memory.u32(self + super_object_field::global_transform);
				float v[3] = { 0, -1, 0 };
				if(t && m_memory.contains(t, 0x58) && m_memory.u32(t) >= 3)
					for(int i = 0; i < 3; i++)
						v[i] = -m_memory.f32(t + 0x40 + std::uint32_t(i) * 4);
				float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
				if(l > 1e-9f)
					for(float& f : v)
						f /= l;
				out = value::vector(v[0], v[1], v[2]);
				break;
			}
			case 7: case 8:
			{
				std::uint32_t mind = m_memory.u32(m_memory.u32(actor + actor_field::brain));
				std::uint32_t intelligence = m_memory.u32(mind + (n.param == 7 ? mind_field::normal : mind_field::reflex));
				out = value::of(value_type::behaviour, intelligence ? m_memory.u32(intelligence + intelligence_field::previous) : 0);
				break;
			}
			case 2: case 3:
			{
				// The actor's speed (dynamics +0x3C), or its length (0x48D000, 0x48D060).
				std::uint32_t dynamics = actor ? m_memory.u32(actor + actor_field::dynamics) : 0;
				std::uint32_t base = dynamics ? m_memory.u32(dynamics) : 0;
				float v[3] = {};
				if(base && m_memory.contains(base + 0x3C, 12))
					for(int i = 0; i < 3; i++)
						v[i] = m_memory.f32(base + 0x3C + i * 4);
				if(n.param == 2)
					out = value::vector(v[0], v[1], v[2]);
				else
					out = value::real(std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
				break;
			}
			case 9: case 10:
				out = value::real(m_memory.f32(m_memory.u32(actor) + data_3d_field::shadow_size + (n.param - 9) * 4));
				break;
			case 11: out = value::vector(movement.vector[0], movement.vector[1], movement.vector[2]); break;
			case 12: out = value::integer(movement.short_a); break;
			case 13: out = value::integer(movement.short_b); break;
			case 14: out = value::real(movement.real_a); break;
			case 15: out = value::real(movement.real_b); break;
			case 16: out = value::real(movement.real_c); break;
			case 17: out = value::integer(movement.integer); break;
			default:
				note_missing("field", n.param);
				out = value::integer(0);
				break;
			}
			return next;
		}
		case std::uint8_t(node_type::variable_10):
		case std::uint8_t(node_type::variable):
			out = read_variable(variable(self, n.param));
			return next;
		case std::uint8_t(node_type::integer): out = value::integer(std::int32_t(n.param)); return next;
		case std::uint8_t(node_type::real): out = value::of(value_type::real, n.param); return next;
		case std::uint8_t(node_type::input): out = value::of(value_type::input, n.param); return next;
		case std::uint8_t(node_type::constant_vector):
			out = value::vector(m_memory.f32(n.param), m_memory.f32(n.param + 4), m_memory.f32(n.param + 8));
			return next;
		case std::uint8_t(node_type::vector):
		{
			value x, y, z;
			next = eval(self, next, x);
			next = eval(self, next, y);
			next = eval(self, next, z);
			out = value::vector(x.as_float(), y.as_float(), z.as_float());
			return next;
		}
		case std::uint8_t(node_type::mask): out = value::of(value_type::mask, n.param & 0xFFFF); return next;
		case std::uint8_t(node_type::small_id): case 29: out = value::of(0x16, n.param); return next;
		case 19: out = value::of(0x17, n.param); return next;
		case std::uint8_t(node_type::text): out = value::of(value_type::text, n.param); return next;
		case 21: out = value::of(0x1C, n.param); return next;
		case std::uint8_t(node_type::family): out = value::of(value_type::family, n.param); return next;
		case std::uint8_t(node_type::actor): out = value::of(value_type::actor, n.param); return next;
		case std::uint8_t(node_type::state): out = value::of(value_type::state, n.param); return next;
		case std::uint8_t(node_type::super_object): out = value::of(value_type::super_object, n.param); return next;
		case std::uint8_t(node_type::waypoint): out = value::of(value_type::waypoint, n.param); return next;
		case std::uint8_t(node_type::id_27): out = value::of(value_type::id, n.param); return next;
		case std::uint8_t(node_type::behaviour): out = value::of(value_type::behaviour, n.param); return next;
		case std::uint8_t(node_type::sound_event): out = value::of(0x21, n.param); return next;
		case std::uint8_t(node_type::reference_31): out = value::of(0x1D, n.param); return next;
		case std::uint8_t(node_type::game_material): out = value::of(0x26, n.param); return next;
		case 33: out = value::of(0x25, n.param); return next;
		case 34: out = value::of(0x27, n.param); return next;
		case std::uint8_t(node_type::model): out = value::of(value_type::model, n.param); return next;
		case std::uint8_t(node_type::reference_36): out = value::of(0x2A, n.param); return next;
		case std::uint8_t(node_type::flags_37): out = value::of(0x2B, n.param); return next;
		case std::uint8_t(node_type::reference_38): out = value::of(0x2C, n.param); return next;
		case std::uint8_t(node_type::subroutine): return subroutine(self, at, out);
		case std::uint8_t(node_type::ignored): return next;
		default:
			throw format_error(std::format("script node at 0x{:08X} has unknown type {}", at, n.type));
		}
	}

	// --- Keywords (0x4A5E80) -------------------------------------------------------------------

	std::uint32_t interpreter::keyword(std::uint32_t self, std::uint32_t at, value& out)
	{
		node_view n = node(at);
		std::uint32_t next = at + node_size;
		out = value::of(value_type::nothing, 0);
		// The node after a block: the next one at this indent or shallower. The exe caches the
		// distance in the node (+4); the result is the same.
		auto after_block = [&](std::uint32_t from) { return skip(from); };
		switch(n.param)
		{
		case 0: case 1: case 2: case 3: case 4: case 5:
		{
			// if / if not / if checked every 2, 4, 8, 16 frames (0x489250).
			static constexpr std::uint8_t masks[] = { 0, 0, 1, 3, 7, 15 };
			bool truth = false;
			if(n.param >= 2 && (m_frame & masks[n.param]) != 0)
			{
				// Not this frame: like a false condition.
				next = skip(at);
			}
			else
			{
				value condition;
				next = eval(self, next, condition);
				truth = condition.word() != 0;
				if(n.param == 1)
					truth = !truth;
			}
			if(!truth)
			{
				// Skip the "then" block that follows, landing on "else" if there is one.
				node_view then = node(next);
				if(then.type != std::uint8_t(node_type::end))
				{
					if(then.type == std::uint8_t(node_type::keyword) && then.param == 8 && then.indent == n.indent)
						next = after_block(next);
				}
				node_view after = node(next);
				if(after.indent == n.indent && after.type == std::uint8_t(node_type::keyword) && after.param == 9)
					next += node_size; // into the else block
			}
			out = value::of(value_type::nothing, 0);
			return next;
		}
		case 6: case 7:
			// The statements one indent deeper run unless a global switch is on; both are off in the
			// release game (0x4A66BC, 0x4B9C34), so they always run.
			return next;
		case 8:
			// then: run the block (0x489150).
			return block(self, next, out);
		case 9:
			// else, reached after a "then" ran: skip the else block (0x489170).
			return after_block(at);
		case 10:
		{
			// jump by a computed number of nodes (0x489340).
			value distance;
			std::uint32_t after = eval(self, next, distance);
			std::int32_t d = distance.as_int();
			out = value::of(value_type::nothing, 0);
			return d ? after + std::uint32_t(d) * node_size : after;
		}
		case 11: out = value::of(value_type::actor, actor_of(self)); return next;
		case 12: out = value::of(value_type::actor, actor_of(m_main_actor)); return next;
		case 13: out = value::of(value_type::actor, 0); return next;
		case 14: out = value::of(value_type::super_object, 0); return next;
		case 15: out = value::of(value_type::waypoint, 0); return next;
		case 16: out = value::of(value_type::id, 0xFFFFFFFF); return next;
		case 17: out = value::of(0x2B, 0); return next;
		case 18: out = value::of(0x2C, 0); return next;
		case 19: out = value::of(value_type::state, 0); return next;
		default:
			throw format_error(std::format("unknown keyword {}", n.param));
		}
	}

	// --- Variables -----------------------------------------------------------------------------

	interpreter::variable_slot interpreter::variable(std::uint32_t self, std::uint32_t index) const
	{
		// An actor without a brain (or none at all) has no variables: address 0 reads as 0.
		std::uint32_t actor = actor_of(self);
		std::uint32_t brain = actor ? m_memory.u32(actor + actor_field::brain) : 0;
		std::uint32_t mind = brain && m_memory.contains(brain, 4) ? m_memory.u32(brain) : 0;
		if(!mind)
			return {};
		std::uint32_t variables = m_memory.u32(mind + mind_field::variables);
		std::uint32_t declaration = m_memory.u32(m_memory.u32(variables));
		// A variable the actor doesn't declare has no slot: reading past the declaration would land
		// in another actor's memory (story bits are set by trying each Fix actor's variable 42).
		if((index & 0xFF) >= m_memory.u8(declaration + declaration_count))
			return {};
		std::uint32_t info = m_memory.u32(declaration + declaration_info) + (index & 0xFF) * variable_info_size;
		return { m_memory.u32(variables + variables_current) + m_memory.u32(info), m_memory.u32(info + 4) };
	}

	value interpreter::read_variable(const variable_slot& s) const
	{
		std::uint32_t a = s.address;
		if(!a)
			return value::integer(0);
		switch(s.type)
		{
		case 0: case 1: return value::integer(std::int8_t(m_memory.u8(a)));
		case 2: return value::integer(m_memory.u8(a));
		case 3: return value::integer(m_memory.read<std::int16_t>(a));
		case 4: return value::integer(m_memory.read<std::uint16_t>(a));
		case 5: case 6: return value::integer(std::int32_t(m_memory.u32(a)));
		case 7: return value::real(m_memory.f32(a));
		case 8: return value::of(value_type::waypoint, m_memory.u32(a));
		// 0x481350: actor variables store a super object, but evaluate to its actor.
		case 9: return value::of(value_type::actor, actor_of(m_memory.u32(a)));
		case 10: return value::of(value_type::buffer, a);
		case 11: return value::vector(m_memory.f32(a), m_memory.f32(a + 4), m_memory.f32(a + 8));
		case 12: return value::of(value_type::behaviour, m_memory.u32(a));
		case 13: return value::of(value_type::state, m_memory.u32(a));
		case 14: return value::of(value_type::id, m_memory.u32(a));
		case 15: return value::of(0x26, m_memory.u32(a));
		case 16: return value::of(0x2B, m_memory.u32(a));
		case 17: return value::of(0x2C, m_memory.u32(a));
		case 24: return value::of(value_type::super_object, m_memory.u32(a));
		default: return value::of(value_type::buffer, a); // arrays: their address
		}
	}

	void interpreter::write_variable(const variable_slot& s, const value& v)
	{
		std::uint32_t a = s.address;
		if(!a)
			return;
		switch(s.type)
		{
		case 0: case 1: case 2: m_memory.write<std::uint8_t>(a, std::uint8_t(v.as_int())); break;
		case 3: case 4: m_memory.write<std::uint16_t>(a, std::uint16_t(v.as_int())); break;
		case 5: case 6: m_memory.write<std::int32_t>(a, v.as_int()); break;
		case 7: m_memory.write<float>(a, v.as_float()); break;
		// 0x481680: store the actor's super object, the inverse of the type-9 getter.
		case 9:
			m_memory.write<std::uint32_t>(a, v.type == value_type::super_object ? v.word() : super_object_of(v.word()));
			break;
		case 11:
			for(int i = 0; i < 3; i++)
				m_memory.write<float>(a + std::uint32_t(i) * 4, v.component(i));
			break;
		case 8: case 12: case 13: case 14: case 15: case 16: case 17: case 24:
			m_memory.write<std::uint32_t>(a, v.word());
			break;
		default:
			break; // whole arrays aren't assigned
		}
	}

	// --- Operators (0x4A6398) ------------------------------------------------------------------

	std::uint32_t interpreter::operation(std::uint32_t self, std::uint32_t at, value& out)
	{
		node_view n = node(at);
		std::uint32_t next = at + node_size;
		switch(n.param)
		{
		case 0: case 1: case 2: case 3: case 16: case 17: case 18: case 19:
		{
			value a, b;
			next = eval(self, next, a);
			next = eval(self, next, b);
			int op = int(n.param % 16);
			if(a.type == value_type::vector)
			{
				float s = b.type == value_type::vector ? 0 : b.as_float();
				std::array<float, 3> r{};
				for(int i = 0; i < 3; i++)
				{
					float x = a.component(i), y = b.type == value_type::vector ? b.component(i) : s;
					r[std::size_t(i)] = op == 0 ? x + y : op == 1 ? x - y : op == 2 ? x * y : (y != 0 ? x / y : x);
				}
				out = value::vector(r[0], r[1], r[2]);
			}
			else if(is_float_math(a, b))
			{
				float x = a.as_float(), y = b.as_float();
				if(op == 3 && std::abs(y) < 1e-6f)
					out = a; // the exe leaves the left side when dividing by (nearly) zero
				else
					out = value::real(op == 0 ? x + y : op == 1 ? x - y : op == 2 ? x * y : x / y);
			}
			else
			{
				std::int32_t x = a.as_int(), y = b.as_int();
				if(op == 3 && y == 0)
					out = a;
				else
					out = value::integer(op == 0 ? x + y : op == 1 ? x - y : op == 2 ? x * y : x / y);
			}
			return next;
		}
		case 4: case 20:
		{
			value a;
			next = eval(self, next, a);
			if(a.type == value_type::vector)
				out = value::vector(-a.component(0), -a.component(1), -a.component(2));
			else
				out = a.is_real() ? value::real(-a.as_float()) : value::integer(-a.as_int());
			return next;
		}
		case 5: case 6: case 7: case 8: case 9: case 10: case 11: case 21: case 22: case 23: case 27:
			return assignment(self, at, n.param, out);
		case 12:
		{
			// another actor's variable
			value who;
			next = eval(self, next, who);
			std::uint32_t other = who.type == value_type::actor ? super_object_of(who.word()) : who.word();
			node_view var = node(next);
			// Or one of its fields (position, ...), read as that actor's own.
			if(var.type == std::uint8_t(node_type::field))
			{
				if(other)
					return eval(other, next, out);
				out = value::integer(0);
				return next + node_size;
			}
			out = other ? read_variable(variable(other, var.param)) : value::integer(0);
			return next + node_size;
		}
		case 13: case 14: case 15:
		{
			value v;
			next = eval(self, next, v);
			out = value::real(v.component(int(n.param - 13)));
			return next;
		}
		case 24:
		{
			// "actor: call": the call acts on that actor (0x4825E0).
			value who;
			next = eval(self, next, who);
			std::uint32_t other = super_object_of(who.word());
			m_acting = other != self ? other : 0;
			return eval(self, next, out);
		}
		case 25:
		{
			// an actor seen as having a given model: just the actor (0x482620)
			value model, who;
			next = eval(self, next, model);
			next = eval(self, next, who);
			out = value::of(value_type::actor, who.word());
			return next;
		}
		case 26:
		{
			// array element: variable[index]
			place p;
			next = resolve_place(self, at, p);
			out = read_place(self, p);
			return next;
		}
		default:
			throw format_error(std::format("unknown operator {}", n.param));
		}
	}

	void interpreter::set_oxygen_pickup_material(const memory_image& image)
	{
		// The shared Lum script uses this Fix game material for the reusable oxygen Lum.
		constexpr std::uint32_t offset = 0x624A4C;
		const auto* fix = image.find({0x05, 0x01});
		m_oxygen_pickup_material = fix && fix->data.size() >= offset + 8 ? fix->base + offset : 0;
		// Ours (card 53): the drop and foam materials Rayman's scripts always give kinds 60 and 62
		// (Fix @05/01 +0x6231BC and +0x623318), so running in water can throw them before his first
		// landing in water has named them.
		constexpr std::uint32_t drops = 0x6231BC, foam = 0x623318;
		// And the ring material they give kind 7, for the small fishes' splashes (gameplay_fixes.cc).
		constexpr std::uint32_t rings = 0x623060;
		if(fix && fix->data.size() >= drops + 8 && fix->data.size() >= foam + 8)
			m_particles.set_water_materials(fix->base + drops, fix->base + foam, fix->base + rings);
	}

	// 0x4062A0: shared removal path for procedures 139 and 140.
	void interpreter::remove_script_actor(std::uint32_t self, std::uint32_t actor)
	{
		auto target = super_object_of(actor);
		if(!target) return;
		// The one-time oxygen Lum refills the gauge and removes itself in one rule.
		// Reusable oxygen Lums stay in the world and already emit their own particles.
		if(visual_improvements && m_oxygen_pickup_material && target == self && target == m_oxygen_refill_source && !removed(target))
		{
			m_oxygen_refill_source = 0;
			if(auto at = global_placement(m_memory, target))
				m_particles.start(9, {at->m[0][3], at->m[1][3], at->m[2][3]}, {0.2f, 5.0f, 0.0f},
					m_oxygen_pickup_material, 1.0f, clock() / 1000.0, target);
		}
		auto standard = actor_of(target) ? m_memory.u32(actor_of(target) + 4) : 0;
		if(standard && m_memory.u32(standard + 8) < 0x10000 && m_memory.u32(standard + 0x14) == 1)
			reset_actor(target);
		else { remove(target); m_generated.release(target); }
		if(target == self) { m_left_at[target] = frame_number(); signal(3); }
	}

	// Procedure 140 (0x467850 case 0x8c): resolve the variable once, remove its
	// actor, then clear that same slot. The getter reports failure for a null object.
	std::uint32_t interpreter::remove_actor_variable(std::uint32_t self, std::uint32_t at)
	{
		auto n = node(at);
		std::uint32_t owner = self, var_node = at;
		if(n.type == std::uint8_t(node_type::operator_))
		{
			value who;
			var_node = eval(self, at + node_size, who);
			owner = who.type == value_type::super_object ? who.word() : super_object_of(who.word());
		}
		auto var = node(var_node);
		auto slot = variable(owner, var.param);
		if(slot.address && (slot.type == 9 || slot.type == 24) && m_memory.u32(slot.address))
		{
			auto v = read_variable(slot);
			auto actor = v.type == value_type::super_object ? actor_of(v.word()) : v.word();
			remove_script_actor(self, actor);
			write_variable(slot, value::of(v.type, 0));
		}
		return var_node + node_size;
	}

	std::uint32_t interpreter::assign(std::uint32_t self, std::uint32_t node, const value& v)
	{
		place p;
		std::uint32_t next = resolve_place(self, node, p);
		write_place(self, p, v);
		return next;
	}

	std::uint32_t interpreter::resolve_place(std::uint32_t self, std::uint32_t at, place& p)
	{
		node_view n = node(at);
		std::uint32_t next = at + node_size;
		if(n.type == std::uint8_t(node_type::variable) || n.type == std::uint8_t(node_type::variable_10))
		{
			p.what = place::kind::variable;
			p.slot = variable(self, n.param);
			return next;
		}
		if(n.type == std::uint8_t(node_type::field))
		{
			p.what = place::kind::field;
			p.field = n.param;
			p.actor = self;
			p.field_node = at;
			return next;
		}
		if(n.type == std::uint8_t(node_type::operator_))
		{
			switch(n.param)
			{
			case 12:
			{
				value who;
				next = eval(self, next, who);
				std::uint32_t other = who.type == value_type::actor ? super_object_of(who.word()) : who.word();
				node_view var = node(next);
				// No actor (a reference not set yet or removed): the write goes nowhere, as the read
				// gives 0. Falling back to self would overwrite self's own variable of that index.
				if(var.type == std::uint8_t(node_type::field))
				{
					if(other)
						return resolve_place(other, next, p);
					p.what = place::kind::variable;
					p.slot = {};
					return next + node_size;
				}
				p.what = place::kind::variable;
				p.slot = other ? variable(other, var.param) : variable_slot{};
				return next + node_size;
			}
			case 13: case 14: case 15:
			{
				next = resolve_place(self, next, p);
				make_component(p, int(n.param - 13));
				return next;
			}
			case 26:
			{
				next = resolve_place(self, next, p);
				value index;
				next = eval(self, next, index);
				p.what = place::kind::element;
				p.element = std::uint32_t(index.as_int());
				return next;
			}
			default:
				break;
			}
		}
		throw format_error(std::format("script node at 0x{:08X} can't be assigned to", at));
	}

	interpreter::variable_slot interpreter::element_slot(const place& p) const
	{
		// An array: u32 element type, u8 count, elements from +8 (vectors take 12 bytes).
		std::uint32_t array = p.slot.address;
		if(!array || !m_memory.contains(array, 8) || p.element >= m_memory.u8(array + 4))
			return {};
		std::uint32_t type = m_memory.u32(array);
		std::uint32_t size = type == 11 ? 12 : 4;
		return { array + 8 + p.element * size, type };
	}

	void interpreter::make_component(place& p, int component)
	{
		// A component of whatever was resolved: a variable, an array element or a field.
		if(p.what != place::kind::component)
			p.base = p.what;
		p.what = place::kind::component;
		p.component = component;
	}

	value interpreter::read_place(std::uint32_t self, const place& p)
	{
		auto whole = [&](place::kind k) -> value {
			switch(k)
			{
			case place::kind::variable: return read_variable(p.slot);
			case place::kind::element: return read_variable(element_slot(p));
			case place::kind::field:
			{
				// Fields are read by evaluating their node, as the actor that owns them.
				value v;
				if(p.field_node && p.actor)
					eval(p.actor, p.field_node, v);
				return v;
			}
			case place::kind::component: break;
			}
			return {};
		};
		(void)self;
		if(p.what == place::kind::component)
			return value::real(whole(p.base).component(p.component));
		return whole(p.what);
	}

	void interpreter::write_place(std::uint32_t self, const place& p, const value& v)
	{
		if(on_write && p.what != place::kind::field && p.what != place::kind::component)
			on_write(self, p.slot.address, v);
		switch(p.what)
		{
		case place::kind::variable:
			write_variable(p.slot, v);
			break;
		case place::kind::component:
		{
			// Change one component of the whole value and store it back where it came from.
			place base = p;
			base.what = p.base;
			value whole = read_place(self, base);
			whole.words[std::size_t(p.component)] = std::bit_cast<std::uint32_t>(v.as_float());
			write_place(self, base, whole);
			break;
		}
		case place::kind::element:
			write_variable(element_slot(p), v);
			break;
		case place::kind::field:
		{
			std::uint32_t actor = actor_of(p.actor);
			switch(p.field)
			{
			case 9: case 10: m_memory.write<float>(m_memory.u32(actor) + data_3d_field::shadow_size + (p.field - 9) * 4, v.as_float()); break;
			case 11: movement.vector = { v.component(0), v.component(1), v.component(2) }; break;
			case 12: movement.short_a = std::int16_t(v.as_int()); break;
			case 13: movement.short_b = std::int16_t(v.as_int()); break;
			case 14: movement.real_a = v.as_float(); break;
			case 15: movement.real_b = v.as_float(); break;
			case 16: movement.real_c = v.as_float(); break;
			case 17: movement.integer = v.as_int(); break;
			default: break; // the others are read-only
			}
			(void)self;
			break;
		}
		}
	}

	std::uint32_t interpreter::assignment(std::uint32_t self, std::uint32_t at, std::uint32_t op, value& out)
	{
		place p;
		std::uint32_t next = at + node_size;
		node_view target_node = node(next);
		if(op >= 21 && op <= 23)
		{
			// target.x := value
			next = resolve_place(self, next, p);
			make_component(p, int(op - 21));
		}
		else
			next = resolve_place(self, next, p);

		value current;
		if(p.what == place::kind::field)
		{
			// Fields are read by evaluating the field node itself.
			eval(self, at + node_size, current);
		}
		else
			current = read_place(self, p);
		(void)target_node;

		value rhs;
		if(op != 9 && op != 10)
			next = eval(self, next, rhs);

		value result;
		switch(op)
		{
		case 11: case 21: case 22: case 23: case 27:
			result = rhs;
			break;
		case 9: case 10:
			result = current.is_real() ? value::real(current.as_float() + (op == 9 ? 1.0f : -1.0f))
				: value::integer(current.as_int() + (op == 9 ? 1 : -1));
			break;
		default:
		{
			int kind = int(op - 5); // += -= *= /=
			if(current.type == value_type::vector)
			{
				std::array<float, 3> r{};
				for(int i = 0; i < 3; i++)
				{
					float x = current.component(i);
					float y = rhs.type == value_type::vector ? rhs.component(i) : rhs.as_float();
					r[std::size_t(i)] = kind == 0 ? x + y : kind == 1 ? x - y : kind == 2 ? x * y : (y != 0 ? x / y : x);
				}
				result = value::vector(r[0], r[1], r[2]);
			}
			else if(current.is_real() || rhs.is_real() || p.what == place::kind::component)
			{
				float x = current.as_float(), y = rhs.as_float();
				result = value::real(kind == 0 ? x + y : kind == 1 ? x - y : kind == 2 ? x * y : (y != 0 ? x / y : x));
			}
			else
			{
				std::int32_t x = current.as_int(), y = rhs.as_int();
				result = value::integer(kind == 0 ? x + y : kind == 1 ? x - y : kind == 2 ? x * y : (y != 0 ? x / y : x));
			}
			break;
		}
		}
		write_place(self, p, result);
		out = value::of(value_type::nothing, 0);
		return next;
	}

	// --- Blocks and behaviours -----------------------------------------------------------------

	std::uint8_t interpreter::settle(const value& out, std::uint32_t next, std::uint8_t indent)
	{
		std::uint8_t flags = std::uint8_t(out.words[0]);
		if(m_signal & flow::no_signal)
			return flags;
		if(m_pending)
		{
			m_pending = false;
			return flags;
		}
		if(!((flags & flow::done) && node(next).indent == indent))
			flags = std::uint8_t((flags & 0x1C) | m_signal);
		m_signal = flow::no_signal;
		m_pending = true;
		return flags;
	}

	std::uint32_t interpreter::block(std::uint32_t self, std::uint32_t at, value& out)
	{
		std::uint8_t indent = node(at).indent;
		std::uint32_t next = eval(self, at, out);
		std::uint8_t flags = settle(out, next, indent);
		while(!(flags & (flow::end | flow::restart)))
		{
			if(flags & flow::done)
				pop_action(m_intelligence);
			if(flags & flow::stop)
			{
				drop_actions_after(m_intelligence, m_script);
				out = value::of(value_type::nothing, flags);
				return next;
			}
			if(node(next).type == std::uint8_t(node_type::end))
			{
				flags = flow::end;
				break;
			}
			if(flags & flow::wait)
				break;
			if(m_schedule)
				m_memory.write<std::uint32_t>(m_intelligence + intelligence_field::schedule_at, next);
			indent = node(next).indent;
			std::uint32_t after = eval(self, next, out);
			flags = settle(out, after, indent);
			next = after;
		}
		out = value::of(value_type::nothing, flags);
		return next;
	}

	std::uint8_t interpreter::run_rules(std::uint32_t self, std::uint32_t intelligence)
	{
		m_schedule = false;
		m_intelligence = intelligence;
		for(;;)
		{
			std::uint32_t behaviour = m_memory.u32(intelligence + intelligence_field::behaviour);
			std::uint8_t count = m_memory.u8(behaviour + behaviour_field::rule_count);
			std::uint32_t rules = m_memory.u32(behaviour + behaviour_field::rules);
			std::uint32_t actions = m_memory.u32(intelligence + intelligence_field::actions);
			std::uint8_t capacity = actions ? m_memory.u8(actions + actions_field::capacity) : 0;
			bool restarted = false;
			for(std::uint8_t i = 0; i < count; i++)
			{
				m_script = std::uint8_t(i + 1);
				std::uint8_t entry = find_action(intelligence, m_script);
				std::uint32_t start = entry < capacity ? resume_action(intelligence, entry) : m_memory.u32(rules + i * 4u);
				value out;
				block(self, start, out);
				std::uint8_t flags = std::uint8_t(out.word());
				if(flags & flow::stop)
					return 1;
				if(flags & flow::restart)
				{
					m_acted = false;
					restarted = true;
					break;
				}
				if(!(flags & flow::end))
					return 0;
			}
			if(!restarted)
				return 0;
		}
	}

	std::uint8_t interpreter::run_schedule(std::uint32_t self, std::uint32_t intelligence)
	{
		m_schedule = true;
		m_intelligence = intelligence;
		std::uint32_t at = m_memory.u32(intelligence + intelligence_field::schedule_at);
		if(!at)
			return flow::end;
		m_script = 0;
		std::uint32_t actions = m_memory.u32(intelligence + intelligence_field::actions);
		std::uint8_t capacity = actions ? m_memory.u8(actions + actions_field::capacity) : 0;
		std::uint8_t entry = find_action(intelligence, 0);
		if(entry < capacity)
			at = resume_action(intelligence, entry);
		if(node(at).type == std::uint8_t(node_type::end))
		{
			// Finished last time: start over.
			std::uint32_t behaviour = m_memory.u32(intelligence + intelligence_field::behaviour);
			at = m_memory.u32(m_memory.u32(behaviour + behaviour_field::schedule));
		}
		value out;
		std::uint32_t next = block(self, at, out);
		std::uint8_t flags = std::uint8_t(out.word());
		if(!(flags & (flow::restart | flow::wait)))
			m_memory.write<std::uint32_t>(intelligence + intelligence_field::schedule_at, next);
		return flags;
	}

	void interpreter::reset_schedule(std::uint32_t intelligence)
	{
		std::uint32_t actions = m_memory.u32(intelligence + intelligence_field::actions);
		std::uint8_t capacity = actions ? m_memory.u8(actions + actions_field::capacity) : 0;
		std::uint8_t entry = find_action(intelligence, 0);
		if(entry < capacity)
		{
			m_memory.write<std::uint32_t>(intelligence + intelligence_field::schedule_at, resume_action(intelligence, entry));
			drop_schedule_actions(intelligence);
		}
	}

	bool interpreter::run(std::uint32_t self, std::uint32_t intelligence)
	{
		bool acted = false;
		std::uint8_t flags = 0;
		m_running = self;
		do
		{
			m_acted = false;
			flags = run_rules(self, intelligence);
			if(!(flags & flow::restart))
			{
				if(!(flags & flow::stop) && !m_acted)
					flags = run_schedule(self, intelligence);
				else
					reset_schedule(intelligence);
			}
			acted = acted || m_acted;
		} while((flags & flow::restart) && !(flags & flow::stop));
		return acted;
	}

	void interpreter::change_behaviour(std::uint32_t intelligence, std::uint32_t behaviour, bool other)
	{
		// 0x469600, 0x481080
		if(m_memory.u32(intelligence + intelligence_field::behaviour) == behaviour)
			return;
		m_memory.write<std::uint32_t>(intelligence + intelligence_field::previous, m_memory.u32(intelligence + intelligence_field::behaviour));
		m_memory.write<std::uint32_t>(intelligence + intelligence_field::behaviour, behaviour);
		clear_actions(intelligence);
		std::uint32_t schedule = m_memory.u32(behaviour + behaviour_field::schedule);
		m_memory.write<std::uint32_t>(intelligence + intelligence_field::schedule_at, schedule ? m_memory.u32(schedule) : 0);
		if(!other)
		{
			loops.clear(); // 0x469600 resets the shared loop depth on a local transition.
			signal(flow::restart);
		}
	}

	namespace
	{
		// The custom bits and flags 0x412230 reads (standard game +0x24 and +0x29).
		std::pair<std::uint32_t, std::uint8_t> custom_bits(const live_memory& m, std::uint32_t actor)
		{
			std::uint32_t standard = actor && m.contains(actor + 4, 4) ? m.u32(actor + 4) : 0;
			if(!standard || !m.contains(standard + 0x24, 6))
				return { 0, 0 };
			return { m.u32(standard + 0x24), m.u8(standard + 0x29) };
		}
	}

	bool interpreter::set_story_bit(std::span<const std::uint32_t> candidates, std::int32_t n)
	{
		for(std::uint32_t self : candidates)
		{
			value array;
			try
			{
				array = get_variable(self, 42);
			}
			catch(const std::exception&)
			{
				continue;
			}
			// A bit array: u32 element type, u8 count of 32-bit words, the words from +8.
			std::uint32_t word = std::uint32_t(n - 1) / 32;
			if(n < 1 || array.type != value_type::buffer || word >= m_memory.u8(array.word() + 4))
				continue;
			std::uint32_t at = array.word() + 8 + word * 4;
			m_memory.write<std::uint32_t>(at, m_memory.u32(at) | 1u << (std::uint32_t(n - 1) % 32));
			return true;
		}
		return false;
	}

	std::vector<std::uint32_t> interpreter::story_words(std::span<const std::uint32_t> candidates) const
	{
		for(std::uint32_t self : candidates)
		{
			value array;
			try
			{
				array = get_variable(self, 42);
			}
			catch(const std::exception&)
			{
				continue;
			}
			if(array.type != value_type::buffer)
				continue;
			std::vector<std::uint32_t> words(m_memory.u8(array.word() + 4));
			for(std::size_t i = 0; i < words.size(); i++)
				words[i] = m_memory.u32(array.word() + 8 + std::uint32_t(i) * 4);
			return words;
		}
		return {};
	}

	void interpreter::set_story_words(std::span<const std::uint32_t> candidates, std::span<const std::uint32_t> words)
	{
		for(std::uint32_t self : candidates)
		{
			value array;
			try
			{
				array = get_variable(self, 42);
			}
			catch(const std::exception&)
			{
				continue;
			}
			if(array.type != value_type::buffer)
				continue;
			std::size_t count = std::min<std::size_t>(words.size(), m_memory.u8(array.word() + 4));
			for(std::size_t i = 0; i < count; i++)
				m_memory.write<std::uint32_t>(array.word() + 8 + std::uint32_t(i) * 4, words[i]);
			return;
		}
	}

	std::int32_t interpreter::ground_sound_type(std::uint32_t super_object) const
	{
		std::uint32_t actor = actor_of(super_object);
		std::uint32_t dynamics = actor && m_memory.contains(actor + actor_field::dynamics, 4) ? m_memory.u32(actor + actor_field::dynamics) : 0;
		std::uint32_t base = dynamics && m_memory.contains(dynamics, 4) ? m_memory.u32(dynamics) : 0;
		std::uint32_t report = base && m_memory.contains(base + 0x150, 4) ? m_memory.u32(base + 0x150) : 0;
		if(!report || !m_memory.contains(report, 0xF4))
			return 0;
		std::uint32_t flags = m_memory.u32(base + 8), touched = m_memory.u32(report + 4);
		std::uint32_t material = 0;
		if((flags & 0x10) && (touched & 0x10))
			material = m_memory.u32(report + 0xF0);
		else if((flags & 0x40) && (touched & 0x04))
			material = m_memory.u32(report + 0x78);
		else if(touched & 0x01)
			material = m_memory.u32(report + 0x50);
		return material && m_memory.contains(material + 8, 4) ? std::int32_t(m_memory.u32(material + 8)) : 0;
	}

	bool interpreter::shows_something(std::uint32_t self) const
	{
		const auto at = [this](std::uint32_t p) { return p && m_memory.contains(p, 4) ? m_memory.u32(p) : 0; };
		const auto actor = actor_of(self), look = actor ? at(actor) : 0, state = look ? at(look + 4) : 0;
		return state && at(state + 4);
	}

	bool interpreter::brain_runs(std::uint32_t self) const
	{
		auto [bits, flags] = custom_bits(m_memory, actor_of(self));
		if(lift_view_pause)
			return !(bits & 0x10000);
		if(((bits & 0x1800) == 0x1800 && !far_only_lifted(self)) || (bits & 0x10000))
			return false;
		return !((bits & 0x80000) && (flags & 0x80));
	}

	bool interpreter::mechanics_runs(std::uint32_t self) const
	{
		auto [bits, flags] = custom_bits(m_memory, actor_of(self));
		if(lift_view_pause)
			return !(bits & 0x8000);
		if(((bits & 0x1800) == 0x1800 && !far_only_lifted(self)) || (bits & 0x8000))
			return false;
		return !((bits & 0x400000) && (flags & 0x80));
	}

	const channel_transforms& interpreter::edited_channels(std::uint32_t actor) const
	{
		static const channel_transforms empty;
		const auto found = m_channel_transforms.find(actor);
		return found == m_channel_transforms.end() ? empty : found->second;
	}

	const channel_draws& interpreter::channel_appearance(std::uint32_t actor) const
	{
		static const channel_draws empty;
		const auto found = m_channel_draws.find(actor);
		return found == m_channel_draws.end() ? empty : found->second;
	}

	bool interpreter::channel_locked(std::uint32_t actor, std::int16_t id) const
	{
		return m_locked_channels.contains({actor, id});
	}

	void interpreter::set_channels_hidden(std::uint32_t actor, bool hidden)
	{
		auto& draws = m_channel_draws[actor];
		draws.hidden = hidden;
		for(auto& [id, draw] : draws.parts)
			draw.hidden.reset();
	}

	void interpreter::unlock_channel(std::uint32_t actor, std::int16_t id)
	{
		if(m_locked_channels.erase({actor, id})) m_channel_edits.emplace(actor, id);
	}

	void interpreter::unlock_channels(std::uint32_t actor)
	{
		auto it = m_locked_channels.lower_bound({actor, std::numeric_limits<std::int16_t>::min()});
		while(it != m_locked_channels.end() && it->first == actor)
		{
			m_channel_edits.insert(*it);
			it = m_locked_channels.erase(it);
		}
	}

	void interpreter::edit_channel(std::uint32_t actor, std::int16_t id, const affine& local)
	{
		m_channel_transforms[actor][id] = local;
		for(auto* map : {&m_channel_scales, &m_channel_moves})
			if(auto found = map->find(actor); found != map->end())
				found->second.positions.erase(id);
		if(!channel_locked(actor, id)) m_channel_edits.emplace(actor, id);
		m_surface_cache.actors.erase(actor);
		m_surface_cache.clock.reset();
	}

	void interpreter::lock_channel(std::uint32_t actor, std::int16_t id, bool lock, const affine& local)
	{
		if(lock == channel_locked(actor, id)) return;
		if(lock) m_locked_channels.emplace(actor, id);
		else m_locked_channels.erase({actor, id});
		edit_channel(actor, id, local);
	}

	std::vector<posed_channel> interpreter::posed_channels(std::uint32_t so) const
	{
		const auto actor = actor_of(so);
		if(!m_animations || !actor) return {};
		const auto data = m_memory.u32(actor);
		if(!data || !m_memory.contains(data, data_3d::playback_rate + 1)) return {};
		const auto state_at = m_memory.u32(data + data_3d::current_state);
		const auto reference = state_at && m_memory.contains(state_at + state::animation, 4)
			? m_memory.u32(state_at + state::animation) : 0;
		const auto world = global_placement(m_memory, so);
		if(!reference || !m_memory.contains(reference + 0x18, 2) || !world) return {};
		const auto animation = m_memory.read<std::uint16_t>(reference + 0x18);
		if(animation >= m_animations->animations.size()) return {};

		double frame = m_memory.read<std::uint16_t>(data + data_3d::frame);
		const auto rate = m_memory.u8(data + data_3d::playback_rate);
		const auto frames = m_animations->animations[animation].frames;
		if(rate && frames && !m_memory.u8(data + data_3d::reached_end))
			frame = std::min(double(m_memory.u32(data + data_3d::elapsed)) * rate / 1000.0, double(frames - 1));
		actor_set::entry entry;
		entry.animation = animation;
		entry.world = *world;
		return pose_channels(entry, *m_animations, frame, placed_channels(so), scaled_channels(so), moved_channels(so), edited_channels(so));
	}

	std::optional<posed_channel> interpreter::posed_part(std::uint32_t actor, std::int16_t id) const
	{
		const auto parts = posed_channels(actor);
		const auto found = std::ranges::find_if(parts, [id](const auto& part) { return part.sample.id == id; });
		return found == parts.end() ? std::nullopt : std::optional{*found};
	}

	void interpreter::clear_channel_overrides(std::uint32_t self)
	{
		m_channel_placements.erase(self);
		m_channel_moves.erase(self);
		m_channel_scales.erase(self);
		m_channel_transforms.erase(self);
		m_channel_draws.erase(self);
		std::erase_if(m_locked_channels, [self](const auto& channel) { return channel.first == self; });
		std::erase_if(m_channel_edits, [self](const auto& channel) { return channel.first == self; });
		m_surface_cache.actors.erase(self);
		m_surface_cache.clock.reset();
	}

	void interpreter::expire_channel_edits()
	{
		for(const auto& [actor, id] : m_channel_edits)
		{
			if(channel_locked(actor, id)) continue;
			auto found = m_channel_transforms.find(actor);
			if(found == m_channel_transforms.end()) continue;
			found->second.erase(id);
			if(found->second.empty()) m_channel_transforms.erase(found);
			m_surface_cache.actors.erase(actor);
			m_surface_cache.clock.reset();
		}
		m_channel_edits.clear();
	}

	// 0x413E30 (and 0x413DB0): the camera forgets what it followed and which way it looked.
	static void clear_camera_scratch(live_memory& m, std::uint32_t camera)
	{
		std::ranges::fill(m.span(camera + 0x78, 0xE0), std::byte{});
		const std::array<float, 9> axes{ 0, -1, 0, -1, 0, 0, 0, 0, -1 };
		for(std::uint32_t i = 0; i < axes.size(); ++i)
			m.write<float>(camera + 0x158 + i * 4, axes[i]);
	}

	bool interpreter::enter_same_level(std::string_view request)
	{
		// 0x4054D0. Only a name with an entrance, and only for the running level.
		const auto name = plain_level_name(request);
		if(name.size() == request.size() || !requested_level({ level_name }, name)) return false;
		const std::uint32_t asked = named_entrance(request);
		if(asked >> 16 == entrance >> 16) return true;
		const auto found = std::ranges::find_if(entrances, [&](const level_entrance& e) { return (std::uint32_t(e.number) << 16 | e.part) == asked; });
		if(found == entrances.end()) return true;
		entrance = remembered_entrance(entrance, request);

		// The entrance becomes his start (3D data +0x18), so a later death brings him back here too.
		// Reset mode 3 leaves his custom bits and health alone (0x4132A0).
		const affine at = affine::from(found->matrix);
		m_start_placements[m_main_actor] = at;
		m_supports.erase(m_main_actor);
		m_attachments.erase(m_main_actor);
		reset_actor(m_main_actor, 3);
		if(auto actor = actor_of(m_main_actor))
		{
			reset_dynamics(m_memory, actor);
			reinstall_state_mechanics(m_memory, actor);
		}

		// The camera starts over, two units behind him and two up.
		for(auto self : m_actors)
			if(auto actor = actor_of(self); actor && m_memory.contains(actor + 0x10, 4))
				if(auto camera = m_memory.u32(actor + 0x10); camera && m_memory.contains(camera, 0x180))
				{
					clear_camera_scratch(m_memory, camera);
					if(auto placed = global_placement(m_memory, self))
					{
						for(int i = 0; i < 3; ++i) placed->m[i][3] = at.m[i][3] + 2 * at.m[i][1] + 2 * at.m[i][2];
						set_global_placement(m_memory, self, *placed);
					}
					break;
				}
		m_camera_motion = {};
		if(on_same_level_entrance) on_same_level_entrance();
		return true;
	}

	void interpreter::reset_actor(std::uint32_t self, unsigned reset_level)
	{
		clear_channel_overrides(self);
		first_look_done.erase(self); // back in its saved state: it picks its look again
		std::uint32_t actor = actor_of(self);
		if(!actor)
			return;
		// 0x418340: the saved transform.
		if(auto start = m_start_placements.find(self); start != m_start_placements.end())
			set_global_placement(m_memory, self, start->second);
		// 0x4132A0, the standard game's part: the custom bits come back from their initial copy
		// (+0x2C into +0x24), and, unless custom bit 31 is set, byte +0x21 from +0x30. Murfy's
		// scene changes his custom bits, so without this he stayed out waving after an F1 replay.
		// Mode 3 (another entrance of the same level) keeps both.
		if(std::uint32_t standard = m_memory.u32(actor + 4); reset_level != 3 && standard && m_memory.contains(standard, 0x34))
		{
			m_memory.write<std::uint32_t>(standard + 0x24, m_memory.u32(standard + 0x2C));
			if(!(m_memory.u32(standard + 0x24) & 0x80000000))
				m_memory.write<std::uint8_t>(standard + 0x21, m_memory.u8(standard + 0x30));
		}
		std::uint32_t data = m_memory.u32(actor + actor_field::data_3d);
		if(data && m_memory.contains(data, 0x14))
		{
			if(m_memory.contains(data, 0x103))
			{
				// 0x418340 modes 2/3/4 restore draw flags, opacity and the think divider.
				m_memory.write<std::uint32_t>(self + 0x2C, m_memory.u32(data + 0xE4));
				m_memory.write<std::uint32_t>(data + 0xE8, m_memory.u32(data + 0xE4));
				m_memory.write<float>(self + 0x38, float(m_memory.u8(data + 0x102)));
				m_memory.write<std::uint8_t>(data + 0xFF, 0xFF);
			}
			m_memory.write<std::uint32_t>(data + 0x0C, m_memory.u32(data + 0x10));
			if(std::uint32_t initial = m_memory.u32(data))
				change_state(m_memory, data, initial, true, m_clock, true, actor);
		}
		// 0x413EE0 (cases 2, 3, 4), the camera's part: its default block follows the main actor, then
		// 0x413DB0 clears the solve's scratch (a waypoint, the solve mode, the swing, the tracked
		// samples) and makes the default block the current one. Bit 2 of +0x74 marks it freshly reset.
		if(auto camera = m_memory.u32(actor + 0x10); camera && m_memory.contains(camera, 0x180))
		{
			const auto defaults = m_memory.u32(camera), current = m_memory.u32(camera + 4);
			if(defaults && current && m_memory.contains(defaults, 0x7C) && m_memory.contains(current, 0x7C))
			{
				m_memory.write<std::uint32_t>(defaults + 0x68, m_main_actor);
				std::ranges::fill(m_memory.span(camera + 0x10, 0x67), std::byte{});
				clear_camera_scratch(m_memory, camera);
				m_memory.write<std::uint8_t>(camera + 0x17C, 1);
				if(defaults != current)
					std::memcpy(m_memory.span(current, 0x7C).data(), m_memory.span(defaults, 0x7C).data(), 0x7C);
				m_memory.write<std::uint8_t>(camera + 0x74, 2);
			}
		}
		std::uint32_t brain = m_memory.u32(actor + actor_field::brain);
		// 0x417F40 clears brain +8 (written by procedure 237) before calling 0x466D30.
		if(brain && m_memory.contains(brain, 9))
			m_memory.write<std::uint8_t>(brain + 8, 0);
		std::uint32_t mind = brain && m_memory.contains(brain, 4) ? m_memory.u32(brain) : 0;
		if(!mind)
			return;
		// 0x417F40 (cases 2, 3, 4) -> 0x466D30 -> 0x466CC0 -> 0x481060: each intelligence back to
		// its initial behaviour (+0x14), with no previous one and no actions in progress.
		for(std::uint32_t field : { mind_field::normal, mind_field::reflex })
		{
			std::uint32_t intelligence = m_memory.u32(mind + field);
			if(!intelligence || !m_memory.contains(intelligence, 0x18))
				continue;
			std::uint32_t behaviour = m_memory.u32(intelligence + 0x14);
			m_memory.write<std::uint32_t>(intelligence + intelligence_field::behaviour, behaviour);
			m_memory.write<std::uint32_t>(intelligence + intelligence_field::previous, behaviour);
			clear_actions(intelligence);
			std::uint32_t schedule = behaviour ? m_memory.u32(behaviour + behaviour_field::schedule) : 0;
			m_memory.write<std::uint32_t>(intelligence + intelligence_field::schedule_at, schedule ? m_memory.u32(schedule) : 0);
		}
		reset_variables(self, reset_level);
	}

	void interpreter::reset_variables(std::uint32_t self, unsigned reset_level)
	{
		auto actor = actor_of(self);
		auto brain = actor ? m_memory.u32(actor + actor_field::brain) : 0;
		auto mind = brain ? m_memory.u32(brain) : 0;
		if(!mind) return;
		// 0x466950 with level 4: a variable whose reset level (declaration +0xC) is 4 or more gets
		// its initial value back; type 10 clears its first byte and takes the second.
		std::uint32_t variables = m_memory.u32(mind + mind_field::variables);
		std::uint32_t declaration = variables ? m_memory.u32(m_memory.u32(variables)) : 0;
		std::uint32_t initial = variables ? m_memory.u32(variables + 4) : 0;
		// Without an initial buffer of its own the actor resets from the model's shared one (the
		// declaration's first word), as 0x466950 does (confirmed live, card 202; see generated.cc).
		if(declaration && !initial)
			initial = m_memory.u32(declaration);
		if(!declaration || !initial)
			return;
		std::uint32_t current = m_memory.u32(variables + variables_current);
		std::uint32_t info = m_memory.u32(declaration + declaration_info);
		for(std::uint32_t index = 0; index < m_memory.u8(declaration + declaration_count); index++)
		{
			std::uint32_t entry = info + index * variable_info_size;
			std::uint32_t offset = m_memory.u32(entry), type = m_memory.u32(entry + 4);
			if(type == 10)
			{
				m_memory.write<std::uint8_t>(current + offset, 0);
				m_memory.write<std::uint8_t>(current + offset + 1, m_memory.u8(initial + offset + 1));
				continue;
			}
			if(m_memory.u32(entry + 0x0C) < reset_level)
				continue;
			if(type >= 18 && type <= 23)
			{
				auto element_type = m_memory.u32(initial + offset);
				auto size = 8u + (element_type == 11 ? 12u : 4u) * m_memory.u8(initial + offset + 4);
				std::ranges::copy(m_memory.span(initial + offset, size), m_memory.span(current + offset, size).begin());
				continue;
			}
			// 0x466950 copies the bytes; for an actor (9) that keeps the super object as stored, where
			// a read and write would go through its actor and lose it if the back pointer isn't set.
			if(type == 9)
			{
				m_memory.write<std::uint32_t>(current + offset, m_memory.u32(initial + offset));
				continue;
			}
			try
			{
				write_variable({ current + offset, type }, read_variable({ initial + offset, type }));
			}
			catch(const std::exception&)
			{
				// Arrays and other kinds read_variable doesn't know: copy their header-sized block.
				std::uint32_t size = 8 + 4 * std::uint32_t(m_memory.u8(initial + offset + 4));
				for(std::uint32_t i = 0; i < size; i++)
					m_memory.write<std::uint8_t>(current + offset + i, m_memory.u8(initial + offset + i));
			}
		}
	}

	void interpreter::request_checkpoint_return(std::uint32_t player_marker, std::uint32_t camera_marker)
	{
		// 0x4064D0 copies the markers now, before any further scripts can move them.
		return_player_placement = player_marker ? global_placement(m_memory, player_marker) : std::nullopt;
		return_camera_placement = camera_marker ? global_placement(m_memory, camera_marker) : std::nullopt;
		restart_mode.reset();
		restart_requested = true;
		stop_sounds_requested = true;
	}

	void interpreter::restart_level(std::optional<unsigned> forced_mode)
	{
		// 0x403150 checks the main actor's hit points (standard game +0x21):
		// - 0 HP: 0x4032A0 -> 0x406470 -> 0x406310(2) -> 0x406620(2), mode-2 full level restart.
		//   Temporary return placements are discarded (0x4032A0 clears 0x500FAB), every placed
		//   actor type is reset via 0x405E50(..., 2) with variable reset level 2 (0x417F40 ->
		//   0x466D30 -> 0x466950), and 0x4132A0 copies standard +0x32 into the low 3 bits of +0x29.
		// - >0 HP: 0x406600 -> 0x406310(4) -> 0x406620(4), mode-4 checkpoint return.
		//   0x406620 resets types 0/1/2, and types 3/5 only while they are present (bit 0x1 clear),
		//   with variable reset level 4.
		// Persistent designer variables (reset level 0) and custom-bit-31 health survive both.
		restart_requested = false;
		const auto explicit_mode = forced_mode ? forced_mode : restart_mode;
		restart_mode.reset();
		unsigned mode = 4;
		if(explicit_mode)
			mode = *explicit_mode;
		else if(auto actor = actor_of(m_main_actor); actor && m_memory.contains(actor + 4, 4))
			if(auto standard = m_memory.u32(actor + 4); standard && m_memory.contains(standard + 0x21, 1) && m_memory.u8(standard + 0x21) == 0)
				mode = 2;
		++restart_count;
		// 0x403150 calls 0x409D40 before resetting actors (and 0x4032A0 calls it again at the end).
		// Use the same time origin as a fresh VM so reset animations and script timers agree.
		set_paused(false);
		m_ticks = m_clock_skipped = 0;
		m_clock = m_paused_clock = 0;
		m_particles.restart_level();
		// 0x4064D0 temporarily changes the reset transforms; 0x403150 restores the original saved
		// transforms after mode-4 reset, whereas 0x4032A0 (mode 2) clears 0x500FAB first so the
		// full restart returns to the level start.
		auto saved_placements = m_start_placements;
		if(mode != 2)
		{
			if(return_player_placement) m_start_placements[m_main_actor] = *return_player_placement;
			if(return_camera_placement)
				for(auto self : m_actors)
					if(auto actor = actor_of(self); actor && m_memory.u32(actor + 0x10))
					{
						m_start_placements[self] = *return_camera_placement;
						break;
					}
		}
		return_player_placement.reset();
		return_camera_placement.reset();
		for(auto self : m_generated.alive())
		{
			remove(self);
			m_generated.release(self);
		}
		for(auto self : m_actors)
		{
			auto actor = actor_of(self), standard = actor ? m_memory.u32(actor + 4) : 0;
			if(!standard) continue;
			// A stamp from the old timeline must never skip a new frame,
			// even on actors whose persistent state survives the return.
			m_memory.write<std::uint32_t>(standard + 0x18, 0);
			auto type = m_memory.u32(standard + 0x14);
			auto flags = m_memory.u8(standard + 0x29);
			if(mode != 2 && type > 2 && !((type == 3 || type == 5) && !(flags & 1))) continue;
			reset_actor(self, mode);
			// 0x4132A0 case 2 clears removed bit 0x1, sets activable bit 0x2, then copies the
			// saved low 3 bits from standard +0x32 into +0x29 (0x4132A0 end: param_2 == 2).
			// Case 4 clears 0x1 and 0x4 and sets 0x2.
			const std::uint8_t restored = (mode == 2 && m_memory.contains(standard, 0x33))
				? std::uint8_t((flags & 0xF8u) | (m_memory.u8(standard + 0x32) & 0x07u))
				: std::uint8_t((flags & ~5u) | 2u);
			if(restored & 1u) remove(self, false);
			else restore(self);
			m_memory.write<std::uint8_t>(standard + 0x29, restored);
			auto data = m_memory.u32(actor);
			if(data && m_memory.contains(data, 0x103))
			{
				// 0x418340 restores the initial draw flags and transparency too.
				m_memory.write<std::uint32_t>(self + 0x2C, m_memory.u32(data + 0xE4));
				m_memory.write<std::uint32_t>(data + 0xE8, m_memory.u32(data + 0xE4));
				m_memory.write<float>(self + 0x38, float(m_memory.u8(data + 0x102)));
			}
			reset_dynamics(m_memory, actor);
			reinstall_state_mechanics(m_memory, actor);
			auto collision = m_memory.u32(actor + 0x14);
			if(collision && m_memory.contains(collision, 0x66)) m_memory.write<std::uint8_t>(collision + 0x65, 0);
		}
		m_start_placements = std::move(saved_placements);
		m_wake_sectors.clear();
		m_sector_members.clear();
		m_actor_sectors.clear();
		run_order.clear();
		run_order_source = 0;
		run_order_sector = 0xFFFFFFFF;
		main_actor_carried = main_region_deferred = false;
		// Frame numbers from before mean nothing now, and no Lum is awake by the camera's look alone.
		m_left_at.clear();
		m_page_asker = m_page_asked = 0;
		m_page_waited.reset();
		m_jump_asked.reset();
		m_seen_lums.clear();
		m_seen_sector.reset();
		m_supports.clear();
		m_attachments.clear();
		m_surface_cache = {};
		m_channel_placements.clear();
		m_channel_scales.clear();
		m_channel_moves.clear();
		m_channel_transforms.clear();
		m_channel_draws.clear();
		m_locked_channels.clear();
		m_channel_edits.clear();
		auto clear_screen_flags = [&](std::uint32_t so) {
			if(so && m_memory.contains(so + 0x30, 4) && (m_memory.u32(so + 0x30) & 0x20u))
				m_memory.write<std::uint32_t>(so + 0x30, m_memory.u32(so + 0x30) & ~0x21u);
		};
		for(const auto& [so, _] : m_screen.objects) clear_screen_flags(so);
		for(const auto& layer : m_screen_stack)
			for(const auto& [so, _] : layer.objects) clear_screen_flags(so);
		m_screen = {};
		m_screen_stack.clear();
		effects_paused = false;
		m_camera_motion = {};
		m_sounds.clear();
		if(m_animations) install_level_events(m_memory, *m_animations);
		// 0x403150 ends by re-sending the stored music event (0x40A5B0(0) -> 0x452D20), so the
		// theme comes back after the restart stopped the sounds; a full death (0x4032A0) first
		// puts the level's startup event back into that slot (0x40A5A0(0x5013CC, 0)).
		if(mode == 2 && startup_channel_1_event)
			saved_channel_1_event = current_channel_1_event = startup_channel_1_event;
		replay_saved_channel_1();
	}

	void interpreter::think(std::uint32_t self)
	{
		if(before_think && before_think(self)) return;
		std::uint32_t actor = actor_of(self);
		if(!actor || removed(self) || !brain_runs(self))
			return;
		if(!m_start_placements.contains(self))
			if(auto placed = global_placement(m_memory, self))
				m_start_placements.emplace(self, *placed);
		std::uint32_t data = m_memory.u32(actor + actor_field::data_3d);
		// 0x418880, 0x4188C0: the game thinks on every (period + 1)th frame (procedure 341).
		bool game_thinks = true;
		if(data)
		{
			std::int8_t counter = std::int8_t(m_memory.u8(data + data_3d_field::brain_counter) + 1);
			if(counter >= std::int8_t(m_memory.u8(data + data_3d_field::brain_period)))
				counter = 0;
			m_memory.write<std::int8_t>(data + data_3d_field::brain_counter, counter);
			game_thinks = counter == 0;
			if(!game_thinks && honour_brain_period)
				return;
		}
		std::uint32_t brain = m_memory.u32(actor + actor_field::brain);
		if(!brain || !m_memory.contains(brain, 4))
			return;
		std::uint32_t mind = m_memory.u32(brain);
		if(!mind || !m_memory.u32(mind + mind_field::model))
			return;
		// The frames thought so far, which "every N frames" ifs test (keywords 2..5). Thinking on
		// every tick anyway (our default), the count still only goes up when the game would think, and
		// in between those ifs don't fire: a slowed brain keeps the game's timing there. The shot
		// thinks every 2nd frame, so its "every 4 frames" countdown of shots too many is 128 ms, as
		// in the real game (tools/r2live.py --generated).
		if(data && game_thinks)
		{
			std::uint16_t frame = std::uint16_t(m_memory.read<std::uint16_t>(data + data_3d_field::frame) + 1);
			m_memory.write<std::uint16_t>(data + data_3d_field::frame, frame);
			m_frame = std::uint8_t(frame);
		}
		else if(data)
			m_frame = 1; // odd: no "every N frames" if passes
		else
			m_frame = 0;

		m_acting = 0;
		// Every actor starts outside any macro, even when a script error ended the last one inside.
		m_macro_depth = 0;
		m_macro_node = 0;
		bool reflex_took_over = false;
		if(std::uint32_t reflex = m_memory.u32(mind + mind_field::reflex); reflex && !(skip_reflex && skip_reflex(self)))
		{
			m_memory.write<std::uint8_t>(mind + mind_field::running_normal, 0);
			reflex_took_over = run(self, reflex);
		}
		if(!reflex_took_over)
		{
			if(std::uint32_t normal = m_memory.u32(mind + mind_field::normal))
			{
				if(on_think) on_think(self);
				m_memory.write<std::uint8_t>(mind + mind_field::running_normal, 1);
				run(self, normal);
			}
		}
	}

	// --- Macros (0x480220) ---------------------------------------------------------------------

	std::uint32_t interpreter::subroutine(std::uint32_t self, std::uint32_t at, value& out)
	{
		std::uint32_t macro = node(at).param;
		std::uint32_t saved = m_memory.u32(macro), running = m_memory.u32(macro + 4);
		auto reset = [&] { m_memory.write<std::uint32_t>(running, m_memory.u32(saved)); };
		m_macro_depth++;
		std::uint32_t outer = m_macro_node;
		m_macro_node = at;

		std::uint32_t actions = m_memory.u32(m_intelligence + intelligence_field::actions);
		std::uint8_t capacity = actions ? m_memory.u8(actions + actions_field::capacity) : 0;
		std::uint8_t entry = find_action(m_intelligence, m_script);
		if(entry >= capacity)
			reset();
		else if(resume_action(m_intelligence, entry) != m_macro_node)
			reset();

		value result;
		block(self, m_memory.u32(running), result);
		m_macro_depth--;
		std::uint8_t flags = std::uint8_t(result.word());
		if(flags & (flow::end | flow::restart))
		{
			reset();
			out = flags & flow::end ? value::of(value_type::nothing, 0) : result;
			m_macro_node = outer;
			return at + node_size;
		}
		// Waiting inside the macro: remember where, and come back to this node.
		entry = find_action(m_intelligence, m_script);
		if(entry < capacity)
		{
			std::uint32_t where = resume_action(m_intelligence, entry);
			if(node(where).type != std::uint8_t(node_type::subroutine))
				m_memory.write<std::uint32_t>(running, where);
			pop_action(m_intelligence);
			push_action(m_intelligence, m_script, m_macro_node);
		}
		out = result;
		m_macro_node = outer;
		return at;
	}

	// --- Meta-actions (0x480A50) ---------------------------------------------------------------

	std::uint32_t interpreter::meta_action(std::uint32_t self, std::uint32_t at, value& out)
	{
		std::uint32_t index = node(at).param;
		std::uint32_t key = m_macro_depth ? m_macro_node : at;
		std::uint32_t actions = m_memory.u32(m_intelligence + intelligence_field::actions);
		if(!actions)
		{
			out = value::of(value_type::nothing, 0);
			return skip(at);
		}
		std::uint8_t capacity = m_memory.u8(actions + actions_field::capacity);
		auto h = m_metas.find(index);
		std::uint8_t entry = find_action(m_intelligence, m_script, key);
		m_memory.write<std::uint8_t>(actions + actions_field::current, entry);
		auto scratch = [&](std::uint8_t e) { return m_memory.u32(actions + actions_field::entries) + e * action_field::size; };
		if(entry < capacity)
		{
			// Resuming: check whether it's done.
			std::uint32_t next = skip(at);
			std::uint8_t flags = h == m_metas.end() ? 0 : h->second.check(*this, self, scratch(entry));
			out = value::of(value_type::nothing, flags);
			m_acted = true;
			return next;
		}
		drop_actions_after(m_intelligence, m_script);
		entry = free_action(m_intelligence);
		m_memory.write<std::uint8_t>(actions + actions_field::current, entry);
		if(entry >= capacity)
		{
			out = value::of(value_type::nothing, 0);
			return skip(at);
		}
		push_action(m_intelligence, m_script, at);
		m_acted = true;
		call c{ *this, self, at + node_size, index };
		if(h == m_metas.end())
		{
			note_missing("meta_action", index);
			out = value::of(value_type::nothing, 0);
			return skip(at);
		}
		std::uint32_t next = h->second.start(c, scratch(entry));
		out = value::of(value_type::nothing, h->second.check(*this, self, scratch(entry)));
		return next;
	}

	// --- The table of actions in progress ------------------------------------------------------

	std::uint8_t interpreter::find_action(std::uint32_t intelligence, std::uint8_t script) const
	{
		std::uint32_t actions = m_memory.u32(intelligence + intelligence_field::actions);
		if(!actions)
			return 0;
		std::uint8_t capacity = m_memory.u8(actions + actions_field::capacity);
		if(!m_memory.u8(actions + actions_field::used))
			return capacity;
		std::uint32_t entries = m_memory.u32(actions + actions_field::entries);
		for(std::uint8_t i = 0; i < capacity; i++)
		{
			std::uint32_t e = entries + i * action_field::size;
			if(m_memory.u8(e + action_field::used) && m_memory.u8(e + action_field::script) == script)
				return i;
		}
		return capacity;
	}

	std::uint8_t interpreter::find_action(std::uint32_t intelligence, std::uint8_t script, std::uint32_t key) const
	{
		std::uint32_t actions = m_memory.u32(intelligence + intelligence_field::actions);
		std::uint8_t capacity = m_memory.u8(actions + actions_field::capacity);
		if(!m_memory.u8(actions + actions_field::used))
			return capacity;
		std::uint32_t entries = m_memory.u32(actions + actions_field::entries);
		for(std::uint8_t i = 0; i < capacity; i++)
		{
			std::uint32_t e = entries + i * action_field::size;
			if(m_memory.u8(e + action_field::used) && m_memory.u8(e + action_field::script) == script && m_memory.u32(e + action_field::node) == key)
				return i;
		}
		return capacity;
	}

	std::uint8_t interpreter::free_action(std::uint32_t intelligence) const
	{
		std::uint32_t actions = m_memory.u32(intelligence + intelligence_field::actions);
		std::uint8_t capacity = m_memory.u8(actions + actions_field::capacity);
		if(m_memory.u8(actions + actions_field::used) >= capacity)
			return capacity;
		std::uint32_t entries = m_memory.u32(actions + actions_field::entries);
		for(std::uint8_t i = 0; i < capacity; i++)
			if(!m_memory.u8(entries + i * action_field::size + action_field::used))
				return i;
		return capacity;
	}

	void interpreter::write_action(std::uint32_t intelligence, std::uint8_t entry, std::uint8_t script, std::uint32_t node_at, bool used)
	{
		std::uint32_t actions = m_memory.u32(intelligence + intelligence_field::actions);
		std::uint32_t e = m_memory.u32(actions + actions_field::entries) + entry * action_field::size;
		m_memory.write<std::uint8_t>(e + action_field::pending, m_pending ? 1 : 0);
		m_memory.write<std::uint8_t>(e + action_field::signal, m_signal);
		m_memory.write<std::uint8_t>(e + action_field::used, used ? 1 : 0);
		m_memory.write<std::uint32_t>(e + action_field::node, node_at);
		m_memory.write<std::uint8_t>(e + action_field::script, script);
		auto scratch = m_memory.span(e, action_field::scratch);
		std::fill(scratch.begin(), scratch.end(), std::byte(0));
	}

	void interpreter::push_action(std::uint32_t intelligence, std::uint8_t script, std::uint32_t node_at)
	{
		std::uint32_t actions = m_memory.u32(intelligence + intelligence_field::actions);
		std::uint8_t current = m_memory.u8(actions + actions_field::current);
		std::uint32_t e = m_memory.u32(actions + actions_field::entries) + current * action_field::size;
		if(m_memory.u8(e + action_field::used))
			return;
		write_action(intelligence, current, script, node_at, true);
		m_memory.write<std::uint8_t>(actions + actions_field::used, std::uint8_t(m_memory.u8(actions + actions_field::used) + 1));
	}

	void interpreter::pop_action(std::uint32_t intelligence)
	{
		std::uint32_t actions = m_memory.u32(intelligence + intelligence_field::actions);
		if(!actions)
			return;
		std::uint8_t current = m_memory.u8(actions + actions_field::current);
		std::uint32_t e = m_memory.u32(actions + actions_field::entries) + current * action_field::size;
		if(!m_memory.u8(e + action_field::used))
			return;
		write_action(intelligence, current, 0, 0, false);
		m_memory.write<std::uint8_t>(actions + actions_field::used, std::uint8_t(m_memory.u8(actions + actions_field::used) - 1));
	}

	void interpreter::drop_actions_after(std::uint32_t intelligence, std::uint8_t script)
	{
		std::uint32_t actions = m_memory.u32(intelligence + intelligence_field::actions);
		if(!actions || !m_memory.u8(actions + actions_field::used))
			return;
		std::uint8_t capacity = m_memory.u8(actions + actions_field::capacity);
		std::uint32_t entries = m_memory.u32(actions + actions_field::entries);
		for(std::uint8_t i = 0; i < capacity; i++)
		{
			std::uint32_t e = entries + i * action_field::size;
			if(m_memory.u8(e + action_field::used) && m_memory.u8(e + action_field::script) > script)
			{
				write_action(intelligence, i, 0, 0, false);
				m_memory.write<std::uint8_t>(actions + actions_field::used, std::uint8_t(m_memory.u8(actions + actions_field::used) - 1));
			}
		}
	}

	void interpreter::drop_schedule_actions(std::uint32_t intelligence)
	{
		std::uint32_t actions = m_memory.u32(intelligence + intelligence_field::actions);
		if(!actions || !m_memory.u8(actions + actions_field::used))
			return;
		std::uint8_t capacity = m_memory.u8(actions + actions_field::capacity);
		std::uint32_t entries = m_memory.u32(actions + actions_field::entries);
		for(std::uint8_t i = 0; i < capacity; i++)
		{
			std::uint32_t e = entries + i * action_field::size;
			if(m_memory.u8(e + action_field::used) && m_memory.u8(e + action_field::script) == 0)
			{
				write_action(intelligence, i, 0, 0, false);
				m_memory.write<std::uint8_t>(actions + actions_field::used, std::uint8_t(m_memory.u8(actions + actions_field::used) - 1));
			}
		}
	}

	void interpreter::clear_actions(std::uint32_t intelligence)
	{
		std::uint32_t actions = m_memory.u32(intelligence + intelligence_field::actions);
		if(!actions)
			return;
		std::uint8_t capacity = m_memory.u8(actions + actions_field::capacity);
		for(std::uint8_t i = 0; i < capacity; i++)
			write_action(intelligence, i, 0, 0, false);
		m_memory.write<std::uint8_t>(actions + actions_field::used, 0);
	}

	std::uint32_t interpreter::resume_action(std::uint32_t intelligence, std::uint8_t entry)
	{
		std::uint32_t actions = m_memory.u32(intelligence + intelligence_field::actions);
		std::uint32_t e = m_memory.u32(actions + actions_field::entries) + entry * action_field::size;
		m_pending = m_memory.u8(e + action_field::pending) != 0;
		m_signal = m_memory.u8(e + action_field::signal);
		return m_memory.u32(e + action_field::node);
	}
}
