#include "test_util.h"
#include "../src/renderer/backdrop.h"
#include "../src/renderer/eye_portals.h"
#include "../src/renderer/transparent_order.h"

#include <bit>
#include <cctype>
#include <set>

#include <openrayman/bnm_bank.h>
#include <openrayman/actor.h>
#include <openrayman/animation.h>
#include <openrayman/brain.h>
#include <openrayman/collision.h>
#include <openrayman/input.h>
#include <openrayman/game/animation_player.h>
#include <openrayman/game/cutscene_skip.h>
#include <openrayman/game/rumble.h>
#include <openrayman/game/handlers.h>
#include <openrayman/game/interpreter.h>
#include <openrayman/game/input.h>
#include <openrayman/game/level_name.h>
#include <openrayman/game/live_memory.h>
#include <openrayman/game/sound_slots.h>
#include <openrayman/game/visibility.h>
#include <openrayman/game/saves.h>
#include <openrayman/game/first_visit.h>
#include <openrayman/game/gameplay_fixes.h>
#include <openrayman/game/ship_panel.h>
#include <openrayman/cnt_archive.h>
#include <openrayman/error.h>
#include <openrayman/game_data.h>
#include <openrayman/geometry.h>
#include <openrayman/gf_texture.h>
#include <openrayman/level_header.h>
#include <openrayman/light.h>
#include <openrayman/mask.h>
#include <openrayman/memory_image.h>
#include <openrayman/pointer_stream.h>
#include <openrayman/game/dialog.h>
#include <openrayman/game/device_glyphs.h>
#include <openrayman/game/dialogue_button.h>
#include <openrayman/relocation.h>
#include <openrayman/scene.h>
#include <openrayman/sna_file.h>
#include <openrayman/texture_table.h>

#include <doctest/doctest.h>
#include <fstream>

#include <algorithm>
#include <cmath>
#include <format>
#include <cstdint>
#include <map>
#include <tuple>

using namespace openrayman;

TEST_CASE("transparent triangles use corner depth and reverse equal-depth submission")
{
	// A long triangle reaches behind the nearer one even though two of its corners are close.
	const auto spanning = transparent_sort_key::from_depths({2, 3, 100}, 0, false);
	const auto near = transparent_sort_key::from_depths({20, 20, 20}, 1, false);
	CHECK(spanning < near);
	// Coincident layers: the water is submitted first, the vortex second. The queue is a stack.
	const auto water = transparent_sort_key::from_depths({20, 25, 30}, 0, false);
	const auto vortex = transparent_sort_key::from_depths({20, 25, 30}, 1, false);
	CHECK(vortex < water);
	CHECK_FALSE(water < vortex);
	const auto screen = transparent_sort_key::from_depths({1000, 1000, 1000}, 2, true);
	CHECK(near < screen);
}

TEST_CASE("real data: pause swirl materials retain offsets, depth rules and saved grey colours")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Learn_10");
	const auto* block = files.memory.find({5, 1}); REQUIRE(block);
	actor_object object;
	object.physical_object = memory_location{block, 0x65BF84};
	actor_set actors;
	std::vector<std::optional<std::size_t>> meshes;
	std::vector<std::optional<vec3>> scales;
	add_meshes(actors, files.memory, {object}, meshes, scales);
	REQUIRE(actors.meshes.size() == 1);
	const auto& mesh = actors.meshes[0];
	CHECK(mesh.lod_count == 1);
	CHECK(mesh.vertices.size() == 258);
	REQUIRE(mesh.colour_sets.size() == 1);
	REQUIRE(mesh.colour_sets[0].size() == 1);
	REQUIRE(mesh.colour_sets[0][0].size() == 258);
	CHECK((mesh.colour_sets[0][0][0] == saved_vertex_colour{109,109,109,255}));
	REQUIRE(mesh.elements.size() == 2);
	for(std::size_t i = 0; i < 2; ++i)
	{
		CHECK(mesh.elements[i].triangles.size() == 240);
		REQUIRE(mesh.elements[i].material);
		const auto& material = *mesh.elements[i].material;
		REQUIRE(material.texture);
		CHECK(material.flags == (i == 0 ? 0x45DC03FFu : 0x4DDC03FFu));
		CHECK(material.texture->flags == (i == 0 ? 0x80000048u : 0x80000008u));
		CHECK(bool(material.texture_draw_flags() & 0x08000000) == (i == 1));
		CHECK((material.texture_draw_flags() & 0x400) == 0);
		CHECK(material.scroll[0] == doctest::Approx(i == 0 ? 0.01f : 0.005f));
		CHECK(material.scroll_offset == material.scroll);
		CHECK(material.scroll[1] == 0);
	}
}

TEST_CASE("additive fullbright requires the texture and both material flags")
{
	visual_material m;
	m.texture.emplace();
	m.texture->flags = texture_flag::additive;
	m.flags = 0x4DDC03FF;
	CHECK(m.additive_fullbright());
	m.flags &= ~0x04000000u;
	CHECK_FALSE(m.additive_fullbright());
	m.flags = 0x4DDC03FF & ~8u;
	CHECK_FALSE(m.additive_fullbright());
	m.flags = 0x4DDC03FF;
	m.texture->flags = 0;
	CHECK_FALSE(m.additive_fullbright());
}

TEST_CASE("real data: Jail_10 far backdrop sector contains only static mountain scenery")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Jail_10");
	const auto header = read_level_header(files);
	scene tree(files.memory, header);
	const auto lights = read_lights(files.memory, tree);
	REQUIRE(lights.sectors.size() == 9);
	CHECK(lights.sectors[7].node == 81);
	CHECK(lights.sectors[7].is_virtual);
	std::size_t objects = 0;
	for(const auto& placed : static_geometry(files.memory, tree))
	{
		if(lights.sector_of(tree, placed.node) != 7) continue;
		++objects;
		CHECK(placed.node == 82);
		CHECK(placed.visible);
		CHECK(placed.object.look == look_at::none);
		CHECK(placed.object.sprites.empty());
		CHECK(placed.object.vertices.size() == 31);
		CHECK(placed.object.elements.size() == 7);
	}
	CHECK(objects == 1);
	// The crack the intro camera emerges from remains real foreground rock.
	const auto geometry = static_geometry(files.memory, tree);
	const auto crack = std::ranges::find(geometry, 17u, &placed_geometry::node);
	REQUIRE(crack != geometry.end());
	CHECK(lights.sector_of(tree, crack->node) == 0);
	CHECK(crack->object.vertices.size() == 22);
	CHECK(crack->object.elements.size() == 2);
	for(std::size_t i = 0; i < tree.nodes().size(); ++i)
		if(tree.node(i).type == super_object_type::actor)
			CHECK(lights.sector_of(tree, i) != 7);
}

TEST_CASE("real data: Chase_22's freed Teensie hops up the tree through its trunk")
{
	// Node 76 has no collision set, so nothing stops him (0x494290). With a body of our own he slid
	// along the trunk on his fifth hop, missed the ledge and fell out of the level (user, 2026-12-24).
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Chase_22");
	auto header = read_level_header(files); scene tree(files.memory, header);
	auto bank = read_animation_bank(files); game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman); game::register_handlers(vm); game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files); vm.set_animations(&bank);
	vm.set_world(game::world_collision(static_collision(files.memory, tree))); game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes()) if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	auto teensie = tree.node(76).at.address(), cage = tree.node(46).at.address();
	CHECK(m.u32(vm.actor_of(teensie) + 0x14) == 0);
	game::input keys(m, read_input_actions(files));
	float lowest = 100;
	vec3 at{};
	for(int tick = 0; tick < 1000; ++tick)
	{
		if(tick == 90) // the cage is open: custom bit 28
		{
			auto standard = m.u32(vm.actor_of(cage) + 4);
			m.write<std::uint32_t>(standard + 0x24, m.u32(standard + 0x24) | (1u << 27));
		}
		game::write_transform(m, rayman, { 62.8f, 353.0f, -25.4f }, { 1, 0, 0, 0, 1, 0, 0, 0, 1 });
		keys.step(); game::step(vm, actors);
		auto placement = game::global_placement(m, teensie); REQUIRE(placement);
		at = { placement->m[0][3], placement->m[1][3], placement->m[2][3] };
		if(tick > 750) lowest = std::min(lowest, at[2]);
	}
	CHECK(at[0] == doctest::Approx(52.30f).epsilon(0.01));
	CHECK(at[1] == doctest::Approx(338.67f).epsilon(0.01));
	CHECK(at[2] == doctest::Approx(19.97f).epsilon(0.01));
	CHECK(lowest > 8.0f);
}

TEST_CASE("real data: Chase_10's curved deck waits for a script to show it")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Chase_10");
	auto header = read_level_header(files); scene tree(files.memory, header);
	auto geometry = static_geometry(files.memory, tree);
	std::vector<std::size_t> hidden;
	for(const auto& piece : geometry) if(!piece.visible) hidden.push_back(piece.node);
	REQUIRE(hidden == std::vector<std::size_t>{ 228 });
	CHECK(std::ranges::find(geometry, 228u, &placed_geometry::node)->scripted);
	// Its switch (node 123) shows it, and makes it solid, when Rayman reaches node 122.
	auto bank = read_animation_bank(files); game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman); game::register_handlers(vm); game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files); vm.set_animations(&bank);
	vm.set_world(game::world_collision(static_collision(files.memory, tree))); game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes()) if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	auto deck = tree.node(228).at.address();
	game::input keys(m, read_input_actions(files));
	for(int tick = 0; tick < 240; ++tick)
	{
		if(tick == 60) CHECK((m.u32(deck + 0x30) & 3) == 3);
		if(tick >= 60) game::write_transform(m, rayman, { 114.2f, 56.3f, 24.5f }, { 1, 0, 0, 0, 1, 0, 0, 0, 1 });
		keys.step(); game::step(vm, actors);
	}
	CHECK((m.u32(deck + 0x30) & 3) == 0);
}

TEST_CASE("real data: Batam_10's far sky and mountains hold scenery only")
{
	const auto recipe = std::ranges::find(backdrop_recipes, std::string_view("Batam_10"), &backdrop_recipe::level);
	REQUIRE(recipe != std::end(backdrop_recipes));
	REQUIRE(recipe->sectors.size() == 1);
	REQUIRE(recipe->skies.size() == 1);
	CHECK(recipe->sky_drift == 1.0f); // the clouds keep the game's speed
	CHECK_FALSE(recipe->sky_floor);
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Batam_10");
	scene tree(files.memory, read_level_header(files));
	const auto lights = read_lights(files.memory, tree);
	std::size_t sky = 0, mountains = 0;
	for(const auto& placed : static_geometry(files.memory, tree))
	{
		const auto sector = lights.sector_of(tree, placed.node);
		if(sector == recipe->skies[0]) ++sky;
		if(sector == recipe->sectors[0]) ++mountains;
	}
	CHECK(sky == 1);
	CHECK(mountains == 1);
}

TEST_CASE("real data: Jail_20 backdrop recipe excludes the chute and solid scenery")
{
	const auto recipe = std::ranges::find(backdrop_recipes, std::string_view("Jail_20"), &backdrop_recipe::level);
	REQUIRE(recipe != std::end(backdrop_recipes));
	REQUIRE(recipe->sectors.size() == 1);
	CHECK(recipe->sectors[0] == 0);
	CHECK(recipe->skies.empty()); // the sky shell shares sector 0 with the mountains
	CHECK(recipe->anchor[0] == doctest::Approx(393.22f));
	CHECK(recipe->anchor[1] == doctest::Approx(321.303f));
	CHECK(recipe->anchor[2] == doctest::Approx(275.931f));
	CHECK(recipe->parallax == doctest::Approx(0.1f));
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Jail_20");
	scene tree(files.memory, read_level_header(files));
	const auto lights = read_lights(files.memory, tree);
	REQUIRE(lights.sectors.size() == 14);
	CHECK(lights.sectors[0].node == 34);
	std::vector<std::size_t> nodes;
	for(const auto& placed : static_geometry(files.memory, tree))
	{
		if(lights.sector_of(tree, placed.node) != 0) continue;
		nodes.push_back(placed.node);
		CHECK(placed.visible);
		CHECK(placed.object.look == look_at::none);
		CHECK(placed.object.sprites.empty());
		const auto& ipo = tree.node(placed.node);
		REQUIRE(ipo.data);
		const auto physical = files.memory.follow(*ipo.data);
		REQUIRE(physical);
		CHECK_FALSE(files.memory.follow(*physical + 4)); // no collision set on either object
		if(placed.node == 35)
		{
			CHECK(placed.object.vertices.size() == 11);
			CHECK(placed.object.elements.size() == 1);
		}
		else
		{
			CHECK(placed.node == 36);
			CHECK(placed.object.vertices.size() == 27);
			CHECK(placed.object.elements.size() == 7);
			for(const auto& e : placed.object.elements)
			{
				REQUIRE(e.material);
				REQUIRE(e.material->texture);
				CHECK(e.material->texture->name.starts_with("textures_vallee\\"));
			}
		}
	}
	CHECK(nodes == std::vector<std::size_t>{ 35, 36 });
	// The trigger/exit remains in ordinary sector 12; the landing actors likewise
	// still draw normally even when their live sector is the backdrop's sector 0.
	CHECK(lights.sector_at(recipe->anchor) == 12);
	CHECK(lights.sector_of(tree, 58) == 8);
	CHECK(lights.sector_of(tree, 13) == std::nullopt); // actors live in the dynamic tree
}

TEST_CASE("real data: Jail_20 cell hides its white panel and selects blue beam meshes")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	auto files = load_level_files(*game, "Jail_20");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto geometry = static_geometry(files.memory, tree);
	for(std::size_t node : { 44u, 45u, 46u })
	{
		auto found = std::ranges::find(geometry, node, &placed_geometry::node);
		REQUIRE(found != geometry.end());
		CHECK(found->visible == (node == 45));
	}
	// The actual beams are node 9; its startup script replaces Fix's red beam list.
	game::live_memory memory(files.memory);
	const auto self = tree.node(9).at.address();
	game::interpreter vm(memory, self);
	game::register_handlers(vm);
	vm.think(self);
	const auto data = memory.u32(memory.u32(self + 4));
	const auto* block = files.memory.find({ 0x04, 0x01 });
	REQUIRE(block);
	memory_location list{ block, 0x3EE0 };
	CHECK(memory.u32(data + 0x10) == list.address());
	auto objects = read_object_list(files.memory, list);
	REQUIRE_FALSE(objects.empty());
	REQUIRE(objects[0].physical_object);
	auto mesh_at = physical_object_geometry(files.memory, *objects[0].physical_object);
	REQUIRE(mesh_at);
	auto mesh = read_geometric_object(files.memory, *mesh_at);
	REQUIRE(mesh.elements.size() == 2);
	REQUIRE(mesh.elements[0].material);
	REQUIRE(mesh.elements[0].material->texture);
	CHECK(mesh.elements[0].material->texture->name == "effets_speciaux\\faisc2_txy_adnzw.tga");
	CHECK((mesh.elements[0].material->texture->flags & 0x20) != 0);
}

TEST_CASE("real data: Ubisoft arc saved vertex colours follow its physical object")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	auto files = load_level_files(*game, "Jail_10");
	const auto* block = files.memory.find({ 0x05, 0x02 });
	REQUIRE(block);
	actor_object object;
	object.physical_object = memory_location{ block, 0x61AC4 };
	actor_set set;
	std::vector<std::optional<std::size_t>> meshes;
	std::vector<std::optional<vec3>> scales;
	add_meshes(set, files.memory, { object }, meshes, scales);
	REQUIRE(meshes.size() == 1);
	REQUIRE(meshes[0]);
	const auto& sets = set.meshes[*meshes[0]].colour_sets;
	REQUIRE(sets.size() == 1);
	REQUIRE(sets[0].size() == 1);
	REQUIRE(sets[0][0].size() == 10);
	CHECK((sets[0][0][0] == saved_vertex_colour{ 255, 255, 36, 255 }));
}

TEST_CASE("real data: level startup music events")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	for(const auto& [level, event] : { std::pair{"Menu", 0x01160000u},
		std::pair{"Mapmonde", 0x01160000u}, std::pair{"Learn_10", 0x00090009u} })
	{
		auto header = read_level_header(load_level_files(*game, level));
		REQUIRE(header.startup_sound);
		CHECK(*header.startup_sound == event);
	}
}

TEST_CASE("real data: Menu Teensy hat morph records")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	auto files = load_level_files(*game, "Menu");
	auto bank = read_animation_bank(files);
	REQUIRE(bank.animations.size() > 316);
	const auto& a = bank.animations[316];
	CHECK(a.morphs == 10);
	for(unsigned frame : { 48u, 49u })
	{
		auto channels = pose(bank, 316, frame);
		auto channel = std::ranges::find_if(channels, [](const auto& c) { return c.id == 12; });
		REQUIRE(channel != channels.end());
		CHECK(channel->object == 11);
		REQUIRE(channel->morph);
		CHECK(channel->morph->target == 16);
		CHECK(channel->morph->amount == 42);
	}
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto actors = read_actors(files.memory, tree, bank);
	auto actor = std::ranges::find_if(actors.actors, [](const auto& e) { return e.node == 29; });
	REQUIRE(actor != actors.actors.end());
	REQUIRE(actor->meshes.size() > 16);
	REQUIRE(actor->meshes[11]);
	REQUIRE(actor->meshes[16]);
	const auto& source = actors.meshes[*actor->meshes[11]];
	const auto& target = actors.meshes[*actor->meshes[16]];
	CHECK(source.vertices.size() == target.vertices.size());
	CHECK(source.normals.size() == target.normals.size());
	CHECK(source.elements.size() == target.elements.size());
	CHECK(source.sprites.empty());
	CHECK(target.sprites.empty());
	CHECK(source.skipped_types.empty());
	CHECK(target.skipped_types.empty());
	CHECK_FALSE(source.vertices.empty());
	auto posed_actor = *actor;
	posed_actor.animation = 316;
	std::vector<posed_part> parts;
	pose_actor(posed_actor, bank, 48, parts);
	CHECK(std::ranges::any_of(parts, [&](const auto& part) {
		return part.mesh == *actor->meshes[11] && part.morph_mesh == actor->meshes[16] && part.morph_amount == 42;
	}));
}

TEST_CASE("mask: decoding is its own inverse")
{
	std::vector<std::byte> data = { std::byte(1), std::byte(2), std::byte(3), std::byte(250) };
	auto original = data;
	mask(1234).decode(data);
	CHECK(data != original);
	mask(1234).decode(data);
	CHECK(data == original);
}

// Builds a masked SNA file from plain block descriptions.
struct sna_builder
{
	bytes plain;

	sna_builder& block(std::uint8_t module, std::uint8_t id, std::uint32_t base, std::uint32_t reserved_end, const bytes& data)
	{
		plain.u8(module).u8(id).u8(0).u32(base);
		plain.u32(reserved_end).u32(0).u32(0).u32(static_cast<std::uint32_t>(data.data.size()));
		plain.data.insert(plain.data.end(), data.data.begin(), data.data.end());
		return *this;
	}

	std::vector<std::byte> build() const
	{
		const std::uint32_t seed = 0x6AB5CC79;
		bytes file;
		file.u32(seed);
		std::vector<std::byte> masked = plain.data;
		mask(seed).decode(masked);
		file.data.insert(file.data.end(), masked.begin(), masked.end());
		return file.data;
	}
};

static bytes& table_block(bytes& b, std::uint8_t module, std::uint8_t id, std::vector<std::pair<std::uint32_t, block_id>> pointers)
{
	b.u8(module).u8(id).u32(static_cast<std::uint32_t>(pointers.size()));
	for(auto [address, target] : pointers)
		b.u32(address).u8(target.module).u8(target.id).u8(0xCD).u8(0xCD);
	return b;
}

TEST_CASE("SNA: announcements and data blocks")
{
	bytes payload;
	payload.u32(0x11111111).u32(0x22222222);

	sna_builder sna;
	sna.block(0x0A, 0, 0x5000, 0x6000, {});                // runtime-only region
	sna.block(0x04, 0, 0x1000, 0x2000, {});                // announcement
	sna.block(0x04, 0, 0x1000, 0x2000, payload);           // the data
	sna.plain.u8(0x99).u8(0).u8(0).u32(0xFFFFFFFF);        // skipped entry

	sna_file file(sna.build());
	REQUIRE(file.blocks().size() == 1);
	CHECK(file.blocks()[0].id == block_id{ 0x04, 0 });
	CHECK(file.blocks()[0].base == 0x1000);
	CHECK(file.blocks()[0].data.size() == 8);
	CHECK(file.regions().size() == 2);
}

TEST_CASE("relocation tables: parse and reject trailing garbage")
{
	bytes b;
	b.u8(1).u32(0);
	table_block(b, 0x04, 0, { { 0x1000, { 0x04, 0 } }, { 0x1004, { 0x0A, 0 } } });

	relocation_table table = parse_relocation_table(b.data);
	CHECK(table.pointer_count() == 2);
	CHECK(table.blocks.at({ 0x04, 0 })[1].target == block_id{ 0x0A, 0 });

	b.u8(0);
	CHECK_THROWS_AS(parse_relocation_table(b.data), format_error);
}

TEST_CASE("memory image: each file's pointers use the addresses that file announced")
{
	// Fix: block 04/00 at 0x1000, pointing to itself.
	bytes fix_data;
	fix_data.u32(0x1008).u32(0).u32(0xAAAA);
	sna_builder fix;
	fix.block(0x04, 0, 0x1000, 0x2000, fix_data);
	bytes fix_table;
	fix_table.u8(1).u32(0);
	table_block(fix_table, 0x04, 0, { { 0x1000, { 0x04, 0 } } });

	// Level: believes Fix's 04/00 starts 8 bytes later, like the real levels do.
	bytes level_data;
	level_data.u32(0x1010).u32(0x5004);
	sna_builder level;
	level.block(0x04, 0, 0x1008, 0x2008, {});
	level.block(0x0A, 0, 0x5000, 0x6000, {});
	level.block(0x04, 1, 0x9000, 0x9100, level_data);
	bytes level_table;
	level_table.u8(1).u32(0);
	table_block(level_table, 0x04, 1, { { 0x9000, { 0x04, 0 } }, { 0x9004, { 0x0A, 0 } } });

	memory_image image;
	image.add(sna_file(fix.build()), parse_relocation_table(fix_table.data));
	image.add(sna_file(level.build()), parse_relocation_table(level_table.data));

	const sna_block* fix_block = image.find({ 0x04, 0 });
	const sna_block* level_block = image.find({ 0x04, 1 });
	REQUIRE(fix_block);
	REQUIRE(level_block);

	// Fix's own pointer: 0x1008 with Fix's base 0x1000.
	auto a = image.follow({ fix_block, 0 });
	REQUIRE(a);
	CHECK(a->block == fix_block);
	CHECK(a->offset == 8);

	// The level's pointer 0x1010 with the level's view (base 0x1008) is the same spot.
	auto b = image.follow({ level_block, 0 });
	REQUIRE(b);
	CHECK(b->block == fix_block);
	CHECK(b->offset == 8);

	// Into memory that only exists at runtime.
	auto c = image.follow({ level_block, 4 });
	REQUIRE(c);
	CHECK(c->block->data.empty());
	CHECK(c->offset == 4);

	CHECK_FALSE(image.is_pointer({ fix_block, 4 }));
	CHECK(image.check().dangling == 0);
}

// One block 05/02 at 0x1000 holding a root super object with two children, at 0x00, 0x40, 0x80.
// `break_link` leaves out the second child's back link to the first.
static memory_image three_super_objects(bool break_link = false)
{
	const std::uint32_t base = 0x1000, root = base, a = base + 0x40, b = base + 0x80;
	std::vector<std::uint32_t> words(0xC0 / 4, 0);
	std::vector<std::pair<std::uint32_t, block_id>> pointers;
	auto set = [&](std::uint32_t node, std::uint32_t field, std::uint32_t value, bool pointer) {
		words[(node - base + field) / 4] = value;
		if(pointer)
			pointers.push_back({ node + field, { 0x05, 2 } });
	};
	set(root, 0x00, super_object_type::world, false);
	set(root, 0x08, a, true);
	set(root, 0x0C, b, true);
	set(root, 0x10, 2, false);
	set(a, 0x00, super_object_type::actor, false);
	set(a, 0x14, b, true);
	set(a, 0x1C, root, true);
	set(b, 0x00, super_object_type::actor, false);
	if(!break_link)
		set(b, 0x18, a, true);
	set(b, 0x1C, root, true);

	bytes data;
	for(std::uint32_t w : words)
		data.u32(w);
	sna_builder sna;
	sna.block(0x05, 2, base, base + 0x1000, data);
	bytes table;
	table.u8(1).u32(0);
	table_block(table, 0x05, 2, pointers);

	memory_image image;
	image.add(sna_file(sna.build()), parse_relocation_table(table.data));
	return image;
}

TEST_CASE("pointer stream: pointers consume relocation entries in order")
{
	memory_image image = three_super_objects();
	bytes stream;
	stream.u32(0x1040).u32(0).u32(7).u32(0x1080);
	bytes table;
	table.u8(1).u32(0);
	table_block(table, 0x0A, 0, { { 0x1040, { 0x05, 2 } }, { 0x1080, { 0x05, 2 } } });
	relocation_table parsed = parse_relocation_table(table.data);

	pointer_stream s(stream.data, parsed, image, 0);
	CHECK(s.scan() == std::vector<std::size_t>{ 0, 12 });
	CHECK(s.peek_pointer()->offset == 0x40);
	CHECK(s.pointer()->offset == 0x40);
	CHECK_FALSE(s.pointer().has_value()); // null takes no entry
	CHECK(s.u32() == 7);
	CHECK(s.pointer()->offset == 0x80);
	CHECK(s.pointers_left() == 0);

	// Reading a data word as a pointer gets out of step with the table and is caught.
	pointer_stream wrong(stream.data, parsed, image, 0);
	wrong.skip(8);
	CHECK_THROWS_AS(wrong.pointer(), format_error);
}

TEST_CASE("scene: the super object tree is rebuilt and its links cross-checked")
{
	memory_image image = three_super_objects();
	const sna_block* block = image.find({ 0x05, 2 });
	REQUIRE(block);
	level_header header;
	header.actual_world = { block, 0x00 };
	header.dynamic_world = { block, 0x40 };
	header.inactive_dynamic_world = { block, 0x80 };
	header.father_sector = { block, 0x80 };

	scene tree(image, header);
	REQUIRE(tree.nodes().size() == 3);
	CHECK(tree.node(tree.actual_world()).children == std::vector<std::size_t>{ 1, 2 });
	CHECK(tree.node(tree.dynamic_world()).type == super_object_type::actor);
	CHECK(tree.node(2).parent == std::optional<std::size_t>(0));
	CHECK(tree.subtree_size(0) == 3);

	memory_image broken = three_super_objects(true);
	const sna_block* broken_block = broken.find({ 0x05, 2 });
	header.actual_world = { broken_block, 0x00 };
	CHECK_THROWS_AS(scene(broken, header), format_error);
}

TEST_CASE("real data: every level loads with all pointers resolved")
{
	auto dir = real_game_dir();
	if(!dir)
	{
		MESSAGE("OPENRAYMAN_GAME_DIR not set, skipping");
		return;
	}
	auto game = game_data::locate(*dir);
	REQUIRE(game.has_value());

	// Texture sizes from the GF files, to check what the PTX entries claim against.
	std::vector<cnt_archive> archives;
	for(const auto& path : game->texture_archives())
		archives.emplace_back(path);
	std::map<std::string, std::pair<std::uint32_t, std::uint32_t>> gf_sizes;
	auto gf_size = [&](const std::string& path) -> std::optional<std::pair<std::uint32_t, std::uint32_t>> {
		if(auto it = gf_sizes.find(path); it != gf_sizes.end())
			return it->second;
		for(const cnt_archive& archive : archives)
		{
			if(const cnt_entry* entry = archive.find(path))
			{
				gf_texture t = decode_gf(archive.read(*entry));
				return gf_sizes[path] = { t.width, t.height };
			}
		}
		return std::nullopt;
	};

	std::size_t references = 0, exact = 0;
	std::map<std::uint16_t, std::size_t> skipped_types;
	std::map<std::uint32_t, std::size_t> transform_types;
	std::pair<std::size_t, std::string> smallest_scene{ SIZE_MAX, "" };
	std::size_t levels_loaded = 0;
	for(const std::string& level : game->game_dsb().levels)
	{
		INFO(level);
		level_files files = load_level_files(*game, level);
		memory_image::statistics stats = files.memory.check();
		CHECK(stats.pointers > 800);
		CHECK(stats.dangling == 0);

		// The same five Fix actors join every level.
		level_header header = read_level_header(files);
		CHECK(header.fix_actors.size() == 10);
		CHECK(header.placements.size() == 5);
		REQUIRE(header.main_actor);
		CHECK(files.memory.read_u32(*header.main_actor) == 2);
		if(level == "Mapmonde")
			CHECK(*header.main_actor != header.placements.front().super_object);
		if(level == "Learn_10" || level == "Jail_20")
			CHECK(*header.main_actor == header.placements.front().super_object);

		scene tree(files.memory, header);
		smallest_scene = std::min(smallest_scene, std::pair(tree.nodes().size(), level));
		if(level == "Learn_10")
		{
			CHECK(tree.nodes().size() == 194);
			CHECK(tree.node(tree.dynamic_world()).children.size() == 83);
			CHECK(tree.subtree_size(tree.father_sector()) == 108);
		}
		CHECK(tree.node(tree.actual_world()).children.size() == 3);
		CHECK(tree.node(tree.dynamic_world()).children.size() >= header.placements.size());
		CHECK(tree.subtree_size(tree.father_sector()) >= 4);
		for(const scene_node& node : tree.nodes())
		{
			if(node.placement)
				CHECK(node.type == super_object_type::actor);
			if(!node.matrix)
				continue;
			// Transform types: 1 and 2 have identity matrices, 3 repeats its rotation in the
			// combined matrix (no scale), 4 differs.
			transform t = read_transform(files.memory, *node.matrix);
			constexpr std::array<float, 9> identity{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };
			CHECK(t.type >= 1);
			CHECK(t.type <= 4);
			if(t.type <= 2)
				CHECK((t.rotation == identity && t.matrix == identity));
			if(t.type == 3)
				CHECK(t.rotation == t.matrix);
			if(t.type == 4)
			{
				// Each row of the combined matrix is the rotation's row times a scale: the game
				// multiplies row vectors, so the matrices are stored transposed (see affine::from).
				for(int r = 0; r < 3; r++)
				{
					float dot = 0, rr = 0;
					for(int k = 0; k < 3; k++)
						dot += t.matrix[r * 3 + k] * t.rotation[r * 3 + k], rr += t.rotation[r * 3 + k] * t.rotation[r * 3 + k];
					for(int k = 0; k < 3; k++)
						CHECK(std::abs(t.matrix[r * 3 + k] - dot / rr * t.rotation[r * 3 + k]) < 1e-3f);
				}
			}
			transform_types[t.type]++;
		}

		// Static geometry: every mesh decodes, with indices in range (checked while reading), and
		// every textured material names a texture that exists.
		std::size_t meshes = 0, level_triangles = 0;
		bool stream_scrolls = false;
		for(const placed_geometry& placed : static_geometry(files.memory, tree))
		{
			meshes++;
			for(std::uint16_t type : placed.object.skipped_types)
				skipped_types[type]++;
			for(const triangle_element& e : placed.object.elements)
			{
				level_triangles += e.triangles.size();
				CHECK(e.uv_triangles.size() == e.triangles.size());
				// The Woods of Light's stream slides along v (0.0065 texture heights per frame).
				if(level == "Learn_10" && e.material && e.material->texture && e.material->texture->name.find("eau_eau") != std::string::npos)
					stream_scrolls = stream_scrolls || (e.material->scroll[0] == 0 && e.material->scroll[1] == doctest::Approx(0.0065f));
				if(e.material && e.material->texture)
					CHECK(gf_size(e.material->texture->cnt_path()).has_value());
			}
		}
		CHECK(meshes > 0);
		CHECK(level_triangles > 0);
		if(level == "Learn_10")
			CHECK(stream_scrolls);
		if(level == "Learn_10")
		{
			// Recorded from the export checked by eye (top and side views of the whole level).
			CHECK(meshes == 87);
			CHECK(level_triangles == 2604);
		}

		// Collision: every level's static collision decodes (indices checked while reading) and
		// has some; normals are unit length.
		std::vector<collision_triangle> collision = static_collision(files.memory, tree);
		CHECK(!collision.empty());
		std::size_t with_material = 0;
		for(const collision_triangle& t : collision)
		{
			CHECK(std::abs(t.normal[0] * t.normal[0] + t.normal[1] * t.normal[1] + t.normal[2] * t.normal[2] - 1) < 1e-3f);
			with_material += t.has_material;
		}
		if(level == "Learn_10") // virtual sectors (lighting only) excluded
		{
			CHECK(collision.size() == 1307);
			CHECK(with_material == 192);
		}

		// Animations: Fix's 289 plus the level's. Reading actors cross-checks each one's animation
		// reference against the bank (frame and channel counts), and posing checks every index.
		animation_bank bank = read_animation_bank(files);
		CHECK(bank.fix_animations == 289);
		CHECK(bank.animations.size() >= bank.fix_animations);
		std::vector<placed_geometry> actors = actor_geometry(files.memory, tree, bank);
		std::size_t actor_triangles = 0, actor_sprites = 0;
		for(const placed_geometry& p : actors)
		{
			for(std::uint16_t type : p.object.skipped_types)
				skipped_types[type]++;
			for(const triangle_element& e : p.object.elements)
				actor_triangles += e.triangles.size();
			for(const sprite& s : p.object.sprites)
			{
				actor_sprites++;
				if(s.material && s.material->texture)
					CHECK(gf_size(s.material->texture->cnt_path()).has_value());
			}
		}
		if(level == "Learn_10")
			CHECK(actor_sprites == 31); // the Lums and other glows, checked by eye

		// Every frame of every actor's animation, and halfway to the next, poses without bad indices.
		actor_set set = read_actors(files.memory, tree, bank);
		std::size_t pose_failures = 0, posed_frames = 0;
		for(const actor_set::entry& actor : set.actors)
		{
			std::uint16_t frames = actor.animation ? bank.animations[*actor.animation].frames : 1;
			for(std::uint16_t f = 0; f < frames; f++)
			{
				for(double offset : { 0.0, 0.5 })
				{
					std::vector<posed_part> parts;
					try
					{
						pose_actor(actor, bank, f + offset, parts);
						posed_frames++;
					}
					catch(const format_error&)
					{
						pose_failures++;
					}
				}
			}
		}
		CHECK(pose_failures == 0);
		CHECK(posed_frames > 0);

		// Every actor with a family is in one of its states, and each state's animation reference
		// agrees with the bank (read_actors checks the counts).
		std::size_t without_state = 0;
		for(const actor_set::entry& actor : set.actors)
		{
			if(actor.family && !actor.state)
				without_state++;
		}
		CHECK(without_state == 0);
		if(level == "Learn_10")
		{
			// The Lums' family (in Fix): saved in a placeholder, state 4 is the yellow Lum with wings.
			auto lum = std::ranges::find(set.actors, std::size_t(12), &actor_set::entry::node);
			REQUIRE(lum != set.actors.end());
			CHECK(lum->states.size() == 15);
			CHECK(lum->state == std::optional<std::size_t>(0));
			CHECK(lum->states[4] == std::optional<std::uint16_t>(std::uint16_t(280)));

			// Lums flap their wings with an animated texture: 4 frames of 0.035 s.
			bool wings = false;
			for(const geometric_object& mesh : set.meshes)
			{
				for(const triangle_element& e : mesh.elements)
				{
					if(!e.material || e.material->frames.size() != 4 || e.material->frames[0].texture.name.find("lum_aile01") == std::string::npos)
						continue;
					wings = true;
					for(const texture_frame& f : e.material->frames)
						CHECK(f.duration == doctest::Approx(0.035f));
				}
			}
			CHECK(wings);
		}
		if(level == "Learn_10")
		{
			// Different physical objects may share the same geometry but have different colour sets.
			std::vector<memory_location> unique;
			for(const auto& at : set.mesh_at)
				if(std::ranges::find(unique, at) == unique.end()) unique.push_back(at);
			CHECK(unique.size() == 113);
		}
		if(level == "Learn_10")
		{
			// Recorded from a render checked by eye: Rayman, Lums and props correctly posed.
			CHECK(bank.animations.size() == 450);
			CHECK(actors.size() == 176);
			CHECK(actor_triangles == 3838);
		}

		CHECK(read_texture_table(files, false).size() == 257);
		std::vector<texture_info> textures = read_texture_table(files, true);
		CHECK(!textures.empty());
		if(level == "Learn_10")
			CHECK(textures.size() == 112);
		levels_loaded++;
		for(const texture_info& t : textures)
		{
			INFO(t.name);
			auto size = gf_size(t.cnt_path());
			REQUIRE(size.has_value());
			// Equal, or (for a few textures) the archive holds a version at twice or half the size.
			auto close = [](std::uint32_t a, std::uint32_t b) { return a == b || a == 2 * b || 2 * a == b; };
			CHECK(close(t.width, size->first));
			CHECK(close(t.height, size->second));
			references++;
			exact += t.width == size->first && t.height == size->second;
		}
	}
	CHECK(levels_loaded == 70);
	CHECK(smallest_scene == std::pair<std::size_t, std::string>(14, "Raycap"));
	CHECK(exact >= references * 95 / 100);
	CHECK(transform_types == std::map<std::uint32_t, std::size_t>{ { 1, 6951 }, { 2, 3109 }, { 3, 1256 }, { 4, 290 } });
	// Every element type in the game is decoded: triangles and sprites.
	CHECK(skipped_types.empty());
}

TEST_CASE("real data: every sector's static lights")
{
	auto dir = real_game_dir();
	if(!dir)
	{
		MESSAGE("OPENRAYMAN_GAME_DIR not set, skipping");
		return;
	}
	auto game = game_data::locate(*dir);
	REQUIRE(game.has_value());

	std::map<light_type, std::size_t> types;
	std::map<int, std::size_t> targets;
	std::size_t most_in_a_sector = 0, levels_with_fog = 0, vertices = 0, outside = 0;
	for(const std::string& level : game->game_dsb().levels)
	{
		INFO(level);
		level_files files = load_level_files(*game, level);
		level_header header = read_level_header(files);
		scene tree(files.memory, header);
		level_lights lights = read_lights(files.memory, tree);
		bool fog = false;
		for(const light& l : lights.lights)
		{
			types[l.type]++;
			targets[l.targets]++;
			fog = fog || l.type == light_type::fog;
		}
		levels_with_fog += fog;
		for(const sector& s : lights.sectors)
			most_in_a_sector = std::max(most_in_a_sector, s.lights.size());

		// Each piece of static geometry belongs to a sector, and lies (nearly) inside its box.
		for(const placed_geometry& placed : static_geometry(files.memory, tree))
		{
			auto s = lights.sector_of(tree, placed.node);
			REQUIRE(s.has_value());
			sector box = lights.sectors[*s];
			for(int axis = 0; axis < 3; axis++)
				box.min[axis] -= 1, box.max[axis] += 1;
			for(const vec3& v : placed.object.vertices)
			{
				vertices++;
				outside += !box.contains(placed.world.apply(v));
			}
		}
		if(level == "Learn_10")
		{
			CHECK(lights.sectors.size() == 20);
			CHECK(lights.lights.size() == 225);
		}
	}
	// Every light type in the game is known (the reader throws otherwise).
	CHECK(types == std::map<light_type, std::size_t>{ { light_type::parallel, 189 }, { light_type::spherical, 10214 },
		{ light_type::ambient, 198 }, { light_type::parallel_other, 11 }, { light_type::fog, 128 } });
	CHECK(targets == std::map<int, std::size_t>{ { 0, 10 }, { 1, 9727 }, { 2, 736 }, { 3, 267 } });
	CHECK(most_in_a_sector == 299);
	CHECK(levels_with_fog == 62);
	// The sector boxes: all but a few vertices (0.6%) lie inside their sector's box, give or take a unit.
	CHECK(vertices == 102016);
	CHECK(outside == 605);
}

TEST_CASE("real data: actor shadows")
{
	auto dir = real_game_dir();
	if(!dir)
	{
		MESSAGE("OPENRAYMAN_GAME_DIR not set, skipping");
		return;
	}
	auto game = game_data::locate(*dir);
	REQUIRE(game.has_value());

	std::size_t with_shadow = 0, actors = 0, shown = 0;
	std::map<std::string, std::size_t> textures;
	for(const std::string& level : game->game_dsb().levels)
	{
		INFO(level);
		level_files files = load_level_files(*game, level);
		level_header header = read_level_header(files);
		scene tree(files.memory, header);
		animation_bank bank = read_animation_bank(files);
		actor_set set = read_actors(files.memory, tree, bank);
		std::size_t here = 0;
		for(const actor_set::entry& a : set.actors)
		{
			actors++;
			if(!a.shadow)
				continue;
			here++;
			shown += a.shadow->shown;
			CHECK(a.shadow->width > 0);
			CHECK(a.shadow->length > 0);
			REQUIRE(a.shadow->material.texture.has_value());
			textures[a.shadow->material.texture->name]++;
		}
		with_shadow += here;
		if(level == "Learn_10")
			CHECK(here == 4); // three of the level's, and one of Fix's (Rayman's, 0.8 by 0.8)
	}
	// Every shadow uses the same blob texture from Fix.
	CHECK(with_shadow == 152);
	// None is switched on as saved: the scripts switch them on (Rayman's) or leave them off.
	CHECK(shown == 0);
	CHECK(actors == 5107);
	CHECK(textures == std::map<std::string, std::size_t>{ { "effets_speciaux\\shadow1_mxy_aaa.tga", 152 } });
}

TEST_CASE("real data: every actor's scripts")
{
	auto dir = real_game_dir();
	if(!dir)
	{
		MESSAGE("OPENRAYMAN_GAME_DIR not set, skipping");
		return;
	}
	auto game = game_data::locate(*dir);
	REQUIRE(game.has_value());

	// The exe's handler tables: keywords, conditions, operators, functions, procedures, meta-actions.
	constexpr std::uint32_t table_size[] = { 20, 149, 28, 314, 514, 12 };
	std::size_t actors = 0, models = 0, behaviours = 0, reflexes = 0, macros = 0, scripts = 0, nodes = 0, variables = 0;
	std::size_t empty_macros = 0;
	std::size_t unprinted = 0; // operators whose argument count doesn't fit their form
	for(const std::string& level : game->game_dsb().levels)
	{
		INFO(level);
		level_files files = load_level_files(*game, level);
		level_header header = read_level_header(files);
		scene tree(files.memory, header);
		level_brains brains = read_brains(files.memory, tree);
		actors += brains.actors.size();
		models += brains.models.size();
		for(const auto& [key, m] : brains.models)
		{
			behaviours += m.behaviours.size();
			reflexes += m.reflexes.size();
			macros += m.macros.size();
			variables += m.variables.size();
			for(const dsg_variable& v : m.variables)
				CHECK(v.offset < m.defaults.size());
			std::vector<const script*> all;
			for(const auto* list : { &m.behaviours, &m.reflexes })
				for(const behaviour& b : *list)
				{
					for(const script& s : b.rules)
						all.push_back(&s);
					if(b.schedule)
						all.push_back(&*b.schedule);
				}
			for(const macro& mc : m.macros)
				if(!mc.body.nodes.empty())
					all.push_back(&mc.body);
				else
					empty_macros++;
			for(const script* s : all)
			{
				scripts++;
				nodes += s->nodes.size();
				// Every script starts one indent in and ends with an end node at indent 0.
				REQUIRE(s->nodes.size() >= 1);
				CHECK(s->nodes.back().type == std::uint8_t(node_type::end));
				CHECK((s->nodes.size() == 1 || s->nodes.front().indent == 1));
				for(const script_node& n : s->nodes)
				{
					if(n.type < std::size(table_size))
						CHECK(n.param < table_size[n.type]);
					if(n.type == std::uint8_t(node_type::subroutine))
						CHECK(std::ranges::any_of(m.macros, [&](const macro& mc) { return n.target == mc.at; }));
				}
				for(const std::string& line : describe_script(*s, m, files.memory, tree))
					unprinted += line.find("operator_") != std::string::npos;
			}
		}
		if(level == "Learn_10")
		{
			CHECK(brains.actors.size() == 82);
			CHECK(brains.models.size() == 38);
			// Rayman, Fix's actor in node 84.
			auto rayman = std::ranges::find_if(brains.actors, [](const actor_brain& b) { return b.node == 84; });
			REQUIRE(rayman != brains.actors.end());
			const ai_model& m = brains.model(*rayman);
			CHECK(m.behaviours.size() == 46);
			CHECK(m.reflexes.size() == 16);
			CHECK(m.macros.size() == 65);
			CHECK(m.variables.size() == 115);
		}
	}
	CHECK(actors == 5020);
	CHECK(models == 1944);
	CHECK(behaviours == 15679);
	CHECK(reflexes == 2151);
	CHECK(macros == 6920);
	CHECK(scripts == 37845);
	CHECK(nodes == 3319729);
	CHECK(variables == 47915);
	CHECK(empty_macros == 1); // in Astro_10
	CHECK(unprinted == 0);
}

TEST_CASE("real data: Learn_10's scripts run")
{
	auto dir = real_game_dir();
	if(!dir)
	{
		MESSAGE("OPENRAYMAN_GAME_DIR not set, skipping");
		return;
	}
	auto game = game_data::locate(*dir);
	REQUIRE(game.has_value());
	level_files files = load_level_files(*game, "Learn_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	game::live_memory memory(files.memory);
	game::interpreter vm(memory, header.placements.at(0).super_object.address());
	game::register_handlers(vm);
	// Five seconds of the game's 60 ticks per second: no actor's scripts may fail.
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor)
			actors.push_back(n.at.address());
	std::size_t errors = 0;
	for(int tick = 0; tick < 300; tick++)
		game::step(vm, actors, [&](std::uint32_t, const std::exception& e) {
			if(errors++ == 0)
				MESSAGE(std::format("tick {}, node 0x{:08X}: {}", tick, vm.last_node(), e.what()));
		});
	CHECK(errors == 0);
}

TEST_CASE("real data: cutscene bars follow the controller script")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game.has_value());
	auto files = load_level_files(*game, "Learn_10");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	game::live_memory memory(files.memory);
	game::interpreter vm(memory, header.placements.at(0).super_object.address());
	game::register_handlers(vm);
	std::vector<std::uint32_t> actors;
	for(const auto& n : tree.nodes())
		if(n.type == super_object_type::actor) actors.push_back(n.at.address());
	auto controller = tree.nodes().at(6).at.address();
	auto tick = [&] { game::step(vm, actors, [&](std::uint32_t, const std::exception& e) { FAIL(e.what()); }); };
	tick(); tick();
	vm.set_variable(controller, 58, game::value::integer(1));
	tick();
	CHECK(vm.get_variable(controller, 60).as_float() == doctest::Approx(vm.frame_ms() * 0.4f));
	for(int i = 0; i < 40; ++i) tick();
	CHECK(vm.get_variable(controller, 60).as_float() == doctest::Approx(195));
	CHECK(vm.world_view_bounds().top == 45);
	CHECK(vm.world_view_bounds().bottom == 805);
	CHECK(vm.get_variable(controller, 58).as_int() == 0);
	vm.set_variable(controller, 59, game::value::integer(1));
	for(int i = 0; i < 40; ++i) tick();
	CHECK(vm.get_variable(controller, 60).as_float() == doctest::Approx(0));
	CHECK(vm.world_view_bounds().top == 0);
	CHECK(vm.world_view_bounds().bottom == 1000);
}

TEST_CASE("channel position uses the selected part and falls back to the actor")
{
	game::live_memory m(three_super_objects());
	auto so = m.allocate(0x48), actor = m.allocate(0x38), data = m.allocate(0x118);
	auto transform = m.allocate(0x58), part = m.allocate(0x48), part_transform = m.allocate(0x58);
	auto table = m.allocate(60), script = m.allocate(24);
	m.write<std::uint32_t>(so, 2);
	m.write(so + 4, actor);
	m.write(actor, data);
	m.write(so + 0x24, transform);
	m.write(transform + 4, vec3{ 1, 2, 3 });
	m.write(part + 0x24, part_transform);
	m.write(part_transform + 4, vec3{ 4, 5, 6 });
	m.write(data + 0x90, table);
	m.write(table + 20, part);
	m.write<std::uint32_t>(script, 210);
	m.write<std::uint8_t>(script + 7, std::uint8_t(node_type::function));
	m.write<std::uint8_t>(script + 14, 1);
	m.write<std::uint8_t>(script + 15, std::uint8_t(node_type::integer));
	game::interpreter vm(m, so);
	game::register_handlers(vm);
	auto check = [&](std::uint32_t index, vec3 expected) {
		m.write(script + 8, index);
		game::value result;
		CHECK(vm.eval(so, script, result) == script + 16);
		CHECK(result.words == game::value::vector(expected[0], expected[1], expected[2]).words);
	};
	check(1, { 4, 5, 6 });
	check(2, { 1, 2, 3 });
	check(255, { 0, 0, 0 });
	m.write<std::uint32_t>(data + 0x90, 0);
	check(1, { 1, 2, 3 });

	auto brain = m.allocate(12);
	m.write(actor + 0x0C, brain);
	m.write<std::uint32_t>(script, 237);
	m.write<std::uint8_t>(script + 7, std::uint8_t(node_type::procedure));
	m.write<std::uint32_t>(script + 8, 0x123);
	game::value result;
	CHECK(vm.eval(so, script, result) == script + 16);
	CHECK(m.u8(brain + 8) == 0x23);
	auto standard = m.allocate(0x34);
	m.write(actor + 4, standard);
	m.write<std::uint32_t>(script, 438);
	CHECK(vm.eval(so, script, result) == script + 16);
	CHECK(m.u8(standard + 0x33) == 0x23);
}

// Synthetic script calls retain value types and verify argument consumption as well as writes.
struct handler_fixture
{
	game::live_memory m{ three_super_objects() };
	std::uint32_t so = m.allocate(0x48), actor = m.allocate(0x38), data = m.allocate(0x118);
	std::uint32_t standard = m.allocate(0x34), dynamics = m.allocate(4), base = m.allocate(0x300);
	std::uint32_t collision = m.allocate(0x68), script = m.allocate(128);
	game::interpreter vm{ m, so };
	handler_fixture()
	{
		m.write<std::uint32_t>(so, 2); m.write(so + 4, actor);
		m.write(actor, data); m.write(actor + 4, standard); m.write(standard + 0xC, so);
		m.write(actor + 8, dynamics); m.write(dynamics, base); m.write(actor + 0x14, collision);
		game::register_handlers(vm);
	}
	game::value invoke(node_type kind, unsigned number, std::initializer_list<game::value> args, std::uint32_t target_actor = 0)
	{
		std::uint32_t start = script;
		if(target_actor)
		{
			m.write<std::uint32_t>(script, 24); m.write<std::uint8_t>(script + 6, 0);
			m.write<std::uint8_t>(script + 7, std::uint8_t(node_type::operator_));
			m.write(script + 8, target_actor); m.write<std::uint8_t>(script + 14, 1);
			m.write<std::uint8_t>(script + 15, std::uint8_t(node_type::actor));
			start += 16;
		}
		m.write(start, number); m.write<std::uint8_t>(start + 6, 1);
		m.write<std::uint8_t>(start + 7, std::uint8_t(kind));
		unsigned j = 0;
		for(auto v : args)
		{
			auto at = start + 8 + j * 8;
			m.write(at, 1000u + j); m.write<std::uint8_t>(at + 6, 2);
			m.write<std::uint8_t>(at + 7, std::uint8_t(node_type::function));
			vm.on_function(1000u + j++, [v](game::call& c, game::value& out) { out = v; return c.args; });
		}
		game::value result;
		CHECK(vm.eval(so, script, result) == start + 8 + unsigned(args.size()) * 8);
		CHECK(vm.missing.empty());
		return result;
	}
	game::value integer(int n) { return game::value::integer(n); }
	game::value me() { return game::value::of(game::value_type::actor, actor); }
	game::value object(std::uint32_t n) { return game::value::of(game::value_type::super_object, n); }
	void procedure(unsigned n, std::initializer_list<game::value> args) { invoke(node_type::procedure, n, args); }
	game::value function(unsigned n, std::initializer_list<game::value> args = {}) { return invoke(node_type::function, n, args); }
	bool condition(unsigned n, std::initializer_list<game::value> args = {}) { return invoke(node_type::condition, n, args).word() != 0; }
};

TEST_CASE("function 66 installs the generated actor's family bounding sphere")
{
	handler_fixture f;
	const auto template_actor = f.m.allocate(0x38);
	const auto data = f.m.allocate(0x118);
	const auto standard = f.m.allocate(0x34);
	const auto family = f.m.allocate(0x30);
	const auto sphere = f.m.allocate(16);
	f.m.write(template_actor, data);
	f.m.write(template_actor + 4, standard);
	f.m.write(data + 0x14, family);
	f.m.write(family + 0x2C, sphere);
	f.m.write(sphere, vec3{0, 0, 2});
	f.m.write(sphere + 12, 1.0f);
	f.m.write(f.so + 0x24, f.m.allocate(0x58));
	game::set_global_placement(f.m, f.so, affine{});

	const auto model = game::value::of(game::value_type::actor, template_actor);
	const auto spawn = game::value::vector(0, 0, 3);
	const auto generated = f.function(66, {model, spawn});
	const auto super_object = f.vm.super_object_of(generated.word());
	REQUIRE(super_object);
	CHECK(f.m.u32(super_object + 0x34) == sphere);
	CHECK(f.function(10, {generated}).as_float() == doctest::Approx(5.0f));

	const auto live_standard = f.m.u32(generated.word() + 4);
	f.m.write<std::uint32_t>(live_standard + 0x24, 0x200000);
	// Identity camera faces -Y. The generated sphere lies above the camera's top plane
	// until it backs away and moves up to the sphere's height.
	game::update_camera_visibility(f.vm, f.so, 4.f / 3.f);
	CHECK(f.m.u32(live_standard + 0x24) == 0x200800);
	game::write_transform(f.m, f.so, { 0, 10, 5 }, { 1,0,0,0,1,0,0,0,1 });
	game::update_camera_visibility(f.vm, f.so, 4.f / 3.f);
	CHECK(f.m.u32(live_standard + 0x24) == 0x200000);
	game::set_global_placement(f.m, f.so, affine{});

	REQUIRE(f.vm.generated().release(super_object));
	f.m.write<std::uint32_t>(family + 0x2C, 0);
	const auto reused = f.function(66, {model, spawn});
	REQUIRE(f.vm.super_object_of(reused.word()) == super_object);
	CHECK(f.m.u32(super_object + 0x34) == 0);
	CHECK(f.function(10, {reused}).as_float() == doctest::Approx(3.0f));
}

TEST_CASE("direction angles with a zero direction and vector equality follow the exe")
{
	handler_fixture f;
	const auto zero = game::value::vector(0, 0, 0), x = game::value::vector(1, 0, 0), y = game::value::vector(0, 2, 0);
	// 0x479BE0: either direction zero gives 0 for 186 (its third argument skipped) and a cosine of
	// 1 for 187, which has only two arguments (invoke checks the cursor lands right after them).
	CHECK(f.function(186, { zero, x, f.integer(2) }).as_float() == 0.0f);
	CHECK(f.function(186, { x, zero, f.integer(2) }).as_float() == 0.0f);
	CHECK(f.function(187, { zero, x }).as_float() == 1.0f);
	CHECK(f.function(187, { x, zero }).as_float() == 1.0f);
	CHECK(f.function(187, { x, y }).as_float() == doctest::Approx(0.0f));
	CHECK(f.function(186, { x, y, f.integer(2) }).as_float() == doctest::Approx(90.0f));
	// 0x489830 compares vectors as floats: -0 equals 0.
	CHECK(f.condition(4, { game::value::vector(-0.0f, 0, 0), zero }));
	CHECK_FALSE(f.condition(5, { game::value::vector(-0.0f, 0, 0), zero }));
	CHECK_FALSE(f.condition(4, { x, zero }));
}

TEST_CASE("condition 67 tests the ground's surface flags; 164 turns like 169; basic blocks answer flag tests")
{
	handler_fixture f;
	// 67 (0x48A950 case 0x43): one mask argument against the contact report's ground material.
	auto report = f.m.allocate(0x110), material = f.m.allocate(0x10), collide = f.m.allocate(4);
	f.m.write(f.base + 0x150, report); f.m.write<std::uint32_t>(report + 4, 1);
	f.m.write(report + 0x50, material); f.m.write(material + 0xC, collide);
	f.m.write<std::uint16_t>(collide + 2, 0x0012);
	CHECK(f.condition(67, { f.integer(0x10) }));
	CHECK(f.condition(67, { f.integer(0x12) }));
	CHECK_FALSE(f.condition(67, { f.integer(0x11) }));
	f.m.write<std::uint32_t>(report + 4, 0); // an empty report
	CHECK_FALSE(f.condition(67, { f.integer(0x10) }));

	// 164 about local Y (0x46AB20's shared switch): X' = cos X + sin Z.
	auto transform = f.m.allocate(0x58);
	f.m.write(f.so + 0x24, transform);
	game::set_global_placement(f.m, f.so, affine{});
	f.procedure(164, { game::value::real(90) });
	const auto t = f.m.u32(f.so + 0x24);
	REQUIRE(t);
	CHECK(f.m.f32(t + 0x10) == doctest::Approx(0).epsilon(1e-4));
	CHECK(f.m.f32(t + 0x10 + 8) == doctest::Approx(1).epsilon(1e-4));

	// A basic dynamics block (0x154) at the very end of the heap still answers flag tests (79..100).
	auto basic = f.m.allocate(0x154);
	f.m.write(f.dynamics, basic);
	f.m.write<std::uint32_t>(basic + 8, 0x10);
	CHECK(f.condition(85)); // dynamics +8 bit 0x10
}

TEST_CASE("script carrier survives missing collision geometry and detaches")
{
	handler_fixture f;
	auto transform = f.m.allocate(0x58), carrier = f.m.allocate(0x48), actor = f.m.allocate(0x38);
	auto standard = f.m.allocate(0x34), ct = f.m.allocate(0x58), kind = f.m.allocate(4);
	f.m.write(f.so + 0x24, transform); f.m.write<std::uint32_t>(carrier, 2);
	f.m.write(carrier + 4, actor); f.m.write(carrier + 0x24, ct);
	f.m.write(actor + 4, standard); f.m.write(standard + 0xC, carrier);
	f.m.write(f.base + 4, kind); f.m.write<std::uint32_t>(kind, 1);
	game::set_global_placement(f.m, f.so, affine{}); game::set_global_placement(f.m, carrier, affine{});
	f.procedure(301, {game::value::of(game::value_type::actor, actor)});
	CHECK(f.m.u32(f.base + 0x284) == carrier);
	CHECK((f.m.u32(f.base + 8) & 0x40000000) != 0);
	affine moved; moved.m[0][3] = 4; game::set_global_placement(f.m, carrier, moved);
	game::move_actor(f.m, f.so, f.actor, 1000.0 / 60, f.vm.world(), &f.vm);
	CHECK(game::global_placement(f.m, f.so)->m[0][3] == doctest::Approx(4));
	CHECK(f.m.u32(f.base + 0x284) == carrier);
	f.procedure(302, {});
	CHECK(f.m.u32(f.base + 0x284) == 0);
	CHECK((f.m.u32(f.base + 8) & 0x40000000) == 0);
	moved.m[0][3] = 8; game::set_global_placement(f.m, carrier, moved);
	game::move_actor(f.m, f.so, f.actor, 1000.0 / 60, f.vm.world(), &f.vm);
	CHECK(game::global_placement(f.m, f.so)->m[0][3] == doctest::Approx(4));
	// 304 releases children only when the carrier's old moving byte was nonzero.
	f.procedure(301, {game::value::of(game::value_type::actor, actor)});
	f.m.write<std::uint8_t>(standard + 0x28, 1);
	f.m.write<std::uint32_t>(f.script, 304); f.m.write<std::uint8_t>(f.script + 6, 1);
	f.m.write<std::uint8_t>(f.script + 7, std::uint8_t(node_type::procedure));
	f.m.write<std::uint32_t>(f.script + 8, 0); f.m.write<std::uint8_t>(f.script + 14, 2);
	f.m.write<std::uint8_t>(f.script + 15, std::uint8_t(node_type::integer));
	game::value result; f.vm.eval(carrier, f.script, result);
	CHECK_FALSE(f.vm.attachments().contains(f.so));
	CHECK(f.m.u32(f.base + 0x284) == 0);
}

TEST_CASE("condition 54 treats missing sectors as clear")
{
	handler_fixture f;
	CHECK(f.condition(54, {f.me()}));
}

TEST_CASE("condition 54 tests scenery in the selected sectors")
{
	handler_fixture f;
	auto t1 = f.m.allocate(0x58), t2 = f.m.allocate(0x58);
	auto other = f.m.allocate(0x48), actor2 = f.m.allocate(0x38), standard2 = f.m.allocate(0x34);
	auto sector = f.m.allocate(0x48), data = f.m.allocate(0x48), info1 = f.m.allocate(4), info2 = f.m.allocate(4);
	f.m.write(f.so + 0x24, t1); f.m.write<std::uint32_t>(other, 2); f.m.write(other + 4, actor2); f.m.write(other + 0x24, t2);
	f.m.write(actor2 + 4, standard2); f.m.write(standard2 + 0xC, other);
	f.m.write(f.actor + 0x20, info1); f.m.write(actor2 + 0x20, info2); f.m.write(info1, sector); f.m.write(info2, sector); f.m.write(sector + 4, data);
	f.m.write<float>(t2 + 4, 2);
	collision_triangle wall; wall.corners = {vec3{1,-1,-1}, vec3{1,1,-1}, vec3{1,0,1}}; wall.normal = {-1,0,0}; wall.sector = sector;
	f.vm.set_world(game::world_collision({wall}));
	auto target = game::value::of(game::value_type::actor, actor2);
	CHECK_FALSE(f.condition(54, {target}));
	wall.flags = 0x8000; f.vm.set_world(game::world_collision({wall}));
	CHECK(f.condition(54, {target}));
}

TEST_CASE("function 313 returns camera placement without a recovery request")
{
	handler_fixture f;
	auto transform = f.m.allocate(0x58);
	f.m.write(f.so + 0x24, transform);
	f.m.write<float>(transform + 4, 3); f.m.write<float>(transform + 8, -2); f.m.write<float>(transform + 12, 7);
	auto result = f.function(313);
	CHECK(result.component(0) == doctest::Approx(3));
	CHECK(result.component(1) == doctest::Approx(-2));
	CHECK(result.component(2) == doctest::Approx(7));
}

TEST_CASE("camera script queries leave the target samples and still timer alone")
{
	handler_fixture f;
	auto cam = f.m.allocate(0x180);
	auto current = f.m.allocate(0x7C), override = f.m.allocate(0x7C);
	auto transform = f.m.allocate(0x58), report = f.m.allocate(0x16C);
	f.m.write(f.actor + 0x10, cam);
	f.m.write(f.so + 0x24, transform);
	f.m.write(f.base + 0x150, report);
	f.m.write(cam + 4, current);
	f.m.write(cam + 0xC, override);
	f.m.write(current + 0x68, f.so);
	f.m.write<float>(current + 0x18, 8);
	f.m.write<float>(current + 0x1C, 8);
	f.m.write<float>(current + 0x60, -100);
	f.m.write<float>(current + 0x64, 100);
	f.m.write(cam + 0xD8, vec3{2, 0, 0});
	f.m.write<float>(cam + 0x138, 0.03f);
	f.m.write<float>(cam + 0x70, 25);
	f.m.write(report + 0x14C, vec3{3, 0, 0});
	f.m.write<float>(transform + 4, 3);
	f.vm.camera_motion().valid = true;
	auto history = f.m.span(cam + 0x78, 0xE0);
	std::vector<std::byte> before(history.begin(), history.end());
	SUBCASE("function 310 reads the existing offset") {
		CHECK(f.function(310).component(0) == doctest::Approx(2));
	}
	SUBCASE("function 313 can run its requested recovery query") {
		f.m.write<std::uint8_t>(cam + 0x17C, 1);
		f.function(313);
	}
	CHECK(std::ranges::equal(history, before));
	CHECK(f.m.f32(cam + 0x70) == 25);
	CHECK((f.m.u8(cam + 0x74) & 4) == 0);
	CHECK(f.vm.camera_motion().tracked_target == 0);
}

TEST_CASE("camera solve handles arrival, fixed positions and two targets")
{
	handler_fixture f;
	auto cam = f.m.allocate(0x180);
	auto current = f.m.allocate(0x7C), spare = f.m.allocate(0x7C), override = f.m.allocate(0x7C);
	auto transform = f.m.allocate(0x58);
	f.m.write(f.actor + 0x10, cam);
	f.m.write(f.so + 0x24, transform);
	f.m.write(cam + 4, current);
	f.m.write(cam + 8, spare);
	f.m.write(cam + 0xC, override);
	f.m.write<std::uint8_t>(cam + 0x74, 1);
	f.m.write<std::uint8_t>(cam + 0x75, 4 | 8);
	f.m.write<std::int8_t>(cam + 0x76, -2);
	f.m.write<int>(cam + 0x60, 1);
	f.m.write<float>(cam + 0x10, 3);
	f.m.write<float>(cam + 0x1C, 7);
	f.m.write<float>(cam + 0x64, 120);
	f.m.write<float>(cam + 0x6C, 360);
	f.m.write<std::uint16_t>(current + 0x72, 0x40);
	f.m.write<std::uint16_t>(override + 0x72, 0x40);
	auto& motion = f.vm.camera_motion();
	motion.valid = true;
	motion.tracked_target = f.so;
	f.m.write(override + 0x68, f.so);
	f.m.write<float>(override + 0x60, -100);
	f.m.write<float>(override + 0x64, 100);
	// Isolate the arrival/cleanup gates from the periodic obstruction checks.
	f.m.write<std::uint16_t>(override + 0x72, 0x40 | 8 | 4);
	SUBCASE("arriving clears the centre hold and swing") {
		f.m.write<float>(override + 0x18, 0.01f);
		f.m.write<float>(override + 0x1C, 0.01f);
		game::solve_camera(f.vm, f.so);
		CHECK((f.m.u8(cam + 0x75) & 4) == 0);
		CHECK((f.m.u32(current + 0x72) & 0x40) == 0);
		CHECK((f.m.u32(override + 0x72) & 0x40) == 0);
		CHECK(f.m.u8(cam + 0x76) == 0);
	}
	SUBCASE("moving-target arrival restores only a saved current block") {
		bool saved = false;
		SUBCASE("with a valid spare") { saved = true; }
		SUBCASE("with stale spare contents") {}
		f.m.write<std::uint8_t>(cam + 0x75, 4 | 8 | (saved ? 2 : 0));
		f.m.write<float>(spare + 0x18, 17);
		f.m.write<float>(current + 0x18, 8);
		f.m.write<float>(override + 0x18, 4);
		f.m.write<float>(cam + 0x78, 1);
		f.m.write<float>(cam + 0x138, 0.03f);
		f.vm.camera().values[0xB0] = 0x10;
		f.m.write<std::uint16_t>(override + 0x72, 0x2000 | 0x40);
		game::solve_camera(f.vm, f.so);
		CHECK(f.m.f32(current + 0x18) == (saved ? 17 : 8));
		CHECK(f.m.f32(override + 0x18) == 4);
		CHECK((f.m.u8(cam + 0x74) & 1) == 0);
		CHECK((f.m.u8(cam + 0x75) & 14) == 0);
		CHECK(f.m.u32(cam + 0x60) == 0);
		CHECK((motion.trace.flags72 & 0x2000) != 0);
	}
	SUBCASE("a fixed eye clears the recovery timers") {
		f.m.write<std::uint16_t>(override + 0x72, 0x2000 | 0x40);
		f.m.write(cam + 0x34, vec3{20, 0, 0});
		game::solve_camera(f.vm, f.so);
		CHECK(f.m.f32(cam + 0x10) == 0);
		CHECK(f.m.f32(cam + 0x1C) == 0);
		CHECK(f.m.f32(cam + 0x64) == 0);
		CHECK(f.m.f32(cam + 0x6C) == 0);
		CHECK((f.m.u8(cam + 0x75) & 8) == 0);
	}
	SUBCASE("two targets bypass search and swing even with a collision report") {
		f.m.write(override + 0x6C, f.so);
		f.m.write(cam + 0xD8, vec3{3, 0, 0});
		f.m.write<float>(cam + 0x138, 0.03f);
		f.m.write<std::uint16_t>(override + 0x72, 0);
		f.m.write<float>(override + 0x18, 8);
		f.m.write<float>(override + 0x1C, 8);
		f.m.write<float>(override + 0x28, 3);
		auto report = f.m.allocate(0x16C);
		f.m.write(f.base + 0x150, report);
		f.m.write<std::uint8_t>(report + 0x168, 3);
		f.m.write<std::int8_t>(cam + 0x76, 0);
		game::solve_camera(f.vm, f.so);
		CHECK((f.m.u32(override + 0x72) & 10) == 10);
		CHECK(motion.look_at[0] == 0);
		CHECK(f.m.u32(cam + 0x60) == 0);
		CHECK(motion.trace.search_candidates == 0);
		CHECK(motion.trace.candidates == 0);
	}
}

TEST_CASE("camera orbit search holds cam+0x75 bit 2, mode-1 current pitch, and active 0x4000 scoring baseline")
{
	handler_fixture f;
	auto cam = f.m.allocate(0x180);
	auto current = f.m.allocate(0x7C), spare = f.m.allocate(0x7C), override = f.m.allocate(0x7C);
	auto transform = f.m.allocate(0x58);
	f.m.write(f.actor + 0x10, cam);
	f.m.write(f.so + 0x24, transform);
	f.m.write(cam + 4, current);
	f.m.write(cam + 8, spare);
	f.m.write(cam + 0xC, override);
	// Place camera on +X (4 units from origin) while target is at origin facing -Y (+Y is back).
	affine target_pose{}, cam_pose{};
	cam_pose.m[0][3] = 4;
	game::set_global_placement(f.m, f.so, target_pose);
	auto target_so = f.m.allocate(0x40), target_actor = f.m.allocate(0x40), target_tx = f.m.allocate(0x58);
	f.m.write<std::uint32_t>(target_so, 2); // super_object_type::actor
	f.m.write(target_so + 4, target_actor);
	f.m.write(target_so + 0x20, target_tx);
	f.m.write(target_so + 0x24, target_tx);
	game::set_global_placement(f.m, target_so, target_pose);
	game::set_global_placement(f.m, f.so, cam_pose);
	f.vm.set_actors({ f.so, target_so });

	auto init_block = [&](std::uint32_t b, float yaw, float yaw_half, float pitch, float pitch_half, std::uint16_t f72) {
		for(unsigned at = 0; at < 0x7C; at += 4) f.m.write<std::uint32_t>(b + at, 0);
		f.m.write<float>(b + 0x18, 4); f.m.write<float>(b + 0x1C, 4);
		f.m.write<float>(b + 0x20, 1);
		f.m.write<float>(b + 0x28, yaw); f.m.write<float>(b + 0x2C, yaw_half);
		f.m.write<float>(b + 0x30, pitch); f.m.write<float>(b + 0x34, pitch_half);
		f.m.write<float>(b + 0x60, -100); f.m.write<float>(b + 0x64, 100);
		f.m.write<std::uint32_t>(b + 0x68, target_so);
		f.m.write<std::uint16_t>(b + 0x72, f72);
	};
	auto& motion = f.vm.camera_motion();
	motion.valid = true;
	motion.tracked_target = target_so;
	f.m.write<std::uint8_t>(cam + 0x74, 1);

	SUBCASE("0x484390 holds cam+0x75 bit 2 even with wide windows and reads current+0x30 in mode 1")
	{
		// Wide yaw window (+0x2C = pi) without block+0x72 bit 0x40; cam+0x75 bit 2 must still hold yaw=0 (+Y).
		// In mode 1, pitch must come from current+0x30 (0.5), ignoring override+0x30 (-0.5).
		init_block(current, 0.0f, 3.14159265f, 0.5f, 3.14159265f, 2 | 4 | 8);
		init_block(override, 0.0f, 3.14159265f, -0.5f, 3.14159265f, 2 | 4 | 8);
		f.m.write<int>(cam + 0x60, 1);
		f.m.write<std::uint8_t>(cam + 0x75, 4);
		game::solve_camera(f.vm, f.so);
		CHECK(motion.trace.wanted[0] == doctest::Approx(0.0f).epsilon(0.02));
		CHECK(motion.trace.wanted[1] == doctest::Approx(4.0f * std::cos(0.5f)).epsilon(0.02));
		CHECK(motion.trace.wanted[2] == doctest::Approx(4.0f * std::sin(0.5f)).epsilon(0.02));
	}

	SUBCASE("0x484540/0x486540/0x487730 keep active 0x4000 axes when spare has f72 = 0")
	{
		// Target +Y is (0, 1, 0), but override sets 0x4000 with cam+0x40 = (1, 0, 0).
		// Spare (saved from current) has f72 = 0, yaw = 0, pitch = 0.35.
		// Mode 1 is currently fitted at yaw = pi/2 (along +Y), while camera stands clear on +X.
		// Improving search (0x487730, mask 11) must score against cam+0x40 (+X) and restore rank 0 -> mode 0.
		init_block(spare, 0.0f, 0.0f, 0.35f, 0.0f, 2);
		init_block(current, 1.5707963f, 0.0f, 0.35f, 0.0f, 2);
		init_block(override, 1.5707963f, 0.0f, 0.35f, 0.0f, 0x4000 | 2 | 4 | 8);
		f.m.write(cam + 0x40, vec3{ 1, 0, 0 });
		f.m.write(cam + 0x4C, vec3{ 0, 0, 1 });
		f.m.write<int>(cam + 0x60, 1);
		f.m.write<std::uint8_t>(cam + 0x75, 2 | 4);
		f.m.write<float>(cam + 0x64, 500.0f); // past the 20-frame improve interval
		f.m.write<std::uint8_t>(cam + 0x17C, 1);
		game::solve_camera(f.vm, f.so);
		CHECK(motion.trace.search_mask == 11);
		CHECK(motion.trace.search_rank == 0);
		CHECK(f.m.read<int>(cam + 0x60) == 0);
		CHECK((f.m.u8(cam + 0x75) & 2) == 0);
		// Restored wanted eye lies along cam+0x40 (+X), not target +Y.
		CHECK(motion.trace.wanted[0] > 3.5f);
		CHECK(std::abs(motion.trace.wanted[1]) < 0.05f);
	}

	SUBCASE("0x486540 compares raw negative scratch pitch without reflecting to positive")
	{
		// Camera sits at (0, 4, 0) blocked only by a thin overhead plane? Easier:
		// put a wall on +Y blocking the positive-pitch (+0.35) follow point, while block pitch is -0.35 (downhill).
		// With pitch = -0.35, the candidate at pitch = -0.35 (yaw = 0) must be ranked #0 ahead of pitch = 0 and +pi/4.
		init_block(current, 0.0f, 0.0f, -0.35f, 0.0f, 2 | 4 | 0x40);
		init_block(override, 0.0f, 0.0f, -0.35f, 0.0f, 2 | 4 | 0x40);
		cam_pose.m[0][3] = 0; cam_pose.m[1][3] = -4; cam_pose.m[2][3] = 0; // opposite side so near() does not skip (0, +4, -1.37)
		game::set_global_placement(f.m, f.so, cam_pose);
		f.m.write<int>(cam + 0x60, 0);
		f.m.write<std::uint8_t>(cam + 0x75, 0);
		f.m.write<std::uint8_t>(cam + 0x17C, 1);
		vec3 best = game::query_camera_position(f.vm, f.so);
		CHECK(best[1] == doctest::Approx(4.0f * std::cos(-0.35f)).epsilon(0.05));
		CHECK(best[2] == doctest::Approx(4.0f * std::sin(-0.35f)).epsilon(0.05));
	}
}

TEST_CASE("camera mode 4 resets the shot and exits after one solve")
{
	handler_fixture f;
	const auto cam = f.m.allocate(0x180);
	const auto defaults = f.m.allocate(0x7C), current = f.m.allocate(0x7C), temporary = f.m.allocate(0x7C);
	const auto transform = f.m.allocate(0x58);
	f.m.write(f.actor + 0x10, cam);
	f.m.write(f.so + 0x24, transform);
	game::set_global_placement(f.m, f.so, affine{});
	f.m.write(cam, defaults);
	f.m.write(cam + 4, current);
	f.m.write(cam + 0xC, temporary);
	f.m.write(defaults + 0x68, f.so);
	f.m.write<float>(defaults + 0x18, 8);
	f.m.write<float>(defaults + 0x60, -100);
	f.m.write<float>(defaults + 0x64, 100);
	f.m.write<float>(temporary + 0x28, 0.5f);
	f.m.write<std::uint8_t>(cam + 0x74, 1);
	f.m.write<std::uint8_t>(cam + 0x75, 0xE);
	f.m.write<std::int8_t>(cam + 0x76, -2);
	f.m.write<int>(cam + 0x60, 4);
	f.m.write<float>(cam + 0x78, 15);
	f.m.write<float>(cam + 0x138, 0.03f);
	f.vm.camera_motion().valid = true;
	game::solve_camera(f.vm, f.so);
	const auto& state = f.vm.camera_motion();
	CHECK(state.trace.mode == 4);
	CHECK(state.trace.flags70 == 0x55);
	CHECK(state.trace.flags72 == 0x0A);
	CHECK(state.trace.search_candidates == 0);
	CHECK(state.trace.candidates == 0);
	CHECK(f.m.u32(cam + 0x60) == 0);
	CHECK(f.m.u8(cam + 0x76) == 0);
	CHECK(f.m.f32(cam + 0x78) == 0);
	CHECK(f.m.f32(current + 0x18) == 8);
	CHECK(f.m.f32(temporary + 0x18) == 2);
	CHECK(f.m.f32(temporary + 0x1C) == 2);
	CHECK(f.m.f32(temporary + 0x28) == 0);
	CHECK(std::hypot(state.move[0], state.move[1], state.move[2]) == doctest::Approx(2));
}

TEST_CASE("camera script tuning gates the target turn report")
{
	handler_fixture f;
	const auto cam = f.m.allocate(0x180), block = f.m.allocate(0x7C);
	const auto transform = f.m.allocate(0x58), report = f.m.allocate(0x16C);
	f.m.write(f.actor + 0x10, cam);
	f.m.write(f.so + 0x24, transform);
	f.m.write(f.base + 0x150, report);
	f.m.write(cam + 4, block);
	f.m.write(block + 0x68, f.so);
	f.m.write<float>(block + 0x60, -100);
	f.m.write<float>(block + 0x64, 100);
	f.m.write<std::uint16_t>(block + 0x72, 2 | 4 | 8 | 0x20);
	f.m.write<float>(report + 0x120, 1);
	game::solve_camera(f.vm, f.so);
	const auto ordinary_turn = f.vm.camera_motion().turn_speed;
	REQUIRE(ordinary_turn < 1);
	f.procedure(492, {});
	f.procedure(491, { game::value::integer(35), game::value::real(2) }); // +0x94
	game::solve_camera(f.vm, f.so);
	CHECK(f.vm.camera_motion().turn_speed == 1);
	f.procedure(491, { game::value::integer(11), game::value::real(1) }); // +0x5C
	game::solve_camera(f.vm, f.so);
	CHECK(f.vm.camera_motion().turn_speed == doctest::Approx(ordinary_turn));
	f.procedure(491, { game::value::integer(11), game::value::real(0.01f) });
	f.procedure(493, {});
	game::solve_camera(f.vm, f.so);
	CHECK(f.vm.camera_motion().turn_speed == doctest::Approx(ordinary_turn));
}

TEST_CASE("camera mechanics carries the realised angle and limits an opposed orbit")
{
	handler_fixture f;
	auto transform = f.m.allocate(0x58);
	f.m.write(f.so + 0x24, transform);
	affine eye{};
	eye.m[0][3] = 2;
	game::set_global_placement(f.m, f.so, eye);
	game::camera_state state;
	state.valid = true;
	state.speed = 4;
	SUBCASE("clear direct movement still updates the carry") {
		state.flags = 4 | 0x40;
		state.move = {-2, 2, 0};
		game::move_camera(f.m, f.so, state, 1000, f.vm.world());
		CHECK(state.carry_angle == doctest::Approx(1.5707963f));
	}
	SUBCASE("a half turn uses the original direction with a degenerate axis") {
		state.move = {-4, 0, 0};
		state.turn_speed = 1;
		// Take the whole position step so the orbit directions are opposed.
		state.speed = 8;
		game::move_camera(f.m, f.so, state, 500, f.vm.world());
		CHECK(f.m.f32(transform + 4) == doctest::Approx(2 * std::cos(0.5f)));
		CHECK(state.carry_angle == doctest::Approx(0));
	}
}

TEST_CASE("camera collision decides head-on recovery using the look-at point")
{
	handler_fixture f;
	auto transform = f.m.allocate(0x58), report = f.m.allocate(0x16C);
	f.m.write(f.so + 0x24, transform);
	f.m.write(f.base + 0x150, report);
	auto list = f.m.allocate(4), node = f.m.allocate(8), zone = f.m.allocate(0x18);
	auto kinds = f.m.allocate(4), data = f.m.allocate(4), entry = f.m.allocate(4), radius = f.m.allocate(4);
	f.m.write(f.collision + 8, list);
	f.m.write(list, node);
	f.m.write(node + 4, zone);
	f.m.write(zone + 0x10, kinds);
	f.m.write(zone + 0x14, data);
	f.m.write<std::uint16_t>(kinds, 7);
	f.m.write(data, entry);
	f.m.write(entry, radius);
	f.m.write<float>(radius, 0.35f);

	collision_triangle wall;
	wall.corners = {vec3{0, -4, -4}, vec3{0, 4, -4}, vec3{0, 0, 4}};
	wall.normal = {-1, 0, 0};
	f.vm.set_world(game::world_collision({wall}));
	affine eye{};
	eye.m[0][3] = -1;
	game::set_global_placement(f.m, f.so, eye);

	game::camera_state state;
	state.valid = true;
	state.flags = 4;
	state.move = {2, 0, 0};
	state.speed = 2;
	state.look_at = {1, 0, 0};
	state.aim = {-1, 2, 0};
	game::move_camera(f.m, f.so, state, 1000, f.vm.world());
	CHECK((f.m.u8(report + 0x168) & 3) == 3);
}

TEST_CASE("procedure 135 integrates rotation and respects the dynamics lock")
{
	handler_fixture f;
	f.m.write<std::uint32_t>(f.base + 0xD0, 1);
	f.procedure(135, {f.integer(90)});
	float angle = 90.0f * float(f.vm.frame_ms()) * 0.0174532925199433f / 1000;
	CHECK(f.m.f32(f.base + 0xE0) == doctest::Approx(std::cos(angle)));
	CHECK(f.m.f32(f.base + 0xE4) == doctest::Approx(std::sin(angle)));
	f.m.write<std::uint32_t>(f.base + 0xC, 0x80);
	f.procedure(135, {f.integer(90)});
	CHECK(f.m.f32(f.base + 0xE4) == doctest::Approx(std::sin(angle)));
}

TEST_CASE("procedure 415 turns toward the point from the current actor orientation")
{
	handler_fixture f;
	auto t = f.m.allocate(0x58);
	f.m.write(f.so + 0x24, t);
	game::set_global_placement(f.m, f.so, affine{});
	// A stale cache facing the opposite direction must not replace the actor frame.
	f.m.write<std::uint32_t>(f.base + 0xD0, 3);
	f.m.write(f.base + 0xE0, vec3{-1, 0, 0});
	f.m.write(f.base + 0xEC, vec3{0, -1, 0});
	f.m.write(f.base + 0xF8, vec3{0, 0, 1});
	f.procedure(415, {game::value::vector(1, -1, 0), f.integer(10)});
	CHECK(f.m.f32(t + 0x10) == doctest::Approx(std::cos(10 * 0.0174532925199433f)));
	CHECK(f.m.f32(t + 0x14) == doctest::Approx(std::sin(10 * 0.0174532925199433f)));
	CHECK(f.m.f32(t + 0x1C) == doctest::Approx(-std::sin(10 * 0.0174532925199433f)));
}

TEST_CASE("turning upright after a sloped wall hold preserves the actor's scale")
{
	handler_fixture f;
	auto t = f.m.allocate(0x58);
	f.m.write(f.so + 0x24, t);
	f.m.write<std::uint32_t>(t, 4);
	const vec3 tilt[] = {{0.95f, 0, 0}, {0, 0.95f, 0.3122499f}, {0, -0.2966374f, 0.9025f}};
	const float scale[] = {1.25f, 1, 0.75f};
	for(std::uint32_t axis = 0; axis < 3; ++axis)
	{
		f.m.write(t + 0x10 + 12 * axis, tilt[axis]);
		for(std::uint32_t component = 0; component < 3; ++component)
			f.m.write(t + 0x34 + 12 * axis + 4 * component, tilt[axis][component] * scale[axis]);
	}
	f.procedure(433, {game::value::vector(0, -1, 0)});
	for(std::uint32_t axis = 0; axis < 3; ++axis)
		for(std::uint32_t component = 0; component < 3; ++component)
			CHECK(f.m.f32(t + 0x34 + 12 * axis + 4 * component) == doctest::Approx(axis == component ? scale[axis] : 0.0f));
}

TEST_CASE("wave, health, input and request handlers")
{
	handler_fixture f;
	f.procedure(56, {f.integer(-3), f.integer(7)});
	CHECK(f.vm.wave_speed[0] == -3); CHECK(f.vm.wave_speed[1] == 7); CHECK(f.vm.wave_speed[2] == 0);
	f.procedure(57, {game::value::vector(10, 20, -30)});
	CHECK(f.vm.wave_amplitude[1] == doctest::Approx(2));
	f.procedure(58, {f.integer(65)}); f.procedure(58, {f.integer(67)});
	CHECK(f.vm.wave_flags == 3);
	f.procedure(58, {f.integer(64)}); f.procedure(58, {f.integer(12)});
	CHECK(f.vm.wave_flags == 2); CHECK(f.vm.wave_mode == 12);
	f.m.write<std::uint8_t>(f.standard + 0x30, 9);
	f.procedure(2, {f.me()}); CHECK(f.m.u8(f.standard + 0x21) == 9);
	auto action = f.m.allocate(0x18);
	f.procedure(65, {f.integer(action)}); CHECK(f.m.u8(action + 0x14) == 1);
	CHECK(f.m.read<std::int32_t>(action + 0xc) == -2);
	f.procedure(64, {f.integer(action)}); CHECK(f.m.u8(action + 0x14) == 0);
	f.vm.menu_request[2] = 42; CHECK(f.function(68).as_int() == 42);
	f.procedure(366, {f.integer(0)});
}

TEST_CASE("sound channel factors retain and remove overrides")
{
	handler_fixture f;
	CHECK(f.function(256).as_int() == 127);
	f.procedure(422, {f.integer(32)}); CHECK(f.vm.sound_channel_0_factors.at(f.so) == 32);
	f.procedure(422, {f.integer(127)}); CHECK(f.vm.sound_channel_0_factors.empty());
	f.procedure(423, {f.integer(63)}); REQUIRE(f.vm.sound_channel_1_factor); CHECK(*f.vm.sound_channel_1_factor == 63);
	CHECK(f.function(256).as_int() == 127);
	f.procedure(423, {f.integer(127)}); CHECK_FALSE(f.vm.sound_channel_1_factor);
}

TEST_CASE("analog calibration stores clamped centres and widens windows")
{
	handler_fixture f;
	f.procedure(350, {f.integer(0x6420), f.integer(0)});
	CHECK(f.vm.movement.analog_center[0] == 32); CHECK(f.vm.movement.analog_center[1] == 49);
	CHECK(f.vm.movement.analog_window[0] == -50); CHECK(f.vm.movement.analog_window[3] == 50);
	auto a = f.m.allocate(0x18); f.m.write<float>(a + 0x10, 60.0f);
	f.vm.movement.analog_actions[0] = a; f.procedure(436, {});
	CHECK(f.vm.movement.analog_center[0] == 60); CHECK(f.vm.movement.analog_window[1] == 61);
}

TEST_CASE("contact actor clears stale links without changing the contact word")
{
	handler_fixture f; auto report = f.m.allocate(0x170);
	auto other = f.m.allocate(0x38), so = f.m.allocate(0x48), standard = f.m.allocate(0x34);
	f.m.write(f.base + 0x150, report); f.m.write(report + 0xa4, so);
	f.m.write<std::uint32_t>(report + 4, 0x10000); f.m.write<std::uint32_t>(so, 2);
	f.m.write(so + 4, other); f.m.write(other + 4, standard);
	CHECK(f.function(208, {f.me()}).word() == other);
	f.m.write<std::uint32_t>(other + 4, 0);
	CHECK(f.function(208, {f.me()}).word() == 0);
	CHECK(f.m.u32(report + 0xa4) == 0); CHECK(f.m.u32(report + 4) == 0x10000);
}

TEST_CASE("camera parameter 303 selects the requested block")
{
	handler_fixture f;
	auto cam = f.m.allocate(0x180); f.m.write(f.actor + 0x10, cam);
	for(unsigned i = 0; i < 4; ++i) { auto block = f.m.allocate(0x7c); f.m.write(cam + i * 4, block); f.m.write<float>(block + 0x5c, float(i + 1)); }
	CHECK(f.function(303, {f.integer(-1)}).as_float() == 1);
	CHECK(f.function(303, {f.integer(1)}).as_float() == 2);
	f.m.write<std::uint8_t>(cam + 0x74, 1); CHECK(f.function(303, {f.integer(1)}).as_float() == 4);
	f.m.write<std::uint8_t>(cam + 0x75, 2); CHECK(f.function(303, {f.integer(0)}).as_float() == 3);
}

TEST_CASE("pivot turns move once without becoming next tick's inertia")
{
	// 0x4329B0 / 0x437AF0 / 0x43DDA0: both turns contribute to the
	// colliding move, and +0x1B4 removes that contribution from inertia.
	handler_fixture f;
	auto transform = f.m.allocate(0x58);
	f.m.write(f.so + 0x24, transform);
	game::set_global_placement(f.m, f.so, affine{});
	f.m.write<std::uint32_t>(f.base + 8, 0x400);
	f.m.write<std::uint32_t>(f.base + 0xC, 2);
	f.m.write(f.base + 0x154, vec3{0.6f, 0.6f, 0.6f});
	f.procedure(172, {game::value::vector(0, 0.6f, 0.8f), game::value::vector(1, 0, 0),
		f.integer(3), game::value::vector(0, 0, 1)});
	f.procedure(167, {f.function(52, {game::value::vector(0, 0, 1)}),
		f.integer(90), game::value::vector(0, 0, 1)});
	CHECK(f.m.f32(f.base + 0x6C) == doctest::Approx(0.6f));
	CHECK(f.m.f32(f.base + 0x74) == doctest::Approx(0.2f));
	for(int tick = 0; tick < 3; ++tick)
	{
		f.procedure(194, {game::value::vector(0, 0, 0)});
		game::move_actor(f.m, f.so, f.actor, 1000.0 / 60, game::world_collision{});
		CHECK(f.m.f32(transform + 4) == doctest::Approx(0.6f));
		CHECK(f.m.f32(transform + 8) == doctest::Approx(0).epsilon(0.00001).scale(1));
		CHECK(f.m.f32(transform + 12) == doctest::Approx(0.2f));
		CHECK(f.m.f32(f.base + 0x3C) == doctest::Approx(tick == 0 ? 36 : 0).epsilon(0.0001).scale(1));
		CHECK(f.m.f32(f.base + 0x44) == doctest::Approx(tick == 0 ? 12 : 0).epsilon(0.0001).scale(1));
		CHECK(f.m.f32(f.base + 0x1B4) == doctest::Approx(tick == 0 ? 0.6f : 0));
		CHECK(f.m.f32(f.base + 0x1BC) == doctest::Approx(tick == 0 ? 0.2f : 0));
		CHECK((f.m.u32(f.base + 8) & 0x20000000) == 0);
	}
}

TEST_CASE("swim ascent leaves the floor without a jump impulse")
{
	// 0x437E60 resolves movement into contacts; the walking follow-down
	// approximation must not cancel a swimmer's gradual upward movement.
	handler_fixture f;
	auto transform = f.m.allocate(0x58), report = f.m.allocate(0x16C);
	f.m.write(f.so + 0x24, transform);
	game::set_global_placement(f.m, f.so, affine{});
	f.m.write(f.base + 0x150, report);
	f.m.write<std::uint32_t>(report + 4, 1);
	f.m.write<std::uint32_t>(f.base + 8, 2 | 0x400);
	f.m.write<std::uint32_t>(f.base + 0xC, 4 | 0x4000 | 0x100000);
	f.m.write(f.base + 0x154, vec3{0.6f, 0.6f, 0.6f});
	collision_triangle floor;
	floor.corners = {vec3{-10,-10,0}, vec3{10,-10,0}, vec3{0,10,0}};
	floor.normal = {0,0,1};
	f.procedure(194, {game::value::vector(0, 0, 1)});
	game::move_actor(f.m, f.so, f.actor, 1000.0 / 60, game::world_collision({floor}));
	CHECK(f.m.f32(transform + 12) == doctest::Approx(0.0256f / 60).epsilon(0.0001));
	CHECK(f.m.f32(f.base + 0x44) == doctest::Approx(0.0256f).epsilon(0.0001));
	CHECK((f.m.u32(report + 4) & 1) == 0);
}

TEST_CASE("queued pivot rotation takes effect after this tick's local speed")
{
	// 0x431AD0: 0x43E680 precedes 0x43E870.
	handler_fixture f;
	auto transform = f.m.allocate(0x58);
	f.m.write(f.so + 0x24, transform);
	game::set_global_placement(f.m, f.so, affine{});
	f.procedure(167, {game::value::vector(0, 0, 1), f.integer(90), game::value::vector(0, 0, 0)});
	f.procedure(188, {game::value::vector(1, 0, 0)});
	game::move_actor(f.m, f.so, f.actor, 1000, game::world_collision{});
	CHECK(f.m.f32(transform + 4) == doctest::Approx(1));
	CHECK(f.m.f32(transform + 8) == doctest::Approx(0).epsilon(0.00001).scale(1));
	f.procedure(188, {game::value::vector(1, 0, 0)});
	game::move_actor(f.m, f.so, f.actor, 1000, game::world_collision{});
	CHECK(f.m.f32(transform + 4) == doctest::Approx(1));
	CHECK(f.m.f32(transform + 8) == doctest::Approx(1));
}

TEST_CASE("climbing input uses the camera up axis (0x46E450)")
{
	handler_fixture f;
	auto own = f.m.allocate(0x58), camera = f.m.allocate(0x48), camera_actor = f.m.allocate(0x38);
	auto standard = f.m.allocate(0x34), camera_transform = f.m.allocate(0x58), up = f.m.allocate(0x20);
	f.m.write(f.so + 0x24, own);
	f.m.write<std::uint32_t>(camera, 2); f.m.write(camera + 4, camera_actor);
	f.m.write(camera + 0x24, camera_transform); f.m.write(camera_actor + 4, standard);
	f.m.write(standard + 0xC, camera);
	for(auto t : {own, camera_transform})
	{
		f.m.write<float>(t + 0x10, 1); f.m.write<float>(t + 0x20, 1); f.m.write<float>(t + 0x30, 1);
	}
	f.m.write<std::int32_t>(up + 0xC, 1);
	f.vm.movement.actions[0] = up; f.vm.movement.snap = true;
	f.invoke(node_type::procedure, 346, {f.integer(0), f.integer(0), f.integer(0), f.integer(0), f.integer(2), f.integer(0), f.integer(0)}, camera_actor);
	CHECK(f.vm.movement.vector[0] == doctest::Approx(0));
	CHECK(f.vm.movement.vector[1] == doctest::Approx(0));
	CHECK(f.vm.movement.vector[2] == doctest::Approx(100));
}

TEST_CASE("procedure 200 preserves a turned scaled actor when dynamics caches are stale")
{
	handler_fixture f;
	auto base = f.m.allocate(0x338), transform = f.m.allocate(0x58);
	f.m.write(f.dynamics, base);
	f.m.write(f.so + 0x24, transform);
	f.m.write<std::uint32_t>(base + 0xC, 4);
	affine before;
	before.m[0][0] = 0; before.m[1][0] = 2;
	before.m[0][1] = -3; before.m[1][1] = 0; before.m[2][2] = 4;
	game::set_global_placement(f.m, f.so, before);
	f.m.write<float>(base + 0x3C, 12);
	f.procedure(200, {f.me(), game::value::vector(10, 20, 30)});
	auto after = game::global_placement(f.m, f.so);
	REQUIRE(after);
	CHECK(after->apply({1, 1, 1}) == vec3{7, 22, 34});
	CHECK(f.m.f32(base + 0x3C) == 0);
	for(auto offset : {0x78u, 0xD0u, 0x288u, 0x2E0u})
	{
		CHECK(f.m.f32(base + offset + 4) == 10);
		CHECK(f.m.f32(base + offset + 0x38) == 2);
		CHECK(f.m.f32(base + offset + 0x40) == -3);
		CHECK(f.m.f32(base + offset + 0x54) == 4);
	}
}

TEST_CASE("procedure 218 places only the transform part and expires on the next tick")
{
	handler_fixture f;
	auto table = f.m.allocate(80), part = f.m.allocate(0x48), visible = f.m.allocate(0x48);
	f.m.write(f.data + 0x90, table);
	f.m.write(table + 40, part); f.m.write(table + 44, visible);
	auto transform = f.m.allocate(0x58), visible_transform = f.m.allocate(0x58), actor_transform = f.m.allocate(0x58);
	f.m.write(part + 0x24, transform); f.m.write(visible + 0x24, visible_transform); f.m.write(f.so + 0x24, actor_transform);
	affine a; a.m[0][0] = 2; a.m[1][1] = 3; a.m[2][2] = 4; a.m[0][3] = 100;
	game::set_global_placement(f.m, f.so, a);
	game::set_global_placement(f.m, part, a);
	f.procedure(218, {game::value::vector(1, 2, 3), f.integer(2), f.integer(0)});
	REQUIRE(f.vm.placed_channels(f.so).contains(2));
	CHECK(f.vm.placed_channels(f.so).at(2) == vec3{102, 6, 12});
	CHECK(f.m.f32(transform + 4) == doctest::Approx(102));
	CHECK(f.m.f32(transform + 0x34) == doctest::Approx(2));
	CHECK(f.m.f32(visible_transform + 4) == 0);
	CHECK(f.m.u8(f.data + 0xFC) == 1);
	f.procedure(218, {game::value::vector(4, 5, 6), f.integer(2), f.integer(1)});
	CHECK(f.vm.placed_channels(f.so).at(2) == vec3{4, 5, 6});
	// Missing entries do not fall back to the actor or to the visible object.
	f.procedure(218, {game::value::vector(9, 9, 9), f.integer(3), f.integer(1)});
	CHECK(f.vm.placed_channels(f.so).size() == 1);
	CHECK(f.m.f32(actor_transform + 4) == doctest::Approx(100));
	// 255 skips the remaining argument without evaluating its function.
	f.m.write<std::uint32_t>(f.script, 218); f.m.write<std::uint8_t>(f.script + 7, std::uint8_t(node_type::procedure));
	f.m.write<std::uint32_t>(f.script + 16, 255); f.m.write<std::uint8_t>(f.script + 23, std::uint8_t(node_type::integer));
	bool evaluated = false;
	f.vm.on_function(1002, [&](game::call& c, game::value&) { evaluated = true; return c.args; });
	game::value out; CHECK(f.vm.eval(f.so, f.script, out) == f.script + 32); CHECK_FALSE(evaluated);
	f.vm.next_tick();
	CHECK(f.vm.placed_channels(f.so).empty());
	f.procedure(218, {game::value::vector(7, 8, 9), f.integer(2), f.integer(1)});
	f.vm.reset_actor(f.so); CHECK(f.vm.placed_channels(f.so).empty());
	// Identity and translation-only transforms ignore the saved matrix rows.
	f.m.write<std::uint32_t>(actor_transform, 1);
	f.procedure(218, {game::value::vector(1, 2, 3), f.integer(2), f.integer(0)});
	CHECK(f.vm.placed_channels(f.so).at(2) == vec3{1, 2, 3});
	f.m.write<std::uint32_t>(actor_transform, 2);
	f.procedure(218, {game::value::vector(1, 2, 3), f.integer(2), f.integer(0)});
	CHECK(f.vm.placed_channels(f.so).at(2) == vec3{101, 2, 3});
	f.vm.remove(f.so); f.vm.restore(f.so); CHECK(f.vm.placed_channels(f.so).empty());
}

TEST_CASE("condition 10 tests the in-world actor's origin in the selected zone frame")
{
	handler_fixture f;
	auto transform = f.m.allocate(0x58), other_transform = f.m.allocate(0x58);
	auto other = f.m.allocate(0x48), actor = f.m.allocate(0x38), standard = f.m.allocate(0x34);
	f.m.write(f.so + 0x24, transform);
	f.m.write<std::uint32_t>(other, 2);
	f.m.write(other + 4, actor);
	f.m.write(other + 0x24, other_transform);
	f.m.write(actor + 4, standard);
	auto head = f.m.allocate(12), link = f.m.allocate(8), zone = f.m.allocate(0x30);
	auto vertices = f.m.allocate(12), kinds = f.m.allocate(2), elements = f.m.allocate(4);
	auto element = f.m.allocate(8), sphere = f.m.allocate(12);
	f.m.write(f.collision, head);
	f.m.write(head, link);
	f.m.write(link + 4, zone);
	f.m.write<std::uint32_t>(f.collision + 0x30, 1);
	f.m.write(zone, vertices);
	f.m.write(zone + 0x10, kinds);
	f.m.write(zone + 0x14, elements);
	f.m.write<std::uint16_t>(zone + 0x2E, 1);
	f.m.write<std::uint16_t>(kinds, 7);
	f.m.write(elements, element);
	f.m.write(element, sphere);
	f.m.write<std::uint16_t>(element + 4, 1);
	f.m.write<float>(sphere, 1);
	auto inside = [&] { return f.condition(10, { f.me(), f.integer(1), f.object(other) }); };
	affine frame;
	frame.m[0][0] = 2;
	frame.m[0][3] = 5;
	game::set_global_placement(f.m, f.so, frame);
	f.m.write<float>(other_transform + 4, 7);
	CHECK_FALSE(inside());
	f.m.write<std::uint8_t>(standard + 0x29, 4);
	CHECK(inside()); // inclusive boundary of the scaled sphere
	f.m.write<float>(other_transform + 4, 7.01f);
	CHECK_FALSE(inside());
	f.m.write<std::uint32_t>(transform, 2);
	f.m.write<float>(other_transform + 4, 6);
	CHECK(inside());
	f.m.write<float>(other_transform + 4, 6.01f);
	CHECK_FALSE(inside()); // translation-only ignores the saved scale
}

TEST_CASE("conditions 19 and 20 test kind-2 zones, material masks and the target's world flag")
{
	handler_fixture f;
	auto make_zone = [&]() {
		auto zone = f.m.allocate(0x30), vertices = f.m.allocate(12), kinds = f.m.allocate(2), elements = f.m.allocate(4);
		auto element = f.m.allocate(8), sphere = f.m.allocate(12), material = f.m.allocate(16), collide = f.m.allocate(4);
		f.m.write(zone, vertices); f.m.write(zone + 0x10, kinds); f.m.write(zone + 0x14, elements);
		f.m.write<std::uint16_t>(zone + 0x2E, 1); f.m.write<std::uint16_t>(kinds, 7);
		f.m.write(elements, element); f.m.write(element, sphere); f.m.write<std::uint16_t>(element + 4, 1);
		f.m.write<float>(sphere, 1); f.m.write(sphere + 4, material); f.m.write(material + 0xC, collide);
		f.m.write<std::uint16_t>(collide + 2, 5);
		return std::pair{zone, collide};
	};
	auto [zone, collide] = make_zone();
	auto head = f.m.allocate(12), link = f.m.allocate(8);
	f.m.write(f.collision + 4, head); f.m.write(head, link); f.m.write<std::uint32_t>(head + 8, 1);
	f.m.write(link + 4, zone); f.m.write<std::uint32_t>(f.collision + 0x34, 1);
	auto other = f.m.allocate(0x48), actor = f.m.allocate(0x38), standard = f.m.allocate(0x34);
	f.m.write<std::uint32_t>(other, 2); f.m.write(other + 4, actor); f.m.write(actor + 4, standard); f.m.write(actor + 0x14, f.collision);
	auto ta = f.m.allocate(0x58), tb = f.m.allocate(0x58);
	f.m.write(f.so + 0x24, ta); f.m.write(other + 0x24, tb);
	affine identity; game::set_global_placement(f.m, f.so, identity); game::set_global_placement(f.m, other, identity);
	auto test = [&](unsigned condition, int number, int mask) {
		return f.condition(condition, {f.me(), f.integer(number), f.object(other), f.integer(mask)});
	};
	CHECK_FALSE(test(19, 1, 0));
	f.m.write<std::uint8_t>(standard + 0x29, 4);
	CHECK(test(19, 1, 0)); CHECK(test(19, 1, 5)); CHECK_FALSE(test(19, 1, 3));
	CHECK(f.condition(22, {f.me(), f.object(other)}));
	CHECK(f.condition(24, {f.me(), f.object(other), f.integer(5)}));
	CHECK_FALSE(f.condition(24, {f.me(), f.object(other), f.integer(2)}));
	CHECK_FALSE(test(19, 0, 0)); CHECK_FALSE(test(19, 2, 0));
	f.m.write<std::uint32_t>(f.collision + 0x34, 2); CHECK_FALSE(test(19, 1, 0));
	f.m.write<std::uint32_t>(f.collision + 0x34, 1);
	f.m.write<float>(tb + 4, 3); CHECK_FALSE(test(19, 1, 0)); f.m.write<float>(tb + 4, 0);
	// Selector 1 uses channel zero directly and geometry +8, not the kind-0 slot.
	auto table = f.m.allocate(20), part = f.m.allocate(0x48), object = f.m.allocate(8), geometry = f.m.allocate(16);
	f.m.write(f.data + 0x90, table); f.m.write(table, part); f.m.write<std::uint32_t>(part, 0x10);
	f.m.write(part + 4, object); f.m.write(object + 4, geometry); f.m.write(geometry + 8, zone); f.m.write(part + 0x24, ta);
	CHECK(test(20, 0, 1)); CHECK_FALSE(test(20, 1, 1));
	// A fallback provides geometry, but the original channel still provides its frame.
	auto large_table = f.m.allocate(0x8001 * 20);
	auto fallback = f.m.allocate(0x48), far_frame = f.m.allocate(0x58);
	f.m.write(f.data + 0x90, large_table); f.m.write(large_table, part);
	f.m.write(large_table + 0x8000 * 20, fallback); f.m.write<std::uint32_t>(part, 0);
	f.m.write(fallback + 4, object); f.m.write(fallback + 0x24, far_frame);
	f.m.write<float>(far_frame + 4, 100);
	CHECK(test(20, 0, 1));
	// B may expose only a collision-bearing visible part, without a collision set.
	f.m.write<std::uint32_t>(actor + 0x14, 0);
	auto bdata = f.m.allocate(0x118), list = f.m.allocate(0x14), active_part = f.m.allocate(12);
	f.m.write(actor, bdata); f.m.write(bdata + 0x10, list); f.m.write<std::uint8_t>(list + 0xE, 2);
	f.m.write(bdata + 0x98, active_part); f.m.write(active_part + 4, part); f.m.write<std::uint32_t>(part, 0x10);
	CHECK(test(19, 1, 1));
	f.m.write<std::uint8_t>(list + 0xE, 0); CHECK_FALSE(test(19, 1, 1));
	f.m.write<std::uint8_t>(list + 0xE, 2);
	f.m.write<std::uint8_t>(standard + 0x29, 0); CHECK_FALSE(test(20, 0, 0));

	// The same geometry can be selected by an animation channel without a native part table.
	animation_bank bank;
	bank.animations.emplace_back();
	bank.animations[0].frames = 1;
	bank.animations[0].channels = 1;
	bank.frames.resize(1);
	bank.channels.emplace_back();
	bank.channels[0].vector = 1;
	bank.ntto_choices = {0};
	bank.objects = {{0, 0}};
	bank.vectors = {{1, 1, 1}, {0, 0, 0}};
	bank.quaternions = {{0, 0, 0, 1}};
	bank.frame_keys = {0};
	bank.keyframes.emplace_back();
	bank.keyframes[0].position_vector = 1;
	bank.keyframes[0].flags = 0x80;
	f.vm.set_animations(&bank);
	auto state = f.m.allocate(0x2C), reference = f.m.allocate(0x20), object_list = f.m.allocate(0x14);
	auto entry = f.m.allocate(0x14);
	f.m.write<std::uint32_t>(f.data + 0x90, 0);
	f.m.write(f.data + 4, state); f.m.write(state + 4, reference);
	f.m.write(f.data + 0x10, object_list); f.m.write(object_list + 4, entry);
	f.m.write<std::uint16_t>(object_list + 0xC, 1);
	f.m.write(entry + 4, object); f.m.write(geometry + 4, zone);
	f.m.write(actor + 0x14, f.collision);
	f.m.write<std::uint8_t>(standard + 0x29, 4);
	auto contains = [&] { return f.condition(11, {f.me(), f.integer(0), f.object(other)}); };
	CHECK(contains());
	CHECK(test(20, 0, 5));
	CHECK_FALSE(test(20, 0, 3));
	f.procedure(218, {game::value::vector(5, 0, 0), f.integer(0), f.integer(1)});
	CHECK_FALSE(contains());
	CHECK_FALSE(test(20, 0, 5));
	f.m.write<float>(tb + 4, 5);
	CHECK(contains());
	CHECK(test(20, 0, 5));
}

TEST_CASE("real data: Learn_31 dust creature places six distinct trailing channels")
{
	float distance = 5;
	SUBCASE("close attack uses the horizontal turn") { distance = 5; }
	SUBCASE("patrol must remove the saved roll through procedure 161") { distance = -12; }
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Learn_31");
	auto header = read_level_header(files); scene tree(files.memory, header);
	auto bank = read_animation_bank(files); game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman); game::register_handlers(vm); game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files); vm.set_animations(&bank);
	vm.set_world(game::world_collision(static_collision(files.memory, tree))); game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes()) if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	auto posed_actors = read_actors(files.memory, tree, bank);
	for(const auto& actor : posed_actors.actors) game::set_global_placement(m, tree.node(actor.node).at.address(), actor.world);
	for(auto bit : game::revisit_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
	auto creature = tree.node(8).at.address();
	game::input keys(m, read_input_actions(files));
	bool placed = false, distinct = false;
	std::vector<vec3> history;
	for(int tick = 0; tick < 600; ++tick)
	{
		auto head = game::global_placement(m, creature); REQUIRE(head);
		history.push_back({head->m[0][3], head->m[1][3], head->m[2][3] + 1});
		game::write_transform(m, rayman, {head->m[0][3] + distance, head->m[1][3] + (distance < 0 ? 7 : 0), head->m[2][3]}, {1,0,0,0,1,0,0,0,1});
		keys.step(); game::step(vm, actors);
		auto standard = m.u32(vm.actor_of(creature) + 4);
		m.write<std::uint32_t>(standard + 0x24, m.u32(standard + 0x24) & ~0x800u); // in view
		const auto& positions = vm.placed_channels(creature);
		if(tick > 30)
		{
			auto upright = game::global_placement(m, creature); REQUIRE(upright);
			INFO("tick ", tick, ", Rayman offset ", distance);
			CHECK(upright->m[2][2] > 0.9f); // pitch towards elevated waypoints is legitimate
			CHECK(std::abs(upright->m[2][0]) < 0.0001f); // level right axis, not retained roll
		}
		if(positions.size() != 6) continue;
		placed = true;
		std::set<vec3> unique;
		for(std::int16_t channel = 3; channel <= 8; ++channel)
		{
			REQUIRE(positions.contains(channel)); unique.insert(positions.at(channel));
		}
		if(tick > 60 && unique.size() == 6)
		{
			distinct = true;
			// Exercise the same bank pose path used by main.cc, not just the stored placements.
			auto entry = std::ranges::find(posed_actors.actors, std::size_t(8), &actor_set::entry::node);
			REQUIRE(entry != posed_actors.actors.end());
			auto actor = *entry;
			auto state = m.u32(m.u32(vm.actor_of(creature)) + 4), reference = m.u32(state + 4);
			actor.animation = m.read<std::uint16_t>(reference + 0x18);
			actor.world = *game::global_placement(m, creature);
			std::vector<posed_part> rendered;
			pose_actor(actor, bank, 0, rendered, positions);
			auto channels = pose(bank, *actor.animation, 0);
			for(const auto& [channel, position] : positions)
			{
				// The script's six delays must survive the actor's rotated frame as world points.
				const auto& behind = history.at(std::size_t(tick - 3 * (channel - 2)));
				for(int axis = 0; axis < 3; ++axis)
					CHECK(position[axis] == doctest::Approx(behind[axis]).epsilon(0.00001));
				auto found = std::ranges::find(channels, channel, &channel_pose::id);
				REQUIRE(found != channels.end()); REQUIRE(found->object);
				auto mesh = actor.meshes.at(*found->object); REQUIRE(mesh);
				CHECK(std::ranges::any_of(rendered, [&](const auto& part) {
					return part.mesh == *mesh && std::abs(part.world.m[0][3] - position[0]) < 0.0001f
						&& std::abs(part.world.m[1][3] - position[1]) < 0.0001f && std::abs(part.world.m[2][3] - position[2]) < 0.0001f;
				}));
			}
			if(tick >= 180) break;
		}
	}
	CHECK(placed); CHECK(distinct);
	for(const auto& [missing, count] : vm.missing)
	{
		CHECK_FALSE((std::string(missing.first) == "procedure" && missing.second == 218));
		CHECK_FALSE((std::string(missing.first) == "condition" && missing.second == 19));
	}
}

TEST_CASE("handler census: object and collision flags preserve neighboring bits")
{
	handler_fixture f;
	f.m.write<std::uint32_t>(f.so + 0x2C, 0x80000001);
	f.procedure(62, { f.object(f.so), f.integer(31), f.integer(2) });
	CHECK(f.m.u32(f.so + 0x2C) == 1);
	f.procedure(62, { f.object(f.so), f.integer(32), f.integer(1) });
	f.procedure(62, { f.object(f.so), f.integer(0), f.integer(3) });
	CHECK(f.m.u32(f.so + 0x2C) == 1);
	f.procedure(311, { f.object(f.so), f.integer(63), f.integer(-1) });
	CHECK(f.m.u32(f.so + 0x30) == 0x80000000);
	f.procedure(311, { f.object(f.so), f.integer(31), f.integer(0) });
	CHECK(f.m.u32(f.so + 0x30) == 0);
	const unsigned masks[] = { 1, 2, 4, 8, 0x20, 0x40 };
	for(unsigned j = 0; j < 6; ++j)
	{
		f.m.write<std::uint8_t>(f.collision + 0x42, 0x90);
		f.procedure(334 + j, { f.integer(257) });
		CHECK(f.m.u8(f.collision + 0x42) == (0x90 | masks[j]));
		f.procedure(334 + j, { f.integer(256) });
		CHECK(f.m.u8(f.collision + 0x42) == 0x90);
	}
	f.procedure(439, { f.integer(0x123), f.integer(-2) });
	CHECK(f.m.u8(f.standard + 0x2A) == 0x23);
	CHECK(f.m.u8(f.standard + 0x2B) == 0xFE);
	CHECK(f.function(271).as_int() == 0x23); CHECK(f.function(272).as_int() == 0xFE);
	f.procedure(438, {f.integer(0x180)}); CHECK(f.function(270).as_int() == 0x80);
	f.procedure(66, {});
	f.vm.menu_request[3] = 0;
	CHECK_FALSE(f.condition(124));
	f.vm.menu_request[3] = 7;
	CHECK(f.condition(124));
}

TEST_CASE("handler census: dynamics fields and linked selections")
{
	handler_fixture f;
	const std::pair<unsigned, unsigned> fields[] = {
		{264,0x1C},{265,0x20},{267,0x154},{268,0x158},{269,0x15C},{271,0x1DC},
		{272,0x1E0},{273,0x1E4},{275,0x160},{277,0x164},{293,0x168},{294,0x16C},{295,0x170}
	};
	for(auto [procedure, offset] : fields)
	{
		f.procedure(procedure, { game::value::real(-0.25f) });
		CHECK(f.m.f32(f.base + offset) == -0.25f);
	}
	f.procedure(266, { game::value::real(45) });
	CHECK(f.m.f32(f.base + 0x14) == doctest::Approx(1.0f));
	f.procedure(270, { game::value::real(0.25f), game::value::real(0.5f), game::value::real(1) });
	CHECK(f.m.f32(f.base + 0x154) == 0.25f);
	CHECK(f.m.f32(f.base + 0x158) == 0.5f);
	CHECK(f.m.f32(f.base + 0x15C) == 1);
	f.procedure(276, { game::value::vector(1, 2, 3) });
	f.procedure(278, { game::value::vector(4, -2, 1) });
	CHECK(f.m.read<vec3>(f.base + 0x184) == vec3{5, 0, 4});
	f.m.write<std::uint32_t>(f.base, 1);
	f.procedure(146, { f.me(), f.integer(0) });
	CHECK(f.m.u32(f.base) == 0x400001);
	f.procedure(146, { f.me(), f.integer(1) });
	CHECK(f.m.u32(f.base) == 1);
	f.procedure(305, { f.integer(257) });
	CHECK(f.m.u32(f.base + 8) == 0x40000000);
	f.procedure(305, { f.integer(256) });
	CHECK(f.m.u32(f.base + 8) == 0);
	auto head = f.m.allocate(12), second = f.m.allocate(12);
	f.m.write(f.base + 0x64, head); f.m.write(head + 8, second);
	f.procedure(150, { f.me(), f.integer(2) });
	CHECK(f.m.u32(f.base + 0x68) == second);
	for(int n : { 0, -1, 3 })
	{
		f.procedure(150, { f.me(), f.integer(n) });
		CHECK(f.m.u32(f.base + 0x68) == head);
	}
}

TEST_CASE("handler census: graph cursor wraps, clamps, and preserves failed moves")
{
	handler_fixture f;
	auto cursor = f.m.allocate(12), graph = f.m.allocate(12), n0 = f.m.allocate(16), n1 = f.m.allocate(16), n2 = f.m.allocate(16);
	f.m.write(f.actor + 0x18, cursor); f.m.write(cursor, graph); f.m.write(graph, n0);
	f.m.write<std::uint32_t>(graph + 8, 3); f.m.write(n0, n1); f.m.write(n1, n2);
	f.m.write<std::uint32_t>(n0 + 12, 100); f.m.write<std::uint32_t>(n1 + 12, 200); f.m.write<std::uint32_t>(n2 + 12, 300);
	CHECK(f.function(128).as_int() == 0);
	CHECK(f.function(129).as_int() == 2);
	CHECK(f.function(127, { f.integer(99) }).as_int() == 2);
	CHECK(f.function(130, { f.integer(1) }).as_int() == -1);
	CHECK(f.function(126).as_int() == 2);
	CHECK(f.function(131, { f.integer(2) }).as_int() == 0);
	CHECK(f.function(132, { f.integer(0) }).word() == 300);
	CHECK(f.function(132, { f.integer(3) }).word() == 0);
	CHECK(f.function(137, { f.integer(100) }).as_int() == 2);
	CHECK(f.function(138, { f.integer(200) }).as_int() == 1);
	CHECK(f.function(138, { f.integer(999) }).as_int() == -1);
	CHECK(f.function(126).as_int() == 1);
	f.m.write<std::uint8_t>(cursor + 8, 1);
	CHECK(f.function(127, { f.integer(-1) }).as_int() == 2);
	CHECK(f.function(130, { f.integer(2) }).as_int() == 1);
	CHECK(f.function(131, { f.integer(5) }).as_int() == 2);
	CHECK(f.function(132, { f.integer(-1) }).word() == 100);
}

TEST_CASE("handler census: list mutation and membership keep stable order")
{
	handler_fixture f;
	auto list = f.m.allocate(20), other = f.m.allocate(0x48), other_actor = f.m.allocate(0x38), other_standard = f.m.allocate(0x34);
	f.m.write<std::uint8_t>(list + 1, 4);
	f.m.write<std::uint32_t>(other, 2); f.m.write(other + 4, other_actor);
	f.m.write(other_actor + 4, other_standard); f.m.write(other_standard + 0xC, other);
	auto l = game::value::of(game::value_type::buffer, list);
	f.procedure(25, { l, f.me() });
	f.procedure(25, { l, f.object(other) });
	f.procedure(25, { l, f.me() });
	CHECK(f.m.u8(list) == 3);
	f.procedure(28, { l, f.me() });
	CHECK(f.m.u8(list) == 2);
	CHECK(f.m.u32(list + 4) == other);
	CHECK(f.m.u32(list + 8) == f.so);
	f.procedure(27, { l, f.integer(255) });
	CHECK(f.m.u8(list) == 1);
	f.procedure(27, { l, f.integer(9) });
	CHECK(f.m.u8(list) == 1);
	f.procedure(27, { l, f.integer(255) });
	f.procedure(27, { l, f.integer(255) });
	CHECK(f.m.u8(list) == 0);
	f.m.write(f.so + 8, other);
	f.procedure(303, { l });
	CHECK(f.m.u8(list) == 1);
	CHECK(f.m.u32(list + 4) == other);
}

TEST_CASE("handler census: health byte conversion and carried-by alternatives")
{
	handler_fixture f;
	f.m.write<std::uint8_t>(f.standard + 0x21, 5); f.m.write<std::uint8_t>(f.standard + 0x22, 10);
	f.procedure(1, { f.me(), f.integer(0x123) });
	CHECK(f.m.u8(f.standard + 0x30) == 0x23);
	f.procedure(4, { f.me(), game::value::real(258.9f) });
	CHECK(f.m.u8(f.standard + 0x21) == 7);
	f.procedure(4, { f.me(), f.integer(9) });
	CHECK(f.m.u8(f.standard + 0x21) == 10);
	f.procedure(5, { f.me(), f.integer(20) });
	CHECK(f.m.u8(f.standard + 0x21) == 0);
	auto carrier = f.m.allocate(0x48);
	f.m.write<std::uint32_t>(f.base + 0xC, 4); f.m.write(f.base + 0x284, carrier);
	CHECK(f.condition(104, { f.object(carrier) }));
	f.m.write<std::uint32_t>(f.base + 0x284, 0);
	CHECK_FALSE(f.condition(104, { f.object(carrier) }));
	f.m.write(carrier + 8, f.so); f.m.write<std::uint32_t>(f.base + 0xC, 0);
	CHECK(f.condition(104, { f.object(carrier) }));
	f.m.write<std::uint32_t>(carrier + 8, 0);
	CHECK_FALSE(f.condition(104, { f.object(carrier) }));
	auto brain = f.m.allocate(12), mind = f.m.allocate(20), reflex = f.m.allocate(32);
	f.m.write(f.actor + 0xC, brain); f.m.write(brain, mind); f.m.write(mind + 8, reflex);
	f.m.write<std::uint32_t>(reflex + 8, 1234);
	CHECK(f.condition(69, { f.me(), f.integer(1234) }));
	CHECK_FALSE(f.condition(69, { f.me(), f.integer(1235) }));
}

TEST_CASE("handler census: zone edits affect queries and invalidate cached surfaces")
{
	handler_fixture f;
	auto head = f.m.allocate(12), node = f.m.allocate(8), zone = f.m.allocate(0x50);
	auto vertices = f.m.allocate(24), kinds = f.m.allocate(4), elements = f.m.allocate(4), element = f.m.allocate(4), entries = f.m.allocate(12);
	f.m.write(f.collision + 8, head); f.m.write(f.collision + 4, head); f.m.write(f.collision, head);
	f.m.write(head, node); f.m.write<std::uint32_t>(head + 8, 1); f.m.write(node + 4, zone);
	f.m.write(zone, vertices); f.m.write(zone + 0x10, kinds); f.m.write(zone + 0x14, elements);
	f.m.write(elements, element); f.m.write(element, entries);
	f.m.write<std::int16_t>(kinds, 7); f.m.write<float>(entries, 1);
	f.procedure(307, { f.me(), f.integer(1), game::value::vector(2, 4, 6) });
	CHECK(f.m.read<vec3>(vertices) == vec3{2, 4, 6});
	for(unsigned fn : {169, 170, 171})
		CHECK(f.function(fn, { f.integer(1) }).words == game::value::vector(2, 4, 6).words);
	f.vm.surface_cache().actors[f.so] = {};
	f.procedure(420, { f.integer(1), game::value::real(2.5f) });
	CHECK(f.m.f32(entries) == 2.5f);
	CHECK(f.vm.surface_cache().actors.empty());
	CHECK(f.function(175, { f.integer(1) }).words == game::value::vector(2.5f, 2.5f, 2.5f).words);
	f.m.write<std::int16_t>(kinds, 8);
	f.m.write<std::int16_t>(entries, 0); f.m.write<std::int16_t>(entries + 2, 1);
	f.m.write(vertices, vec3{1, 2, 3}); f.m.write(vertices + 12, vec3{5, 8, 11});
	f.procedure(308, { f.me(), f.integer(1), game::value::vector(10, 20, 30) });
	CHECK(f.m.read<vec3>(vertices) == vec3{10, 20, 30});
	CHECK(f.m.read<vec3>(vertices + 12) == vec3{14, 26, 38});
	CHECK(f.function(171, { f.integer(1) }).words == game::value::vector(12, 23, 34).words);
	f.procedure(309, { f.me(), f.integer(1), game::value::vector(0, 0, 0) });
	CHECK(f.m.read<vec3>(vertices + 12) == vec3{4, 6, 8});
	f.procedure(340, { f.integer(0x123) });
	CHECK(f.m.u8(f.collision + 0x40) == 0x23);
}

TEST_CASE("handler census: part positions, scale and direction use the chosen transform")
{
	handler_fixture f;
	auto world = f.m.allocate(0x58), local = f.m.allocate(0x58), part = f.m.allocate(0x48), table = f.m.allocate(40);
	f.m.write(f.data + 0x90, table); f.m.write(table + 20, part);
	f.m.write(part + 0x24, world); f.m.write(part + 0x20, local); f.m.write(f.so + 0x24, world);
	f.m.write(world + 4, vec3{10, 20, 30}); f.m.write(local + 4, vec3{1, 2, 3});
	f.m.write<std::uint32_t>(world, 4);
	f.m.write(world + 0x10, vec3{0, 1, 0}); f.m.write(world + 0x1C, vec3{-1, 0, 0}); f.m.write(world + 0x28, vec3{0, 0, 1});
	f.m.write(world + 0x34, vec3{0, 2, 0}); f.m.write(world + 0x40, vec3{-3, 0, 0}); f.m.write(world + 0x4C, vec3{0, 0, 4});
	f.m.write<std::uint32_t>(local, 4);
	f.m.write(local + 0x10, vec3{1, 0, 0}); f.m.write(local + 0x1C, vec3{0, 1, 0}); f.m.write(local + 0x28, vec3{0, 0, 1});
	f.m.write(local + 0x34, vec3{5, 0, 0}); f.m.write(local + 0x40, vec3{0, 6, 0}); f.m.write(local + 0x4C, vec3{0, 0, 7});
	CHECK(f.function(1).words == game::value::vector(10, 20, 30).words);
	CHECK(f.function(210, { f.integer(1) }).words == game::value::vector(10, 20, 30).words);
	CHECK(f.function(211, { f.integer(1) }).words == game::value::vector(1, 2, 3).words);
	CHECK(f.function(212, { f.integer(1) }).words == game::value::vector(5, 6, 7).words);
	auto forward = f.function(213, { f.integer(1), f.integer(1) });
	CHECK(forward.component(0) == 1); CHECK(forward.component(1) == 0); CHECK(forward.component(2) == 0);
	CHECK(f.function(213, { f.integer(1), f.integer(0) }).component(1) == -1);
	for(unsigned n : {210, 211, 212}) CHECK(f.function(n, { f.integer(255) }).words == game::value::vector(0, 0, 0).words);
	CHECK(f.function(213, { f.integer(255), f.integer(0) }).words == game::value::vector(0, 0, 0).words);
}

TEST_CASE("handler census: projection and ballistic calculations have exact simple cases")
{
	handler_fixture f;
	auto v = [](float x, float y, float z) { return game::value::vector(x,y,z); };
	CHECK(f.function(178, { v(3,4,0), v(0,0,0), v(1,0,0) }).words == v(0,-4,0).words);
	CHECK(f.function(178, { v(3,4,0), v(0,0,0), v(0,0,0) }).words == v(0,0,0).words);
	CHECK(f.function(179, { v(3,4,0), v(0,0,0), v(2,0,0) }).words == v(-1,-4,0).words);
	CHECK(f.function(179, { v(-1,4,0), v(0,0,0), v(2,0,0) }).words == v(1,-4,0).words);
	CHECK(f.function(179, { v(3,4,0), v(0,0,0), v(0,0,0) }).words == v(-3,-4,0).words);
	f.m.write<float>(f.base + 0x10, 8);
	CHECK(f.function(238, { v(0,0,0), v(8,4,0), game::value::real(4) }).words == v(4,2,8).words);
	CHECK(f.function(238, { v(0,0,0), v(8,4,0), game::value::real(-1) }).words == v(0,0,0).words);
	// A lower destination uses destination + height if it is above the start.
	auto downhill = f.function(238, { v(0,0,30), v(20,0,0), game::value::real(34) });
	CHECK(downhill.component(2) == doctest::Approx(8));
	// Otherwise the apex is start + height.
	auto low = f.function(238, { v(0,0,30), v(20,0,0), game::value::real(4) });
	CHECK(low.component(2) == doctest::Approx(8));
	f.m.write<float>(f.base + 0x10, 0);
	CHECK(f.function(238, { v(0,0,0), v(8,4,0), game::value::real(4) }).words == v(0,0,0).words);
}

TEST_CASE("state procedure installs gravity before the next script function")
{
	handler_fixture f;
	auto state = f.m.allocate(0x50), mechanics = f.m.allocate(0x3C);
	f.m.write(state + 0x24, mechanics);
	f.m.write<std::uint32_t>(mechanics, 1);
	f.m.write<float>(mechanics + 8, 8);
	f.procedure(72, { f.integer(int(state)) });
	CHECK(f.m.f32(f.base + 0x10) == 8);
	auto v = [](float x, float y, float z) { return game::value::vector(x, y, z); };
	CHECK(f.function(238, { v(0, 0, 0), v(8, 4, 0), game::value::real(4) }).words == v(4, 2, 8).words);
}

TEST_CASE("handler census: directed graph fields and reset restore saved defaults")
{
	handler_fixture f;
	auto graph = f.m.allocate(12), first = f.m.allocate(28), last = f.m.allocate(28), links = f.m.allocate(12), link = f.m.allocate(32);
	f.m.write(graph, first); f.m.write(first, last); f.m.write<std::uint32_t>(first + 12, 100); f.m.write<std::uint32_t>(last + 12, 200);
	f.m.write(first + 0x18, links); f.m.write(links, link); f.m.write(link + 12, last);
	f.m.write<std::uint32_t>(first + 0x14, 8); f.m.write<std::uint32_t>(link + 0x14, 3); f.m.write<std::uint32_t>(link + 0x1C, 9);
	f.procedure(400, { f.integer(int(graph)) });
	CHECK(f.function(144, {f.integer(int(graph)), f.integer(100)}).word() == 8);
	CHECK(f.function(140, {f.integer(int(graph)), f.integer(100), f.integer(200)}).word() == 3);
	CHECK(f.function(142, {f.integer(int(graph)), f.integer(100), f.integer(200)}).word() == 9);
	CHECK(f.function(141, {f.integer(int(graph)), f.integer(100), f.integer(200), f.integer(4), f.integer(0)}).as_int() == 0);
	CHECK(f.m.u32(link + 0x10) == 7);
	CHECK(f.function(141, {f.integer(int(graph)), f.integer(100), f.integer(200), f.integer(3), f.integer(4)}).as_int() == 0);
	CHECK(f.m.u32(link + 0x10) == 4);
	CHECK(f.function(143, {f.integer(int(graph)), f.integer(100), f.integer(200), f.integer(-8)}).as_int() == 0);
	CHECK(f.m.read<std::int32_t>(link + 0x18) == -8);
	CHECK(f.function(142, {f.integer(int(graph)), f.integer(200), f.integer(100)}).as_int() == -1);
	f.procedure(400, { f.integer(int(graph)) });
	CHECK(f.m.u32(link + 0x10) == 3); CHECK(f.m.u32(link + 0x18) == 9);
}

TEST_CASE("handler census: mechanics reset, update stamp and contact actor ancestor")
{
	handler_fixture f;
	auto state = f.m.allocate(0x30), mechanics = f.m.allocate(0x3C), report = f.m.allocate(0x100), part = f.m.allocate(0x48);
	f.m.write(f.data + 4, state); f.m.write(state + 0x24, mechanics);
	f.m.write<std::uint32_t>(mechanics, 1); f.m.write<std::uint32_t>(mechanics + 4, 4); f.m.write<float>(mechanics + 8, 25);
	f.procedure(80, {}); CHECK(f.m.u32(f.base + 4) == mechanics); CHECK(f.m.f32(f.base + 0x10) == 25);
	f.m.write<float>(f.base + 0x10, 3);
	f.procedure(80, {}); CHECK(f.m.f32(f.base + 0x10) == 25);
	f.vm.next_tick(); CHECK_FALSE(f.condition(56, { f.me() }));
	f.m.write(f.standard + 0x18, f.vm.frame_number()); CHECK(f.condition(56, { f.me() }));
	f.vm.next_tick(); CHECK_FALSE(f.condition(56, { f.me() }));
	f.m.write(f.base + 0x150, report); f.m.write<std::uint32_t>(report + 4, 0x10000);
	f.m.write(report + 0xA4, part); f.m.write(part + 0x1C, f.so);
	CHECK(f.condition(33, { f.me() }));
	f.m.write<std::uint32_t>(report + 4, 0); CHECK_FALSE(f.condition(33, { f.me() }));
}

TEST_CASE("handler census: scalar speeds set the appropriate axes and preserve other fields")
{
	handler_fixture f;
	for(auto [number, offset, flags] : std::initializer_list<std::tuple<unsigned,unsigned,unsigned>>{
		{185,0x2C,0x84000}, {187,0x24,0xE4000}, {189,0x30,0x100000}, {191,0x38,0x400000},
		{192,0x30,0x300000}, {193,0x30,0x700000}, {195,0x30,0x108000}, {196,0x34,0x208000},
		{197,0x38,0x408000}, {199,0x30,0x708000}, {202,0x190,0x800000}, {203,0x194,0x1000000},
		{204,0x198,0x2000000}, {205,0x190,0x1800000}, {206,0x190,0x3800000},
		{208,0x24,0x810000}, {209,0x28,0x1010000}, {210,0x2C,0x2010000},
		{211,0x24,0x1810000}, {212,0x24,0x3810000}, {281,0x19C,0x4000000},
		{282,0x1A0,0x8000000}, {283,0x1A4,0x10000000}, {284,0x19C,0x1C000000}})
	{
		f.m.write<std::uint32_t>(f.base + 8, 1);
		if(number == 187 || number == 193 || number == 199 || number == 206 || number == 212 || number == 284)
			f.procedure(number, {game::value::real(2),game::value::real(3),game::value::real(4)});
		else if(number == 192 || number == 205 || number == 211)
			f.procedure(number, {game::value::real(2),game::value::real(3)});
		else f.procedure(number, {game::value::real(2)});
		CHECK(f.m.f32(f.base + offset) == 2);
		CHECK(f.m.u32(f.base + 8) == (flags | 1));
	}
	f.m.write<std::uint32_t>(f.base + 8, 0x1C000001);
	f.procedure(285, {}); CHECK(f.m.u32(f.base + 8) == 0x18000001);
	f.procedure(286, {}); CHECK(f.m.u32(f.base + 8) == 0x10000001);
	f.procedure(287, {}); CHECK(f.m.u32(f.base + 8) == 1);
	f.procedure(262, {f.integer(1)}); CHECK(f.m.u32(f.base + 8) == 0x2001);
	f.procedure(262, {f.integer(256)}); CHECK(f.m.u32(f.base + 8) == 1);
}

TEST_CASE("handler census: percentage channel packing and native crossed addition")
{
	handler_fixture f;
	auto packed = game::value::of(0x27, 0x001E140A);
	CHECK(f.function(76, {f.integer(10),f.integer(20),f.integer(30)}).word() == packed.word());
	CHECK(f.function(75, {f.integer(-1),game::value::real(25.9f),f.integer(200),f.integer(100)}).word() == 0x64641900);
	CHECK(f.function(70, {packed,game::value::of(0x27,0x04030201)}).word() == 0x0420170B);
	CHECK(f.function(71, {packed,f.integer(5)}).word() == 0x001E140F);
	CHECK(f.function(72, {packed,f.integer(5)}).word() == 0x0023140A);
	CHECK(f.function(73, {packed,f.integer(5)}).word() == 0x001E190A);
	CHECK(f.function(74, {packed,f.integer(5)}).word() == 0x051E140A);
	for(unsigned j = 0; j < 4; ++j)
		CHECK(f.function(77 + j, {game::value::of(0x27, 0xFF1E140A)}).word() == std::array<unsigned,4>{10,20,30,100}[j]);
	CHECK(f.function(71, {packed,f.integer(-1)}).word() == 0x001E1464);
}

TEST_CASE("handler census: secondary dynamics and high-word masks")
{
	handler_fixture f;
	auto block = f.m.allocate(0x20), masks = f.m.allocate(8), dynamics = f.m.allocate(8);
	f.m.write(f.actor + 8, dynamics); f.m.write(dynamics + 4, block); f.m.write(block + 0x10, vec3{1,2,3});
	CHECK(f.function(311).words == game::value::vector(1,2,3).words);
	f.m.write(f.actor + 0x2C, masks);
	f.procedure(364, {f.integer(0x12345678), f.integer(-1)});
	CHECK(f.m.u32(masks) == 0x56780000); CHECK(f.m.u32(masks + 4) == 0xFFFF0000);
}

TEST_CASE("handler census: shortest paths honor capability bits and cheaper queued routes")
{
	handler_fixture f;
	auto graph = f.m.allocate(12), cursor = f.m.allocate(12), a = f.m.allocate(28), b = f.m.allocate(28), c = f.m.allocate(28);
	auto ab_list = f.m.allocate(12), b_list = f.m.allocate(12), ab = f.m.allocate(32), ac = f.m.allocate(32), bc = f.m.allocate(32);
	f.m.write(f.actor + 0x18, cursor); f.m.write(graph, a); f.m.write<std::uint32_t>(graph + 8, 3);
	f.m.write(a, b); f.m.write(b, c); f.m.write<std::uint32_t>(a + 12, 100); f.m.write<std::uint32_t>(b + 12, 200); f.m.write<std::uint32_t>(c + 12, 300);
	f.m.write(a + 0x18, ab_list); f.m.write(ab_list, ac); f.m.write(ac, ab); f.m.write(ac + 12, c);
	f.m.write(ab + 12, b); f.m.write(b + 0x18, b_list); f.m.write(b_list, bc); f.m.write(bc + 12, c);
	f.m.write<std::uint32_t>(ac + 0x10, 2); f.m.write<std::uint32_t>(ac + 0x18, 10);
	f.m.write<std::uint32_t>(ab + 0x10, 1); f.m.write<std::uint32_t>(ab + 0x18, 2);
	f.m.write<std::uint32_t>(bc + 0x10, 1); f.m.write<std::uint32_t>(bc + 0x18, 3);
	f.m.write<std::uint32_t>(f.standard + 0x1C, 3);
	CHECK(f.function(121, {f.integer(int(graph)),f.integer(100),f.integer(300)}).as_int() == 3);
	CHECK(f.function(126).as_int() == 0);
	CHECK(f.function(132, {f.integer(0)}).word() == 100);
	CHECK(f.function(132, {f.integer(1)}).word() == 200);
	CHECK(f.function(132, {f.integer(2)}).word() == 300);
	CHECK(f.function(133, {f.integer(0)}).word() == 1);
	CHECK(f.function(127, {f.integer(99)}).as_int() == 2);
	CHECK(f.function(131, {f.integer(1)}).as_int() == 1);
	CHECK(f.function(138, {f.integer(100)}).as_int() == 0);
	f.m.write<std::uint32_t>(f.standard + 0x1C, 2);
	CHECK(f.function(121, {f.integer(int(graph)),f.integer(100),f.integer(300)}).as_int() == 2);
	CHECK(f.function(132, {f.integer(1)}).word() == 300);
	CHECK(f.function(133, {f.integer(0)}).word() == 2);
	f.m.write<std::uint32_t>(f.standard + 0x1C, 0);
	CHECK(f.function(121, {f.integer(int(graph)),f.integer(100),f.integer(300)}).as_int() == 0);
	CHECK(f.function(126).as_int() == -1);
	CHECK(f.function(132, {f.integer(0)}).word() == 0);
}

TEST_CASE("nearest eligible waypoint honors capability and exclusions")
{
	handler_fixture f;
	auto graph = f.m.allocate(12), a = f.m.allocate(28), b = f.m.allocate(28), c = f.m.allocate(28);
	auto wa = f.m.allocate(20), wb = f.m.allocate(20), wc = f.m.allocate(20);
	f.m.write(graph, a); f.m.write<std::uint32_t>(graph + 8, 3);
	f.m.write(a, b); f.m.write(b, c);
	f.m.write(a + 12, wa); f.m.write(b + 12, wb); f.m.write(c + 12, wc);
	f.m.write<std::uint32_t>(a + 16, 1); f.m.write<std::uint32_t>(b + 16, 3); f.m.write<std::uint32_t>(c + 16, 3);
	f.m.write(wa, vec3{1, 0, 0}); f.m.write(wb, vec3{2, 0, 0}); f.m.write(wc, vec3{3, 0, 0});
	auto query = [&](int mask, std::uint32_t x, std::uint32_t y) {
		return f.function(115, {f.integer(int(graph)), f.integer(0), f.integer(mask), f.integer(int(x)), f.integer(int(y))}).word();
	};
	CHECK(query(3, 0, 0) == wb);
	CHECK(query(3, wb, 0) == wc);
	CHECK(query(3, wb, wc) == 0);
	CHECK(query(1, 0, 0) == wa);
	CHECK(f.function(116, {f.integer(int(graph)), f.integer(0), game::value::vector(1,0,0)}).word() == wa);
	CHECK(f.function(117, {f.integer(int(graph)), f.integer(0), f.integer(3), f.integer(int(wb)), f.integer(0), game::value::vector(1,0,0)}).word() == wc);
	collision_triangle wall;
	wall.corners = {vec3{1.5f,-4,-4}, vec3{1.5f,4,-4}, vec3{1.5f,0,4}};
	f.vm.set_world(game::world_collision({wall}));
	CHECK(f.function(115, {f.integer(int(graph)), f.integer(1), f.integer(3), f.integer(0), f.integer(0)}).word() == 0);
	CHECK(f.function(115, {f.integer(int(graph)), f.integer(1), f.integer(1), f.integer(0), f.integer(0)}).word() == wa);
}

TEST_CASE("procedure 78 exits the loop opened by procedure 76")
{
	handler_fixture f;
	auto node = [&](unsigned offset, unsigned parameter, node_type type, unsigned indent) {
		f.m.write<std::uint32_t>(f.script + offset, parameter);
		f.m.write<std::uint8_t>(f.script + offset + 6, std::uint8_t(indent));
		f.m.write<std::uint8_t>(f.script + offset + 7, std::uint8_t(type));
	};
	node(0, 76, node_type::procedure, 1); node(8, 30, node_type::integer, 2);
	node(16, 78, node_type::procedure, 1); node(24, 0, node_type::integer, 2);
	node(32, 77, node_type::procedure, 1); node(40, 0, node_type::end, 0);
	game::value result;
	CHECK(f.vm.eval(f.so, f.script, result) == f.script + 16);
	REQUIRE(f.vm.loops.size() == 1);
	CHECK(f.vm.eval(f.so, f.script + 16, result) == f.script + 40);
	CHECK(f.vm.loops.empty());
}

TEST_CASE("handler census: list model and family filters distinguish retaining from dropping")
{
	handler_fixture f;
	auto brain = f.m.allocate(12), mind = f.m.allocate(20), list = f.m.allocate(12);
	f.m.write(f.actor + 0xC, brain); f.m.write(brain, mind); f.m.write<std::uint32_t>(mind, 123);
	f.m.write<std::uint32_t>(f.data + 0x14, 456);
	f.m.write<std::uint8_t>(list + 1, 2);
	auto l = game::value::of(game::value_type::buffer, list);
	f.procedure(25, {l, f.me()});
	CHECK(f.condition(38, {l, f.me()}));
	CHECK(f.condition(39, {l, f.integer(123)}));
	CHECK_FALSE(f.condition(39, {l, f.integer(124)}));
	CHECK(f.condition(40, {l, f.integer(456)}));
	f.procedure(32, {l, f.integer(456)}); CHECK(f.m.u8(list) == 1);
	f.procedure(33, {l, f.integer(123)}); CHECK(f.m.u8(list) == 1);
	f.procedure(36, {l, f.integer(456)}); CHECK(f.m.u8(list) == 0);
	f.procedure(25, {l, f.me()});
	f.procedure(37, {l, f.integer(123)}); CHECK(f.m.u8(list) == 0);
}

TEST_CASE("handler census: redirected byte setters and position queries choose the right actor")
{
	handler_fixture f;
	auto so = f.m.allocate(0x48), actor = f.m.allocate(0x38), standard = f.m.allocate(0x34), brain = f.m.allocate(12), data = f.m.allocate(0x118);
	auto world = f.m.allocate(0x58), own_world = f.m.allocate(0x58);
	f.m.write<std::uint32_t>(so, 2); f.m.write(so + 4, actor); f.m.write(actor + 4, standard); f.m.write(standard + 0xC, so);
	f.m.write(actor + 0xC, brain); f.m.write(actor, data); f.m.write(so + 0x24, world); f.m.write(f.so + 0x24, own_world);
	f.m.write(world + 4, vec3{4,5,6}); f.m.write(own_world + 4, vec3{1,2,3});
	f.invoke(node_type::procedure, 237, {f.integer(0x123)}, actor); CHECK(f.m.u8(brain + 8) == 0x23);
	f.invoke(node_type::procedure, 438, {f.integer(0x124)}, actor); CHECK(f.m.u8(standard + 0x33) == 0x24);
	CHECK(f.m.u8(f.standard + 0x33) == 0);
	CHECK(f.invoke(node_type::function, 210, {f.integer(0)}, actor).words == game::value::vector(4,5,6).words);
	CHECK(f.invoke(node_type::function, 1, {}, actor).words == game::value::vector(1,2,3).words);
	// Function 1 leaves the pending target alone, as its native handler does.
	CHECK(f.function(0).words == game::value::vector(4,5,6).words);
}

TEST_CASE("handler census: the actor tick writes the update stamp only for active actors")
{
	handler_fixture f;
	f.m.write<std::uint8_t>(f.standard + 0x29, 2);
	std::array<std::uint32_t,1> actors{f.so};
	game::step(f.vm, actors);
	CHECK(f.m.u32(f.standard + 0x18) == f.vm.frame_number());
	CHECK(f.condition(56, {f.me()}));
	f.m.write<std::uint8_t>(f.standard + 0x29, 0);
	game::step(f.vm, actors);
	CHECK_FALSE(f.condition(56, {f.me()}));
}

TEST_CASE("handler census: channel bytes and animation frame count")
{
	handler_fixture f;
	auto table = f.m.allocate(60), state = f.m.allocate(0x30), animation = f.m.allocate(0x20);
	f.m.write(f.data + 0x90, table); f.m.write<std::uint32_t>(f.data + 0x94, 3);
	f.procedure(97, {f.integer(1)}); CHECK(f.m.u8(table + 36) == 1); CHECK(f.m.u8(table + 16) == 0);
	f.procedure(98, {f.integer(2)}); CHECK(f.m.u8(table + 16) == 1); CHECK(f.m.u8(table + 56) == 0);
	f.procedure(99, {f.integer(1)}); CHECK(f.m.u8(table + 36) == 0);
	f.procedure(97, {f.integer(0xFFFF)}); CHECK(f.m.u8(table + 16) == 1); CHECK(f.m.u8(table + 36) == 1); CHECK(f.m.u8(table + 56) == 1);
	f.procedure(216, {}); CHECK(f.m.u8(table + 16) == 0); CHECK(f.m.u8(table + 36) == 0); CHECK(f.m.u8(table + 56) == 0);
	f.m.write(f.data + 4, state); f.m.write(state + 4, animation); f.m.write<std::uint16_t>(animation, 456);
	CHECK(f.function(148).as_int() == 456);
}

TEST_CASE("handler census: graph neighbor choice and node capability modes")
{
	handler_fixture f;
	auto graph = f.m.allocate(12), a = f.m.allocate(28), b = f.m.allocate(28), c = f.m.allocate(28), list = f.m.allocate(12), ab = f.m.allocate(32), ac = f.m.allocate(32);
	f.m.write(graph, a); f.m.write(a, b); f.m.write(b, c);
	f.m.write<std::uint32_t>(a + 12, 100); f.m.write<std::uint32_t>(b + 12, 200); f.m.write<std::uint32_t>(c + 12, 300);
	f.m.write(a + 0x18, list); f.m.write(list, ab); f.m.write(ab, ac); f.m.write(ab + 12, b); f.m.write(ac + 12, c);
	f.m.write<std::uint32_t>(ab + 0x10, 1); f.m.write<std::uint32_t>(ac + 0x10, 2);
	f.m.write<std::uint32_t>(ab + 0x18, 9); f.m.write<std::uint32_t>(ac + 0x18, 5);
	CHECK(f.function(118, {f.integer(int(graph)),f.integer(100),f.integer(3)}).word() == 300);
	CHECK(f.function(118, {f.integer(int(graph)),f.integer(100),f.integer(1)}).word() == 200);
	CHECK(f.function(118, {f.integer(int(graph)),f.integer(100),f.integer(0)}).word() == 0);
	f.m.write<std::uint32_t>(a + 0x10, 7); f.m.write<std::uint32_t>(b + 0x10, 7);
	f.procedure(395, {f.integer(int(graph)),f.integer(100),f.integer(2),f.integer(2)});
	CHECK(f.m.u32(a + 0x10) == 7); CHECK(f.m.u32(b + 0x10) == 5);
	f.procedure(395, {f.integer(int(graph)),f.integer(100),f.integer(1),f.integer(4)});
	CHECK(f.m.u32(a + 0x10) == 0); // native mode 4 clears everything via fallthrough
	f.procedure(395, {f.integer(int(graph)),f.integer(200),f.integer(8),f.integer(3)});
	CHECK(f.m.u32(a + 0x10) == 0); CHECK(f.m.u32(b + 0x10) == 8);
}

TEST_CASE("handler census: newly reached capability tests and animation motion")
{
	handler_fixture f;
	CHECK(f.condition(107, {f.integer(7),f.integer(3)}));
	CHECK_FALSE(f.condition(107, {f.integer(1),f.integer(3)}));
	CHECK(f.condition(108, {f.integer(1),f.integer(3)}));
	CHECK_FALSE(f.condition(108, {f.integer(0),f.integer(3)}));
	f.m.write<std::uint32_t>(f.standard + 0x1C, 5);
	CHECK(f.condition(110, {f.integer(5)})); CHECK_FALSE(f.condition(110, {f.integer(3)}));
	CHECK(f.condition(111, {f.integer(3)})); CHECK(f.condition(112, {f.integer(2)}));
	CHECK_FALSE(f.condition(112, {f.integer(32)}));
	f.m.write(f.base + 0x54, vec3{2,4,6});
	CHECK(f.function(239).words == game::value::vector(2,4,6).words);
}

TEST_CASE("homing ranks live actors only in the current and linked sectors")
{
	game::live_memory m(three_super_objects());
	auto make_actor = [&](vec3 position) {
		std::uint32_t so = m.allocate(0x48), actor = m.allocate(0x38), standard = m.allocate(0x34), transform = m.allocate(0x58);
		m.write<std::uint32_t>(so, 2);
		m.write(so + 4, actor);
		m.write<std::uint32_t>(so + 0x1C, 0x1000);
		m.write(so + 0x24, transform);
		m.write(actor + 4, standard);
		m.write(standard + 0xC, so);
		m.write<std::uint32_t>(standard + 0x24, 32);
		m.write<std::uint32_t>(transform, 3);
		m.write(transform + 4, position);
		for(std::uint32_t i = 0; i < 3; i++)
		{
			m.write<float>(transform + 0x10 + i * 16, 1);
			m.write<float>(transform + 0x34 + i * 16, 1);
		}
		return so;
	};
	auto make_sector = [&](float low, float high) {
		std::uint32_t so = m.allocate(0x48), data = m.allocate(0x88);
		m.write<std::uint32_t>(so, 4);
		m.write(so + 4, data);
		m.write(data + 0x60, vec3{ low, -20, -40 });
		m.write(data + 0x6C, vec3{ high, 20, 40 });
		return so;
	};
	std::uint32_t self = make_actor({ 0, 0, 0 }), near = make_actor({ 5, 2, 0 }), far = make_actor({ 15, 1, 0 });
	std::uint32_t a = make_sector(-10, 10), b = make_sector(10, 30);
	m.write(0x1008, a);
	m.write(a + 0x14, b);
	game::interpreter vm(m, self);
	game::register_handlers(vm);
	vm.set_actors({ self, near, far });
	CHECK(vm.sector_at({ 15, 1, 0 }) == b);
	std::uint32_t script = m.allocate(8 * 8), direction = m.allocate(12);
	m.write(direction, vec3{ 1, 0, 0 });
	auto node = [&](std::uint32_t at, node_type type, std::uint32_t param) {
		m.write(at, param);
		m.write<std::uint8_t>(at + 6, at == script ? 0 : 1);
		m.write<std::uint8_t>(at + 7, std::uint8_t(type));
	};
	node(script, node_type::function, 113);
	node(script + 8, node_type::integer, 32);
	node(script + 16, node_type::integer, 1); // lateral weight
	node(script + 24, node_type::integer, 0);
	node(script + 32, node_type::integer, 0);
	node(script + 40, node_type::constant_vector, direction);
	node(script + 48, node_type::integer, 35);
	node(script + 56, node_type::integer, 35);
	auto search = [&] {
		game::value out;
		CHECK(vm.eval(self, script, out) == script + 64);
		CHECK(out.type == game::value_type::actor);
		return out.word();
	};
	CHECK(search() == vm.actor_of(near));
	// The more distant actor wins on lateral alignment once its sector becomes reachable.
	std::uint32_t link = m.allocate(12), sector_data = m.u32(a + 4);
	m.write(link + 4, b);
	m.write(sector_data + 0x24, link);
	m.write<std::uint32_t>(sector_data + 0x2C, 1);
	CHECK(search() == vm.actor_of(far));
	node(script + 16, node_type::integer, 0);
	node(script + 24, node_type::integer, 1); // horizontal distance instead of lateral alignment
	CHECK(search() == vm.actor_of(near));
	node(script + 24, node_type::integer, 0);
	node(script + 32, node_type::integer, 1); // full distance
	CHECK(search() == vm.actor_of(near));
	node(script + 32, node_type::integer, 0);
	node(script + 16, node_type::integer, 1);
	std::uint32_t standard = m.u32(vm.actor_of(far) + 4), transform = m.u32(far + 0x24);
	m.write<std::uint8_t>(standard + 0x29, 1);
	CHECK(search() == vm.actor_of(near));
	m.write<std::uint8_t>(standard + 0x29, 0);
	m.write<std::uint32_t>(standard + 0x24, 0);
	CHECK(search() == vm.actor_of(near));
	m.write<std::uint32_t>(standard + 0x24, 32);
	m.write(transform + 4, vec3{ 15, 1, 30 });
	CHECK(search() == vm.actor_of(near)); // above the elevation limit
	m.write(transform + 4, vec3{ 15, 1, -30 });
	CHECK(search() == vm.actor_of(far)); // the exe's elevation limit is signed
	m.write(transform + 4, vec3{ 5, 0, 0 });
	m.write<std::uint32_t>(sector_data + 0x2C, 0);
	CHECK(search() == vm.actor_of(far)); // live move across the sector boundary; exact axis
	vm.remove(far);
	CHECK(search() == vm.actor_of(near));
	m.write(direction, vec3{ 1, 0, 1 });
	CHECK(search() == vm.actor_of(near)); // transpose of the non-unit frame, not its matrix inverse
	m.write(direction, vec3{ -1, 0, 0 });
	CHECK(search() == 0);

	// A scaled and rotated box centre must be an offset in the target's rotation axes, not a
	// world position. Its active state and material mask both matter (function 154).
	std::uint32_t actor = vm.actor_of(near), set = m.allocate(0x68), head = m.allocate(12), entry = m.allocate(8);
	std::uint32_t zone = m.allocate(0x30), vertices = m.allocate(24), kinds = m.allocate(4), elements = m.allocate(4);
	std::uint32_t element = m.allocate(8), box = m.allocate(8), material = m.allocate(16), collide = m.allocate(4);
	m.write(actor + 0x14, set);
	m.write(set + 4, head);
	m.write<std::uint32_t>(set + 0x34, 1);
	m.write(head, entry);
	m.write<std::uint32_t>(head + 8, 1);
	m.write(entry + 4, zone);
	m.write(zone, vertices);
	m.write(zone + 0x10, kinds);
	m.write(zone + 0x14, elements);
	m.write<std::uint16_t>(zone + 0x2E, 1);
	m.write(vertices, vec3{ 0, 0, 0 });
	m.write(vertices + 12, vec3{ 2, 4, 6 });
	m.write<std::uint16_t>(kinds, 8);
	m.write(elements, element);
	m.write(element, box);
	m.write<std::uint16_t>(element + 4, 1);
	m.write<std::uint16_t>(box + 2, 1);
	m.write(box + 4, material);
	m.write(material + 0xC, collide);
	m.write<std::uint16_t>(collide + 2, 1);
	std::uint32_t t = m.u32(near + 0x24);
	m.write<std::uint32_t>(t, 4);
	m.write(t + 0x10, vec3{ 0, 1, 0 });
	m.write(t + 0x1C, vec3{ -1, 0, 0 });
	m.write(t + 0x34, vec3{ 0, 2, 0 });
	m.write(t + 0x40, vec3{ -3, 0, 0 });
	m.write(t + 0x4C, vec3{ 0, 0, 4 });
	node(script, node_type::function, 154);
	node(script + 8, node_type::actor, actor);
	node(script + 16, node_type::mask, 1);
	game::value centre;
	CHECK(vm.eval(self, script, centre) == script + 24);
	CHECK(centre.component(0) == doctest::Approx(2));
	CHECK(centre.component(1) == doctest::Approx(6));
	CHECK(centre.component(2) == doctest::Approx(12));
	m.write<std::uint16_t>(collide + 2, 2);
	vm.eval(self, script, centre);
	CHECK(centre.words == game::value::vector(0, 0, 0).words);
	m.write<std::uint16_t>(collide + 2, 1);
	m.write<std::uint32_t>(set + 0x34, 2);
	vm.eval(self, script, centre);
	CHECK(centre.words == game::value::vector(0, 0, 0).words);

	// With direct zones off, a collision-bearing part supplies a world centre, converted back
	// through the full actor matrix. Hiding that part restores the zero-offset fallback.
	std::uint32_t data = m.allocate(0x118), part_link = m.allocate(12), part = m.allocate(0x48);
	std::uint32_t object = m.allocate(8), physical = m.allocate(16), part_transform = m.allocate(0x58);
	m.write(actor, data);
	m.write(data + 0x98, part_link);
	m.write(part_link, part);
	m.write<std::uint32_t>(part, 0x10);
	m.write(part + 4, object);
	m.write(object + 4, physical);
	m.write(physical + 8, zone);
	m.write(part + 0x24, part_transform);
	m.write<std::uint32_t>(part_transform, 3);
	m.write(part_transform + 4, vec3{ 5, 2, 0 });
	for(std::uint32_t i = 0; i < 3; i++)
	{
		m.write<float>(part_transform + 0x10 + i * 16, 1);
		m.write<float>(part_transform + 0x34 + i * 16, 1);
	}
	vm.eval(self, script, centre);
	CHECK(centre.component(0) == doctest::Approx(1));
	CHECK(centre.component(1) == doctest::Approx(-1.0f / 3));
	CHECK(centre.component(2) == doctest::Approx(0.75f));
	m.write<std::uint32_t>(part + 0x30, 2);
	vm.eval(self, script, centre);
	CHECK(centre.words == game::value::vector(0, 0, 0).words);
}

TEST_CASE("real data: an off-axis shot hits Learn_10's last cage")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Learn_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	std::uint32_t rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor)
			actors.push_back(n.at.address());
	vm.set_actors(actors);
	CHECK(vm.set_story_bit(actors, 1133));
	actor_set set = read_actors(files.memory, tree, bank);
	for(const actor_set::entry& e : set.actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	level_lights lights = read_lights(files.memory, tree);
	for(std::uint32_t so : actors)
		if(auto placement = game::global_placement(m, so))
		{
			vec3 p{ placement->m[0][3], placement->m[1][3], placement->m[2][3] };
			auto sector = lights.sector_at(p);
			REQUIRE(sector);
			CHECK(vm.sector_at(p) == tree.node(lights.sectors[*sector].node).at.address());
		}
	bool homing = true, away = false;
	SUBCASE("a 23 degree miss is corrected into the cage") {}
	SUBCASE("without the target search the same shot misses")
	{
		homing = false;
		vm.on_function(113, [](game::call& c, game::value& out) {
			for(int i = 0; i < 7; i++) c.args = c.vm.skip(c.args);
			out = game::value::of(game::value_type::actor, 0);
			return c.args;
		});
	}
	SUBCASE("nothing in the cone leaves a straight shot") { away = true; }
	game::input keys(m, read_input_actions(files));
	std::uint32_t cage_so = tree.node(53).at.address(), cage = vm.actor_of(cage_so);
	std::uint32_t cage_set = m.u32(cage + 0x14), cage_data = m.u32(cage);
	int made = -1, hit = -1, reaction = -1;
	std::uint32_t waiting_state = 0;
	std::size_t errors = 0;
	for(int tick = 0; tick < 370; tick++)
	{
		if(tick == 240)
		{
			float sign = away ? -1.0f : 1.0f;
			game::write_transform(m, rayman, { 24.8f, 125, 24.25f }, { sign, 0, 0, 0, sign, 0, 0, 0, 1 });
		}
		keys.set_key(0x39, tick >= 300 && tick < 305); // Space
		keys.step();
		game::step(vm, actors, [&](std::uint32_t, const std::exception& e) {
			if(errors++ == 0) MESSAGE(e.what());
		});
		// Headless test: the target is in view. The viewer's render pass clears
		// fresh-wake bit 0x800 after this update (0x45C450).
		const auto cage_standard = m.u32(cage + 4);
		m.write<std::uint32_t>(cage_standard + 0x24, m.u32(cage_standard + 0x24) & ~0x800u);
		if(tick == 308) waiting_state = m.u32(cage_data + 4);
		if(tick > 308 && hit < 0 && m.u8(cage_set + 0x65))
		{
			hit = tick;
			CHECK(m.u8(cage_set + 0x65) == 10);
			CHECK(m.f32(cage_set + 0x5C) == doctest::Approx(1));
		}
		if(tick > 308 && reaction < 0 && m.u32(cage_data + 4) != waiting_state)
			reaction = tick;
		for(const auto& slot : vm.generated().slots())
			if(slot.creator == rayman && !vm.removed(slot.super_object))
			{
				if(made < 0) made = tick;
				auto target = vm.get_variable(slot.super_object, 22);
				if(tick == 309)
					CHECK(target.word() == (homing && !away ? cage : 0));
				if(away && tick <= 330)
				{
					CHECK(target.word() == 0);
					auto velocity = vm.get_variable(slot.super_object, 13);
					CHECK(velocity.component(0) == doctest::Approx(0).epsilon(0.0001));
					CHECK(velocity.component(1) == doctest::Approx(25));
					CHECK(velocity.component(2) == doctest::Approx(0));
				}
			}
	}
	CHECK(errors == 0);
	CHECK(made == 309);
	CHECK(hit == (homing && !away ? 352 : -1));
	CHECK(reaction == (homing && !away ? 353 : -1));
}

TEST_CASE("real data: English dialog table")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game.has_value());
	level_files files = load_level_files(*game, "Learn_10");
	game::live_memory memory(files.memory);
	auto resolve = game::make_dialog_resolver(memory, files);
	struct sample { int id, length, sum; };
	for(auto [id, length, sum] : { sample{0,51,3268}, sample{1,114,8442}, sample{2,85,6330},
		sample{100,4,224}, sample{665,45,3563} })
	{
		auto s = resolve(id);
		REQUIRE(s.has_value());
		int actual = 0;
		for(unsigned char c : *s) actual += c;
		CHECK(s->size() == length);
		CHECK(actual == sum);
	}
	CHECK_FALSE(resolve(666).has_value());
	// The main menu's "Site Rayman2" entry (id 0x16A) names us instead, its format codes kept.
	auto site = resolve(0x16A);
	REQUIRE(site.has_value());
	CHECK(site->ends_with("OpenRayman " OPENRAYMAN_TEST_VERSION));
	game::interpreter vm(memory, 0);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	auto id = game::value::of(game::value_type::id, 0);
	for(unsigned language = 0; language < 5; ++language)
	{
		vm.language = static_cast<std::uint8_t>(language);
		CHECK(game::resolve_dialog_value(vm, id) == game::make_dialog_resolver(memory, files, language)(0));
	}
}

TEST_CASE("dialog glyph byte mapping")
{
	CHECK_FALSE(game::dialog_glyph_index(0x1f).has_value());
	CHECK(game::dialog_glyph_index('A') == 33);
	CHECK(game::dialog_glyph_index('a') == 33);
	CHECK(game::dialog_glyph_index(0x9f) == 127);
	CHECK(game::dialog_glyph_index(0xa0) == 96);
	CHECK(game::dialog_glyph_index('A', 800) == 833);
}

TEST_CASE("dialog layout measures the whole block and reveals only its prefix")
{
	game::dialog_text text;
	text.widths.fill(1);
	text.line_height = 0.5f;
	text.prepared = "/C:/W500:/Z2000:AB/H250:/L:/O800:CDE/E9:";
	text.revealed = 2;
	auto layout = game::layout_dialog(text);
	CHECK(layout.centred);
	REQUIRE(layout.glyphs.size() == 5);
	CHECK(layout.width == doctest::Approx(3));
	CHECK(layout.glyphs[1].x == doctest::Approx(1));
	CHECK(layout.glyphs[2].x == doctest::Approx(0));
	CHECK(layout.glyphs[2].y == doctest::Approx(0.25));
	CHECK(layout.glyphs[2].index == 835);
	CHECK(layout.glyphs[0].revealed);
	CHECK(layout.glyphs[1].revealed);
	CHECK_FALSE(layout.glyphs[2].revealed);
}

TEST_CASE("screen text inline colours select a texture bank and gradient")
{
	game::dialog_text text;
	text.screen = true;
	text.tint = std::array<float, 4>{1, 1, 1, 1};
	text.widths.fill(1);
	text.prepared = "A/O200:B/O400:C/O999:D/O600:E";
	text.revealed = 5;
	auto layout = game::layout_dialog(text);
	REQUIRE(layout.glyphs.size() == 5);
	CHECK(layout.glyphs[0].screen_colour == -1);
	CHECK(layout.glyphs[1].screen_colour == 200);
	CHECK(layout.glyphs[2].screen_colour == 400);
	CHECK(layout.glyphs[3].screen_colour == 400);
	CHECK(layout.glyphs[4].screen_colour == 600);
	CHECK(layout.glyphs[1].index == *game::dialog_glyph_index('B') + 200);
	CHECK(layout.glyphs[3].index == *game::dialog_glyph_index('D') + 999);
}

TEST_CASE("dialog screen projection uses the fixed camera and reciprocal depth")
{
	// Derived independently from 0x422940 / 0x422AB0: unproject through the fixed
	// camera, then project its result. Screen text must not use the world camera's FOV.
	auto p = game::project_dialog_screen(60.9f, 850.9f, 16.9f);
	CHECK(p.x == doctest::Approx(42.8346457));
	CHECK(p.y == doctest::Approx(405.354331));
	CHECK(p.unit_x == doctest::Approx(50.3937008));
	CHECK(p.unit_y == doctest::Approx(55.8500014));
	auto centre = game::project_dialog_screen(500, 500, 32);
	CHECK(centre.x == doctest::Approx(320));
	CHECK(centre.y == doctest::Approx(240));
	CHECK(centre.unit_x > p.unit_x);
}

TEST_CASE("real data: intro counter increments request the click and keep the recorded slot layout")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Jail_10");
	auto header = read_level_header(files);
	game::live_memory m(files.memory);
	const auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm); game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	game::apply_sound_slots(m, *data, "Jail_10");
	const auto* templates = files.memory.find({4, 1}); REQUIRE(templates);
	const auto counter = vm.generated().create(m, templates->base + 0x680, rayman, {0,0,0}, vm.clock());
	REQUIRE(counter);
	const int values[] = {700,620,20,2,3,18900,0,0,255,0};
	for(unsigned i = 0; i < 10; ++i) vm.set_variable(counter, i, game::value::integer(values[i]));
	const auto standard = m.u32(vm.actor_of(counter) + 4);
	m.write<std::uint32_t>(standard + 0x24, m.u32(standard + 0x24) | (1u << 27));
	bool clicked = false;
	for(int tick = 0; tick < 10; ++tick)
	{
		vm.next_tick(); vm.think(counter);
		for(const auto& sound : vm.take_sounds())
		{
			CHECK(sound.event == 0x008A0000);
			CHECK(sound.source == counter);
			CHECK(sound.procedure == 115);
			clicked = true;
		}
	}
	CHECK(clicked);
	CHECK(vm.get_variable(counter, 5).as_int() > 18900);
	const auto& slot = vm.screen_text().at(26);
	CHECK(slot.used); CHECK(slot.x == 700); CHECK(slot.y == 620); CHECK(slot.size == 20);
	CHECK(slot.flags == 0); CHECK(slot.colour == 0);
}

TEST_CASE("real data: dialog template glyph objects")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game.has_value());
	auto files = load_level_files(*game, "Learn_10");
	auto block = files.memory.find({4, 0});
	REQUIRE(block != nullptr);
	CHECK(game::screen_slot_font_actor(files) == block->base + 0x15ca8);
	auto data = files.memory.follow({block, 0x15ca8});
	REQUIRE(data.has_value());
	auto list = files.memory.follow(*data + 0x10);
	REQUIRE(list.has_value());
	auto objects = read_object_list(files.memory, *list);
	CHECK(objects.size() == 0x372);
	auto index = game::dialog_glyph_index('A');
	REQUIRE(index.has_value());
	REQUIRE(objects.size() > std::size_t(*index));
	REQUIRE(objects[*index].physical_object.has_value());
	auto geometry = physical_object_geometry(files.memory, *objects[*index].physical_object);
	REQUIRE(geometry.has_value());
	auto glyph = read_geometric_object(files.memory, *geometry);
	CHECK(glyph.vertices.size() == 4);
	REQUIRE(glyph.elements.size() == 1);
	CHECK(glyph.elements[0].triangles.size() == 2);
	REQUIRE(glyph.elements[0].material.has_value());
	CHECK(glyph.elements[0].material->texture.has_value());
	// Murfy's /O400 selects a painted A. Its colon entry is intentionally empty.
	REQUIRE(objects.size() > 433);
	CHECK_FALSE(objects[426].physical_object.has_value());
	REQUIRE(objects[433].physical_object.has_value());
	auto visual = files.memory.follow(*objects[433].physical_object);
	REQUIRE(visual);
	auto blocks = files.memory.follow(*visual + 0x10);
	REQUIRE(blocks);
	auto first = files.memory.follow(*blocks);
	REQUIRE(first);
	auto colours = files.memory.follow(*first + 4);
	REQUIRE(colours);
	CHECK(files.memory.read_u32(*colours) == 4);
	auto colour_data = files.memory.follow(*colours + 4);
	REQUIRE(colour_data);
	CHECK(files.memory.read_u32(*colour_data) == 0x00BB00FF);
	// The live font pointers at 0x4A727C / entries 33,233,433,633 (2026-11-07)
	// select these same objects. All four palettes share a material, so a frame
	// sample naming that material does not identify the palette being drawn.
	const saved_vertex_colour first_colours[] = {
		{125,94,201,255}, {96,5,33,255}, {255,187,60,255}, {125,94,201,255}
	};
	for(unsigned bank = 0; bank < 4; ++bank)
	{
		const auto& physical = objects[33 + bank * 200].physical_object;
		REQUIRE(physical);
		auto sets = physical_object_colour_sets(files.memory, *physical);
		REQUIRE(sets.size() == 1); REQUIRE(sets[0].size() == 1); REQUIRE(sets[0][0].size() == 4);
		CHECK(sets[0][0][0] == first_colours[bank]);
		auto at = physical_object_geometry(files.memory, *physical); REQUIRE(at);
		auto mesh = read_geometric_object(files.memory, *at);
		REQUIRE(mesh.elements.size() == 1); REQUIRE(mesh.elements[0].material);
		const auto& material = *mesh.elements[0].material;
		CHECK(material.at == glyph.elements[0].material->at);
		CHECK((material.ambient == rgba{0,0,0,1}));
		CHECK((material.diffuse == rgba{1,1,1,1}));
	}
}

// A level made only of what the input evaluator needs: one block 0x06/00 with 138 actions (all
// disabled but the ones `actions` names) and a pool of expressions the actions point at. Each
// expression is a list of 8-byte slots, the first byte a kind and the rest its operands.
struct input_fixture
{
	static constexpr std::uint32_t base = 0x1000;
	static constexpr std::uint32_t count = 138;
	static constexpr std::uint32_t expressions = base + count * input_action_size;
	static constexpr std::uint32_t pool_size = 0x400;

	std::array<std::vector<std::uint32_t>, count> nodes; // per action: its slots, 2 words each

	// Slot helper: the kind's low byte in the first word, as the files have it.
	static std::uint32_t kind(std::uint8_t k) { return 0xF000u | k; }

	// A pad button test (kinds 12..15, 26): slots kind, pad, button; the button slot's bytes +5/+6
	// hold the tick range (node +0x15/+0x16, 0x42EFE0).
	static std::vector<std::uint32_t> pad(std::uint8_t k, std::uint32_t pad_number, std::uint32_t button, std::uint8_t lo = 0, std::uint8_t hi = 0)
	{
		return { kind(k), 0, pad_number, 0, button, std::uint32_t(lo) << 8 | std::uint32_t(hi) << 16 };
	}

	// A pad axis test (kind 16): slots kind, pad, axis, min, max.
	static std::vector<std::uint32_t> axis(std::uint32_t pad_number, std::uint32_t axis_number, std::int32_t min, std::int32_t max)
	{
		return { kind(16), 0, pad_number, 0, axis_number, 0, std::uint32_t(min), 0, std::uint32_t(max), 0 };
	}

	// Points action `index` at the expression given as 32-bit slot words.
	input_fixture& set(std::size_t index, std::vector<std::uint32_t> words)
	{
		nodes[index] = std::move(words);
		return *this;
	}

	memory_image build() const
	{
		// The block: 138 actions, then each enabled action's expression one after the other.
		std::vector<std::uint8_t> block(count * input_action_size + pool_size, 0);
		auto put = [&](std::uint32_t address, std::uint32_t value) {
			std::uint32_t at = address - base;
			for(int i = 0; i < 4; i++)
				block[at + i] = std::uint8_t(value >> (8 * i) & 0xFF);
		};
		std::vector<std::pair<std::uint32_t, block_id>> pointers;
		std::uint32_t at = expressions;
		for(std::size_t i = 0; i < count; i++)
		{
			if(nodes[i].empty())
				continue;
			std::uint32_t action = base + std::uint32_t(i) * input_action_size;
			put(action + input_action::slots, std::uint32_t(nodes[i].size() / 2));
			put(action + input_action::expression, at);
			put(action + input_action::counter, 0xFFFFFFFE); // -2, as the files have it
			block[action - base + input_action::enabled] = 1;
			for(std::uint32_t word : nodes[i])
			{
				put(at, word);
				at += 4;
			}
			pointers.push_back({ action + input_action::expression, { 0x06, 0 } });
		}
		bytes data;
		for(std::uint8_t byte : block)
			data.u8(byte);
		sna_builder sna;
		sna.block(0x06, 0, base, base + std::uint32_t(block.size()), data);
		bytes table;
		table.u8(1).u32(0);
		table_block(table, 0x06, 0, pointers);
		memory_image image;
		image.add(sna_file(sna.build()), parse_relocation_table(table.data));
		return image;
	}
};

TEST_CASE("input: joystick buttons and axes feed the actions")
{
	input_fixture fixture;
	// 10: held button 11 (kind 26), 11: button 12 went down, 12: button 13 went up,
	// 13: button 14 down for at least 3 frames, 14: button 15 up, 15: an axis in -110..110.
	fixture.set(10, input_fixture::pad(26, 0, 11, 0, 0xFF));
	fixture.set(11, input_fixture::pad(12, 0, 12));
	fixture.set(12, input_fixture::pad(13, 0, 13));
	fixture.set(13, input_fixture::pad(14, 0, 14, 3, 0xFF));
	fixture.set(14, input_fixture::pad(15, 0, 15, 0, 0xFF));
	fixture.set(15, input_fixture::axis(0, 4, -110, 110));
	memory_image image = fixture.build();
	game::live_memory memory(image);
	input_actions actions{ { image.find({ 0x06, 0 }), 0 }, input_fixture::count };
	game::input pad(memory, actions);
	auto counter = [&](std::size_t index) { return memory.read<std::int32_t>(pad.action(index) + input_action::counter); };
	auto analog = [&](std::size_t index) { return memory.read<float>(pad.action(index) + input_action::analog); };

	// Everything starts up and its counter counts down.
	pad.step();
	CHECK(counter(10) == -3);
	CHECK_FALSE(pad.pad_button(0, 11));

	// Kind 26 is the held test: button 11 down keeps action 10 down.
	pad.set_pad_button(0, 11, true);
	pad.step();
	CHECK(counter(10) == 1);
	CHECK(pad.pad_button(0, 11));
	pad.step();
	CHECK(counter(10) == 2);
	pad.set_pad_button(0, 11, false);
	pad.step();
	CHECK(counter(10) == -1);

	// Kind 12 is the press edge only: button 12 held gives a counter that stops at 1.
	pad.set_pad_button(0, 12, true);
	pad.step();
	CHECK(counter(11) == 1);
	pad.step();
	CHECK(counter(11) == -1);

	// Kind 13 is the release edge: nothing while it is held, then the release frame.
	pad.set_pad_button(0, 13, true);
	pad.step();
	CHECK(counter(12) < 0);
	pad.set_pad_button(0, 13, false);
	pad.step();
	CHECK(counter(12) == 1);

	// Kind 14 is down for between the operand's frames: 3..255 here (the press tick counts 1), so
	// the third tick qualifies.
	pad.set_pad_button(0, 14, true);
	pad.step();
	pad.step();
	CHECK(counter(13) < 0);
	pad.step();
	CHECK(counter(13) == 1);
	pad.set_pad_button(0, 14, false);
	pad.step();
	CHECK(counter(13) == -1);

	// Kind 15 is up for 0..255 frames: button 15 has been up all along, so action 14 is held.
	pad.step();
	CHECK(counter(14) > 1);
	pad.set_pad_button(0, 15, true);
	pad.step();
	CHECK(counter(14) == -1);
	pad.set_pad_button(0, 15, false);

	// Kind 16 reads the axis over -32768..32767 as -100..100 (each side over its own end) and keeps
	// it as the analog value.
	pad.set_pad_axis(0, 4, 0);
	pad.step();
	CHECK(counter(15) > 0); // 0 is inside -110..110, as it has been since the start
	CHECK(analog(15) == doctest::Approx(0.0f));
	pad.set_pad_axis(0, 4, 16384);
	pad.step();
	CHECK(analog(15) == doctest::Approx(50.0f).epsilon(0.001));
	pad.set_pad_axis(0, 4, -32768);
	pad.step();
	CHECK(analog(15) == doctest::Approx(-100.0f));
	// A full push the other way reaches 100 too (it used to stop at 99.997, 32767 / 32768).
	pad.set_pad_axis(0, 4, 32767);
	pad.step();
	CHECK(counter(15) > 0);
	CHECK(analog(15) == doctest::Approx(100.0f));

	// The other pad numbers are separate, and release_pad clears one of them.
	pad.set_pad_button(1, 11, true);
	pad.step();
	CHECK(pad.pad_button(1, 11));
	CHECK(counter(10) < 0); // pad 0's button is still up, so the action stays up
	pad.release_all();
	pad.step();
	CHECK_FALSE(pad.pad_button(1, 11));
}

TEST_CASE("input: a pad axis test outside its range leaves the analog value alone")
{
	input_fixture fixture;
	// Action 0: axis 6 in -110..-50 (the game's action 12 axis), action 1: the same axis in 1..1.
	fixture.set(0, input_fixture::axis(0, 6, -110, -50));
	fixture.set(1, input_fixture::axis(0, 6, 1, 1));
	memory_image image = fixture.build();
	game::live_memory memory(image);
	input_actions actions{ { image.find({ 0x06, 0 }), 0 }, input_fixture::count };
	game::input pad(memory, actions);
	auto analog = [&](std::size_t index) { return memory.read<float>(pad.action(index) + input_action::analog); };

	pad.set_pad_axis(0, 6, -32768); // -100: inside
	pad.step();
	CHECK(analog(0) == doctest::Approx(-100.0f));
	CHECK(analog(1) == doctest::Approx(0.0f));
	CHECK(memory.read<std::int32_t>(pad.action(1) + input_action::counter) < 0);

	pad.set_pad_axis(0, 6, 0); // 0: outside
	pad.step();
	CHECK(analog(0) == doctest::Approx(0.0f));
	CHECK(memory.read<std::int32_t>(pad.action(0) + input_action::counter) < 0);
}

TEST_CASE("real data: input actions follow the keys")
{
	auto dir = real_game_dir();
	if(!dir)
	{
		MESSAGE("OPENRAYMAN_GAME_DIR not set, skipping");
		return;
	}
	auto game = game_data::locate(*dir);
	REQUIRE(game.has_value());
	level_files files = load_level_files(*game, "Learn_10");
	input_actions actions = read_input_actions(files);
	CHECK(actions.count == 138);
	auto describe = [&](std::uint32_t i) {
		return describe_input_action(files.memory, actions, { actions.first.block, actions.first.offset + i * input_action_size });
	};
	// The game's keyboard controls: arrows move, A jumps, Space shoots, LShift walks, Ctrl puts
	// the camera back, Q and W turn it.
	CHECK(describe(2) == "key Up");
	CHECK(describe(5) == "key Left");
	CHECK(describe(6) == "any(key LShift, key Num7)");
	CHECK(describe(10) == "any(any(key A, key Num8), pad 0 button 11 held)");
	CHECK(describe(11) == "any(any(key Space, key Num1), pad 0 button 10 held)");
	CHECK(describe(13) == "any(any(key LCtrl, key RCtrl), held action 12)");
	CHECK(describe(16) == "any(any(key W, key PgDn), pad 0 button 13 held)");

	// The counter's timeline (0x42E710): 1 on the press tick, then up; -1 on release, then down.
	game::live_memory memory(files.memory);
	game::input keys(memory, actions);
	std::uint32_t jump = keys.action(10);
	auto counter = [&] { return memory.read<std::int32_t>(jump + input_action::counter); };
	CHECK(counter() == -2);
	keys.step();
	CHECK(counter() == -3);
	keys.set_key(0x1E, true); // A
	keys.step();
	CHECK(counter() == 1);
	keys.step();
	CHECK(counter() == 2);
	keys.set_key(0x1E, false);
	keys.step();
	CHECK(counter() == -1);
	keys.step();
	CHECK(counter() == -2);
	// Ctrl (action 13) through "held action 12" stays off with no joystick.
	keys.set_key(0x1D, true);
	keys.step();
	CHECK(memory.read<std::int32_t>(keys.action(13) + input_action::counter) == 1);
}

TEST_CASE("real data: a level portal lets Rayman out with one soft rumble")
{
	// Learn_30's portal (node 63) takes its arrival branch when its var0 is set (a level entered
	// through it): it sets Rayman tiny at once and grows him back (procedure 173). The sudden
	// shrink isn't a swallow; reaching full size again is one portal pulse.
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	level_files files = load_level_files(*data, "Learn_30");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	std::uint32_t rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	const auto portal = tree.node(63).at.address();
	REQUIRE(vm.actor_of(portal));
	vm.set_variable(portal, 0, game::value::integer(1));
	game::input keys(m, read_input_actions(files));
	const auto world = vm.super_object_of(header.fix_actors.at(2).address());
	float smallest = 1;
	int portal_pulses = 0, other_pulses = 0;
	for(int tick = 0; tick < 480; ++tick)
	{
		keys.step();
		const auto before = game::sample_rumble(vm, rayman, world);
		game::step(vm, actors);
		const auto after = game::sample_rumble(vm, rayman, world);
		smallest = std::min(smallest, after.scale);
		if(auto pulse = game::detect_rumble(before, after, vm.main_actor_landing_speed))
			(pulse->moment == game::rumble_moment::portal ? portal_pulses : other_pulses)++;
	}
	INFO("smallest scale ", smallest);
	CHECK(smallest < 0.1f);
	CHECK(game::sample_rumble(vm, rayman, world).scale > 0.999f);
	CHECK(portal_pulses == 1);
	CHECK(other_pulses == 0);
}

TEST_CASE("real data: Learn_10 portal camera lands with a clear view")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	level_files files = load_level_files(*data, "Learn_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	std::uint32_t rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const actor_set::entry& e : read_actors(files.memory, tree, bank).actors)
	{
		auto so = tree.node(e.node).at.address();
		auto placed = game::global_placement(m, so);
		if(!placed) continue;
		float difference = 0;
		for(int r = 0; r < 3; r++)
			for(int c = 0; c < 4; c++)
				difference = std::max(difference, std::abs(placed->m[r][c] - e.world.m[r][c]));
		if(difference > 1e-3f) game::set_global_placement(m, so, e.world);
	}
	for(std::uint32_t bit : game::revisit_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
	game::input keys(m, read_input_actions(files));
	bool saw_startup_cover = false;
	for(int tick = 0; tick < 120; tick++)
	{
		keys.step();
		game::step(vm, actors);
		if(tick < 3)
			for(const auto& rectangle : vm.particles().screen_rectangles())
				saw_startup_cover |= rectangle.first[0] <= 0 && rectangle.first[1] <= 0 &&
					rectangle.second[0] >= 100 && rectangle.second[1] >= 100 && rectangle.alpha > 200;
		if(tick >= 3)
			for(const auto& rectangle : vm.particles().screen_rectangles())
			{
				bool covers_screen = rectangle.first[0] <= 0 && rectangle.first[1] <= 0 &&
					rectangle.second[0] >= 100 && rectangle.second[1] >= 100;
				INFO("tick ", tick, " full-screen alpha ", rectangle.alpha);
				CHECK_FALSE((covers_screen && rectangle.alpha > 32));
			}
		if(tick == 1 || tick == 119)
		{
			auto view = game::global_placement(m, vm.camera_motion().super_object);
			REQUIRE(view);
			std::array<float, 3> eye{ view->m[0][3], view->m[1][3], view->m[2][3] };
			auto aim = vm.camera_motion().look_at;
			float distance = 0;
			for(int i = 0; i < 3; i++) distance += (eye[i] - aim[i]) * (eye[i] - aim[i]);
			INFO("tick ", tick, " eye ", eye[0], ",", eye[1], ",", eye[2], " aim ", aim[0], ",", aim[1], ",", aim[2]);
			CHECK(distance < 144.0f);
			CHECK_FALSE(vm.world().first_hit(aim, eye).has_value());
		}
	}
	CHECK(saw_startup_cover);

	// Exercise the executable's swing decisions on the real camera object and block. Keep the
	// geometry empty so this isolates the settle-distance check and the report gate.
	vm.set_world(game::world_collision{});
	auto camera_so = vm.camera_motion().super_object;
	auto camera_actor = m.u32(camera_so + 4);
	auto dynamics = m.u32(camera_actor + 8);
	auto base = m.u32(dynamics);
	auto report = m.u32(base + 0x150);
	REQUIRE(m.contains(report + 0x168, 1));
	m.write<std::uint8_t>(report + 0x168, 0); // isolate swing geometry from the startup collision

	auto camera_object = m.u32(camera_actor + 0x10);
	auto block = m.u32(camera_object + 4);
	m.write<std::uint8_t>(camera_object + 0x74, 0);
	affine target_pose{}, camera_pose{};
	for(int i = 0; i < 3; ++i) { target_pose.m[i][i] = 1; camera_pose.m[i][i] = 1; }
	camera_pose.m[1][3] = 8;
	game::set_global_placement(m, rayman, target_pose);
	game::set_global_placement(m, camera_so, camera_pose);
	for(unsigned at = 0; at < 0x18; at += 4) m.write<float>(block + at, 0);
	m.write<float>(block + 0x18, 8); m.write<float>(block + 0x1C, 8);
	m.write<float>(block + 0x20, 8);
	m.write<float>(block + 0x28, 3.14159265f); m.write<float>(block + 0x2C, 0);
	m.write<float>(block + 0x30, 0); m.write<float>(block + 0x34, 0);
	m.write<float>(block + 0x60, -100); m.write<float>(block + 0x64, 100);
	m.write<std::uint32_t>(block + 0x68, rayman);
	m.write<std::uint16_t>(block + 0x72, 2);
	auto& camera = vm.camera_motion();
	camera.tracked_target = rayman;
	m.write<std::uint8_t>(camera_object + 0x76, 0);
	game::solve_camera(vm, camera_so);
	CHECK(camera.trace.candidates == 2);
	CHECK(camera.trace.rejected[0] == 1);
	CHECK(camera.trace.rejected[1] == 1);
	CHECK(camera.swing == -2);
	// The blocked latch persists until the window gap is small.
	m.write<float>(block + 0x20, 3);
	game::solve_camera(vm, camera_so);
	CHECK(camera.trace.candidates == 0);
	CHECK(camera.swing == -2);
	m.write<float>(block + 0x28, 0);
	game::solve_camera(vm, camera_so);
	CHECK(camera.swing == 0);
	m.write<float>(block + 0x28, 3.14159265f);
	game::solve_camera(vm, camera_so);
	CHECK(camera.trace.candidates == 1);
	CHECK(camera.trace.rejected[0] == 0);
	CHECK(camera.swing != 0);

	// A collision report blocks a new swing unless global option bit 0 allows it.
	m.write<std::uint8_t>(report + 0x168, 1);
	m.write<std::uint8_t>(camera_object + 0x76, 0);
	game::solve_camera(vm, camera_so);
	CHECK(camera.swing == -2);
	CHECK(camera.trace.candidates == 0);
	m.write<std::uint8_t>(camera_object + 0x76, 0);
	vm.camera().values[0xB0] |= 1;
	game::solve_camera(vm, camera_so);
	CHECK(camera.trace.candidates == 1);
	CHECK(camera.swing != -2);

	// Procedure 497's fixed reference, used for Q/W in open space, still permits a swing.
	m.write<std::uint8_t>(report + 0x168, 0);
	m.write<std::uint16_t>(block + 0x72, 0x4002);
	m.write<float>(block + 0x28, 0);
	for(unsigned i = 0; i < 3; ++i) {
		m.write<float>(camera_object + 0x40 + i * 4, i == 0 ? 1.0f : 0.0f);
		m.write<float>(camera_object + 0x4C + i * 4, i == 2 ? 1.0f : 0.0f);
	}
	m.write<std::uint8_t>(camera_object + 0x76, 0);
	game::solve_camera(vm, camera_so);
	CHECK(camera.trace.candidates == 1);
	CHECK(camera.trace.rejected[0] == 0);
	CHECK(camera.swing != 0);

	// A fixed camera destination skips the mechanics orbit (0x474420), even when the
	// script did not request that option itself. The first movement must be straight.
	game::set_global_placement(m, camera_so, camera_pose);
	m.write<std::uint16_t>(block + 0x70, 0x40);
	m.write<std::uint16_t>(block + 0x72, 0x2082);
	m.write<float>(camera_object + 0x34, 10);
	m.write<float>(camera_object + 0x38, 8);
	m.write<float>(camera_object + 0x3C, 0);
	m.write<float>(block + 0x38, 6);
	m.write<float>(block + 0x3C, 1);
	m.write<float>(block + 0x40, 0);
	camera.previous_move = {};
	camera.valid = true;
	game::solve_camera(vm, camera_so);
	CHECK((camera.flags & 4) != 0);
	game::move_camera(m, camera_so, camera, 100, vm.world());
	auto straight = game::global_placement(m, camera_so);
	REQUIRE(straight);
	CHECK(straight->m[0][3] == doctest::Approx(0.6f));
	CHECK(straight->m[1][3] == doctest::Approx(8.0f));
	CHECK(straight->m[2][3] == doctest::Approx(0.0f));
}

TEST_CASE("real data: Bast_20 director cuts back to Rayman at the scene handoff")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& n : tree.nodes())
		if(n.type == super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::first_visit_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
	game::input keys(m, read_input_actions(files));
	auto camera_so = tree.node(3).at.address();
	auto cam = m.u32(vm.actor_of(camera_so) + 0x10);
	int handoff = -1, jump = -1, transition_frames = 0;
	vec3 previous{};
	auto distance = [](const vec3& a, const vec3& b) {
		return std::sqrt((a[0]-b[0])*(a[0]-b[0]) + (a[1]-b[1])*(a[1]-b[1]) + (a[2]-b[2])*(a[2]-b[2]));
	};
	for(int tick = 0; tick < 610; ++tick)
	{
		keys.step();
		game::step(vm, actors);
		auto pose = *game::global_placement(m, camera_so);
		vec3 eye{pose.m[0][3], pose.m[1][3], pose.m[2][3]};
		// The director clears custom bit 30 as it releases the fixed shot.
		auto standard = m.u32(vm.actor_of(camera_so) + 4);
		if(tick > 500 && handoff < 0 && !(m.u32(standard + 0x24) & 0x20000000)) handoff = tick;
		if(handoff >= 0 && distance(eye, previous) > 35)
		{
			jump = tick;
			auto hero = *game::global_placement(m, rayman);
			vec3 at{hero.m[0][3], hero.m[1][3], hero.m[2][3]};
			CHECK(distance(eye, at) < 10);
			// The cut takes the offset from stored history. The following commit can
			// already have a newer sample in its offset, so check framing and aim separately.
			const auto& motion = vm.camera_motion();
			CHECK(distance(motion.off, at) < 2);
			CHECK(distance(motion.aim, motion.off) < 0.3f);
			CHECK(m.u32(cam + 0x60) == 1);
			CHECK(m.u8(cam + 0x17C) == 0);
		}
		if(handoff >= 0 && m.u32(cam + 0x60) == 1) ++transition_frames;
		previous = eye;
	}
	REQUIRE(handoff >= 0);
	REQUIRE(jump >= 0);
	CHECK(jump - handoff <= 2);
	CHECK(transition_frames == 1);
	CHECK(m.u32(cam + 0x60) == 0);
	// rec_bast20cam1 has a 40-unit jump, 8.4 units from Rayman, and
	// exactly one sampled mode-1 frame. Candidate azimuth remains approximate.

	// The fight-region controller raises the aim by 2.5 units and uses a
	// 12-unit boom. Its ordinary floor fitting must also run: without it
	// this view settles about 1.7 units too high (rec_bast20cam2 endpoint).
	// Isolate the camera fit from later pirate attacks on the teleported Rayman.
	vm.remove(tree.node(40).at.address());
	vm.remove(tree.node(46).at.address());
	for(int tick = 610; tick < 1000; ++tick)
	{
		if(tick == 700)
		{
			game::write_transform(m, rayman, {32.824f,70.048f,-58.963f},
				{0.5f,0.8660254f,0,-0.8660254f,0.5f,0,0,0,1});
			vm.camera_motion().tracked_target = 0;
		}
		keys.step();
		game::step(vm, actors);
	}
	auto settled = *game::global_placement(m, camera_so);
	vec3 eye{settled.m[0][3], settled.m[1][3], settled.m[2][3]};
	CHECK(distance(eye, {23.157f,76.820f,-59.707f}) < 0.2f);

	// 0x473660 uses the valid ground slot (1), without remembering a floor
	// normal for airborne frames. Slot 0 can describe a different first contact.
	auto block = m.u32(cam + 4);
	auto report = m.u32(m.u32(m.u32(vm.actor_of(rayman) + 8)) + 0x150);
	REQUIRE((m.u32(report + 4) & 1) != 0);
	vm.set_world(game::world_collision{});
	m.write<std::uint8_t>(cam + 0x74, 0);
	m.write<std::uint8_t>(cam + 0x75, 0);
	m.write<std::uint16_t>(block + 0x72, 0x4002 | 4 | 0x40);
	game::solve_camera(vm, camera_so);
	auto grounded_wanted = vm.camera_motion().trace.wanted;
	for(unsigned k = 0; k < 3; ++k) m.write<float>(report + 0x0C + 4*k, k == 2 ? 1.0f : 0.0f);
	game::solve_camera(vm, camera_so);
	CHECK(distance(grounded_wanted, vm.camera_motion().trace.wanted) < 0.001f);
	m.write<std::uint32_t>(report + 4, 0);
	game::solve_camera(vm, camera_so);
	auto airborne_wanted = vm.camera_motion().trace.wanted;
	CHECK(distance(grounded_wanted, airborne_wanted) > 1);
	m.write<std::uint32_t>(report + 4, 1);
	m.write<std::uint16_t>(block + 0x72, 0x4002 | 4 | 0x40 | 0x20);
	game::solve_camera(vm, camera_so);
	CHECK(distance(airborne_wanted, vm.camera_motion().trace.wanted) < 0.001f);
}

TEST_CASE("real data: Bast_20 movement releases a tunnel recovery yaw")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& n : tree.nodes())
		if(n.type == super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::first_visit_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
	game::input keys(m, read_input_actions(files));
	auto camera_so = tree.node(3).at.address();
	auto cam = m.u32(vm.actor_of(camera_so) + 0x10);
	// Run the actual opening, then isolate the camera from pirate attacks.
	for(int tick = 0; tick < 610; ++tick) { keys.step(); game::step(vm, actors); }
	vm.remove(tree.node(40).at.address());
	vm.remove(tree.node(46).at.address());
	game::write_transform(m, rayman, {32.824f,70.048f,-58.963f},
		{0.5f,0.8660254f,0,-0.8660254f,0.5f,0,0,0,1});
	vm.camera_motion().tracked_target = 0;
	for(int tick = 0; tick < 300; ++tick) { keys.step(); game::step(vm, actors); }

	// Seed the state measured in the failing round-trip replay: mode 1 has
	// fitted a 135-degree yaw to avoid the tunnel. The fight zone writes its
	// reference axis and distance each tick but relies on recovery to restore yaw.
	auto current = m.u32(cam + 4), spare = m.u32(cam + 8);
	std::memcpy(m.span(spare, 0x7C).data(), m.span(current, 0x7C).data(), 0x7C);
	REQUIRE(m.f32(spare + 0x28) == 0);
	m.write<float>(current + 0x28, 2.35619449f);
	m.write<int>(cam + 0x60, 1);
	m.write<std::uint8_t>(cam + 0x75, 2);
	m.write<std::uint8_t>(cam + 0x17C, 0);
	m.write<float>(cam + 0x64, 0);
	auto base = m.u32(m.u32(vm.actor_of(rayman) + 8));
	bool moved = false, recovered = false;
	keys.set_key(0xC8, true);
	for(int tick = 0; tick < 120; ++tick)
	{
		keys.step(); game::step(vm, actors);
		moved |= (m.u32(base + 0x0C) & 0x01000000) != 0;
		if(m.u32(cam + 0x60) == 0 && !(m.u8(cam + 0x75) & 2) && m.f32(current + 0x28) == 0)
		{ recovered = true; break; }
	}
	CHECK(moved);
	CHECK(recovered);
	keys.step(); game::step(vm, actors);
	CHECK(std::abs(vm.camera_motion().trace.block[4]) < 0.001f);
}

TEST_CASE("real data: camera fallback relocates across an unreachable wall and restores follow")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Learn_10");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	auto camera_so = tree.node(5).at.address();
	game::interpreter vm(m, rayman);
	auto actor = m.u32(camera_so + 4), cam = m.u32(actor + 0x10);
	REQUIRE(cam);
	auto block = m.u32(cam + 4);
	std::memcpy(m.span(block, 0x7C).data(), m.span(m.u32(cam), 0x7C).data(), 0x7C);
	for(unsigned at = 0; at < 0x18; at += 4) m.write<float>(block + at, 0);
	m.write<float>(block + 0x18, 4); m.write<float>(block + 0x1C, 4);
	m.write<float>(block + 0x20, 1);
	for(unsigned at : { 0x28u, 0x2Cu, 0x30u, 0x34u }) m.write<float>(block + at, 0);
	m.write<float>(block + 0x60, -100); m.write<float>(block + 0x64, 100);
	m.write<std::uint32_t>(block + 0x68, rayman);
	m.write<std::uint16_t>(block + 0x70, 4);
	m.write<std::uint16_t>(block + 0x72, 2 | 4 | 0x40);
	m.write<std::uint8_t>(cam + 0x74, 0); m.write<std::uint8_t>(cam + 0x75, 0);
	m.write<int>(cam + 0x60, 0);
	m.write<float>(cam + 0x68, 0); m.write<float>(cam + 0x6C, 0);
	affine target{}, eye{};
	target.m[0][3] = 2; eye.m[0][3] = -2;
	game::set_global_placement(m, rayman, target);
	game::set_global_placement(m, camera_so, eye);
	collision_triangle lower, upper;
	lower.corners = { vec3{ 0, -2, -4 }, vec3{ 0, 2, -4 }, vec3{ 0, 2, 4 } };
	upper.corners = { vec3{ 0, -2, -4 }, vec3{ 0, 2, 4 }, vec3{ 0, -2, 4 } };
	lower.normal = upper.normal = { 1, 0, 0 };
	// The camera's rays are one-sided (0x45D8F0 -> 0x48EE70), so the wall faces both ways to
	// stop the movement rays from the eye's side too.
	collision_triangle lower_back = lower, upper_back = upper;
	std::swap(lower_back.corners[1], lower_back.corners[2]);
	std::swap(upper_back.corners[1], upper_back.corners[2]);
	lower_back.normal = upper_back.normal = { -1, 0, 0 };
	vm.set_world(game::world_collision({ lower, upper, lower_back, upper_back }));
	auto& state = vm.camera_motion();
	state.valid = true;
	state.look_at = { 2, 0, 0 };
	state.previous_move = { 0, 0.01f, 0 }; // do not suppress static tests as stationary/parallel
	for(int tick = 0; tick < 3; ++tick) {
		game::solve_camera(vm, camera_so);
		CHECK(m.u32(cam + 0x60) == 0); // the four-frame route timer has not expired
	}
	game::solve_camera(vm, camera_so);
	CHECK(m.u32(cam + 0x60) == 1);
	CHECK((m.u8(cam + 0x75) & 2) != 0);
	CHECK(state.trace.relocated);
	CHECK(state.trace.search_mask == 5);
	CHECK(state.trace.search_candidates == 40); // eight yaws, four pitches and a half-distance sample
	auto landed = *game::global_placement(m, camera_so);
	vec3 p{ landed.m[0][3], landed.m[1][3], landed.m[2][3] };
	CHECK_FALSE(vm.world().first_hit({ 2, 0, 0 }, p));
	CHECK(vm.world().slide_sphere({ -2, 0, 0 }, p, 0.35f) != p);
	// The ordinary speed law is retained; there is no invented transition speed.
	CHECK(state.speed <= 10);
	// 0x485810's moving-target arrival gate restores the spare follow block.
	for(unsigned i = 0; i < 8; ++i) {
		m.write<float>(cam + 0x78 + i * 12, 1);
		m.write<float>(cam + 0x138 + i * 4, 0.03f);
	}
	vm.camera().values[0xB0] = 0x10;
	game::solve_camera(vm, camera_so);
	CHECK(m.u32(cam + 0x60) == 0);
	CHECK((m.u8(cam + 0x75) & 2) == 0);
	CHECK(m.f32(block + 0x28) == 0);
}

TEST_CASE("real data: Learn_10 cave follow does not circle at the first clearance waypoint")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	level_files files = load_level_files(*data, "Learn_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	game::live_memory memory(files.memory);
	const auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(memory, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(memory, bank);
	game::apply_sound_slots(memory, *data, "Learn_10");
	std::vector<std::uint32_t> actors, fix;
	for(const auto& placed : header.placements) fix.push_back(placed.super_object.address());
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(auto bit : game::revisit_story_bits) vm.set_story_bit(fix, bit);
	// With the silver shot too (1095), node 4 removes the kids' director: this replay is about the
	// camera in their cave, without the scene (which replays when only Learn_10 is cleared).
	vm.set_story_bit(fix, 1095);
	for(const auto& entry : read_actors(files.memory, tree, bank).actors)
	{
		auto so = tree.node(entry.node).at.address();
		auto placed = game::global_placement(memory, so);
		if(!placed) continue;
		float difference = 0;
		for(int r = 0; r < 3; ++r)
			for(int c = 0; c < 4; ++c)
				difference = std::max(difference, std::abs(placed->m[r][c] - entry.world.m[r][c]));
		if(difference > 1e-3f) game::set_global_placement(memory, so, entry.world);
	}
	game::apply_revisit_state(vm, tree, "Learn_10");
	game::input keys(memory, read_input_actions(files));
	for(int tick = 0; tick <= 3300; ++tick)
	{
		if(tick == 300 || tick == 3100)
		{
			auto transform = memory.u32(rayman + 0x24);
			const std::array<float, 3> pos = tick == 300 ? vec3{ -62, 204, 0.5f } : vec3{ -65, 204, 0 };
			const float angle = tick == 300 ? 0.0f : 90.0f * 0.01745329f;
			float fx = std::cos(angle), fy = std::sin(angle);
			const float axes[] = { -fy, fx, 0, -fx, -fy, 0, 0, 0, 1 };
			for(unsigned i = 0; i < 3; ++i) memory.write<float>(transform + 4 + i * 4, pos[i]);
			for(unsigned i = 0; i < 9; ++i) {
				memory.write<float>(transform + 0x10 + i * 4, axes[i]);
				memory.write<float>(transform + 0x34 + i * 4, axes[i]);
			}
		}
		keys.set_key(0x39, tick >= 400 && tick < 3004 && (tick - 400) % 60 < 3);
		keys.set_key(0xD0, tick >= 3200);
		keys.step();
		game::step(vm, actors);
	}
	auto position = game::global_placement(memory, rayman);
	REQUIRE(position);
	// Before the obstruction gate, he was circling at y=193.2 under a fixed camera.
	CHECK(position->m[1][3] < 191.0f);
	CHECK_FALSE(vm.camera_motion().trace.focus);
}

TEST_CASE("real data: completed Learn_10 revisit keeps its actors and counters")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	level_files files = load_level_files(*data, "Learn_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	game::live_memory memory(files.memory);
	const auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(memory, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(memory, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::revisit_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
	// The five placed Lums, the end cage and Teensies. Not the kids' director (node 3): the level's
	// own rule (node 4, story bits 1133 and 1095) takes it out, so with only Learn_10 cleared the
	// kids' scene replays, as in the game (card 78).
	constexpr std::size_t absent[] = { 11, 12, 13, 36, 53, 56, 57, 58, 59, 60, 61, 70, 71 };
	for(auto node : absent) CHECK_FALSE(vm.removed(tree.node(node).at.address()));
	bool silver_shot = false;
	SUBCASE("only Learn_10 cleared: the kids' director wakes when Rayman walks up") {}
	SUBCASE("with the silver shot, node 4 removes the kids' director") { silver_shot = true; }
	if(silver_shot) REQUIRE(vm.set_story_bit(actors, 1095));
	const auto director = tree.node(3).at.address();
	game::apply_revisit_state(vm, tree, "Learn_10");
	CHECK_FALSE(vm.removed(director));
	game::input keys(memory, read_input_actions(files));
	std::size_t errors = 0;
	for(int tick = 0; tick < 390; ++tick)
	{
		if(tick == 240) game::write_transform(memory, rayman, { -61.53f, 204.99f, 0.16f }, { 0, 1, 0, -1, 0, 0, 0, 0, 1 });
		if(tick == 330) game::write_transform(memory, rayman, { 32.605f, 106.09f, 33.868f }, { 0, 1, 0, -1, 0, 0, 0, 0, 1 });
		keys.step();
		game::step(vm, actors, [&](std::uint32_t, const std::exception&) { ++errors; });
		CHECK(vm.removed(director) == silver_shot);
		// Asleep until Rayman is put on the kids' spot (tick 240); there it runs its scene.
		if(tick < 240 || silver_shot) CHECK_FALSE(vm.active(director));
		if(tick == 329) CHECK(vm.active(director) == !silver_shot);
		if(tick == 270)
		{
			auto at = game::global_placement(memory, rayman);
			REQUIRE(at);
			CHECK(at->m[0][3] == doctest::Approx(-61.53f).epsilon(0.001));
			CHECK(at->m[1][3] == doctest::Approx(204.99f).epsilon(0.001));
		}
	}
	for(auto node : absent)
	{
		const auto so = tree.node(node).at.address();
		CHECK(vm.removed(so));
		const auto standard = memory.u32(vm.actor_of(so) + 4);
		CHECK((memory.u8(standard + 0x29) & 1) == 1);
	}
	CHECK(errors == 0);
	const auto globals = tree.node(6).at.address();
	CHECK(vm.get_variable(globals, 4).as_int() == 2);
	CHECK(vm.get_variable(globals, 5).as_int() == 2);
	CHECK(vm.get_variable(globals, 44).as_int() == 5);
	CHECK(vm.get_variable(globals, 43).as_int() == 0);
}

TEST_CASE("real data: Rayman stands on Learn_10's closed tutorial trapdoor")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Learn_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	std::uint32_t rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const actor_set::entry& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	bool revisit = false, collect = false, camera_drop = false, running_jump = false;
	SUBCASE("closed trapdoor matches the recording") {}
	SUBCASE("revisit has an open trapdoor") { revisit = true; }
	SUBCASE("the tutorial releases the door and the Lum opens it") { collect = true; }
	SUBCASE("camera recovers below the sliding door") { collect = camera_drop = true; }
	// Jumping in while the door opens: the door's top stops the camera, and at this angle the
	// original's search keeps finding spots it can't reach; Visual improvements jump instead.
	SUBCASE("camera jumps after a running jump past the sliding door") { collect = camera_drop = running_jump = true; vm.visual_improvements = true; }
	int jammed_from = -1, jumped = -1;
	float jump_distance = 100;
	for(std::uint32_t bit : revisit ? std::span<const std::uint32_t>(game::revisit_story_bits) : std::span<const std::uint32_t>(game::first_visit_story_bits))
		REQUIRE(vm.set_story_bit(actors, bit));
	if(!revisit) REQUIRE(game::apply_first_visit_hand_over(m, vm, tree, "Learn_10", rayman));
	game::input keys(m, read_input_actions(files));
	const std::uint32_t door = tree.node(66).at.address();
	std::uint32_t rayman_base = m.u32(m.u32(vm.actor_of(rayman) + 8));
	std::uint32_t report = m.u32(rayman_base + 0x150);
	std::size_t errors = 0;
	const auto camera_so = tree.node(5).at.address();
	const auto cam = m.u32(vm.actor_of(camera_so) + 0x10);
	int drop_tick = -1, transition_tick = -1, restored_tick = -1;
	float recovery_distance = 100, recovery_height = 0, lowest_rayman = 0;
	for(int tick = 0; tick <= 600; tick++)
	{
		if(tick == 240)
		{
			if(camera_drop) game::write_transform(m, rayman, { -26.3f, 291.4f, -9 }, { 0, -1, 0, 1, 0, 0, 0, 0, 1 });
			else game::write_transform(m, rayman, { -25, 291.4f, -9 }, { 0, 1, 0, -1, 0, 0, 0, 0, 1 });
			if(camera_drop) vm.camera_motion().tracked_target = 0;
		}
		if(collect && tick == 300)
		{
			// Node 66 watches the Lum's custom bit 28. Set exactly that signal; the door's
			// own scripts perform the move, without changing its state or collision ourselves.
			std::uint32_t lum = vm.get_variable(door, 1).word();
			std::uint32_t standard = m.u32(lum + 4);
			REQUIRE(m.contains(standard + 0x24, 4));
			m.write<std::uint32_t>(standard + 0x24, m.u32(standard + 0x24) | (1u << 27));
			// The tutorial freezes the door's brain during its dialogue. Its release clears
			// custom bit 17 (run4 actor 64, clock 44225) before the collected signal is acted on.
			standard = m.u32(vm.actor_of(door) + 4);
			m.write<std::uint32_t>(standard + 0x24, m.u32(standard + 0x24) & ~(1u << 16));
		}
		if(camera_drop && tick == 300)
		{
			// Seed the approach eye/aim from rec_camsnap; let scripts open the door,
			// choose behaviour 8, and release it themselves. Never force a camera mode.
			game::write_transform(m, camera_so, { -18.787f, 292.758f, -6.671f },
				{ 0.1779f, -0.9840f, 0, 0.9257f, 0.1673f, 0.3392f, -0.3338f, -0.0603f, 0.9407f });
			auto& motion = vm.camera_motion();
			motion.aim = motion.look_at = motion.off = { -26.3f, 291.4f, -9.424f };
			motion.previous_move = motion.previous_aim = {};
			motion.carry_angle = 0;
		}
		if(camera_drop) keys.set_key(0xC8, tick >= (running_jump ? 300 : 340) && tick < 580);
		if(running_jump) keys.set_key(0x1E, tick >= 310 && tick < 322);
		keys.step();
		game::step(vm, actors, [&](std::uint32_t, const std::exception& e) {
			if(errors++ == 0) MESSAGE(std::format("tick {}: {}", tick, e.what()));
		});
		if(camera_drop && tick >= 300)
		{
			auto ray = *game::global_placement(m, rayman);
			lowest_rayman = std::min(lowest_rayman, ray.m[2][3]);
			if(drop_tick < 0 && ray.m[2][3] < -11.8f) drop_tick = tick;
			if(running_jump && jammed_from < 0 && m.u32(cam + 0x60) == 1) jammed_from = tick;
			if(running_jump && jumped < 0 && vm.camera_motion().trace.relocated)
			{
				jumped = tick;
				const auto eye = *game::global_placement(m, camera_so);
				jump_distance = std::hypot(eye.m[0][3] - ray.m[0][3], eye.m[1][3] - ray.m[1][3], eye.m[2][3] - ray.m[2][3]);
			}
			if(transition_tick < 0 && m.u32(cam + 0x60) == 1)
			{
				transition_tick = tick;
				const auto& trace = vm.camera_motion().trace;
				INFO("transition ", tick, ", mask ", trace.search_mask, ", rank ", trace.search_rank,
					" relocated ", trace.relocated, " eye z ", trace.wanted[2]);
				// A relocation resets the aim. A reachable waypoint continues to ease it.
				if(trace.relocated)
					CHECK(vm.camera_motion().aim[2] == doctest::Approx(vm.camera_motion().off[2]));
				auto eye = *game::global_placement(m, camera_so);
				CHECK(vm.camera_motion().aim[2] < eye.m[2][3]);
			}
			if(transition_tick >= 0 && restored_tick < 0 && m.u32(cam + 0x60) == 0)
			{
				restored_tick = tick;
				auto eye = *game::global_placement(m, camera_so);
				recovery_height = eye.m[2][3];
				float squared = 0;
				for(unsigned k = 0; k < 3; ++k) { float d = eye.m[k][3] - ray.m[k][3]; squared += d * d; }
				recovery_distance = std::sqrt(squared);
			}
		}
		if(tick == 270 || tick == 299 || tick == 420)
		{
			auto placement = game::global_placement(m, rayman);
			REQUIRE(placement);
			const float z = placement->m[2][3];
			INFO("tick ", tick, ", Z ", z);
			if(!revisit && (!collect || tick < 300))
			{
				CHECK(z == doctest::Approx(-10.8240f).epsilon(0.00001));
				CHECK((m.u32(report + 4) & 1) == 1);
				CHECK(m.u32(report + 8 + 0x28 + 0x24) == door);
			}
			else CHECK(z < -11.0f);
		}
	}
	if(collect)
	{
		// The door slides out from under him and he drops straight down the shaft onto the floor
		// below (user, the real game), not shoved sideways past it (#73).
		auto fell = *game::global_placement(m, rayman);
		if(!camera_drop) CHECK(fell.m[0][3] == doctest::Approx(-25.0f).epsilon(0.02));
		// The follow replay holds Up after landing and can walk up the onward slope.
		const float landing_height = camera_drop ? lowest_rayman : fell.m[2][3];
		CHECK(landing_height > -30.0f);
		CHECK(landing_height < -27.0f);
		auto at = *game::global_placement(m, door);
		CHECK(at.m[0][3] > -20); // a sideways slide, not a lowered or switched-off floor
		CHECK(at.m[2][3] == doctest::Approx(-10.8240f).epsilon(0.00001));
	}
	if(running_jump)
	{
		INFO("jammed from ", jammed_from, ", jumped ", jumped, ", distance ", jump_distance);
		REQUIRE(jammed_from >= 0);
		REQUIRE(jumped > jammed_from);
		CHECK(jumped - jammed_from <= 6);
		CHECK(jump_distance <= 6);
	}
	else if(camera_drop)
	{
		INFO("drop ", drop_tick, ", mode 1 ", transition_tick, ", mode 0 ", restored_tick,
			", recovery distance ", recovery_distance, ", height ", recovery_height);
		REQUIRE(drop_tick >= 0);
		REQUIRE(transition_tick >= drop_tick);
		CHECK(transition_tick - drop_tick <= 39); // about 0.6 s from the behaviour-8 fall threshold
		REQUIRE(restored_tick > transition_tick);
		CHECK(recovery_distance <= 6);
		CHECK(recovery_height < -20);
	}
	CHECK(errors == 0);
}

TEST_CASE("real data: Seat_11 carrier attachment follows and releases")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Seat_11");
	auto header = read_level_header(files); scene tree(files.memory, header);
	auto bank = read_animation_bank(files); game::live_memory m(files.memory);
	auto carrier = tree.node(3).at.address(), rider = tree.node(72).at.address();
	game::interpreter vm(m, rider); game::register_handlers(vm);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	auto script = m.allocate(32);
	auto invoke = [&](unsigned number, bool argument) {
		m.write(script, number); m.write<std::uint8_t>(script + 6, 1); m.write<std::uint8_t>(script + 7, std::uint8_t(node_type::procedure));
		if(argument) { m.write<std::uint32_t>(script + 8, vm.actor_of(carrier)); m.write<std::uint8_t>(script + 14, 2); m.write<std::uint8_t>(script + 15, std::uint8_t(node_type::actor)); }
		game::value out; vm.eval(rider, script, out);
	};
	invoke(301, true); REQUIRE(vm.attachments().contains(rider));
	auto before = *game::global_placement(m, rider), moved = *game::global_placement(m, carrier);
	moved.m[0][3] += 3; game::set_global_placement(m, carrier, moved);
	game::move_actor(m, rider, vm.actor_of(rider), 1000.0 / 60, vm.world(), &vm);
	CHECK(game::global_placement(m, rider)->m[0][3] == doctest::Approx(before.m[0][3] + 3));
	invoke(302, false); CHECK_FALSE(vm.attachments().contains(rider));
	auto detached = *game::global_placement(m, rider);
	moved.m[0][3] += 3; game::set_global_placement(m, carrier, moved);
	game::move_actor(m, rider, vm.actor_of(rider), 1000.0 / 60, vm.world(), &vm);
	CHECK(game::global_placement(m, rider)->m[0][3] == doctest::Approx(detached.m[0][3]));
}

TEST_CASE("real data: Fairy Glade mushroom launches Rayman onto the overhead vines")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Learn_30");
	auto header = read_level_header(files); scene tree(files.memory, header);
	auto bank = read_animation_bank(files); game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman); game::register_handlers(vm); game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank); game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes()) if(n.type == super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const actor_set::entry& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::start_story_bits("Learn_30", false)) vm.set_story_bit(actors, bit);
	game::apply_revisit_state(vm, tree, "Learn_30");
	game::input keys(m, read_input_actions(files));
	const game::world_collision vines(static_collision(files.memory, tree));
	float highest = -100; bool supported = false; std::size_t errors = 0;
	const auto mushroom = tree.node(4).at.address();
	const auto base = m.u32(m.u32(vm.actor_of(rayman) + 8));
	const auto contact = m.u32(base + 0x150);
	REQUIRE(contact);
	for(int tick = 0; tick <= 1260; tick++)
	{
		if(tick == 240)
		{
			vm.camera_motion().tracked_target = 0;
			game::write_transform(m, rayman, {-104.7f, 216.1f, -2}, {0,1,0,-1,0,0,0,0,1});
		}
		keys.set_key(0xC8, tick >= 320 && tick < 1200); // Up, across the vines
		keys.set_key(0x1E, tick >= 1220 && tick < 1226); // A, let go
		keys.step();
		game::step(vm, actors, [&](std::uint32_t, const std::exception& e) {
			if(errors++ == 0) MESSAGE(std::format("tick {}: {}", tick, e.what()));
		});
		// Headless equivalent of the viewer's visibility pass, as in ortool run.
		for(auto so : actors) if(vm.active(so))
		{
			auto standard = m.u32(vm.actor_of(so) + 4);
			m.write<std::uint32_t>(standard + 0x24, m.u32(standard + 0x24) & ~0x800u);
		}
		if(tick >= 240)
		{
			supported |= m.u32(base + 0x284) == mushroom;
			highest = std::max(highest, game::global_placement(m, rayman)->m[2][3]);
		}
		if(tick == 315 || tick == 1200)
			CHECK((m.u32(contact + 4) & 0x10) != 0);
		if(tick == 1200 || tick == 1260)
		{
			auto position = game::global_placement(m, rayman);
			REQUIRE(position);
			CHECK(position->m[0][3] > -73.0f); // past the far lip of the riverbank
			if(tick == 1200)
			{
				// The real game hangs him 2.335..2.353 under the vine (r2live, 2026-11-23).
				const float x = position->m[0][3], y = position->m[1][3], z = position->m[2][3];
				auto vine = vines.ceiling_at(x, y, z + 2.9f, z + 1.8f);
				REQUIRE(vine);
				CHECK(vine->height - z == doctest::Approx(2.34f).epsilon(0.005));
			}
			if(tick == 1260)
			{
				CHECK((m.u32(contact + 4) & 0x11) == 0x01);
				CHECK(position->m[2][3] < 0.0f);
			}
		}
	}
	CHECK(errors == 0);
	CHECK(supported);
	CHECK(highest > 1.0f);
}

TEST_CASE("real data: Rayman's super object gets his family's bounding sphere (Learn_31 cave Lums)")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Learn_31");
	auto header = read_level_header(files); scene tree(files.memory, header);
	game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes()) if(n.type == super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors);
	// The exe hands an actor its family's volume (family +0x2C, 0x40BCC0); Rayman's is centred
	// 1.4 above his feet, radius 3.3. Measured from his feet, function 10 missed the cave's red Lums.
	const std::uint32_t sphere = m.u32(rayman + 0x34);
	REQUIRE(sphere);
	CHECK(m.f32(sphere + 8) == doctest::Approx(1.4f));
	CHECK(m.f32(sphere + 12) == doctest::Approx(3.3f));
}

TEST_CASE("real data: Learn_10 rumble distinguishes a normal jump, high drop, hit and fatal hit")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Learn_10");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	const auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::first_visit_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
	REQUIRE(game::apply_first_visit_hand_over(m, vm, tree, "Learn_10", rayman));
	game::input keys(m, read_input_actions(files));
	for(int tick = 0; tick < 300; ++tick)
	{
		keys.step();
		game::step(vm, actors);
	}
	{
		// Standing on the ground, as behaviour 38 (the slide) he slides; as his own he doesn't.
		// The first build read the dynamics one pointer too deep and never saw a slide (user,
		// 2026-11-28: "the slide doesn't rumble").
		const auto mind = m.u32(m.u32(vm.actor_of(rayman) + 0xC));
		const auto normal = m.u32(mind + 4);
		const auto behaviours = m.u32(m.u32(m.u32(mind)));
		const auto own = m.u32(normal + 8);
		CHECK_FALSE(game::sample_rumble(vm, rayman, 0).sliding);
		m.write<std::uint32_t>(normal + 8, behaviours + 38 * 0xC);
		CHECK(game::sample_rumble(vm, rayman, 0).sliding);
		m.write<std::uint32_t>(normal + 8, own);
	}

	int hold = 1, damage = 0;
	bool drop = false;
	SUBCASE("tap jump") {}
	SUBCASE("hold jump") { hold = 70; }
	SUBCASE("drop from 12 units up") { drop = true; }
	SUBCASE("nonfatal hit") { damage = 2; }
	SUBCASE("fatal hit") { damage = 30; }
	SUBCASE("Lum pickup")
	{
		// Rayman put on the first placed Lum (node 12, bit 1396): its script counts it on the world
		// controller (the HUD's var44 - var43), and nothing rumbles (user, 2026-12-01: no Lum blips).
		const auto world = vm.super_object_of(header.fix_actors.at(2).address());
		const auto lum = game::global_placement(m, tree.node(12).at.address());
		REQUIRE(lum);
		auto at = *game::global_placement(m, rayman);
		at.m[0][3] = lum->m[0][3]; at.m[1][3] = lum->m[1][3]; at.m[2][3] = lum->m[2][3] - 1;
		game::set_global_placement(m, rayman, at);
		auto collected = [&] { return vm.get_variable(world, 44).as_int() - vm.get_variable(world, 43).as_int(); };
		const int before_pickup = collected();
		int pulses = 0;
		for(int tick = 0; tick < 90; ++tick)
		{
			keys.step();
			const auto before = game::sample_rumble(vm, rayman, world);
			game::step(vm, actors);
			for(auto so : actors) if(vm.active(so))
			{
				auto standard = m.u32(vm.actor_of(so) + 4);
				m.write<std::uint32_t>(standard + 0x24, m.u32(standard + 0x24) & ~0x800u);
			}
			if(game::detect_rumble(before, game::sample_rumble(vm, rayman, world), 0))
				++pulses;
		}
		CHECK(collected() == before_pickup + 1);
		CHECK(pulses == 0);
		return;
	}
	const auto start = game::global_placement(m, rayman);
	REQUIRE(start);
	if(drop)
	{
		auto above = *start;
		above.m[2][3] += 12;
		game::set_global_placement(m, rayman, above);
	}

	const auto world = vm.super_object_of(header.fix_actors.at(2).address());
	float impact = 0;
	int landing_pulses = 0, hit_pulses = 0, death_pulses = 0;
	if(damage)
	{
		// Seed the same collision mailbox as procedures 232..234 (0x469B30).
		// The real Fix script reads the event and deducts HP itself.
		const auto collision = m.u32(vm.actor_of(rayman) + 0x14);
		REQUIRE(m.contains(collision + 0x65));
		m.write<std::uint8_t>(collision + 0x64, 1);
		m.write<std::uint8_t>(collision + 0x65, 10);
		m.write<float>(collision + 0x5C, float(damage));
	}
	for(int tick = 0; tick < 180; ++tick)
	{
		keys.set_key(0x1E, !drop && !damage && tick < hold);
		keys.step();
		const auto before = game::sample_rumble(vm, rayman, world);
		game::step(vm, actors);
		impact = std::max(impact, vm.main_actor_landing_speed);
		if(auto pulse = game::detect_rumble(before, game::sample_rumble(vm, rayman, world), vm.main_actor_landing_speed))
		{
			landing_pulses += pulse->moment == game::rumble_moment::landing;
			hit_pulses += pulse->moment == game::rumble_moment::hit;
			death_pulses += pulse->moment == game::rumble_moment::death;
		}
	}
	if(!damage)
	{
		INFO("Downward impact speed: ", impact, " units/s");
		CHECK(impact > 0);
		CHECK((impact > game::landing_threshold) == drop);
	}
	CHECK(landing_pulses == int(drop));
	CHECK(hit_pulses == int(damage == 2));
	CHECK(death_pulses == int(damage == 30));
}

TEST_CASE("real data: Fairy Glade cage HUD uses chapter total and saved progress")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Learn_30");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	game::live_memory memory(files.memory);
	game::interpreter vm(memory, header.placements.at(0).super_object.address());
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);

	const auto global = tree.node(6).at.address();
	const auto hud = tree.node(65).at.address();
	const auto cage = tree.node(13).at.address();
	const std::array fix{global};
	REQUIRE(vm.set_story_bit(fix, 841)); // a Woods of Light cage
	bool revisit = false;
	SUBCASE("fresh chapter") {}
	SUBCASE("a cage from another Fairy Glade section was saved") { revisit = true; }
	if(revisit) REQUIRE(vm.set_story_bit(fix, 848));
	game::initialize_level_cage_counter(vm, header, "Learn_30");
	CHECK(vm.get_variable(global, 4).as_int() == 7);
	CHECK(vm.get_variable(global, 5).as_int() == int(revisit));
	vm.think(tree.node(2).at.address()); // the Lum counter startup rule
	CHECK(vm.get_variable(global, 44).as_int() == 50);
	CHECK(vm.get_variable(global, 43).as_int() == 50);

	// Run the cage's break bookkeeping and the normal HUD rule that formats the counter.
	auto set_behaviour = [&](std::size_t node, std::size_t behaviour) {
		const auto actor = *tree.node(node).data;
		const auto brains = read_brain_at(files.memory, actor);
		const auto& model = brains.model(brains.actors.at(0));
		const auto mind = memory.u32(memory.u32(actor.address() + 0x0C));
		const auto normal = memory.u32(mind + 4);
		vm.change_behaviour(normal, model.behaviours.at(behaviour).at.address(), false);
	};
	const auto rayman = vm.main_actor();
	REQUIRE(vm.actor_of(rayman) == header.fix_actors.at(0).address());
	REQUIRE(global == vm.super_object_of(header.fix_actors.at(2).address()));
	const auto before = game::sample_rumble(vm, rayman, global);
	vm.next_tick();
	set_behaviour(13, 6);
	vm.think(cage);
	const auto after = game::sample_rumble(vm, rayman, global);
	const auto pulse = game::detect_rumble(before, after, vm.main_actor_landing_speed);
	REQUIRE(pulse);
	CHECK(pulse->moment == game::rumble_moment::cage);
	CHECK_FALSE(game::detect_rumble(after, after, 0));
	CHECK(vm.get_variable(global, 5).as_int() == 1 + int(revisit));
	set_behaviour(65, 1);
	vm.think(hud);
	CHECK(vm.screen_text().at(16).text.find(revisit ? "2;7" : "1;7") != std::string::npos);
}

TEST_CASE("real data: Bast_10's script-run CD check passes and leaves the pirate flag alone")
{
	// Node 82 decodes x86 code into var1 and calls it with function 273; a result other than var2
	// sets actor 8's var63 (the pirate flag). We answer as the GOG release's stubs do.
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Bast_10");
	auto header = read_level_header(files); scene tree(files.memory, header);
	game::live_memory memory(files.memory);
	game::interpreter vm(memory, header.placements.at(0).super_object.address());
	game::register_handlers(vm);
	const auto check = tree.node(82).at.address();
	const auto flagged = tree.node(8).at.address();
	const auto expected = vm.get_variable(check, 2).as_int();
	REQUIRE(expected != 0); // otherwise a missing handler's 0 would pass too
	REQUIRE(vm.get_variable(flagged, 63).as_int() == 0);

	const auto actor = *tree.node(82).data;
	const auto brains = read_brain_at(files.memory, actor);
	const auto& model = brains.model(brains.actors.at(0));
	const auto mind = memory.u32(memory.u32(actor.address() + 0x0C));
	vm.change_behaviour(memory.u32(mind + 4), model.behaviours.at(3).at.address(), false);
	vm.next_tick();
	vm.think(check);
	CHECK(vm.get_variable(check, 4).as_int() == expected);
	CHECK(vm.get_variable(flagged, 63).as_int() == 0);
	CHECK(vm.missing.empty());
}

TEST_CASE("real data: Fairy Glade one-time oxygen Lum sparkles follow visual improvements")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Learn_30");
	auto header = read_level_header(files); scene tree(files.memory, header);
	game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman); game::register_handlers(vm);
	game::apply_sound_slots(m, *data, "Learn_30");
	vm.set_oxygen_pickup_material(files.memory);
	SUBCASE("visual improvements on") { vm.visual_improvements = true; }
	SUBCASE("visual improvements off") {}
	const auto lum = tree.node(57).at.address();
	auto placement = game::global_placement(m, lum);
	REQUIRE(placement);
	game::set_global_placement(m, rayman, *placement);
	vm.camera().gauge = 10;
	vm.camera().gauge_max = 100;
	for(int tick = 0; tick < 5 && !vm.removed(lum); ++tick)
	{
		vm.next_tick();
		vm.think(lum);
	}
	CHECK(vm.removed(lum));
	CHECK(vm.camera().gauge == 60);
	const auto sounds = vm.take_sounds();
	CHECK(std::ranges::count(sounds, 0x00320000u, &game::interpreter::sound_request::event) == 1);
	CHECK(std::ranges::count(sounds, 0x00170000u, &game::interpreter::sound_request::event) == 1);
	CHECK(vm.particles().all().size() == (vm.visual_improvements ? 9 : 0));
}

TEST_CASE("real data: Murfy's tablet tip comes back each time Rayman returns")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Learn_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	std::uint32_t rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const actor_set::entry& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(std::uint32_t bit : game::revisit_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
	game::input keys(m, read_input_actions(files));
	// Node 42 shows the tip when Rayman stands by the tablet, fades it when he leaves, and
	// procedure 139 resets it (0x4062A0, standard type 1) to wait for him again.
	const std::uint32_t tip = tree.node(42).at.address();
	const std::uint32_t normal = m.u32(m.u32(m.u32(vm.actor_of(tip) + 0x0C)) + 4);
	const auto start = game::global_placement(m, tip);
	REQUIRE(start);
	std::uint32_t showing = 0, previous = m.u32(normal + 8);
	const std::uint32_t standard = m.u32(vm.actor_of(tip) + 4);
	std::uint32_t waiting = 0;
	bool back = false;
	const std::uint32_t custom = m.u32(standard + 0x24);
	int shown = 0;
	bool replay = false;
	SUBCASE("walking away and back") {}
	// Holding F1 on the tablet replays Murfy's whole scene; Space pages through it. Afterwards
	// the reset puts his custom bits back (0x4132A0), or he stays out waving (user, 2026-11-02).
	SUBCASE("F1 replays the scene") { replay = true; }
	for(int tick = 0; tick <= (replay ? 1400 : 760); tick++)
	{
		if(tick == 260 || (!replay && tick == 700))
			game::write_transform(m, rayman, { 7.4f, 311.9f, -6.9f }, { 0, 1, 0, -1, 0, 0, 0, 0, 1 });
		if(!replay && tick == 520)
			game::write_transform(m, rayman, { 30, 295, -7 }, { 0, 1, 0, -1, 0, 0, 0, 0, 1 });
		keys.set_key(0x3B, replay && tick >= 300 && tick < 420); // F1
		keys.set_key(0x39, replay && tick >= 700 && (tick - 700) % 40 < 4); // Space
		keys.step();
		game::step(vm, actors);
		std::uint32_t now = m.u32(normal + 8);
		if(tick == 1) waiting = now;
		if(tick > 1000 && now == waiting) back = true;
		if(tick == 270) showing = now;
		if(!replay && tick == 535) // reset: back where the level put it
		{
			auto back = game::global_placement(m, tip);
			REQUIRE(back);
			CHECK(back->m[0][3] == doctest::Approx(start->m[0][3]));
			CHECK(back->m[1][3] == doctest::Approx(start->m[1][3]));
		}
		if(now != previous && showing && now == showing) shown++;
		previous = now;
	}
	CHECK_FALSE(vm.removed(tip));
	if(replay)
	{
		CHECK(m.u32(standard + 0x24) == custom);
		CHECK(back); // reset after the scene, waiting by the tablet again
	}
	else CHECK(shown == 1); // the second visit (the first set `showing`)
}

TEST_CASE("actor floors carry a rider through translation and rotation and release it")
{
	game::live_memory m(three_super_objects());
	auto make_actor = [&](vec3 position) {
		std::uint32_t so = m.allocate(0x48), actor = m.allocate(0x38), standard = m.allocate(0x34), transform = m.allocate(0x58);
		m.write<std::uint32_t>(so, 2);
		m.write(so + 4, actor);
		m.write(so + 0x24, transform);
		m.write(actor + 4, standard);
		m.write(standard + 0xC, so);
		game::set_global_placement(m, so, affine{});
		m.write(transform + 4, position);
		return so;
	};
	std::uint32_t rider = make_actor({ 1, 0, 2 }), platform = make_actor({ 0, 0, 0 });
	std::uint32_t actor = m.u32(rider + 4), dynamics = m.allocate(4), base = m.allocate(0x288), report = m.allocate(0x16C);
	m.write(actor + 8, dynamics);
	m.write(dynamics, base);
	m.write<std::uint32_t>(base + 8, 0x406); // collision, gravity and inertia
	m.write<std::uint32_t>(base + 0xC, 4); // full dynamics, including support selection
	m.write(base + 0x154, vec3{ 0.4f, 0.4f, 1 });
	m.write<float>(base + 0x10, 25);
	m.write(base + 0x150, report);
	m.write(base + 0x7C, vec3{ 1, 0, 2 });
	std::uint32_t platform_actor = m.u32(platform + 4), standard = m.u32(platform_actor + 4);
	m.write<std::uint8_t>(standard + 0x28, 1); // an eligible moving support (0x413730)
	std::uint32_t set = m.allocate(0x68), head = m.allocate(12), link = m.allocate(8), zone = m.allocate(0x30);
	std::uint32_t vertices = m.allocate(48), kinds = m.allocate(2), elements = m.allocate(4), element = m.allocate(0x14), indices = m.allocate(12);
	m.write(actor + 0x14, m.allocate(0x68)); // without a collision set the rider would touch nothing (0x494290)
	m.write(platform_actor + 0x14, set);
	m.write(set + 0xC, head);
	m.write<std::uint32_t>(set + 0x3C, 1);
	m.write(head, link);
	m.write(link + 4, zone);
	m.write(zone, vertices);
	m.write(zone + 0x10, kinds);
	m.write(zone + 0x14, elements);
	m.write<std::uint16_t>(zone + 0x2C, 4);
	m.write<std::uint16_t>(zone + 0x2E, 1);
	m.write<std::uint16_t>(kinds, 1);
	m.write(elements, element);
	m.write<std::uint16_t>(element + 4, 2);
	m.write(element + 8, indices);
	const vec3 corners[] = { { -3, -3, 0 }, { 3, -3, 0 }, { 3, 3, 0 }, { -3, 3, 0 } };
	for(std::uint32_t i = 0; i < 4; i++) m.write(vertices + i * 12, corners[i]);
	const std::uint16_t faces[] = { 0, 1, 2, 0, 2, 3 };
	for(std::uint32_t i = 0; i < 6; i++) m.write(indices + i * 2, faces[i]);
	game::interpreter vm(m, rider);
	vm.set_actors({ platform, rider });
	auto move = [&] { game::move_actor(m, rider, actor, 1000.0 / 60, vm.world(), &vm); };
	for(int i = 0; i < 60; i++) move();
	CHECK(game::global_placement(m, rider)->m[2][3] == doctest::Approx(0));
	CHECK(m.u32(base + 0x284) == platform);
	CHECK(m.u32(report + 8 + 0x28 + 0x24) == platform);
	// A platform moves up and sideways, then turns 90 degrees. The off-centre rider must
	// follow the arc and turn with it; a stationary platform must add no subsequent drift.
	affine moved;
	moved.m[0][3] = 4; moved.m[1][3] = 2; moved.m[2][3] = 1;
	game::set_global_placement(m, platform, moved);
	move();
	auto at = *game::global_placement(m, rider);
	CHECK(at.m[0][3] == doctest::Approx(5));
	CHECK(at.m[1][3] == doctest::Approx(2));
	CHECK(at.m[2][3] == doctest::Approx(1));
	moved.m[0][0] = 0; moved.m[0][1] = -1;
	moved.m[1][0] = 1; moved.m[1][1] = 0;
	game::set_global_placement(m, platform, moved);
	move();
	for(int i = 0; i < 10; i++) move();
	at = *game::global_placement(m, rider);
	CHECK(at.m[0][3] == doctest::Approx(4));
	CHECK(at.m[1][3] == doctest::Approx(3));
	CHECK(at.m[2][3] == doctest::Approx(1));
	CHECK(at.m[1][0] == doctest::Approx(1));
	CHECK(game::actor_collision_triangles(vm, platform).empty()); // no self-collision
	// The selected group enables mode 0, while priority and collision exclusions can reject it.
	m.write<std::uint32_t>(set + 0x3C, 0);
	CHECK(game::actor_collision_triangles(vm, rider).empty());
	std::uint32_t group = m.allocate(12), group_link = m.allocate(8);
	m.write(set + 0x28, group);
	m.write(group, group_link);
	m.write<std::uint32_t>(group + 8, 1);
	CHECK(game::actor_collision_triangles(vm, rider).size() == 2);
	m.write<std::uint8_t>(set + 0x41, 1);
	CHECK(game::actor_collision_triangles(vm, rider).empty());
	m.write<std::uint8_t>(set + 0x41, 0);
	m.write<std::uint8_t>(set + 0x42, 8); // exclude the main actor
	CHECK(game::actor_collision_triangles(vm, rider).empty());
	m.write<std::uint8_t>(set + 0x42, 0);
	// A state override disables the receiving zone: the rider must fall and lose its support.
	m.write<std::uint32_t>(set + 0x3C, 2);
	move();
	CHECK(m.u32(base + 0x284) == 0);
	CHECK(game::global_placement(m, rider)->m[2][3] < 1);
	m.write<std::uint32_t>(set + 0x3C, 1);
	// Receiving spheres obey the same zone selection and bilateral exclusions as triangles.
	const auto sphere = m.allocate(12), material = m.allocate(16), collide = m.allocate(4);
	m.write<std::uint16_t>(kinds, 7); m.write<std::uint16_t>(zone + 0x2C, 1);
	m.write(vertices, vec3{0, 0, 0}); m.write(element, sphere);
	m.write<std::uint16_t>(element + 4, 1); m.write<float>(sphere, 1);
	m.write(sphere + 4, material); m.write(material + 0xC, collide);
	// The geometry cache is keyed by the selected zone's state, as in ordinary play.
	m.write<std::uint32_t>(set + 0x3C, 2);
	CHECK(game::actor_collision_triangles(vm, rider).empty());
	m.write<std::uint32_t>(set + 0x3C, 1);
	auto sphere_triangles = game::actor_collision_triangles(vm, rider);
	REQUIRE_FALSE(sphere_triangles.empty());
	game::world_collision sphere_world(sphere_triangles, true);
	CHECK(sphere_world.floor_at(4, 2, 3, 1)->height == doctest::Approx(2));
	const auto raycast = [&] { return game::camera_actor_geometry(vm, rider, {}); };
	auto ray_geometry = raycast();
	REQUIRE(ray_geometry.shapes.size() == 1);
	CHECK(ray_geometry.triangles.empty());
	// The narrow ray crosses the real sphere between the tessellated faces.
	CHECK(ray_geometry.shapes.front().intersects({ 4.8f, 2.5f, 0 }, { 4.8f, 2.5f, 2 }));
	CHECK_FALSE(ray_geometry.shapes.front().intersects({ 4.9f, 2.5f, 0 }, { 4.9f, 2.5f, 2 }));
	const std::array foreign_sector{ m.allocate(0x48) };
	CHECK(game::camera_actor_geometry(vm, rider, foreign_sector).shapes.empty());
	m.write<std::uint8_t>(set + 0x42, 8);
	CHECK(game::actor_collision_triangles(vm, rider).empty());
	CHECK(raycast().shapes.size() == 1); // movement exclusions do not control the camera rays
	m.write<std::uint8_t>(set + 0x42, 0);
	m.write<std::uint8_t>(set + 0x41, 1);
	CHECK(game::actor_collision_triangles(vm, rider).empty());
	CHECK(raycast().shapes.empty());
	m.write<std::uint32_t>(standard + 0x24, m.u32(standard + 0x24) | 0x02000000);
	CHECK(raycast().shapes.size() == 1);
	// A receiving box remains solid to a camera ray even without a triangle mesh.
	const auto box = m.allocate(8);
	m.write<std::uint16_t>(kinds, 8);
	m.write<std::uint16_t>(zone + 0x2C, 2);
	m.write(vertices, vec3{ -1, -0.5f, -0.5f });
	m.write(vertices + 12, vec3{ 1, 0.5f, 0.5f });
	m.write(element, box);
	m.write<std::uint16_t>(box + 2, 1);
	m.write(box + 4, material);
	m.write<std::uint32_t>(set + 0x3C, 0); // rebuild with the group selecting the box
	ray_geometry = raycast();
	REQUIRE(ray_geometry.shapes.size() == 1);
	CHECK(ray_geometry.shapes.front().intersects({ 4, 0, 1 }, { 4, 4, 1 }));
	CHECK_FALSE(ray_geometry.shapes.front().intersects({ 4.75f, 0, 1 }, { 4.75f, 4, 1 }));
	m.write<std::uint8_t>(set + 0x41, 0);
	vm.remove(platform);
	CHECK(game::actor_collision_triangles(vm, rider).empty());
}

TEST_CASE("Learn_10 opening recognizes the completed story bit")
{
	std::vector<std::uint32_t> words(35);
	CHECK(game::learn_10_opening("learn_10"));
	CHECK_FALSE(game::learn_10_opening("Jail_20"));
	CHECK_FALSE(game::story_has(words, 1091));
	words[(1091 - 1) / 32] |= 1u << ((1091 - 1) % 32);
	CHECK(game::story_has(words, 1091));
	CHECK_FALSE(game::story_has(words, 0));
	CHECK_FALSE(game::story_has(words, 1121));
}

TEST_CASE("real data: sector wake delays the kids and story removal prevents their first thought")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game_data = game_data::locate(*dir);
	REQUIRE(game_data);
	auto files = load_level_files(*game_data, "Learn_10");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::first_visit_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
	REQUIRE(game::apply_first_visit_hand_over(m, vm, tree, "Learn_10", rayman));
	bool completed = false;
	SUBCASE("first visit waits for the cave approach") {}
	SUBCASE("the level script removes the completed director before he wakes") { completed = true; }
	if(completed)
	{
		REQUIRE(vm.set_story_bit(actors, 1133));
		REQUIRE(vm.set_story_bit(actors, 1095));
	}
	// Do not apply_revisit_state: node 4 must perform this removal itself.
	auto director = tree.node(3).at.address();
	auto standard = m.u32(vm.actor_of(director) + 4);
	auto data = m.u32(vm.actor_of(director));
	auto before = m.read<std::uint16_t>(data + 0x100);
	game::input keys(m, read_input_actions(files));
	for(int tick = 0; tick < 6; ++tick)
	{
		keys.step();
		game::step(vm, actors);
		CHECK_FALSE(vm.active(director));
		CHECK(m.u32(standard + 0x18) == 0);
		CHECK(m.read<std::uint16_t>(data + 0x100) == before);
	}
	CHECK(vm.removed(director) == completed);
	// run4: the director wakes at clock 60289, as Rayman reaches this approach
	// (last recorded point at 60257). The warp isolates activation from route/input timing.
	game::write_transform(m, rayman, { -98.75f, 243.19f, -7.51f }, { 0, 1, 0, -1, 0, 0, 0, 0, 1 });
	keys.step();
	game::step(vm, actors);
	CHECK(vm.active(director) == !completed);
	if(completed)
	{
		CHECK(m.read<std::uint16_t>(data + 0x100) == before);
		CHECK(m.u8(standard + 0x29) == 0x0B);
		CHECK(m.u32(standard + 0x18) == 0);
	}
	else
	{
		CHECK(m.u32(standard + 0x18) == vm.frame_number());
		CHECK(m.read<std::uint16_t>(data + 0x100) != before);
	}
}

TEST_CASE("water immersion chooses the upper face regardless of paired triangle order")
{
	collision_triangle up;
	up.corners = {vec3{-5,-5,0}, vec3{5,-5,0}, vec3{0,5,0}};
	up.normal = {0,0,1}; up.flags = surface::water;
	auto down = up; down.normal = {0,0,-1};
	std::vector<collision_triangle> triangles{down, up};
	SUBCASE("underside first") {}
	SUBCASE("upper face first") { std::reverse(triangles.begin(), triangles.end()); }
	game::world_collision world(triangles);
	auto wet = world.water_at(0, 0, 1, -1);
	REQUIRE(wet);
	CHECK(wet->height == 0);
	CHECK(wet->normal == vec3{0,0,1});
	CHECK_FALSE(world.water_at(0, 0, 2, 0.01f));
	CHECK_FALSE(world.floor_at(0, 0, 1, -1));
	CHECK_FALSE(world.ceiling_at(0, 0, 1, -1));
	CHECK_FALSE(world.first_hit({0,0,1}, {0,0,-1}));
	// Function 201's explicit water cast remains bidirectional.
	CHECK(world.first_hit({0,0,-1}, {0,0,1}, surface::water).has_value());
}

TEST_CASE("real data: Learn_10 shallow water retains its surface and solid depth cast")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Learn_10");
	scene tree(files.memory, read_level_header(files));
	game::world_collision world(static_collision(files.memory, tree));
	auto wet = world.water_at(-27, 291.5f, -27.5f, -28.5f);
	REQUIRE(wet);
	CHECK(wet->height == doctest::Approx(-28.040f).epsilon(0.0001));
	CHECK(wet->normal[2] == doctest::Approx(1));
	// Macro 36's unfiltered depth cast must pass through water to the shallow
	// solid bed (function 198, 0x479720), preserving the splash/standing route.
	auto bed = world.first_hit({-27,291.5f,wet->height - 0.001f}, {-27,291.5f,wet->height - 2});
	REQUIRE(bed);
	CHECK(bed->point[2] == doctest::Approx(-28.569f).epsilon(0.0001));
}

TEST_CASE("real data: Learn_30 swimming surface cast sees the river")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Learn_30");
	scene tree(files.memory, read_level_header(files));
	game::world_collision world(static_collision(files.memory, tree));
	const vec3 below = { -110, 200, -10 }, above = { -110, 200, 0 };
	// Behaviour 5 uses function 201 with mask 0x4000 every eight frames to find
	// the surface above the swimmer; ordinary solid casts must still ignore it.
	CHECK_FALSE(world.first_hit(below, above));
	auto water = world.first_hit(below, above, 0x4000);
	REQUIRE(water);
	CHECK(water->point[2] == doctest::Approx(-8.339).epsilon(0.001));
	// Card 118, rec_20261116_211454 clock 17783: paired planes must report
	// the face used for entry from above (0x43EEC0), not its downward underside.
	auto entry = world.water_at(-68.957f, 223.870f, -6.645f, -8.445f);
	REQUIRE(entry);
	CHECK(entry->height == doctest::Approx(-8.339f).epsilon(0.001));
	CHECK(entry->normal[2] == doctest::Approx(1));
}

TEST_CASE("real data: Learn_30 swim ascent stays submerged and directional input steers")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Learn_30");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	auto rayman = tree.node(90).at.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::revisit_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
	game::apply_revisit_state(vm, tree, "Learn_30");
	game::input keys(m, read_input_actions(files));
	vec3 entry_position = {-85.3f, 201.1f, -6};
	float entry_heading = 70;
	float surface_lower_bound = -9.65f;
	SUBCASE("original river entry") {}
	SUBCASE("card 118 underside at the third jump landing")
	{
		entry_position = {-68.957f, 223.870f, -6};
		entry_heading = 250; // swim back along the river, away from its bank
		// The ceiling rejects the move, retaining the preceding Z rather than
		// snapping to a fixed depth. This trajectory approaches it faster.
		surface_lower_bound = -9.85f;
	}
	auto base = m.u32(m.u32(vm.actor_of(rayman) + 8));
	auto report = m.u32(base + 0x150);
	auto swimming = [&] { return vm.get_variable(rayman, 9).as_int() == 25; };
	float deepest = 0, before_turn = 0;
	bool entered = false;
	for(int tick = 0; tick < 1050; ++tick)
	{
		if(tick == 400)
		{
			// Falling into the recorded river, facing roughly the recording's heading.
			const float cs = std::cos(entry_heading * 0.0174532925f), sn = std::sin(entry_heading * 0.0174532925f);
			game::write_transform(m, rayman, {entry_position[0], entry_position[1], entry_position[2]}, {-sn, cs, 0, -cs, -sn, 0, 0, 0, 1});
			vm.camera_motion().tracked_target = 0;
		}
		keys.set_key(0x2C, tick >= 550 && tick < 620); // Z (dive)
		keys.set_key(0xC8, tick >= 550 && tick < 850); // Up: propel during both dive and ascent
		keys.set_key(0x1E, tick >= 620); // A (ascend)
		keys.set_key(0xCD, tick >= 900); // Right
		keys.step();
		game::step(vm, actors);
		auto pose = game::global_placement(m, rayman); REQUIRE(pose);
		float z = pose->m[2][3];
		if(tick >= 400 && z > -8.339f)
		{
			CHECK_FALSE(swimming()); // no swim entry while the feet are above the plane
			CHECK((m.u32(report + 4) & 0x40) == 0);
		}
		if(tick == 540)
		{
			REQUIRE(swimming());
			CHECK((m.u32(base + 0xC) & 0x100000) != 0);
			auto state = m.u32(m.u32(vm.actor_of(rayman)) + 4);
			CHECK((m.u32(m.u32(state + 0x24) + 4) & 0x20000) != 0);
			entered = true;
		}
		if(tick >= 620 && tick < 700) deepest = std::min(deepest, z);
		if(tick >= 750)
		{
			CHECK(swimming());
			CHECK(z <= -9.53f);
			CHECK(z > surface_lower_bound);
			CHECK((m.u32(report + 4) & 0x40) != 0);
			CHECK(vm.get_variable(rayman, 49).as_float() == doctest::Approx(-8.339f).epsilon(0.001));
		}
		float heading = std::atan2(-pose->m[1][1], -pose->m[0][1]);
		if(tick == 899) before_turn = heading;
		if(tick == 960) CHECK(std::abs(std::remainder(heading - before_turn, 6.2831853f)) > 0.5f);
	}
	CHECK(entered);
	CHECK(deepest < -10.5f);
	// Behaviour 5's surface exit (0x46AB20/0x472290): rearm A after
	// ascending, then press it at the surface to jump out of swim mechanics.
	keys.set_key(0x1E, false);
	keys.set_key(0xCD, false);
	keys.step(); game::step(vm, actors);
	keys.set_key(0x1E, true);
	for(int tick = 0; tick < 18; ++tick) { keys.step(); game::step(vm, actors); }
	CHECK((m.u32(base + 0xC) & 0x100000) == 0);
	CHECK(game::global_placement(m, rayman)->m[2][3] > -8.339f);
	// Follow the complete jump and re-entry after rising above the waterline.
	keys.set_key(0x1E, false);
	bool reentered = false;
	for(int tick = 0; tick < 180; ++tick)
	{
		keys.step(); game::step(vm, actors);
		float z = game::global_placement(m, rayman)->m[2][3];
		if(z > -8.339f) CHECK_FALSE(swimming());
		if(swimming())
		{
			reentered = true;
			CHECK(z < -8.339f);
		}
	}
	CHECK(reentered);
	CHECK(vm.missing_by_actor[rayman].empty());
}

TEST_CASE("real data: Learn_30 oxygen source refills repeatedly while ordinary oxygen Lums disappear")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Learn_30");
	scene tree(files.memory, read_level_header(files));
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	auto rayman = tree.node(90).at.address(), source = tree.node(58).at.address(), single = tree.node(57).at.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	vm.next_tick(); vm.think(source); vm.think(single);
	CHECK(vm.get_variable(source, 0).as_int() == 4);
	CHECK(vm.get_variable(single, 0).as_int() == 3);
	CHECK(vm.get_variable(source, 1).as_float() == 4);
	CHECK(vm.get_variable(single, 1).as_float() == 4);
	vm.camera().gauge_max = 200;
	vm.camera().gauge = 0;
	constexpr float upright[9] = {1,0,0,0,1,0,0,0,1};
	// Card 135 recording clock 84133: collection is centre distance < 4
	// (function 10, 0x47B480), not a zone/sector overlap. Procedure 382
	// (0x470770) adds 50 each think; variant 4 deliberately skips removal.
	game::write_transform(m, rayman, {-70.411f, 240.775f, -26.619f}, upright);
	vm.next_tick(); vm.think(source);
	CHECK(vm.camera().gauge == 50);
	CHECK(vm.get_variable(source, 4).as_int() == 1);
	CHECK_FALSE(vm.removed(source));
	vm.next_tick(); vm.think(source);
	CHECK(vm.camera().gauge == 100);
	CHECK_FALSE(vm.removed(source));
	game::write_transform(m, rayman, {-80, 230, -26}, upright);
	vm.next_tick(); vm.think(source);
	CHECK(vm.camera().gauge == 100);
	CHECK(vm.get_variable(source, 4).as_int() == 0);
	game::write_transform(m, rayman, {-70.411f, 240.775f, -26.619f}, upright);
	vm.next_tick(); vm.think(source);
	CHECK(vm.camera().gauge == 150);
	CHECK_FALSE(vm.removed(source));
	game::write_transform(m, rayman, {-49.14f, 241.05f, -21.58f}, upright);
	vm.next_tick(); vm.think(single);
	CHECK(vm.camera().gauge == 200);
	CHECK(vm.removed(single));
	CHECK(vm.missing_by_actor[source].empty());
	CHECK(vm.missing_by_actor[single].empty());
}

TEST_CASE("real data: Fairy Glade deadly water returns Rayman to a playable state")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	bool checkpoint = false, same_sector = false;
	SUBCASE("Learn_30 level entry") {}
	SUBCASE("Learn_30 checkpoint marker") { checkpoint = true; }
	SUBCASE("Learn_31 checkpoint in the sector of the deadly water") { checkpoint = same_sector = true; }
	const auto level = same_sector ? "Learn_31" : "Learn_30";
	auto files = load_level_files(*data, level);
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	REQUIRE(header.main_actor);
	auto rayman = header.main_actor->address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm); game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank); game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes()) if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::revisit_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
	game::apply_revisit_state(vm, tree, level);
	game::input keys(m, read_input_actions(files));
	auto standard = m.u32(vm.actor_of(rayman) + 4);
	auto marker = tree.node(same_sector ? 25 : 35).at.address();
	auto checkpoint_pose = game::global_placement(m, marker); REQUIRE(checkpoint_pose);
	int health = 0; bool dying = false, returned = false;
	int death_pulses = 0;
	const auto world = vm.super_object_of(header.fix_actors.at(2).address());
	const int final_tick = same_sector ? 700 : 550;
	for(int tick = 0; tick < final_tick; ++tick)
	{
		if(checkpoint && tick == 320)
			game::set_global_placement(m, rayman, *checkpoint_pose);
		if(tick == 400)
		{
			health = m.u8(standard + 0x21);
			if(checkpoint)
				CHECK(vm.get_variable(tree.node(same_sector ? 7 : 6).at.address(), 29).word() == vm.actor_of(marker));
			if(same_sector)
				game::write_transform(m, rayman, {-165.0f, 500.0f, 11.0f}, {0, 1, 0, -1, 0, 0, 0, 0, 1});
			else
				game::write_transform(m, rayman, {-19.467f, 194.857f, -5}, {0, 1, 0, -1, 0, 0, 0, 0, 1});
		}
		const auto before = game::sample_rumble(vm, rayman, world);
		const bool restarting = vm.restart_requested;
		keys.step(); game::step(vm, actors);
		if(tick >= 400 && !restarting)
			if(auto pulse = game::detect_rumble(before, game::sample_rumble(vm, rayman, world), vm.main_actor_landing_speed);
				pulse && pulse->moment == game::rumble_moment::death)
				++death_pulses;
		if(tick >= 400 && vm.get_variable(rayman, 68).as_int() == 52) dying = true;
		if(tick >= 400 && vm.restart_requested) returned = true;
	}
	CHECK(dying); CHECK(returned);
	CHECK(death_pulses == 1);
	CHECK(m.u8(standard + 0x21) == health - 2);
	if(same_sector)
	{
		CHECK(vm.active(rayman));
		const auto data_3d = m.u32(vm.actor_of(rayman));
		CHECK(m.u32(data_3d + 4) != m.u32(data_3d)); // left the invisible spawn state
		const auto base = m.u32(m.u32(vm.actor_of(rayman) + 8));
		const auto contacts = m.u32(base + 0x150);
		REQUIRE(contacts);
		CHECK((m.u32(contacts + 4) & 1) != 0);
	}
	auto pose = game::global_placement(m, rayman); REQUIRE(pose);
	CHECK(pose->m[0][3] == doctest::Approx(checkpoint ? checkpoint_pose->m[0][3] : -94.21f).epsilon(0.001));
	CHECK(pose->m[1][3] == doctest::Approx(checkpoint ? checkpoint_pose->m[1][3] : 171.32f).epsilon(0.001));
	const float expected_z = same_sector ? 12.372f : checkpoint ? checkpoint_pose->m[2][3] : -6.06f;
	CHECK(pose->m[2][3] == doctest::Approx(expected_z).epsilon(0.002));
}

TEST_CASE("real data: Bast_20 ladder channel moves reset with the actor")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	auto brains = read_brains(files.memory, tree);
	auto brain = std::ranges::find(brains.actors, 66, &actor_brain::node);
	REQUIRE(brain != brains.actors.end());
	const auto& behaviours = brains.model(*brain).behaviours;
	game::live_memory m(files.memory);
	game::interpreter vm(m, header.placements.at(0).super_object.address());
	game::register_handlers(vm);
	vm.set_animations(&bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	auto ladder = tree.node(66).at.address(), laser = tree.node(8).at.address();
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	game::actor_collision_triangles(vm, vm.main_actor());
	const auto closed = vm.surface_cache().actors[ladder].triangles;
	REQUIRE(closed.size() == 58);
	auto normal = m.u32(m.u32(m.u32(vm.actor_of(ladder) + 0xC)) + 4);
	vm.scale_channel(laser, 1, { 1, 2, 3 });
	for(int pass = 0; pass < 2; ++pass)
	{
		vm.change_behaviour(normal, behaviours.at(1).at.address(), true);
		for(int tick = 0; tick < 69; ++tick) { vm.next_tick(); vm.think(ladder); }
		const auto& moves = vm.moved_channels(ladder);
		REQUIRE(moves.contains(1));
		REQUIRE(moves.contains(2));
		CHECK(moves.at(1)[0] == doctest::Approx(-6.8f));
		CHECK(moves.at(2)[0] == doctest::Approx(-13.6f));
		game::actor_collision_triangles(vm, vm.main_actor());
		const auto& extended = vm.surface_cache().actors[ladder].triangles;
		REQUIRE(extended.size() == closed.size());
		bool moved = false;
		for(std::size_t i = 0; i < closed.size(); ++i)
			for(std::size_t axis = 0; axis < 3; ++axis)
				moved |= std::abs(extended[i].corners[0][axis] - closed[i].corners[0][axis]) > 0.01f;
		CHECK(moved);
		vm.scale_channel(ladder, 1, { 2, 2, 2 });
		vm.reset_actor(ladder);
		CHECK(vm.moved_channels(ladder).empty());
		CHECK(vm.scaled_channels(ladder).empty());
		CHECK(vm.scaled_channels(laser).at(1)[1] == 2);
	}
	const auto rayman = vm.main_actor();
	auto place = [&](vec3 p) {
		game::write_transform(m, rayman, { p[0], p[1], p[2] }, { 1, 0, 0, 0, 1, 0, 0, 0, 1 });
		vm.update_activation(actors);
	};
	place({ 143.9f, -51.7f, 22.4f });
	vm.move_channel(ladder, 1, { -6.8f, 0, 0 });
	place({ 13, 67, -57 });
	place({ 143.9f, -51.7f, 22.4f });
	CHECK(vm.moved_channels(ladder).empty());
}

TEST_CASE("real data: animated part handlers share the Bast_20 pose and draw overrides")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game_data = openrayman::game_data::locate(*dir);
	REQUIRE(game_data);
	auto files = load_level_files(*game_data, "Bast_20");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	const auto bank = read_animation_bank(files);
	const auto actors = read_actors(files.memory, tree, bank);
	game::live_memory memory(files.memory);
	const auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(memory, rayman);
	game::register_handlers(vm);
	vm.set_animations(&bank);

	// Use a saved parent/child pair with a drawable child from the installed level.
	const actor_set::entry* selected = nullptr;
	std::int16_t parent = -1, child = -1;
	std::uint16_t changed_frame = 0;
	for(const auto& entry : actors.actors)
	{
		if(!entry.animation) continue;
		const auto frames = bank.animations.at(*entry.animation).frames;
		if(frames < 2) continue;
		const auto parts = pose(bank, *entry.animation, 0);
		const auto later = pose(bank, *entry.animation, frames - 1);
		for(const auto& part : parts)
			if(part.id >= 0 && part.id < 255 && part.parent && part.object && *part.object < entry.meshes.size() &&
				entry.meshes[*part.object] && parts[*part.parent].id >= 0 && parts[*part.parent].id < 255 &&
				parts[*part.parent].local != later[*part.parent].local)
			{
				selected = &entry;
				parent = parts[*part.parent].id;
				child = part.id;
				changed_frame = frames - 1;
				break;
			}
		if(selected) break;
	}
	REQUIRE(selected);
	const auto owner = tree.node(selected->node).at.address();
	const auto data = memory.u32(vm.actor_of(owner));
	REQUIRE(memory.u32(data + 0x90) == 0);
	memory.write<std::uint16_t>(data + game::data_3d::frame, 0);
	memory.write<std::uint32_t>(data + game::data_3d::elapsed, 0);
	memory.write<std::uint8_t>(data + game::data_3d::playback_rate, 0);
	game::set_global_placement(memory, owner, selected->world);

	const auto script = memory.allocate(64);
	using value = game::value;
	auto invoke = [&](std::uint32_t self, node_type kind, unsigned number, std::initializer_list<value> args) {
		memory.write(script, number);
		memory.write<std::uint8_t>(script + 6, 1);
		memory.write<std::uint8_t>(script + 7, std::uint8_t(kind));
		unsigned i = 0;
		for(auto arg : args)
		{
			const auto node = script + 8 + i * 8;
			memory.write(node, 1000u + i);
			memory.write<std::uint8_t>(node + 6, 2);
			memory.write<std::uint8_t>(node + 7, std::uint8_t(node_type::function));
			vm.on_function(1000u + i++, [arg](game::call& c, value& out) { out = arg; return c.args; });
		}
		memory.write<std::uint32_t>(script + 8 + i * 8, 0);
		memory.write<std::uint8_t>(script + 14 + i * 8, 0);
		value output;
		CHECK(vm.eval(self, script, output) == script + 8 + i * 8);
		return output;
	};
	auto procedure = [&](unsigned number, std::initializer_list<value> args) { invoke(owner, node_type::procedure, number, args); };
	auto function = [&](unsigned number, std::initializer_list<value> args) { return invoke(owner, node_type::function, number, args); };
	const auto parent_id = value::integer(parent), child_id = value::integer(child);
	const auto initial = function(210, {child_id});
	const auto local = function(211, {child_id});
	const auto initial_parent = vm.posed_part(owner, parent);
	REQUIRE(initial_parent);
	procedure(97, {parent_id});
	memory.write(data + game::data_3d::frame, changed_frame);
	const auto locked_parent = vm.posed_part(owner, parent);
	REQUIRE(locked_parent);
	CHECK(locked_parent->sample.local == initial_parent->sample.local);
	memory.write<std::uint16_t>(data + game::data_3d::frame, 0);
	procedure(219, {value::vector(4, -3, 2), parent_id, value::integer(1)});
	vm.next_tick();
	const auto moved = function(210, {child_id});
	CHECK(moved.component(0) == doctest::Approx(initial.component(0) + 4));
	CHECK(moved.component(1) == doctest::Approx(initial.component(1) - 3));
	CHECK(moved.component(2) == doctest::Approx(initial.component(2) + 2));
	CHECK(function(211, {child_id}).words == local.words);

	const auto before_rotation = vm.posed_part(owner, child);
	REQUIRE(before_rotation);
	procedure(221, {child_id, value::integer(90)});
	const auto heading = function(213, {child_id, value::integer(0)});
	const auto part = vm.posed_part(owner, child);
	REQUIRE(part);
	CHECK(part->sample.local != before_rotation->sample.local);
	for(int axis = 0; axis < 3; ++axis)
		CHECK(heading.component(axis) == doctest::Approx(-part->sample.local.m[axis][1] /
			std::sqrt(part->sample.local.m[0][1] * part->sample.local.m[0][1] +
				part->sample.local.m[1][1] * part->sample.local.m[1][1] + part->sample.local.m[2][1] * part->sample.local.m[2][1])));
	procedure(231, {child_id, value::vector(2, 3, 4)});
	const auto scale = function(212, {child_id});
	for(int axis = 0; axis < 3; ++axis)
		CHECK(scale.component(axis) == doctest::Approx(axis + 2));

	const auto copy_target = owner == rayman ? tree.node(8).at.address() : rayman;
	invoke(copy_target, node_type::procedure, 158,
		{value::of(game::value_type::actor, vm.actor_of(owner)), child_id});
	const auto copied = game::global_placement(memory, copy_target);
	REQUIRE(copied);
	for(int axis = 0; axis < 3; ++axis)
		CHECK(copied->m[axis][3] == doctest::Approx(moved.component(axis)));

	auto draw = [&] {
		std::vector<posed_part> parts;
		pose_actor(*selected, bank, 0, parts, vm.placed_channels(owner), vm.scaled_channels(owner),
			vm.moved_channels(owner), vm.edited_channels(owner), vm.channel_appearance(owner));
		return parts;
	};
	const auto count = draw().size();
	REQUIRE(count > 0);
	procedure(103, {child_id});
	CHECK(draw().size() == count - 1);
	const auto hidden = function(210, {child_id});
	for(int axis = 0; axis < 3; ++axis)
		CHECK(hidden.component(axis) == doctest::Approx(moved.component(axis)));
	procedure(102, {child_id});
	procedure(14, {child_id, value::integer(1)});
	procedure(16, {child_id, value::integer(64)});
	const auto faded = draw();
	CHECK(faded.size() == count);
	CHECK(std::ranges::count_if(faded, [](const auto& mesh) { return mesh.alpha < 1; }) == 1);
	CHECK(std::ranges::any_of(faded, [](const auto& mesh) { return mesh.alpha == 64.0f / 255; }));
	procedure(217, {value::vector(1, 0, 0), child_id, value::integer(1)});
	CHECK(function(213, {child_id, value::integer(1)}).component(0) == doctest::Approx(1));
	procedure(99, {parent_id});
	vm.next_tick();
	CHECK(function(210, {child_id}).component(0) == doctest::Approx(initial.component(0)));
	vm.reset_actor(owner);
	CHECK(vm.edited_channels(owner).empty());
	CHECK(vm.channel_appearance(owner).parts.empty());
	CHECK_FALSE(vm.channel_locked(owner, parent));
}

TEST_CASE("real data: Bast_20 piranhas only catch Rayman in their wake region")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	auto triangles = static_collision(files.memory, tree);
	// This level's piranha script supplies the hazard, not a water/kill triangle.
	CHECK(std::ranges::none_of(triangles, [](const auto& t) { return (t.flags & 0x4400) != 0; }));
	vm.set_world(game::world_collision(std::move(triangles)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::revisit_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
	bool pond = false, unfiltered = false;
	SUBCASE("falling near the reported camera does not wake the distant piranhas") {}
	SUBCASE("the actual pond still catches Rayman") { pond = true; }
	SUBCASE("running the sleeping script reproduces the remote mid-air capture") { unfiltered = true; }
	game::write_transform(m, rayman, { pond ? 118.0f : 13.0f, 67, -57 }, { 0, 1, 0, -1, 0, 0, 0, 0, 1 });
	auto fish = tree.node(24).at.address(), fish_actor = vm.actor_of(fish);
	auto fish_standard = m.u32(fish_actor + 4), fish_data = m.u32(fish_actor);
	auto fish_state = m.u32(fish_data + 4);
	auto ray_actor = vm.actor_of(rayman);
	auto contacts = m.u32(m.u32(m.u32(ray_actor + 8)) + 0x150);
	REQUIRE(contacts);
	game::input keys(m, read_input_actions(files));
	bool caught = false;
	for(int tick = 0; tick < 90; ++tick)
	{
		keys.step();
		game::step(vm, actors);
		if(unfiltered)
		{
			// Negative control: the pre-activation scheduler ran every placed actor.
			// Node 24 tests only Z; 0x40B620/0x40B4C0 must supply its spatial gate.
			vm.think(fish);
		}
		CHECK((m.u32(contacts + 4) & 0x40) == 0);
		if(m.u32(fish_data + 4) != fish_state)
		{
			caught = true;
			CHECK(vm.get_variable(rayman, 8).as_int() == 9);
			CHECK(game::global_placement(m, rayman)->m[2][3] == doctest::Approx(-57.8498f));
			break;
		}
		if(!pond && !unfiltered)
		{
			CHECK_FALSE(vm.active(fish));
			CHECK(m.u32(fish_standard + 0x18) == 0);
		}
	}
	CHECK(caught == (pond || unfiltered));
	if(!pond && !unfiltered)
	{
		CHECK(vm.get_variable(rayman, 9).as_int() != 28); // the scripted capture mode
		CHECK(game::global_placement(m, rayman)->m[2][3] < -61);
	}
}

TEST_CASE("real data: a Learn_30 piranha survives biting Rayman")
{
	// Its reflex bites with var0: procedure_233(100, 0, function_53(...)); the nested function
	// used to take the var0 override, the event landed in the fish's own collision set and its
	// condition 66 sent it to behaviour 11 (destroy). 0x469B30 reads the target first.
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Learn_30");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	auto fish = tree.node(42).at.address();
	auto fish_set = m.u32(vm.actor_of(fish) + 0x14);
	auto ray_set = m.u32(vm.actor_of(rayman) + 0x14);
	REQUIRE(fish_set);
	REQUIRE(ray_set);
	game::input keys(m, read_input_actions(files));
	bool bitten = false;
	for(int tick = 0; tick < 120; ++tick)
	{
		game::write_transform(m, rayman, { -4.0f, 211.9f, -4.0f }, { 0, 1, 0, -1, 0, 0, 0, 0, 1 });
		keys.step();
		game::step(vm, actors);
		bitten = bitten || m.u8(ray_set + 0x65) >= 100 || m.f32(ray_set + 0x5C) == 3.0f;
		CHECK(m.u8(fish_set + 0x65) == 0);
		REQUIRE_FALSE(vm.removed(fish));
	}
	CHECK(bitten);
}

TEST_CASE("real data: Bast_20 pond capture completes the death and return route")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	auto brains = read_brains(files.memory, tree);
	auto ray_brain = std::ranges::find(brains.actors, 114, &actor_brain::node);
	REQUIRE(ray_brain != brains.actors.end());
	const auto& ray_model = brains.model(*ray_brain);
	game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::revisit_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
	auto fish = tree.node(24).at.address(), fish_actor = vm.actor_of(fish);
	auto fish_data = m.u32(fish_actor);
	auto home = game::global_placement(m, fish);
	REQUIRE(home);
	auto ray_actor = vm.actor_of(rayman), standard = m.u32(ray_actor + 4);
	auto mind = m.u32(m.u32(ray_actor + 0xC)), normal = m.u32(mind + 4);
	auto collision = m.u32(ray_actor + 0x14);
	game::input keys(m, read_input_actions(files));
	for(int tick = 0; tick < 120; ++tick) { keys.step(); game::step(vm, actors); }
	bool fall = false, rim = false;
	SUBCASE("placement below the trigger") {}
	SUBCASE("falling from above the pond") { fall = true; }
	SUBCASE("walking off the reported rim") { fall = true; rim = true; }
	game::write_transform(m, rayman, { fall ? 132.8f : 118.0f, rim ? 47.8f : (fall ? 60.0f : 67.0f), fall ? -51.7f : -57.0f },
		{ -1, 0, 0, 0, -1, 0, 0, 0, 1 });
	if(fall)
	{
		// Isolate playing from the unrelated portal-arrival script: its ordinary
		// var8=0 hand-over reinstalls idle/falling mechanics through behaviour 9.
		vm.set_variable(rayman, 8, game::value::integer(0));
		vm.change_behaviour(normal, ray_model.behaviours[9].at.address(), true);
		vm.change_behaviour(m.u32(mind + 8), ray_model.reflexes[13].at.address(), true);
	}
	const auto* fix_states = files.memory.find({ 0x04, 0x00 });
	REQUIRE(fix_states);
	const auto return_state = memory_location{ fix_states, 0x7338 }.address();
	bool caught = false, held = false, dying = false, returned = false;
	int capture_tick = -1, return_tick = -1;
	for(int tick = 0; tick < 420; ++tick)
	{
		keys.set_key(0xCB, rim && !caught); // Left, towards the pond through the game's input/camera path
		keys.step();
		game::step(vm, actors);
		auto behaviour = m.u32(normal + 8);
		if(!caught && vm.get_variable(rayman, 8).as_int() == 9)
		{
			caught = true; capture_tick = tick;
			CHECK(game::global_placement(m, rayman)->m[2][3] == doctest::Approx(-57.8498f));
			CHECK(m.f32(fish + 0x38) == 255);
		}
		held |= caught && (behaviour == ray_model.behaviours[9].at.address() || behaviour == ray_model.behaviours[10].at.address());
		if(behaviour == ray_model.behaviours[21].at.address())
		{
			dying = true;
			CHECK(vm.get_variable(rayman, 68).as_int() == 52);
			CHECK(m.u8(standard + 0x21) == 10); // the first event's damage: 12 - 2
			CHECK(m.u32(m.u32(ray_actor) + game::data_3d::requested_state) == return_state);
		}
		if(vm.restart_requested)
		{
			returned = true; return_tick = tick;
			CHECK(dying);
			CHECK(m.u8(collision + 0x64) == 50);
			break;
		}
	}
	INFO("fall ", fall, " rim ", rim, " capture tick ", capture_tick, " return tick ", return_tick);
	auto final_position = game::global_placement(m, rayman);
	INFO("position ", final_position->m[0][3], ",", final_position->m[1][3], ",", final_position->m[2][3],
		" var8 ", vm.get_variable(rayman, 8).as_int(), " var9 ", vm.get_variable(rayman, 9).as_int(),
		" normal ", m.u32(normal + 8), " state ", m.u32(m.u32(ray_actor) + 4));
	CHECK(caught); CHECK(held); CHECK(dying); CHECK(returned);
	if(returned) CHECK(return_tick - capture_tick <= 101);
	if(returned)
	{
		keys.set_key(0xCB, false); keys.step(); game::step(vm, actors);
		CHECK_FALSE(vm.restart_requested);
		CHECK(m.u32(normal + 8) != ray_model.behaviours[21].at.address());
		CHECK(game::global_placement(m, fish)->m[0][3] == doctest::Approx(home->m[0][3]));
		CHECK(game::global_placement(m, fish)->m[1][3] == doctest::Approx(home->m[1][3]));
		CHECK(m.u32(fish_data + 4) == m.u32(fish_data));
		CHECK(vm.generated().alive().empty());
	}
	for(const auto& [handler, count] : vm.missing)
		CHECK_FALSE((std::string_view(handler.first) == "procedure" && handler.second == 79));
}

TEST_CASE("procedure 79 requests a deferred return and its 0x467770 siblings exist")
{
	handler_fixture f;
	CHECK_FALSE(f.vm.restart_requested);
	f.procedure(79, {});
	CHECK(f.vm.restart_requested);
	CHECK(f.vm.stop_sounds_requested);
	f.procedure(80, {});
	f.procedure(81, {});
	f.vm.cast_ignore_mask = 0x40;
	f.procedure(82, {});
	CHECK(f.vm.cast_ignore_mask == 0);
}

TEST_CASE("procedure 92 snapshots a checkpoint for the next return")
{
	handler_fixture f;
	auto transform = f.m.allocate(0x58);
	f.m.write(f.so + 0x24, transform);
	game::write_transform(f.m, f.so, { 12, 23, 34 }, { 1, 0, 0, 0, 1, 0, 0, 0, 1 });
	f.procedure(92, { f.me(), f.object(0) });
	REQUIRE(f.vm.return_player_placement);
	CHECK(f.vm.return_player_placement->m[0][3] == 12);
	CHECK(f.vm.return_player_placement->m[1][3] == 23);
	CHECK(f.vm.return_player_placement->m[2][3] == 34);
	CHECK_FALSE(f.vm.return_camera_placement);
	CHECK(f.vm.restart_requested);
	CHECK(f.vm.stop_sounds_requested);
	game::write_transform(f.m, f.so, { 1, 2, 3 }, { 1, 0, 0, 0, 1, 0, 0, 0, 1 });
	CHECK(f.vm.return_player_placement->m[0][3] == 12);
	f.procedure(79, {});
	CHECK_FALSE(f.vm.return_player_placement);
}

TEST_CASE("procedure 140 removes the referenced actor and clears the same typed variable")
{
	handler_fixture f;
	auto attach_variable = [&](std::uint32_t actor) {
		auto brain = f.m.allocate(0x10), mind = f.m.allocate(0x20), vars = f.m.allocate(0x10);
		auto ptr = f.m.allocate(4), decl = f.m.allocate(0x10), info = f.m.allocate(0x10), storage = f.m.allocate(4);
		f.m.write(actor + 0xc, brain); f.m.write(brain, mind); f.m.write(mind + 0xc, vars);
		f.m.write(vars, ptr); f.m.write(ptr, decl); f.m.write(vars + 8, storage);
		f.m.write(decl + 4, info); f.m.write<std::uint8_t>(decl + 0xc, 1); f.m.write<std::uint32_t>(info + 4, 9);
		return storage;
	};
	auto own = attach_variable(f.actor);
	auto other_so = f.m.allocate(0x48), other_actor = f.m.allocate(0x38), standard = f.m.allocate(0x34);
	f.m.write<std::uint32_t>(other_so, 2); f.m.write(other_so + 4, other_actor);
	f.m.write(other_actor + 4, standard); f.m.write(standard + 0xc, other_so);
	f.m.write<std::uint32_t>(standard + 0x14, 3); f.m.write<std::uint8_t>(standard + 0x29, 6);
	auto other_var = attach_variable(other_actor);
	auto emit = [&](std::uint32_t at, std::uint32_t param, node_type kind, std::uint8_t indent) {
		f.m.write(at, param); f.m.write<std::uint8_t>(at + 6, indent); f.m.write<std::uint8_t>(at + 7, std::uint8_t(kind));
	};
	emit(f.script, 140, node_type::procedure, 1);
	emit(f.script + 8, 0, node_type::variable, 2);
	game::value out;
	// Empty variables leave both removal state and flow alone.
	CHECK(f.vm.eval(f.so, f.script, out) == f.script + 16); CHECK(out.word() == 0);
	f.m.write(own, other_so);
	CHECK(f.vm.eval(f.so, f.script, out) == f.script + 16);
	CHECK(f.vm.removed(other_so)); CHECK(f.m.u32(own) == 0); CHECK(out.word() == 0);
	// A cross-actor variable is resolved from the operand, not from the caller.
	f.vm.restore(other_so); f.m.write(other_var, f.so); f.m.write(own, other_so);
	f.m.write<std::uint32_t>(f.standard + 0x14, 3); f.m.write<std::uint8_t>(f.standard + 0x29, 6);
	emit(f.script + 8, 12, node_type::operator_, 2);
	emit(f.script + 16, other_actor, node_type::actor, 3);
	emit(f.script + 24, 0, node_type::variable, 3);
	CHECK(f.vm.eval(f.so, f.script, out) == f.script + 32);
	CHECK(f.vm.removed(f.so)); CHECK(f.m.u32(other_var) == 0); CHECK(f.m.u32(own) == other_so);
	CHECK(out.word() == 3);
}

TEST_CASE("assignments: a missing other actor writes nowhere, array element parts stick, shared initial values reset")
{
	handler_fixture f;
	// Three variables: 0 an actor (empty), 1 an integer, 2 an array of two vectors.
	auto brain = f.m.allocate(0x10), mind = f.m.allocate(0x20), vars = f.m.allocate(0x10);
	auto ptr = f.m.allocate(4), decl = f.m.allocate(0x10), info = f.m.allocate(0x30);
	auto storage = f.m.allocate(40), shared = f.m.allocate(40);
	f.m.write(f.actor + 0xc, brain); f.m.write(brain, mind); f.m.write(mind + 0xc, vars);
	f.m.write(vars, ptr); f.m.write(ptr, decl); f.m.write(vars + 8, storage); // no initial buffer of its own (+4)
	f.m.write(decl, shared); f.m.write(decl + 4, info); f.m.write<std::uint8_t>(decl + 0xc, 3);
	const std::uint32_t offsets[] = { 0, 4, 8 }, types[] = { 9, 5, 18 };
	for(std::uint32_t i = 0; i < 3; i++)
	{
		f.m.write(info + i * 0x10, offsets[i]); f.m.write(info + i * 0x10 + 4, types[i]);
	}
	for(auto buffer : { storage, shared })
	{
		f.m.write<std::uint32_t>(buffer + 8, 11); f.m.write<std::uint8_t>(buffer + 12, 2);
	}
	auto emit = [&](std::uint32_t at, std::uint32_t param, node_type kind, std::uint8_t indent) {
		f.m.write(at, param); f.m.write<std::uint8_t>(at + 6, indent); f.m.write<std::uint8_t>(at + 7, std::uint8_t(kind));
	};
	game::value out;

	// (empty actor).variable 1 := 7 leaves the caller's own variable 1 alone.
	emit(f.script, 11, node_type::operator_, 1);
	emit(f.script + 8, 12, node_type::operator_, 2);
	emit(f.script + 16, 0, node_type::variable, 3);
	emit(f.script + 24, 1, node_type::variable, 3);
	emit(f.script + 32, 7, node_type::integer, 2);
	f.vm.eval(f.so, f.script, out);
	CHECK(f.m.u32(storage + 4) == 0);

	// array[1].y := 5 changes that one component of that element.
	emit(f.script, 22, node_type::operator_, 1);
	emit(f.script + 8, 26, node_type::operator_, 2);
	emit(f.script + 16, 2, node_type::variable, 3);
	emit(f.script + 24, 1, node_type::integer, 3);
	emit(f.script + 32, std::bit_cast<std::uint32_t>(5.0f), node_type::real, 2);
	f.vm.eval(f.so, f.script, out);
	CHECK(f.m.f32(storage + 16 + 12 + 4) == 5.0f);
	CHECK(f.m.f32(storage + 16 + 12) == 0.0f);
	// An index past the array's count writes nothing.
	emit(f.script + 24, 2, node_type::integer, 3);
	f.vm.eval(f.so, f.script, out);
	CHECK(f.m.f32(storage + 16 + 24 + 4) == 0.0f);

	// Without its own initial buffer the actor resets from the model's shared buffer, as 0x466950
	// does (confirmed live, card 202).
	f.m.write<std::int32_t>(shared + 4, 42); f.m.write<std::int32_t>(storage + 4, 3);
	f.vm.reset_variables(f.so, 0);
	CHECK(f.m.read<std::int32_t>(storage + 4) == 42);
}

TEST_CASE("procedure 365 captures channel one and replays the captured event")
{
	handler_fixture f;
	f.procedure(365, {f.integer(0)}); CHECK(f.vm.saved_channel_1_event == 0);
	f.vm.play_sound(100, 0, 117, -1); f.vm.play_sound(200, f.so, 115, -1);
	f.procedure(365, {f.integer(5)}); CHECK(f.vm.saved_channel_1_event == 100);
	f.vm.play_sound(300, 0, 117, -1); CHECK(f.vm.current_channel_1_event == 300);
	f.vm.take_sounds(); f.vm.replay_saved_channel_1();
	auto requests = f.vm.take_sounds(); REQUIRE(requests.size() == 1);
	CHECK(requests[0].event == 100); CHECK(requests[0].procedure == 117);
	CHECK(f.vm.current_channel_1_event == 100);
}

TEST_CASE("handler census: procedure 139 writes placed actor removal flags")
{
	handler_fixture f;
	f.m.write<std::uint32_t>(f.standard + 0x14, 3);
	f.m.write<std::uint8_t>(f.standard + 0x29, 0x46);
	f.procedure(139, { f.me() });
	CHECK(f.vm.removed(f.so));
	CHECK(f.m.u8(f.standard + 0x29) == 0x43);
}

TEST_CASE("sector wake uses eligibility, fresh entry and moving-head order")
{
	handler_fixture f;
	auto root = f.m.allocate(0x48);
	auto a = f.m.allocate(0x48), b = f.m.allocate(0x48);
	auto ad = f.m.allocate(0x88), bd = f.m.allocate(0x88);
	f.m.write<std::uint32_t>(a, 4); f.m.write(a + 4, ad);
	f.m.write<std::uint32_t>(b, 4); f.m.write(b + 4, bd);
	f.m.write(root + 8, a); f.m.write(a + 0x14, b);
	f.m.write(a + 0x1C, root); f.m.write(b + 0x1C, root);
	f.m.write(f.so + 0x1C, root);
	for(auto d : { ad, bd })
	{
		f.m.write(d + 0x60, vec3{ d == ad ? 0.0f : 10.0f, -5, -5 });
		f.m.write(d + 0x6C, vec3{ d == ad ? 9.0f : 20.0f, 5, 5 });
	}
	auto transform = f.m.allocate(0x58);
	f.m.write(f.so + 0x24, transform);
	auto place = [&](float x) {
		affine p; p.m[0][3] = x;
		game::set_global_placement(f.m, f.so, p);
	};
	place(1);
	f.m.write<std::uint8_t>(f.standard + 0x29, 2);
	auto target = f.m.allocate(0x48), actor = f.m.allocate(0x38), standard = f.m.allocate(0x34);
	f.m.write<std::uint32_t>(target, 2); f.m.write(target + 4, actor); f.m.write(actor + 4, standard);
	f.m.write<std::uint8_t>(standard + 0x29, 3);
	f.m.write<std::uint32_t>(standard + 0x14, 3);
	bool eligible = false, overlap = false, reset = false;
	SUBCASE("removed type 3 never wakes") {}
	SUBCASE("removed type 1 wakes on a fresh entry") { eligible = reset = true; f.m.write<std::uint32_t>(standard + 0x14, 1); }
	SUBCASE("negative standard type uses the executable's signed comparison") { eligible = true; f.m.write<std::int32_t>(standard + 0x14, -1); }
	SUBCASE("a shared sector is not fresh") { overlap = true; f.m.write<std::uint32_t>(standard + 0x14, 1); }
	SUBCASE("mask 2 clear prevents wake without entry reset") { f.m.write<std::uint8_t>(standard + 0x29, 0); f.m.write<std::uint32_t>(standard + 0x10, 1); }
	SUBCASE("moving actor enters the head") { eligible = reset = true; f.m.write<std::uint8_t>(standard + 0x29, 2); f.m.write<std::uint8_t>(standard + 0x28, 1); }
	SUBCASE("present actor with entry reset disabled keeps its custom flags") { eligible = true; f.m.write<std::uint8_t>(standard + 0x29, 2); f.m.write<std::uint32_t>(standard + 0x10, 1); }
	SUBCASE("standard bit 0x10 exempts an actor from entry reset") { eligible = true; f.m.write<std::uint8_t>(standard + 0x29, 0x12); }
	f.m.write<std::uint32_t>(standard + 0x24, 0x10000);
	f.m.write<std::uint32_t>(standard + 0x2C, 0x20);
	auto fixed = f.m.allocate(0x48), fixed_actor = f.m.allocate(0x38), fixed_standard = f.m.allocate(0x34);
	f.m.write<std::uint32_t>(fixed, 2); f.m.write(fixed + 4, fixed_actor); f.m.write(fixed_actor + 4, fixed_standard);
	f.m.write<std::uint8_t>(fixed_standard + 0x29, 2);
	auto entry = f.m.allocate(0x10), fixed_entry = f.m.allocate(0x10);
	f.m.write(entry, target); f.m.write(fixed_entry, fixed); f.m.write(fixed_entry + 4, entry);
	f.m.write(bd, fixed_entry); f.m.write<std::uint32_t>(bd + 8, 2);
	if(overlap)
	{
		auto link = f.m.allocate(8);
		f.m.write(link, b); f.m.write(ad + 0x3C, link); f.m.write<std::uint32_t>(ad + 0x44, 1);
	}
	std::vector<std::uint32_t> actors{f.so, target, fixed};
	f.vm.set_actors(actors);
	f.vm.update_activation(actors);
	CHECK(f.vm.active(f.so));
	CHECK(f.vm.active(target) == overlap); // first entry is fresh
	CHECK((f.m.u32(standard + 0x24) & ~0x800u) == 0x10000); // startup never resets
	if(overlap) f.vm.remove(target);
	place(12);
	f.vm.update_activation(actors);
	CHECK(f.vm.active(f.so));
	CHECK(f.vm.active(target) == eligible);
	CHECK((f.m.u32(standard + 0x24) & ~0x800u) == (reset ? 0x20u : 0x10000u));
	if(eligible)
	{
		CHECK((f.m.u32(standard + 0x24) & 0x800) != 0);
		CHECK(f.vm.run_order.front() == (f.m.u8(standard + 0x28) ? target : fixed));
	}
	place(1);
	f.vm.update_activation(actors);
	CHECK_FALSE(f.vm.active(target));
}

TEST_CASE("real data: Learn_10 kids reset on every return from the cave")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Learn_10");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	vm.set_animations(&bank);
	std::vector<std::uint32_t> actors;
	for(const auto& n : tree.nodes())
		if(n.type == super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	REQUIRE(vm.set_story_bit(actors, 1092)); // after the scene: behaviour 0 chooses crying
	auto kids = tree.node(39).at.address(), actor = vm.actor_of(kids);
	auto standard = m.u32(actor + 4), anim = m.u32(actor);
	auto normal = m.u32(m.u32(m.u32(actor + 0x0C)) + 4);
	auto place = [&](vec3 p) {
		game::write_transform(m, rayman, {p[0], p[1], p[2]}, {0, 1, 0, -1, 0, 0, 0, 0, 1});
		vm.update_activation(actors);
	};
	place({-63, 202, 0});
	REQUIRE(vm.active(kids));
	vm.think(kids);
	auto crying = m.u32(anim + 4);
	REQUIRE(crying != m.u32(anim));
	REQUIRE(m.u32(normal + 8) != m.u32(normal + 0x14));
	for(int visit = 0; visit < 3; ++visit)
	{
		place({-40, 181, 1.6f});
		CHECK_FALSE(vm.active(kids));
		CHECK(m.u32(anim + 4) == crying); // sleeping itself does not reset
		place({-63, 202, 0});
		CHECK(vm.active(kids));
		CHECK(m.u32(normal + 8) == m.u32(normal + 0x14));
		CHECK(m.u32(anim + 4) == m.u32(anim));
		CHECK(m.u32(standard + 0x24) == (m.u32(standard + 0x2C) | 0x800u));
		vm.think(kids);
		CHECK(m.u32(anim + 4) == crying);
		CHECK(m.u32(normal + 8) != m.u32(normal + 0x14));
		CHECK((m.u32(standard + 0x24) & 0x10000) != 0);
	}
}

TEST_CASE("real data: static objects carry their bounding-sphere centre (0x42AF70 culling)")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Jail_10");
	scene tree(files.memory, read_level_header(files));
	std::size_t with = 0, total = 0;
	for(const auto& placed : static_geometry(files.memory, tree))
	{
		total++;
		if(placed.object.bounding_centre) with++;
	}
	CHECK(total > 0);
	CHECK(with == total);
}

TEST_CASE("real data: cutscene skip matches normal hand-over state")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	std::string level;
	unsigned hand_over_bit = 0;
	SUBCASE("Jail_20 new-game cell") { level = "Jail_20"; hand_over_bit = 1089; }
	SUBCASE("Learn_10 --start intro") { level = "Learn_10"; hand_over_bit = 1091; }
	auto files = load_level_files(*data, level);
	auto header = read_level_header(files);
	REQUIRE(header.main_actor);
	const auto rayman = header.main_actor->address(), camera = header.placements.at(1).super_object.address();
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	auto placed = read_actors(files.memory, tree, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	struct result
	{
		int ticks = 0;
		std::vector<std::uint32_t> story, generated;
		std::vector<std::array<std::array<float, 4>, 3>> transforms;
		std::uint32_t behaviour = 0;
		std::string level_request;
	};
	auto replay = [&](bool skip) {
		game::live_memory m(files.memory);
		game::interpreter vm(m, rayman);
		game::register_handlers(vm);
		game::install_exe_reads(vm, *dir); // the anti-tamper checksums read the exe (card 202)
		game::register_dialog_handlers(vm);
		game::set_dialog_resolver(vm, files);
		vm.set_world(game::world_collision(static_collision(files.memory, tree, true), m));
		vm.set_animations(&bank);
		game::install_level_events(m, bank);
		vm.set_actors(actors);
		for(const auto& e : placed.actors)
			game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
		if(level == "Learn_10")
			for(auto bit : game::intro_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
		game::input keys(m, read_input_actions(files));
		game::cutscene_skip cutscene;
		cutscene.bind(vm, keys, files);
		result end;
		auto tick = [&] {
			++end.ticks;
			keys.step();
			game::step(vm, actors);
			vm.take_sounds();
		};
		while(end.ticks < 120 && !cutscene.available(vm)) tick();
		REQUIRE(cutscene.available(vm));
		const int locked_at = end.ticks;
		if(skip)
		{
			cutscene.press(100);
			CHECK(cutscene.prompting(100));
			CHECK_FALSE(cutscene.running());
			cutscene.press(200);
			REQUIRE(cutscene.running());
		}
		while(end.ticks < 7000 && (skip ? cutscene.running() : cutscene.available(vm)))
		{
			const int batch = skip ? game::cutscene_skip::ticks_per_batch : 1;
			for(int i = 0; i < batch && (!skip || cutscene.running()); ++i)
			{
				tick();
				cutscene.update(vm, false);
			}
		}
		CAPTURE(end.ticks);
		CHECK_GT(end.ticks - locked_at, game::cutscene_skip::ticks_per_batch);
		CHECK_LT(end.ticks, 7000);
		CHECK_FALSE(cutscene.available(vm));
		end.story = vm.story_words(actors);
		CHECK(game::story_has(end.story, hand_over_bit));
		end.level_request = vm.level_request;
		CHECK(end.level_request.empty());
		const auto mind = m.u32(m.u32(vm.actor_of(rayman) + 0xC));
		end.behaviour = m.u32(m.u32(mind + 4) + 8);
		// The anti-tamper check actor (its model's variables: 0x750 bytes, 15 of them; spawned every
		// few seconds and gone soon after, card 202) is left out: whether it happens to exist at
		// this tick is timing, not the scene. Its checks must pass in both runs: the pirate flag
		// (Fix actor 6's var63) stays clear.
		for(auto so : vm.generated().alive())
		{
			const auto model = m.u32(m.u32(m.u32(vm.actor_of(so) + 0xC)));
			const auto declaration = model ? m.u32(model + 8) : 0;
			const bool checker = declaration && m.u32(declaration + 8) == 0x750 && m.u8(declaration + 0xC) == 15;
			if(!checker) end.generated.push_back(so);
		}
		CHECK(vm.get_variable(tree.node(6).at.address(), 63).as_int() == 0);
		for(auto so : actors)
			if(auto pose = game::global_placement(m, so)) end.transforms.push_back(pose->m);
		REQUIRE(game::global_placement(m, rayman));
		REQUIRE(game::global_placement(m, camera));
		return end;
	};
	const auto watched = replay(false), skipped = replay(true);
	CHECK(skipped.ticks == watched.ticks);
	CHECK(skipped.story == watched.story);
	CHECK(skipped.behaviour == watched.behaviour);
	CHECK(skipped.level_request == watched.level_request);
	CHECK(skipped.generated == watched.generated);
	CHECK(skipped.transforms == watched.transforms);
}

TEST_CASE("real data: cutscene skip advances Murfy's page and leaves choice input to the player")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Learn_10");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	game::live_memory m(files.memory);
	const auto rayman = header.placements.at(0).super_object.address(), murfy = tree.node(42).at.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, [](int id) -> std::optional<std::string> {
		if(id == 0x11E) return "A page of tutorial text./e9:";
		return std::nullopt;
	});
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	game::input keys(m, read_input_actions(files));
	game::cutscene_skip cutscene;
	cutscene.bind(vm, keys, files);

	// Start where the tutorial has already taken control and begun showing its first page.
	const auto actor = vm.actor_of(murfy), mind = m.u32(m.u32(actor + 0xC));
	const auto normal = m.u32(mind + 4), behaviours = m.u32(m.u32(m.u32(mind)));
	const auto standard = m.u32(actor + 4);
	m.write<std::uint8_t>(standard + 0x29, 4);
	vm.set_variable(rayman, 16, game::value::integer(0));
	vm.set_variable(murfy, 0, game::value::integer(2));
	vm.set_variable(murfy, 34, game::value::integer(1));
	vm.set_variable(murfy, 32, game::value::integer(0));
	vm.set_variable(murfy, 40, game::value::vector(140, 870, 16));
	vm.change_behaviour(normal, behaviours + 3 * 12, false);
	REQUIRE(cutscene.available(vm));
	vm.think(murfy);
	REQUIRE(m.u32(normal + 8) == behaviours + 10 * 12);
	REQUIRE(game::dialog_page_state(vm, murfy) == game::dialog_page::ready);

	cutscene.press(100); cutscene.press(200);
	// A general confirm request from a dialog owner is unclassified and may select an answer.
	CHECK_FALSE(vm.on_input_condition(murfy, 45, keys.action(9)).has_value());
	CHECK_FALSE(cutscene.running());
	CHECK(vm.get_variable(murfy, 34).as_int() == 1);
	cutscene.press(300); cutscene.press(400);
	CHECK_FALSE(vm.on_input_condition(murfy, 45, keys.action(20)).has_value()); // original Enter skip
	CHECK(cutscene.running());
	vm.next_tick();
	vm.think(murfy);
	CHECK(vm.get_variable(murfy, 34).as_int() == 2);
}

TEST_CASE("real data: Jail_20 cell scene: the pirate carrying Globox wakes and walks in on cue")
{
	// The user's recording of the real game (2026-11-07): the combined actor (actor 5 there, node 7 here)
	// leaves behaviour 0 at once, changes state at 16.0 s and steps into the cell at 24.4 s,
	// reaching (709.071, 130.369). It switches itself off first (procedure_85(me), which must not
	// end the rule) and the director's cue 1301/1410 switches it back on (procedure 84 relinks it
	// into the active world) and sends it message 10.
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Jail_20");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::first_visit_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
	auto pirate = tree.node(7).at.address();
	for(int tick = 0; tick < 1240; ++tick)
		game::step(vm, actors);
	CHECK(vm.active(pirate));
	auto at = game::global_placement(m, pirate);
	REQUIRE(at);
	CHECK(at->m[0][3] == doctest::Approx(709.071f).epsilon(0.001));
	CHECK(at->m[1][3] == doctest::Approx(130.369f).epsilon(0.001));
	CHECK(at->uniform_scale() == doctest::Approx(1));

	// rec_jail20_3: Rayman settles at load, before the scene freezes mechanics;
	// handing back control does not cause another descent.
	auto settled = game::global_placement(m, rayman);
	REQUIRE(settled);
	CHECK(settled->m[2][3] == doctest::Approx(455.482f).epsilon(0.00001));
	for(int tick = 1240; tick < 5750; ++tick)
		game::step(vm, actors);
	auto handed_back = game::global_placement(m, rayman);
	REQUIRE(handed_back);
	CHECK(handed_back->m[2][3] == doctest::Approx(settled->m[2][3]).epsilon(0.000001));
	CHECK(vm.active(rayman));
	CHECK_FALSE((m.u32(rayman + 0x30) & 2) != 0);
	CHECK(handed_back->uniform_scale() == doctest::Approx(1));

	// 0x4061B0 clears activity, but leaves the actor in the active world's list.
	// The original renderer's 0x20 last-draw bit is absent in this headless VM.
	auto cell_globox = tree.node(14).at.address();
	auto standard = m.u32(vm.actor_of(cell_globox) + 4);
	CHECK((m.u8(standard + 0x29) & 0x0F) == 0x08);
	CHECK_FALSE(vm.active(cell_globox));
	CHECK_FALSE(vm.removed(cell_globox));
	CHECK(std::ranges::find(vm.run_order, cell_globox) != vm.run_order.end());

	// The visible gameplay Globox uses the combined actor's other AI model (3/12),
	// not the switched-off cutscene model (2/16). Its object bank contains Globox.
	CHECK(vm.active(pirate));
	CHECK_FALSE((m.u32(pirate + 0x30) & 2) != 0);
	auto drawable = read_actors(files.memory, tree, bank);
	auto body = std::ranges::find(drawable.actors, std::size_t(7), &actor_set::entry::node);
	REQUIRE(body != drawable.actors.end());
	bool globox_skin = false;
	for(const auto& mesh : body->meshes)
		if(mesh)
			for(const auto& element : drawable.meshes[*mesh].elements)
				if(element.material && element.material->texture)
					globox_skin |= element.material->texture->name.find("globo_peau") != std::string::npos;
	CHECK(globox_skin);
	auto live_state = m.u32(m.u32(vm.actor_of(pirate)) + 4);
	auto reference = m.u32(live_state + 4);
	body->animation = m.read<std::uint16_t>(reference + 0x18);
	body->world = *game::global_placement(m, pirate);
	CHECK(body->world.uniform_scale() == doctest::Approx(1));
	std::vector<posed_part> visible_parts;
	pose_actor(*body, bank, 76.5, visible_parts);
	CHECK(visible_parts.size() == 11);
}

TEST_CASE("real data: Ly_10 gains downhill speed on the first slippery face")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Ly_10");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	const auto rayman = header.main_actor->address();
	game::live_memory m(files.memory);
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree, true), m));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& entry : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(entry.node).at.address(), entry.world);
	for(auto bit : game::start_story_bits("Ly_10", false)) REQUIRE(vm.set_story_bit(actors, bit));
	game::apply_revisit_state(vm, tree, "Ly_10");
	game::input keys(m, read_input_actions(files));

	const auto base = m.u32(m.u32(vm.actor_of(rayman) + 8));
	const auto report = m.u32(base + 0x150);
	constexpr int first_tick = 388, last_tick = 422;
	double time_speed = 0, time_squared = 0;
	for(int tick = 0; tick <= last_tick; ++tick)
	{
		keys.set_key(0xC8, tick >= 336 && tick < 385);
		keys.step();
		game::step(vm, actors);
		if(tick < first_tick) continue;
		REQUIRE((m.u32(report + 4) & 1) != 0);
		REQUIRE(m.f32(report + 0x3C) == doctest::Approx(0.878f).epsilon(0.003f));
		// Fit speed projected onto the fall line of the recorded face.
		const double downhill = 0.270f * m.f32(base + 0x3C)
			- 0.836f * m.f32(base + 0x40) - 0.478f * m.f32(base + 0x44);
		const double time = (tick - (first_tick + last_tick) / 2) / 60.0;
		time_speed += time * downhill;
		time_squared += time * time;
	}
	// Retail was about 10 per mechanics second. Allow for the different approach
	// heading and contact approximation while catching the old 12.2 replay.
	CHECK(time_speed / time_squared == doctest::Approx(10).epsilon(0.10));
}

TEST_CASE("real data: Jail_20 walking into the chute cuts the camera and reaches the slide")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Jail_20");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	auto brains = read_brains(files.memory, tree);
	auto controller_brain = std::ranges::find(brains.actors, 23, &actor_brain::node);
	REQUIRE(controller_brain != brains.actors.end());
	const auto& behaviours = brains.model(*controller_brain).behaviours;
	const auto rayman = header.placements.at(0).super_object.address();
	const auto camera = tree.node(4).at.address();
	const auto grate = tree.node(19).at.address();
	const auto controller = tree.node(23).at.address();
	const auto placements = read_actors(files.memory, tree, bank);
	const auto triangles = static_collision(files.memory, tree, true);
	for(float x : { 709.3f, 709.6f })
	{
		CAPTURE(x);
		game::live_memory m(files.memory);
		game::interpreter vm(m, rayman);
		game::register_handlers(vm);
		game::register_dialog_handlers(vm);
		game::set_dialog_resolver(vm, files);
		vm.set_world(game::world_collision(triangles, m));
		vm.set_animations(&bank);
		game::install_level_events(m, bank);
		std::vector<std::uint32_t> actors;
		for(const auto& node : tree.nodes())
			if(node.type == super_object_type::actor) actors.push_back(node.at.address());
		vm.set_actors(actors);
		for(const auto& e : placements.actors)
			game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
		for(auto bit : game::first_visit_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
		game::input keys(m, read_input_actions(files));
		for(int tick = 0; tick < 5800; ++tick)
		{
			if(tick == 5000)
			{
				REQUIRE_FALSE(vm.removed(grate));
				// Aim the first shot along the line from the cell to the grate.
				game::write_transform(m, rayman, { 711.15f, 133.242f, 455.482f },
					{ -0.997755f, -0.06697f, 0, 0.06697f, -0.997755f, 0, 0, 0, 1 });
			}
			keys.set_key(0x39, tick >= 5002 && tick < 5010); // Space
			keys.step();
			game::step(vm, actors);
		}
		REQUIRE(vm.removed(grate));
		const auto normal = m.u32(m.u32(m.u32(vm.actor_of(controller) + 0xC)) + 4);
		REQUIRE(m.u32(normal + 8) == behaviours.at(1).at.address());
		// Seed the approach after the grate, facing into the opening with the camera behind Rayman.
		game::write_transform(m, rayman, { x, 142.5f, 455.4f }, { -1, 0, 0, 0, -1, 0, 0, 0, 1 });
		game::write_transform(m, camera, { 709.6f, 133.5f, 459 }, { -1, 0, 0, 0, -0.9486833f, 0.3162278f, 0, 0.3162278f, 0.9486833f });
		auto& motion = vm.camera_motion();
		motion.aim = motion.look_at = motion.off = { 709.6f, 142.5f, 456 };
		motion.previous_move = motion.previous_aim = {};
		motion.tracked_target = 0;
		motion.carry_angle = 0;
		bool requested = false, cut = false, entered = false;
		float previous_z = 455.4f;
		for(int tick = 0; tick < 150 && !entered; ++tick)
		{
			keys.set_key(0xC8, tick >= 2); // Up remains held through the cut.
			keys.step();
			game::step(vm, actors);
			const auto p = game::global_placement(m, rayman);
			const auto eye = game::global_placement(m, camera);
			REQUIRE(p);
			REQUIRE(eye);
			const float y = p->m[1][3], z = p->m[2][3];
			if(!requested && m.u32(normal + 8) == behaviours.at(2).at.address())
			{
				CHECK(y >= 144.35f);
				CHECK(y <= 144.85f);
				requested = true;
			}
			if(!cut && eye->m[0][3] > 718 && eye->m[1][3] > 148)
			{
				CHECK(requested);
				CHECK(y >= 144.53f);
				CHECK(y <= 145.1f);
				CHECK(z < previous_z);
				cut = true;
			}
			previous_z = z;
			entered = z < 450 && y > 144;
		}
		CHECK(requested);
		CHECK(cut);
		CHECK(entered);
	}
}

TEST_CASE("real data: Jail_20 chute Lums wake in the game camera view")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Jail_20");
	auto header = read_level_header(files); scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	const auto rayman = header.main_actor->address();
	const auto lum = tree.node(15).at.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm); game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree, true), m));
	vm.set_animations(&bank); game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::first_visit_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
	const auto standard = m.u32(vm.actor_of(lum) + 4);
	bool woke_outside_view = false, seen_by_camera = false;
	game::input keys(m, read_input_actions(files));
	for(int tick = 0; tick < 5200; ++tick)
	{
		if(tick == 5000)
		{
			game::write_transform(m, rayman, { 711.15f, 133.242f, 455.482f },
				{ -0.997755f, -0.06697f, 0, 0.06697f, -0.997755f, 0, 0, 0, 1 });
			vm.camera_motion().tracked_target = 0;
		}
		if(tick == 5100)
		{
			vm.camera_motion().tracked_target = 0;
			game::write_transform(m, rayman, { 709.85f, 143.36f, 455.38f },
				{ -0.98480775f, -0.17364818f, 0, 0.17364818f, -0.98480775f, 0, 0, 0, 1 });
		}
		keys.set_key(0x39, tick >= 5002 && tick < 5010);
		keys.set_key(0xC8, tick >= 5102);
		keys.step(); game::step(vm, actors);
		auto camera = game::global_placement(m, vm.camera_motion().super_object);
		auto position = game::global_placement(m, lum);
		if(camera && position)
		{
			// Same 0.9-radian perspective and camera axes as the playing draw pass.
			const auto sphere = m.u32(lum + 0x34);
			const auto center = position->apply({ m.f32(sphere), m.f32(sphere+4), m.f32(sphere+8) });
			float d[3], x = 0, y = 0, z = 0;
			for(int i = 0; i < 3; ++i) { d[i] = center[i] - camera->m[i][3]; x += d[i]*camera->m[i][0]; y -= d[i]*camera->m[i][1]; z += d[i]*camera->m[i][2]; }
			const float r = m.f32(sphere+12) * position->uniform_scale();
			const float v = std::tan(0.45f), h = v * (16.f/9.f);
			const bool visible = y >= 0.1f-r && std::abs(x) <= y*h+r*std::sqrt(1+h*h) && std::abs(z) <= y*v+r*std::sqrt(1+v*v);
			auto bits = m.u32(standard+0x24);
			if(vm.active(lum) && (bits & 0x1800) == 0x1800) woke_outside_view = true;
			if(vm.active(lum) && visible) seen_by_camera = true;
			m.write<std::uint32_t>(standard+0x24, visible ? bits & ~0x800u : bits | 0x800u);
		}
	}
	CHECK(woke_outside_view);
	CHECK(seen_by_camera);
	CHECK(vm.active(lum));
	const auto d = m.u32(vm.actor_of(lum));
	CHECK(m.read<std::uint16_t>(m.u32(m.u32(d+4)+4)+0x18) != 276);
}

TEST_CASE("real data: Jail_20 angled chute approaches slip over the lip instead of turning back")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Jail_20");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	const auto rayman = header.placements.at(0).super_object.address();
	const auto grate = tree.node(19).at.address();
	const auto camera = tree.node(4).at.address();
	const auto placements = read_actors(files.memory, tree, bank);
	const auto triangles = static_collision(files.memory, tree, true);
	struct approach { float x, y, yaw_deg; };
	// First: the F10 recording rec_20261124_230159 approach; second: run4's real-game line; then
	// two straighter lines and the full-speed run of F10 rec_20261203_223147 (lip at x 709.8).
	// Without 0x43FF20 edge-slip reporting (end flag 0x40 / +0x1FC), the camera cut stalls
	// Rayman on the lip and Up turns him into the corner wall and back out (-Y).
	for(const approach a : { approach{ 709.85f, 143.36f, 100.0f }, approach{ 710.35f, 143.40f, 95.0f }, approach{ 710.20f, 140.50f, 96.0f }, approach{ 709.95f, 142.50f, 94.0f }, approach{ 711.00f, 137.50f, 100.0f },
		// Card 106: the camera used to cut just before he slipped (the first two), or late (the others).
		approach{ 711.40f, 139.50f, 90.0f }, approach{ 710.60f, 141.50f, 80.0f }, approach{ 709.30f, 141.50f, 90.0f }, approach{ 711.20f, 142.50f, 90.0f } })
	{
		CAPTURE(a.x);
		CAPTURE(a.y);
		CAPTURE(a.yaw_deg);
		game::live_memory m(files.memory);
		game::interpreter vm(m, rayman);
		game::register_handlers(vm);
		game::register_dialog_handlers(vm);
		game::set_dialog_resolver(vm, files);
		vm.set_world(game::world_collision(triangles, m));
		vm.set_animations(&bank);
		game::install_level_events(m, bank);
		std::vector<std::uint32_t> actors;
		for(const auto& node : tree.nodes())
			if(node.type == super_object_type::actor) actors.push_back(node.at.address());
		vm.set_actors(actors);
		for(const auto& e : placements.actors)
			game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
		for(auto bit : game::first_visit_story_bits) REQUIRE(vm.set_story_bit(actors, bit));
		game::input keys(m, read_input_actions(files));
		const float rad = a.yaw_deg * 0.0174532924f;
		const float c = std::cos(rad), s = std::sin(rad);
		bool entered = false, cut_at_lip = false;
		for(int tick = 0; tick < 5250 && !entered; ++tick)
		{
			if(tick == 5000)
			{
				REQUIRE_FALSE(vm.removed(grate));
				game::write_transform(m, rayman, { 711.15f, 133.242f, 455.482f },
					{ -0.997755f, -0.06697f, 0, 0.06697f, -0.997755f, 0, 0, 0, 1 });
			}
			if(tick == 5100)
			{
				REQUIRE(vm.removed(grate));
				vm.camera_motion().tracked_target = 0;
				game::write_transform(m, rayman, { a.x, a.y, 455.38f },
					{ -s, c, 0, -c, -s, 0, 0, 0, 1 });
			}
			keys.set_key(0x39, tick >= 5002 && tick < 5010); // Space breaks the grate
			keys.set_key(0xC8, tick >= 5102);                // Up held continuously through the cut
			keys.step();
			game::step(vm, actors);
			if(tick >= 5102)
			{
				const auto p = game::global_placement(m, rayman);
				REQUIRE(p);
				// The chute view's camera stands at 719.5, 149.1, 458.4; Rayman is still at the lip.
				const auto eye = game::global_placement(m, camera);
				REQUIRE(eye);
				cut_at_lip |= eye->m[0][3] > 718.0f && p->m[2][3] > 454.0f;
				entered = p->m[2][3] < 450.0f && p->m[1][3] > 144.0f;
			}
		}
		CHECK(entered);
		CHECK(cut_at_lip);
	}
}

TEST_CASE("real data: direct Woods start carries its first clear to the Hall and unlocks Fairy Glade")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	std::vector<std::byte> general;
	std::array<std::uint8_t, 4> entry{};
	{
		auto woods = load_level_files(*data, "Learn_10");
		auto header = read_level_header(woods);
		scene tree(woods.memory, header);
		game::live_memory memory(woods.memory);
		REQUIRE(header.main_actor);
		game::interpreter vm(memory, header.main_actor->address());
		game::register_handlers(vm);
		std::vector<std::uint32_t> fix;
		for(const auto& p : header.placements) fix.push_back(p.super_object.address());
		const bool first_visit = game::start_as_new_game(woods.name);
		const auto bits = first_visit ? std::span<const std::uint32_t>(game::intro_story_bits)
			: game::start_story_bits(woods.name, false);
		for(auto bit : bits) REQUIRE(vm.set_story_bit(fix, bit));
		if(!first_visit) game::apply_revisit_state(vm, tree, woods.name);

		const auto controller = tree.node(6).at.address();
		const auto level_start = tree.node(4).at.address();
		const auto exit_director = tree.node(62).at.address();
		const auto scene_rayman = tree.node(45).at.address();
		vm.next_tick();
		vm.think(level_start);
		vm.think(exit_director);
		CHECK_FALSE(game::story_has(vm.story_words(fix), 1133));
		CHECK_FALSE(game::story_has(vm.story_words(fix), 961));
		CHECK(vm.get_variable(controller, 5).as_int() == 0);
		CHECK(vm.get_variable(controller, 43).as_int() == 5);
		REQUIRE_FALSE(vm.removed(exit_director));
		CHECK_FALSE(vm.removed(tree.node(53).at.address()));
		CHECK_FALSE(vm.removed(tree.node(70).at.address()));

		// Stand in for the player's collecting the five Lums and freeing both cages.
		for(auto bit : {840, 841, 1396, 1397, 1398, 1399, 1400})
			REQUIRE(vm.set_story_bit(fix, bit));

		// The gate scene sends mailbox 99. Run the installed script that commits the clear.
		for(int tick = 0; tick < 4; ++tick) { vm.next_tick(); vm.think(scene_rayman); }
		const auto standard = memory.u32(vm.actor_of(scene_rayman) + 4);
		memory.write<std::uint8_t>(standard + 0x22, 99);
		vm.next_tick();
		vm.think(scene_rayman);
		REQUIRE(vm.level_request == "mapmonde");
		CHECK(game::story_has(vm.story_words(fix), 1133));
		CHECK_FALSE(game::story_has(vm.story_words(fix), 961));
		entry = vm.menu_request;
		CHECK(entry[0] == 3);
		CHECK(entry[1] == 1);
		CHECK(vm.missing.empty());
		auto registry = read_save_registry(woods.memory, header, tree);
		general = game::capture_save_entries(memory, registry.general, registry.general_size);
	}
	auto files = load_level_files(*data, "Mapmonde");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	REQUIRE(header.main_actor);
	game::interpreter vm(m, header.main_actor->address());
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors, fix;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	for(const auto& p : header.placements) fix.push_back(p.super_object.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	auto registry = read_save_registry(files.memory, header, tree);
	game::apply_save_entries(vm, tree, registry.general, general, registry.general_size);
	game::initialize_hall_door_counts(vm, header, tree, "Mapmonde");
	vm.menu_request = entry;
	vm.save_folder.clear(); // isolated new session: no save prompt
	game::input keys(m, read_input_actions(files));
	auto selected = [&] { return vm.get_variable(vm.main_actor(), 5).word(); };
	auto fairy = vm.actor_of(tree.node(8).at.address());
	for(int tick = 0; tick < 2100 && vm.level_request.empty(); ++tick)
	{
		// Down: Woods -> Fairy Glade. Later try continuing beyond the locked next door.
		keys.set_key(0xD0, (tick >= 100 && tick < 200) || (tick >= 1100 && tick < 1150));
		keys.set_key(0x39, tick >= 600 && tick <= 900 && tick % 60 == 0);
		keys.set_key(0x1E, tick == 1250); // A enters the chosen door after the explanation.
		keys.step();
		game::step(vm, actors);
		// ortool's headless draw pass: a newly woken visible actor clears bit 12.
		for(auto so : actors)
			if(vm.active(so))
			{
				auto standard = m.u32(vm.actor_of(so) + 4);
				m.write<std::uint32_t>(standard + 0x24, m.u32(standard + 0x24) & ~0x800u);
			}
		// Loading a save puts the standing Rayman at a door after the camera has started following
		// him. His idle mechanics records nothing, so the camera must still look at him there, not
		// at his empty earlier spot (card 206). The Fairy Glade door is 12.7 units away.
		// The arrival text (node 90) shows the Woods' counts, not 0 before the door counted
		// them (user, 2026-11-28: 0/5 and 0/2 with a red swirl).
		if(tick == 10)
		{
			CHECK(vm.screen_text().at(16).text == "5;5");
			CHECK(vm.screen_text().at(17).text == "2;2");
		}
		if(tick == 20)
			if(auto glade = game::global_placement(m, tree.node(8).at.address()))
				game::teleport_actor(vm, vm.main_actor(), { glade->m[0][3], glade->m[1][3], glade->m[2][3] });
		if(tick == 95)
		{
			const auto placed = game::global_placement(m, vm.main_actor());
			REQUIRE(placed);
			const auto& look = vm.camera_motion().look_at;
			INFO("Rayman " << placed->m[0][3] << " " << placed->m[1][3] << ", camera looks at " << look[0] << " " << look[1]);
			CHECK(std::hypot(look[0] - placed->m[0][3], look[1] - placed->m[1][3]) < 2.0f);
		}
		if(tick == 500)
		{
			const auto woods_door = tree.node(7).at.address();
			auto door_var = [&](int index) { return vm.get_variable(woods_door, index).as_int(); };
			CHECK(door_var(12) == 5);
			CHECK(door_var(4) - door_var(3) + 1 == 5);
			CHECK(door_var(13) == 2);
			CHECK(door_var(6) - door_var(5) + 1 == 2);
			CHECK(selected() == fairy);
			CHECK(vm.get_variable(tree.node(77).at.address(), 22).as_int() == 1);
			CHECK(vm.get_variable(vm.main_actor(), 7).as_int() == 0); // tutorial holds input
			auto bits = vm.story_words(fix);
			CHECK(game::story_has(bits, 960));
			CHECK(game::story_has(bits, 961));
			CHECK_FALSE(game::story_has(bits, 962));
			CHECK_FALSE(game::story_has(bits, 989));
		}
		if(tick == 1200)
		{
			CHECK(selected() == fairy);
			CHECK(game::story_has(vm.story_words(fix), 989));
			CHECK(vm.get_variable(vm.main_actor(), 7).as_int() == 1);
		}
	}
	CHECK(vm.level_request == "Learn_30");
	CHECK(vm.missing.empty());
}

TEST_CASE("fast mechanics applies an imposed world speed once and retains it")
{
	game::live_memory m(three_super_objects());
	auto so = m.allocate(0x48), actor = m.allocate(0x38), transform = m.allocate(0x58);
	auto dynamics = m.allocate(4), base = m.allocate(0x1DC);
	m.write<std::uint32_t>(so, 2); m.write(so + 4, actor); m.write(so + 0x24, transform);
	m.write(actor + 8, dynamics); m.write(dynamics, base);
	affine turned;
	turned.m[0][0] = 0; turned.m[0][1] = -1; turned.m[1][0] = 1; turned.m[1][1] = 0;
	game::set_global_placement(m, so, turned);
	m.write<std::uint32_t>(base + 8, 0xE4000);
	m.write<std::uint32_t>(base + 0xC, 0x200);
	m.write(base + 0x24, vec3{ 12, 0, -9 });
	m.write<float>(base + 0x10, 30);
	game::world_collision world;
	game::move_actor(m, so, actor, 1000, world);
	CHECK(m.f32(transform + 4) == doctest::Approx(12));
	CHECK(m.f32(transform + 8) == doctest::Approx(0));
	CHECK(m.f32(transform + 12) == doctest::Approx(-9));
	CHECK((m.u32(base + 8) & 0xE0000) == 0);
	game::move_actor(m, so, actor, 1000, world);
	CHECK(m.f32(transform + 4) == doctest::Approx(24));
	CHECK(m.f32(transform + 12) == doctest::Approx(-18));
	CHECK((m.u32(base + 0x0C) & 0x01000000) != 0);
	m.write(base + 0x3C, vec3{});
	game::move_actor(m, so, actor, 1000, world);
	CHECK((m.u32(base + 0x0C) & 0x01000000) == 0);
}

TEST_CASE("real data: Bast_20 chute barrel follows Rayman while carried and launches on throw")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files); scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	const auto rayman = header.main_actor->address();
	const auto barrel = tree.node(13).at.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm); game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	vm.set_world(game::world_collision(static_collision(files.memory, tree, true), m));
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& entry : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(entry.node).at.address(), entry.world);
	for(auto bit : game::start_story_bits("Bast_20", false)) vm.set_story_bit(actors, bit);
	game::apply_revisit_state(vm, tree, "Bast_20");
	game::initialize_level_cage_counter(vm, header, "Bast_20");

	// Stand by the chute and face the barrel. Its script offers pickup on contact.
	const float yaw = -48 * 0.01745329f;
	const float fx = std::cos(yaw), fy = std::sin(yaw);
	game::write_transform(m, rayman, {145.15f, -36.14f, 3.018f}, {-fy, fx, 0, -fx, -fy, 0, 0, 0, 1});
	auto position = [&](std::uint32_t so) {
		const auto placement = game::global_placement(m, so); REQUIRE(placement);
		return vec3{placement->m[0][3], placement->m[1][3], placement->m[2][3]};
	};
	auto distance = [](const vec3& a, const vec3& b) {
		return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
	};

	game::input keys(m, read_input_actions(files));
	vec3 chute{}, walk_start{}, carried_at_end{};
	for(int tick = 0; tick < 200; ++tick)
	{
		keys.set_key(0xCD, tick >= 65 && tick < 146); // Right
		keys.set_key(0x39, tick >= 155 && tick < 163); // Space throws the held barrel
		keys.step();
		game::step(vm, actors);
		if(tick == 15) chute = position(barrel);
		if(tick == 64) walk_start = position(rayman);
		if(tick >= 60 && tick < 155)
		{
			CAPTURE(tick);
			// The carry cycle moves the hands from about 1.4 to 1.8 units from Rayman's origin.
			CHECK(distance(position(barrel), position(rayman)) < 1.9f);
		}
		if(tick == 154)
		{
			carried_at_end = position(barrel);
			CHECK(distance(position(rayman), walk_start) > 3.0f);
			CHECK(distance(carried_at_end, chute) > 3.0f);
		}
	}
	CHECK(distance(position(barrel), carried_at_end) > 5.0f);
	CHECK(position(barrel)[2] > carried_at_end[2] + 2.0f);
}

TEST_CASE("real data: Bast_20 respawned chute barrel clears the wall and settles on the floor (card #208)")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files); scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	const auto rayman = header.main_actor->address();
	const auto barrel = tree.node(13).at.address();
	const auto barrel_actor = m.u32(barrel + 4);
	game::interpreter vm(m, rayman);
	game::register_handlers(vm); game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	vm.set_world(game::world_collision(static_collision(files.memory, tree, true), m));
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& entry : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(entry.node).at.address(), entry.world);
	for(auto bit : game::start_story_bits("Bast_20", false)) vm.set_story_bit(actors, bit);
	game::apply_revisit_state(vm, tree, "Bast_20");
	game::initialize_level_cage_counter(vm, header, "Bast_20");

	const float yaw = -48 * 0.01745329f;
	const float fx = std::cos(yaw), fy = std::sin(yaw);
	game::write_transform(m, rayman, {145.15f, -36.14f, 3.018f}, {-fy, fx, 0, -fx, -fy, 0, 0, 0, 1});
	auto position = [&](std::uint32_t so) {
		const auto placement = game::global_placement(m, so); REQUIRE(placement);
		return vec3{placement->m[0][3], placement->m[1][3], placement->m[2][3]};
	};

	game::input keys(m, read_input_actions(files));
	vec3 initial_rest{};
	bool saw_respawn_behind_wall = false;
	for(int tick = 0; tick < 300; ++tick)
	{
		keys.set_key(0xCD, tick >= 65 && tick < 146); // Right
		keys.set_key(0x39, tick >= 155 && tick < 163); // Space throws the held barrel
		keys.step();
		game::step(vm, actors);
		const vec3 pos = position(barrel);
		if(tick == 15) initial_rest = pos;
		if(tick > 200 && pos[0] > 147.5f) saw_respawn_behind_wall = true;
	}
	REQUIRE(saw_respawn_behind_wall);
	const vec3 respawned_rest = position(barrel);
	// Must clear the x = 146.7 wall and land on the floor (z ~ 3.62), not hang at (146.54, -37.64, 5.14).
	CHECK(respawned_rest[0] > 143.0f);
	CHECK(respawned_rest[0] < 146.0f);
	CHECK(respawned_rest[1] == doctest::Approx(-37.6436f).epsilon(0.1));
	CHECK(respawned_rest[2] == doctest::Approx(initial_rest[2]).epsilon(0.1));
	const auto data_3d = m.u32(barrel_actor);
	const auto state_0 = m.u32(data_3d + 0);
	CHECK(m.u32(data_3d + 4) == state_0); // resting state 0 (04/01 +0x215C)
}

TEST_CASE("real data: Bast_20 gravity barrel sweeps its selected collision sphere")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	const auto* templates = files.memory.find({4, 1}); REQUIRE(templates);
	game::live_memory m(files.memory);
	game::generated_actors generated;
	const auto so = generated.create(m, templates->base + 0x1F04, 0, {0,0,4}, 0);
	REQUIRE(so);
	const auto actor = m.u32(so + 4), actor_data = m.u32(actor);
	m.write(actor_data + 4, templates->base + 0x228C);
	game::select_zone_groups(m, actor);
	game::reinstall_state_mechanics(m, actor);
	const auto base = m.u32(m.u32(actor + 8));
	CHECK((m.u32(base + 8) & 0x72) == 2); // simple resolver
	CHECK((m.u32(base + 0xC) & 6) == 2); // basic dynamics, not Rayman's full dynamics
	// Isolate the movement from AI, gravity, inertia and speed caps: keep the real state,
	// collision selection, sphere vertices and radius. No proprietary geometry in the test.
	m.write<std::uint32_t>(base + 8, 2 | 0xE4000);
	m.write<std::uint32_t>(base + 0xC, m.u32(base + 0xC) & ~0x80u);
	m.write(base + 0x24, vec3{ 0, 0, -12 });
	collision_triangle floor;
	floor.corners = { vec3{-10,-10,0}, vec3{10,-10,0}, vec3{0,10,0} };
	floor.normal = {0,0,1};
	game::move_actor(m, so, actor, 1000, game::world_collision({floor}));
	const auto transform = m.u32(so + 0x24), report = m.u32(base + 0x150);
	CHECK(m.f32(transform + 12) == doctest::Approx(0.6f).epsilon(0.001));
	REQUIRE(report);
	CHECK((m.u32(report + 4) & 1) != 0);
	CHECK(m.f32(base + 0x44) == doctest::Approx(0));
}

TEST_CASE("real data: recorded Bast_20 gravity barrels land and explode using their scripts")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data,"Bast_20");
	auto header = read_level_header(files); scene tree(files.memory,header);
	game::live_memory m(files.memory);
	const auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m,rayman); game::register_handlers(vm);
	vm.set_world(game::world_collision(static_collision(files.memory,tree)));
	std::vector<std::uint32_t> actors;
	for(const auto& n : tree.nodes()) if(n.type==super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors);
	const auto* templates=files.memory.find({4,1}); REQUIRE(templates);
	// Numeric positions from rec_20261115_132731, node=0 anim=297 at ticks 2350/2896.
	vec3 launch{68.67f,57.70f,-30.29f};
	SUBCASE("first throwing spot") {}
	SUBCASE("bottom-right throwing spot") {launch={54.54f,33.62f,-38.03f};}
	const auto so=vm.generated().create(m,templates->base+0x1F04,rayman,launch,0); REQUIRE(so);
	vm.set_variable(so,0,game::value::vector(40,62,-57));
	const auto actor=vm.actor_of(so), base=m.u32(m.u32(actor+8));
	bool grounded=false;
	int ticks=0;
	for(;ticks<230&&!vm.removed(so);++ticks)
	{
		vm.next_tick(); vm.think(so);
		if(vm.removed(so)) break;
		game::move_actor(m,so,actor,1000.0/60,vm.world(),&vm);
		grounded |= (m.u32(m.u32(base+0x150)+4)&1)!=0;
	}
	CHECK(grounded);
	CHECK(vm.removed(so)); // real behavior 1 consumed condition 27, before its 4 s expiry
	CHECK(ticks<230);
	CHECK(game::global_placement(m,so)->m[2][3]>-60);
}

TEST_CASE("real data: Bast_20 barrel aimed toward cave meets a wall")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files); scene tree(files.memory, header);
	game::live_memory m(files.memory);
	const auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman); game::register_handlers(vm);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	std::vector<std::uint32_t> actors;
	for(const auto& n : tree.nodes()) if(n.type == super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors);
	const auto* templates = files.memory.find({4, 1}); REQUIRE(templates);
	// Recorded throwing position; cave target is a diagnostic input, not a recorded throw.
	// With 0x437E60's remaining (1 - fraction) * slide step (flags & 0x80, tangent = 1.0),
	// the barrel slides down the vertical cave wall under gravity instead of freezing at contact.
	const auto so = vm.generated().create(m, templates->base + 0x1F04, rayman, {54.54f, 33.62f, -38.03f}, 0);
	REQUIRE(so);
	vm.set_variable(so, 0, game::value::vector(82.4f, 76.6f, -51.8f));
	const auto actor = vm.actor_of(so), base = m.u32(m.u32(actor + 8));
	for(int tick = 0; tick <= 60; ++tick)
	{
		vm.next_tick(); vm.think(so); REQUIRE_FALSE(vm.removed(so));
		game::move_actor(m, so, actor, 1000.0 / 60, vm.world(), &vm);
	}
	const auto p = game::global_placement(m, so); REQUIRE(p);
	CHECK(p->m[0][3] == doctest::Approx(70.8038f).epsilon(0.0001));
	CHECK(p->m[1][3] == doctest::Approx(58.5531f).epsilon(0.0001));
	CHECK(p->m[2][3] == doctest::Approx(-37.4063f).epsilon(0.0001));
	CHECK((m.u32(m.u32(base + 0x150) + 4) & 4) != 0); // wall report, 0x43F940
}

TEST_CASE("script impact casts include water and pass-through materials with world displacement")
{
	handler_fixture f;
	collision_triangle floor;
	floor.corners = {vec3{-10,-10,1},vec3{10,-10,1},vec3{0,10,1}};
	floor.normal={0,0,1};
	SUBCASE("water") {floor.flags=surface::water;}
	SUBCASE("0x8000") {floor.flags=surface::skip;}
	SUBCASE("plain") {}
	f.vm.set_world(game::world_collision({floor}));
	const auto from=game::value::vector(0,0,5), down=game::value::vector(0,0,-100);
	auto point=f.function(198,{from,down,f.integer(2)});
	CHECK(point.words==game::value::vector(0,0,1).words);
	CHECK(f.function(199,{from,down,f.integer(2)}).words==game::value::vector(0,0,1).words);
	CHECK(f.function(198,{from,game::value::vector(0,0,-2),f.integer(2)}).words==game::value::vector(0,0,0).words);
	CHECK(f.function(198,{game::value::vector(0,0,-5),game::value::vector(0,0,100),f.integer(2)}).words==game::value::vector(0,0,0).words);
	CHECK(f.function(198,{from,down,f.integer(1)}).words==game::value::vector(0,0,0).words);
}

TEST_CASE("real data: Bast_20 fast projectile explodes at its scripted thin-surface impact")
{
	auto dir=real_game_dir(); if(!dir) return;
	auto data=game_data::locate(*dir); REQUIRE(data);
	auto files=load_level_files(*data,"Bast_20");
	auto header=read_level_header(files);
	game::live_memory m(files.memory);
	const auto rayman=header.placements.at(0).super_object.address();
	game::interpreter vm(m,rayman); game::register_handlers(vm);
	game::write_transform(m,rayman,{100,100,100},{1,0,0,0,1,0,0,0,1});
	collision_triangle floor;
	floor.corners={vec3{-10,-10,1},vec3{10,-10,1},vec3{0,10,1}}; floor.normal={0,0,1};
	SUBCASE("water") {floor.flags=surface::water;}
	SUBCASE("pass-through floor") {floor.flags=surface::skip;}
	SUBCASE("thin wall")
	{
		floor.corners={vec3{3,-10,-5},vec3{3,0,15},vec3{3,10,-5}};
		floor.normal={-1,0,0}; floor.flags=surface::skip;
	}
	vm.set_world(game::world_collision({floor}));
	const auto* templates=files.memory.find({4,1}); REQUIRE(templates);
	const auto so=vm.generated().create(m,templates->base+0x8B0,rayman,{0,0,5},0); REQUIRE(so);
	vm.set_variable(so,0,game::value::integer(3));
	vm.set_variable(so,1,game::value::of(game::value_type::actor,vm.actor_of(rayman)));
	const bool wall=floor.normal[0]!=0;
	vm.set_variable(so,2,wall ? game::value::vector(15,0,0) : game::value::vector(0,0,-15));
	vm.think(so);
	const auto impact=vm.get_variable(so,3);
	CHECK(impact.words==(wall ? game::value::vector(3,0,5) : game::value::vector(0,0,1)).words);
	const auto actor=vm.actor_of(so), base=m.u32(m.u32(actor+8)), transform=m.u32(so+0x24);
	CHECK((m.u32(base+8)&2)==0);
	CHECK((m.u32(base+12)&0x200)!=0);
	// Even a manually supplied gravity cannot curve the executable's fast-mechanics path.
	m.write<float>(base+0x10,30);
	for(int tick=0;tick<30&&!vm.removed(so);++tick){game::move_actor(m,so,actor,1000.0/60,vm.world(),&vm); vm.next_tick(); vm.think(so);}
	CHECK(vm.removed(so));
	if(wall) { CHECK(m.f32(transform+4)>2); CHECK(m.f32(transform+4)<=3); CHECK(m.f32(transform+12)==doctest::Approx(5)); }
	else { CHECK(m.f32(transform+12)>=1); CHECK(m.f32(transform+12)<2); }
}

TEST_CASE("script casts honor receiver eligibility, actor mode and scenery object ignore bits")
{
	handler_fixture f;
	auto& m=f.m;
	auto so=m.allocate(0x48), actor=m.allocate(0x38), standard=m.allocate(0x34), transform=m.allocate(0x58);
	m.write<std::uint32_t>(so,2); m.write(so+4,actor); m.write(so+0x24,transform);
	m.write(actor+4,standard); m.write(standard+0xC,so);
	game::set_global_placement(m,so,affine{});
	m.write<std::uint32_t>(standard+0x24,0x10); m.write<std::uint8_t>(standard+0x29,4);
	auto set=m.allocate(0x48), head=m.allocate(12), node=m.allocate(8), zone=m.allocate(0x30);
	auto vertices=m.allocate(36), kinds=m.allocate(2), elements=m.allocate(4), element=m.allocate(0x14), indices=m.allocate(6);
	m.write(actor+0x14,set); m.write(set+0xC,head); m.write(head,node); m.write(node+4,zone);
	m.write<std::uint32_t>(set+0x3C,1);
	m.write(zone,vertices); m.write(zone+0x10,kinds); m.write(zone+0x14,elements);
	m.write<std::uint16_t>(zone+0x2C,3); m.write<std::uint16_t>(zone+0x2E,1);
	m.write<std::uint16_t>(kinds,1); m.write(elements,element);
	m.write<std::uint16_t>(element+4,1); m.write(element+8,indices);
	const vec3 corners[]={ {-5,-5,2},{5,-5,2},{0,5,2} };
	for(std::uint32_t i=0;i<3;i++){m.write(vertices+i*12,corners[i]);m.write<std::uint16_t>(indices+i*2,std::uint16_t(i));}
	f.vm.set_actors({f.so,so});
	collision_triangle floor; floor.corners={vec3{-5,-5,0},vec3{5,-5,0},vec3{0,5,0}}; floor.normal={0,0,1};
	const auto owner=m.allocate(0x48); floor.node=owner;
	f.vm.set_world(game::world_collision({floor}));
	const auto start=game::value::vector(0,0,5), down=game::value::vector(0,0,-100);
	auto cast=[&](int mode){return f.function(198,{start,down,f.integer(mode)});};
	CHECK(cast(0).words==game::value::vector(0,0,0).words);
	CHECK(cast(1).words==game::value::vector(0,0,2).words);
	CHECK(cast(2).words==game::value::vector(0,0,2).words);
	m.write<std::uint32_t>(standard+0x24,0);
	CHECK(cast(1).words==game::value::vector(0,0,0).words);
	m.write<std::uint32_t>(standard+0x24,0x10); m.write<std::uint8_t>(standard+0x29,0);
	CHECK(cast(1).words==game::value::vector(0,0,0).words);
	floor.object_flags = 0x40;
	// Move the floor off zero so its hit point differs from the no-hit sentinel.
	for(auto& v:floor.corners) v[2]=1;
	f.vm.set_world(game::world_collision({floor}));
	CHECK(cast(0).words==game::value::vector(0,0,0).words);
	f.procedure(82,{});
	CHECK(cast(0).words==game::value::vector(0,0,1).words);
	CHECK(cast(0).words==game::value::vector(0,0,0).words); // restored default ignore mask
}

TEST_CASE("real data: bottom-right pirate shot casts through the back of the launch wall to the floor")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files); scene tree(files.memory, header);
	game::live_memory m(files.memory);
	const auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman); game::register_handlers(vm);
	game::write_transform(m, rayman, {100,100,100}, {1,0,0,0,1,0,0,0,1});
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	const auto* templates = files.memory.find({4,1}); REQUIRE(templates);
	// Launch sampled from tick 2895 of rec_20261115_132731; aim at the arena floor.
	const vec3 launch{54.58f,33.50f,-38.57f}, goal{40,62,-57};
	float length = 0;
	for(int i = 0; i < 3; i++) length += (goal[i]-launch[i])*(goal[i]-launch[i]);
	vec3 velocity;
	for(int i = 0; i < 3; i++) velocity[i] = 15*(goal[i]-launch[i])/std::sqrt(length);
	const auto so = vm.generated().create(m, templates->base+0x8B0, rayman, launch, 0); REQUIRE(so);
	vm.set_variable(so,0,game::value::integer(3));
	vm.set_variable(so,1,game::value::of(game::value_type::actor,vm.actor_of(rayman)));
	vm.set_variable(so,2,game::value::vector(velocity[0],velocity[1],velocity[2]));
	vm.think(so);
	const auto impact = vm.get_variable(so,3);
	CHECK(impact.component(0) == doctest::Approx(39.59478f).epsilon(0.0001));
	CHECK(impact.component(1) == doctest::Approx(62.79209f).epsilon(0.0001));
	CHECK(impact.component(2) == doctest::Approx(-57.51222f).epsilon(0.0001));
	// The old two-sided query selected (52.762,37.053,-40.868), an outward-facing
	// wall near the launch point, instead of the front-facing floor farther along.
	const auto actor = vm.actor_of(so), transform = m.u32(so+0x24);
	for(int tick = 0; tick < 220 && !vm.removed(so); tick++)
	{
		game::move_actor(m,so,actor,1000.0/60,vm.world(),&vm);
		vm.next_tick(); vm.think(so);
	}
	CHECK(vm.removed(so));
	float distance2 = 0;
	for(std::uint32_t i = 0; i < 3; i++)
	{
		float d = m.f32(transform+4+i*4)-impact.component(i);
		distance2 += d*d;
	}
	CHECK(distance2 < 1);
}


TEST_CASE("real data: Learn_31 climbable tree reports its wall material and holds Rayman")
{
	auto dir = real_game_dir(); if(!dir) return;
	bool overhang = false;
	int sideways = 0;
	SUBCASE("tree base") {}
	SUBCASE("recorded sideways vine overhang") { overhang = true; }
	SUBCASE("recorded sideways vine bend toward increasing X") { overhang = true; sideways = 1; }
	SUBCASE("recorded sideways vine bend toward decreasing X") { overhang = true; sideways = -1; }
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Learn_31");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	auto rayman = tree.node(75).at.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::start_story_bits("Learn_31", false)) vm.set_story_bit(actors, bit);
	game::apply_revisit_state(vm, tree, "Learn_31");
	game::input keys(m, read_input_actions(files));
	bool entered = false;
	float entry_height = 0, high = -1e6f;
	for(int tick = 0; tick < (sideways ? 326 : 300); ++tick)
	{
		if(tick == 150)
		{
			if(sideways)
				game::write_transform(m, rayman, {-158.05f, 475.134f, 21.332f}, {0.7986355f, -0.6018150f, 0, 0.6018150f, 0.7986355f, 0, 0, 0, 1});
			else if(overhang)
				game::write_transform(m, rayman, {-157.69f, 474.95f, 21.45f}, {0.8660254f, -0.5f, 0, 0.5f, 0.8660254f, 0, 0, 0, 1});
			else
				game::write_transform(m, rayman, {-205, 376, 35}, {0, 1, 0, -1, 0, 0, 0, 0, 1});
			vm.camera_motion().tracked_target = 0;
		}
		keys.set_key(0xC8, tick >= (overhang ? 155 : 100) && tick < (sideways ? 186 : 290));
		keys.set_key(0xCB, sideways > 0 && tick >= 188);
		keys.set_key(0xCD, sideways < 0 && tick >= 188);
		keys.step(); game::step(vm, actors);
		if(tick < 150) continue;
		const bool attached = vm.get_variable(rayman, 9).as_int() == 22;
		// Toward decreasing X he holds on past the bend and lets go only at the vines' end,
		// beyond x -165 (the exe's hold leaves the bark beside the vine out, 2026-11-23).
		if(sideways && tick >= 185 && !attached)
		{
			auto at = game::global_placement(m, rayman); REQUIRE(at);
			REQUIRE(sideways < 0);
			REQUIRE(at->m[0][3] < -165.0f);
			break;
		}
		if(attached)
		{
			auto pose = game::global_placement(m, rayman); REQUIRE(pose);
			// 0x4394A0/0x436E40: the wall rotation must not compound scale.
			auto transform = m.u32(rayman + 0x24);
			for(std::uint32_t axis = 0; axis < 3; ++axis)
			{
				float rotation2 = 0, scaled2 = 0;
				for(std::uint32_t component = 0; component < 3; ++component)
				{
					float rotation = m.f32(transform + 0x10 + axis * 12 + component * 4);
					float scaled = m.f32(transform + 0x34 + axis * 12 + component * 4);
					rotation2 += rotation * rotation;
					scaled2 += scaled * scaled;
				}
				CHECK(scaled2 == doctest::Approx(rotation2).epsilon(0.001));
			}
			if(!entered) { entered = true; entry_height = pose->m[2][3]; }
			high = std::max(high, pose->m[2][3]);
		}
	}
	CHECK(entered);
	CHECK(high > entry_height + (sideways > 0 ? 1.0f : sideways < 0 ? 1.5f : overhang ? 3.0f : 0.1f));
	if(sideways)
	{
		auto pose = game::global_placement(m, rayman); REQUIRE(pose);
		if(sideways > 0)
			CHECK(pose->m[0][3] > -150.0f);
		else // the upper band's 0x8040 lip (z 28 to 29.5) stops his body sphere's top, as at the
			// vine gap below (0x43A260 blockers): he stays on, under it
			CHECK(pose->m[0][3] < -162.0f);
	}
}

TEST_CASE("real data: Learn_31 vines hold Rayman only where they are (gap, tree bottom)")
{
	auto dir = real_game_dir(); if(!dir) return;
	// gap: climbing up the lower band under the gap, the band above's 0x8040 underside stops his body
	// sphere's top 1.8 over his feet and he slides along under it, as the real game (r2live,
	// 2026-11-23: z 15.42 when he passed x -160.7); ours used to climb through to z 23. bottom: climbing down the tree onto the platform at z 62.5 lets go (end flag
	// 0x10000 with ground contact, then walking; the real game stood at z 62.48).
	bool bottom = false;
	SUBCASE("gap") {}
	SUBCASE("tree bottom") { bottom = true; }
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Learn_31");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	auto rayman = tree.node(75).at.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::start_story_bits("Learn_31", false)) vm.set_story_bit(actors, bit);
	game::apply_revisit_state(vm, tree, "Learn_31");
	game::input keys(m, read_input_actions(files));
	bool attached_once = false, attached_end = false;
	float high = -1e6f, at_x = 0, let_go = 0;
	for(int tick = 0; tick < 420; ++tick)
	{
		if(tick == 150)
		{
			if(bottom)
				game::write_transform(m, rayman, {-204.87f, 378.33f, 64.6f}, {-0.0860f, 0.9963f, 0, -0.9963f, -0.0860f, 0, 0, 0, 1});
			else
				game::write_transform(m, rayman, {-157.24f, 474.74f, 13.0f}, {0.7916f, -0.6110f, 0, 0.6110f, 0.7916f, 0, 0, 0, 1});
			vm.camera_motion().tracked_target = 0;
		}
		keys.set_key(0xC8, !bottom && tick >= 155);
		keys.set_key(0xD0, bottom && tick >= 175 && !let_go);
		keys.step(); game::step(vm, actors);
		if(tick < 150) continue;
		const bool attached = vm.get_variable(rayman, 9).as_int() == 22;
		auto pose = game::global_placement(m, rayman); REQUIRE(pose);
		if(attached_end && !attached && !let_go) let_go = pose->m[2][3];
		attached_once |= attached;
		attached_end = attached;
		if(attached) high = std::max(high, pose->m[2][3]);
		if(!at_x && pose->m[0][3] < -160.7f) at_x = pose->m[2][3];
	}
	REQUIRE(attached_once);
	if(bottom)
	{
		CHECK_FALSE(attached_end);
		CHECK(let_go == doctest::Approx(62.48f).epsilon(0.002));
	}
	else
	{
		CHECK(attached_end);
		CHECK(at_x == doctest::Approx(15.42f).epsilon(0.01));
		CHECK(high < 16.5f);
	}
}

TEST_CASE("real data: Bast_20 enables the lower web and Rayman climbs the whole shaft")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files); scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	auto rayman = header.main_actor->address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm); game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree, true), m));
	vm.set_animations(&bank); game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(std::size_t i = 0; i < tree.nodes().size(); ++i)
	{
		// Skip the shaft's falling barrel spawners/barrels (36, 37, 38, 42) so this test exercises
		// the web climb itself; before card 223, hits on the web failed to knock Rayman off.
		if(i == 36 || i == 37 || i == 38 || i == 42) continue;
		const auto& node = tree.nodes()[i];
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	}
	vm.set_actors(actors);
	for(const auto& entry : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(entry.node).at.address(), entry.world);
	for(auto bit : game::start_story_bits("Bast_20", true)) vm.set_story_bit(actors, bit);
	const auto web = tree.node(190).at.address();
	auto probe_web = [&] { return vm.world().first_hit({60, -38, -77}, {60, -42, -77}, 0x40, true); };
	REQUIRE((m.u32(web + 0x30) & 1) != 0);
	CHECK_FALSE(probe_web());
	game::input keys(m, read_input_actions(files));
	bool held_lower = false, held_upper = false;
	float top = -1e6f;
	for(int tick = 0; tick <= 1800; ++tick)
	{
		if(tick == 960)
		{
			REQUIRE((m.u32(web + 0x30) & 1) == 0); // controller 113 ran procedure 311
			REQUIRE(probe_web());
			for(std::size_t n : { 36u, 37u, 38u, 42u })
				vm.remove(tree.node(n).at.address());
			game::write_transform(m, rayman, {60, -38.5f, -79.4f}, {1, 0, 0, 0, 1, 0, 0, 0, 1});
			vm.camera_motion().tracked_target = 0;
		}
		keys.set_key(0x1C, (tick >= 80 && tick < 90) || (tick >= 200 && tick < 210) || (tick >= 480 && tick < 490));
		keys.set_key(0xC8, tick >= 965);
		keys.set_key(0x1E, tick >= 969 && tick < 994);
		keys.set_key(0xCD, tick >= 1045 && tick < 1180);
		keys.step(); game::step(vm, actors);
		if(tick >= 965 && vm.get_variable(rayman, 9).as_int() == 22)
		{
			const auto pose = game::global_placement(m, rayman); REQUIRE(pose);
			held_lower |= pose->m[2][3] < -68.0f;
			held_upper |= pose->m[2][3] > -50.0f;
		}
		if(held_upper)
			if(const auto pose = game::global_placement(m, rayman)) top = std::max(top, pose->m[2][3]);
	}
	CHECK(held_lower);
	CHECK(held_upper);
	// He stepped off onto the upper platform (held Up then walks him on and off its far edge,
	// so where he is at the last tick says nothing).
	CHECK(top > -4.0f);
}

TEST_CASE("real data: Bast_20 tunnel Lums take their first look from afar (card 149)")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files); scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	bool first_look = true;
	SUBCASE("our first-look step") {}
	SUBCASE("the game's rule (OPENRAYMAN_FIRST_LOOK=0)") { first_look = false; }
	game::live_memory m(files.memory);
	auto rayman = header.main_actor->address();
	game::interpreter vm(m, rayman);
	vm.first_look = first_look;
	game::register_handlers(vm); game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree, true), m));
	vm.set_animations(&bank); game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& entry : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(entry.node).at.address(), entry.world);
	for(auto bit : game::start_story_bits("Bast_20", true)) vm.set_story_bit(actors, bit);
	game::input keys(m, read_input_actions(files));
	for(int tick = 0; tick < 640; ++tick)
	{
		if(tick == 600) // the tunnel entrance, 28+ units from the nearest of them
		{
			game::write_transform(m, rayman, {48.7f, 52.4f, -77.5f}, {1, 0, 0, 0, 1, 0, 0, 0, 1});
			vm.camera_motion().tracked_target = 0;
		}
		keys.set_key(0x1C, (tick >= 80 && tick < 90) || (tick >= 200 && tick < 210) || (tick >= 480 && tick < 490));
		keys.step(); game::step(vm, actors);
		// Headless equivalent of the viewer's visibility pass (all in view), as in ortool run.
		for(auto so : actors) if(vm.active(so))
		{
			auto standard = m.u32(vm.actor_of(so) + 4);
			m.write<std::uint32_t>(standard + 0x24, m.u32(standard + 0x24) & ~0x800u);
		}
	}
	for(unsigned node : { 55u, 57u, 58u, 59u, 60u })
	{
		auto so = tree.node(node).at.address();
		CHECK_FALSE(vm.removed(so)); // not collected from afar
		auto data_3d = m.u32(vm.actor_of(so));
		auto state = m.u32(data_3d + 4);
		// State 2 of the Lum family plays animation 278 (the real look); the saved state 0 plays 276.
		auto animation = m.read<std::uint16_t>(m.u32(state + 4) + 0x18);
		CHECK(animation == (first_look ? 278 : 276));
	}
}

TEST_CASE("real data: Bast_20 recorded barrel approaches the cave from a different collision sector")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files); scene tree(files.memory, header);
	game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman); game::register_handlers(vm);
	std::vector<std::uint32_t> actors;
	for(const auto& n : tree.nodes()) if(n.type == super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors); vm.update_activation(actors);
	const auto* templates = files.memory.find({4, 1}); REQUIRE(templates);
	// Recorded tick 1205, not the original launch position.
	auto barrel = vm.generated().create(m, templates->base + 0x1F04, rayman, {80.56f, 71.22f, -42.13f}, 0);
	REQUIRE(barrel); vm.update_activation(actors);
	const auto sectors = vm.collision_sectors(barrel);
	const auto triangles = static_collision(files.memory, tree);
	const auto roof = std::ranges::find_if(triangles, [](const auto& t) {
		return t.node == 205 && t.normal[2] < -0.9f && t.corners[0][2] > -46 && t.corners[0][2] < -40;
	});
	REQUIRE(roof != triangles.end());
	CHECK(roof->flags == 0);
	CHECK(roof->normal[2] == doctest::Approx(-0.984f).epsilon(0.01));
	CHECK(std::ranges::find(sectors, roof->sector) == sectors.end()); // 0x494610 collision neighbours
}

TEST_CASE("script global setters retain values and paired getters")
{
	handler_fixture f;
	f.procedure(152, {f.integer(-1)});
	CHECK(f.vm.script_volume[1] == 127);
	f.procedure(153, {f.integer(42)});
	CHECK(f.function(257).as_int() == 42);
	f.procedure(357, {f.integer(150)});
	CHECK(f.function(263).as_int() == 100);
	f.procedure(357, {f.integer(-1)});
	CHECK(f.function(263).as_int() == 0);
	f.procedure(502, {f.integer(257)});
	f.procedure(513, {f.integer(258)});
	CHECK(f.vm.scripted_camera == 1);
	CHECK(f.vm.random_level_choice == 2);
	f.procedure(296, {f.integer(3)});
	CHECK(f.vm.stationary_speed == 3.0f);
}

TEST_CASE("batch 23 state, camera and display readers")
{
	handler_fixture f;
	f.m.write<std::uint8_t>(f.data + 0x104, 7); f.procedure(342, {f.integer(7)});
	CHECK(f.m.u8(f.data + 0x103) == 7); CHECK(f.m.u8(f.data + 0x104) == 0);
	f.m.write<std::uint8_t>(f.data + 0x104, 0xff); f.procedure(342, {f.integer(0)});
	CHECK(f.m.u8(f.data + 0x104) == 0xff);
	auto action = f.m.allocate(0x18); f.m.write<float>(action + 0x10, -71.9f);
	CHECK(f.function(64, {f.integer(action)}).as_int() == -71);
	f.vm.movement.analog_actions[0] = action; f.procedure(437, {});
	CHECK(f.vm.movement.analog_window[0] == -71);
	auto cam = f.m.allocate(0x180); f.m.write(f.actor + 0x10, cam);
	for(unsigned i = 0; i < 4; ++i) { auto b = f.m.allocate(0x7c); f.m.write(cam + i * 4, b); f.m.write<float>(b + 0x18, float(i + 1)); f.m.write<float>(b + 0x30, float(10 + i)); }
	CHECK(f.function(286, {f.integer(-1)}).as_float() == 1);
	f.m.write<std::uint8_t>(cam + 0x74, 1); CHECK(f.function(292, {f.integer(1)}).as_float() == 13);
	auto block = f.m.u32(cam + 12); f.m.write<std::uint16_t>(block + 0x72, 0x2000);
	CHECK(f.condition(146, {f.integer(1)})); CHECK_FALSE(f.condition(146, {f.integer(-1)}));
	CHECK(f.function(260).as_int() == 3); f.vm.display_available[1] = 1; f.vm.display_mode_ids[1] = 42; f.vm.display_current_mode = 42;
	CHECK(f.function(260).as_int() == 1); CHECK(f.function(262, {f.integer(1)}).as_int() == 1);
	f.procedure(356, {f.integer(0)}); CHECK(f.vm.display_pending_mode == 0);
	CHECK(f.function(261).as_int() == 1); CHECK(f.vm.display_save_requested);
	auto state = f.m.allocate(0x30), forbidden = f.m.allocate(8); f.m.write(f.data + 0x88, state);
	f.m.write(state + 0x14, forbidden); f.m.write<std::uint32_t>(state + 0x1c, 1); f.m.write<std::uint32_t>(forbidden + 4, 123);
	CHECK_FALSE(f.condition(71, {f.integer(123)})); CHECK(f.condition(71, {f.integer(124)}));
	f.m.write<std::uint8_t>(state + 0x2a, 1); CHECK_FALSE(f.condition(71, {f.integer(124)}));
}

TEST_CASE("batch 23 frame invalidation and part transforms")
{
	handler_fixture f;
	auto child = f.m.allocate(0x48); f.m.write(f.so + 8, child);
	f.m.write(f.standard + 0x18, f.vm.frame_number()); f.m.write<std::uint32_t>(f.so + 0x28, 7);
	f.m.write<std::uint32_t>(child + 0x28, 0xffffffffu); f.procedure(91, {f.me()});
	CHECK(f.m.u32(f.standard + 0x18) == 0xffffffffu);
	CHECK(f.m.u32(f.so + 0x28) == 0xfffffffeu); CHECK(f.m.u32(child + 0x28) == 0xffffffffu);
	auto table = f.m.allocate(40), part = f.m.allocate(0x48), transform = f.m.allocate(0x58);
	f.m.write(f.data + 0x90, table); f.m.write(table + 20, part); f.m.write(part + 0x24, transform);
	f.m.write<std::uint32_t>(transform, 1); f.m.write<float>(transform + 4, 10);
	f.procedure(219, {game::value::vector(2, 3, 4), f.integer(1), f.integer(1)});
	CHECK(f.m.f32(transform + 4) == 12); CHECK(f.m.f32(transform + 8) == 3);
	f.procedure(219, {game::value::vector(1, 1, 1), f.integer(1), f.integer(0)});
	CHECK(f.m.f32(transform + 4) == 13); CHECK(f.m.f32(transform + 8) == 4);
	f.procedure(231, {f.integer(1), game::value::vector(2, 3, 4)});
	CHECK(f.m.u32(transform) == 4); CHECK(f.m.f32(transform + 0x34) == 2);
	CHECK(f.m.f32(transform + 0x44) == 3); CHECK(f.m.f32(transform + 0x54) == 4);
}

TEST_CASE("batch four wave, sound and integer handlers")
{
 handler_fixture f;
 f.procedure(59, {f.integer(-2), f.integer(3), f.integer(65535)});
 CHECK(f.vm.wave_speed[0] == -2); CHECK(f.vm.wave_speed[2] == -1);
 f.procedure(60, {f.integer(1), f.integer(2), f.integer(3)});
 f.procedure(61, {f.integer(4), f.integer(5), f.integer(6)});
 CHECK(f.vm.line_wave_scale[1] == 2); CHECK(f.vm.line_wave_offset[2] == 6);
 CHECK(f.function(275, {f.integer(5), f.integer(3)}).as_int() == 6);
 CHECK(f.function(277, {f.integer(5), f.integer(3)}).as_int() == 7);
 f.procedure(424, {f.integer(42)}); REQUIRE(f.vm.sound_channel_0_factor); CHECK(*f.vm.sound_channel_0_factor == 42);
 f.procedure(424, {f.integer(127)}); CHECK_FALSE(f.vm.sound_channel_0_factor);
 f.procedure(355, {});
}

TEST_CASE("part transparency uses target flags and channel entry")
{
 handler_fixture f;
 auto data = f.m.u32(f.actor); auto table = f.m.allocate(40); auto part = f.m.allocate(0x40);
 f.m.write(data + 0x90, table); f.m.write(table + 20, part);
 f.m.write<std::uint32_t>(f.so + 0x2c, 0x20);
 f.m.write<std::uint32_t>(part + 0x30, 0x10000);
 f.procedure(14, {f.integer(1), f.integer(0)});
 CHECK(f.m.u32(part + 0x2c) == 0x28); CHECK(f.m.u32(part + 0x30) == 0);
 f.procedure(16, {f.integer(1), f.integer(300)});
 CHECK(f.m.f32(part + 0x38) == doctest::Approx(255)); CHECK((f.m.u32(part + 0x30) & 0x10000) != 0);
}

TEST_CASE("batch four snapshots, level words and pending player")
{
 handler_fixture f;
 f.vm.wave_speed = {1,2,3}; f.vm.wave_amplitude = {4,5,6}; f.vm.wave_phase = {7,8,9};
 f.vm.wave_extra = {10,11,12}; f.vm.wave_extra_word = 13; f.vm.wave_mode = 14; f.vm.wave_flags = 3;
 f.procedure(441, {}); f.vm.wave_speed = {}; f.vm.wave_amplitude = {}; f.vm.wave_phase = {}; f.vm.wave_extra = {};
 f.vm.wave_extra_word = 0; f.vm.wave_mode = 0; f.vm.wave_flags = 0;
 f.procedure(442, {}); CHECK(f.vm.wave_speed[2] == 3); CHECK(f.vm.wave_amplitude[1] == doctest::Approx(5));
 CHECK(f.vm.wave_phase[2] == 9); CHECK(f.vm.wave_extra[0] == 10); CHECK(f.vm.wave_extra_word == 13);
 CHECK(f.vm.wave_mode == 14); CHECK(f.vm.wave_flags == 3);
 auto word = f.m.allocate(4); f.procedure(388, {f.integer(word), f.integer(0x1234)}); CHECK(f.m.u32(word) == 0x34);
 auto so = f.m.allocate(0x48), actor = f.m.allocate(0x38); f.m.write<std::uint32_t>(so, 2); f.m.write(so+4, actor);
 f.procedure(83, {f.object(so)}); CHECK(f.vm.main_actor() == f.so); f.vm.apply_pending_main_actor(); CHECK(f.vm.main_actor() == so);
}

TEST_CASE("batch four rotations preserve pivot and select part")
{
 handler_fixture f; auto t = f.m.allocate(0x58); f.m.write(f.so+0x24,t); affine identity; game::set_global_placement(f.m,f.so,identity);
 f.procedure(170, {f.integer(90), game::value::vector(1,0,0)});
 CHECK(f.m.f32(t+4) == doctest::Approx(1)); CHECK(f.m.f32(t+8) == doctest::Approx(-1));
 auto part = f.m.allocate(0x48), pt = f.m.allocate(0x58), table = f.m.allocate(20);
 f.m.write(f.data+0x90,table); f.m.write(table,part); f.m.write(part+0x24,pt); game::set_global_placement(f.m,part,identity);
 f.procedure(221, {f.integer(0), f.integer(90)});
 CHECK(f.m.f32(pt+0x20) == doctest::Approx(0)); CHECK(f.m.f32(pt+0x24) == doctest::Approx(1));
 CHECK(f.m.u8(f.data+0xfc) == 1);
 f.procedure(217, {game::value::vector(1,0,0), f.integer(0), f.integer(1)});
 CHECK(f.m.f32(pt+0x1c) == doctest::Approx(-1));
}

TEST_CASE("batch four camera second target and text insertion")
{
 handler_fixture f; auto cam=f.m.allocate(0x80), blocks=f.m.allocate(4*0x7c);
 f.m.write(f.actor+0x10,cam); for(unsigned i=0;i<4;++i) f.m.write(cam+4*i,blocks+0x7c*i);
 f.m.write(blocks+0x68,f.so);
 f.procedure(468,{f.integer(0),f.integer(-1),f.me(),game::value::real(0.3f)});
 for(unsigned i=1;i<4;++i) CHECK(f.m.u32(blocks+i*0x7c+0x6c)==f.so);
 CHECK(f.m.f32(cam+0x58)==doctest::Approx(0.3));
 game::register_dialog_handlers(f.vm);
 game::set_dialog_resolver(f.vm, [](int id) -> std::optional<std::string> { return id == 1 ? std::optional<std::string>("7") : std::nullopt; });
 auto id = game::value::of(game::value_type::id,1);
 f.procedure(239,{id,f.integer(0),f.integer('0')});
 CHECK(game::resolve_dialog_value(f.vm,id).value_or("") == "07");
 f.procedure(239,{id,f.integer(2),f.integer('1')});
 CHECK(game::resolve_dialog_value(f.vm,id).value_or("") == "07");
}

TEST_CASE("batch four region and dynamics queries")
{
 handler_fixture f; auto t=f.m.allocate(0x58), tb=f.m.allocate(0x58);
 auto other=f.m.allocate(0x48), actor=f.m.allocate(0x38), standard=f.m.allocate(0x34);
 f.m.write(f.so+0x24,t); f.m.write<std::uint32_t>(other,2); f.m.write(other+4,actor); f.m.write(other+0x24,tb);
 f.m.write(actor+4,standard); f.m.write<std::uint8_t>(standard+0x29,4);
 affine identity; game::set_global_placement(f.m,f.so,identity); game::set_global_placement(f.m,other,identity);
 auto head=f.m.allocate(12), link=f.m.allocate(8), zone=f.m.allocate(0x30), vertices=f.m.allocate(12);
 auto kinds=f.m.allocate(2), elements=f.m.allocate(4), element=f.m.allocate(8), sphere=f.m.allocate(12), list=f.m.allocate(12);
 f.m.write(f.collision,head); f.m.write(head,link); f.m.write<std::uint32_t>(head+8,1); f.m.write(link+4,zone); f.m.write<std::uint32_t>(f.collision+0x2c,1);
 f.m.write(zone,vertices); f.m.write(zone+0x10,kinds); f.m.write(zone+0x14,elements); f.m.write<std::uint16_t>(zone+0x2e,1);
 f.m.write<std::uint16_t>(kinds,7); f.m.write(elements,element); f.m.write(element,sphere); f.m.write<std::uint16_t>(element+4,1); f.m.write<float>(sphere,2);
 f.m.write<std::uint8_t>(list+1,2); f.vm.set_actors({f.so,other}); f.m.write<std::uint32_t>(f.collision+0x30,1);
 f.procedure(18,{f.integer(list),f.integer(1)}); CHECK(f.m.u8(list)==1); CHECK(f.m.u32(list+4)==other);
 f.m.write<float>(tb+4,3); f.procedure(18,{f.integer(list),f.integer(1)}); CHECK(f.m.u8(list)==0);
 f.m.write<std::uint32_t>(f.base+0xd0,1);
 f.procedure(415,{game::value::vector(3,0,0),f.integer(45)});
 CHECK(f.m.f32(f.base+0xe0)==doctest::Approx(std::sqrt(0.5f)));
 f.m.write<std::uint32_t>(f.base+0xc,0x80); auto x=f.m.f32(f.base+0xe0);
 f.procedure(416,{game::value::vector(-3,0,0),f.integer(180)}); CHECK(f.m.f32(f.base+0xe0)==x);
}

TEST_CASE("batch four light detach updates flags and links")
{
 handler_fixture f; auto light=f.m.allocate(0x38), node=f.m.allocate(0x10), list=f.m.allocate(12);
 f.m.write(f.actor+0x1c,light); f.m.write(light+0x34,node); f.m.write(node+0xc,list);
 f.m.write(list,node); f.m.write(list+4,node); f.m.write<std::uint32_t>(list+8,1);
 f.procedure(387,{f.me(),f.integer(1),f.integer(1)});
 CHECK(f.m.u32(list)==0); CHECK(f.m.u32(list+8)==0); CHECK(f.m.u8(light)==1);
 CHECK(f.m.u8(light+1)==1); CHECK((f.m.u32(f.so+0x30)&0x20000)!=0);
}

TEST_CASE("batch four collision boxes overlap after transformation")
{
 handler_fixture f; auto head=f.m.allocate(12), link=f.m.allocate(8), zone=f.m.allocate(0x30), vertices=f.m.allocate(24);
 auto kinds=f.m.allocate(2), elements=f.m.allocate(4), element=f.m.allocate(8), box=f.m.allocate(8);
 f.m.write(f.collision+4,head); f.m.write(head,link); f.m.write<std::uint32_t>(head+8,1); f.m.write(link+4,zone);
 f.m.write<std::uint32_t>(f.collision+0x34,1); f.m.write(zone,vertices); f.m.write(zone+0x10,kinds); f.m.write(zone+0x14,elements);
 f.m.write<std::uint16_t>(zone+0x2e,1); f.m.write<std::uint16_t>(kinds,8); f.m.write(elements,element); f.m.write(element,box);
 f.m.write<std::uint16_t>(element+4,1); f.m.write<std::uint16_t>(box+2,1);
 f.m.write(vertices,vec3{-1,-1,-1}); f.m.write(vertices+12,vec3{1,1,1});
 auto other=f.m.allocate(0x48), actor=f.m.allocate(0x38), standard=f.m.allocate(0x34), ta=f.m.allocate(0x58), tb=f.m.allocate(0x58);
 f.m.write(f.so+0x24,ta); f.m.write<std::uint32_t>(other,2); f.m.write(other+4,actor); f.m.write(other+0x24,tb);
 f.m.write(actor+4,standard); f.m.write(actor+0x14,f.collision); f.m.write<std::uint8_t>(standard+0x29,4);
 affine identity; game::set_global_placement(f.m,f.so,identity); game::set_global_placement(f.m,other,identity);
 CHECK(f.condition(22,{f.me(),f.object(other)})); f.m.write<float>(tb+4,3); CHECK_FALSE(f.condition(22,{f.me(),f.object(other)}));
}

TEST_CASE("real data: generated Bast_20 actor inherits its creator sector at spawn")
{
 auto dir = real_game_dir(); if(!dir) return;
 auto data = game_data::locate(*dir); REQUIRE(data);
 auto files = load_level_files(*data, "Bast_20");
 auto header = read_level_header(files); scene tree(files.memory, header);
 game::live_memory m(files.memory);
 game::interpreter vm(m, header.placements.at(0).super_object.address());
 std::vector<std::uint32_t> actors;
 for(const auto& n : tree.nodes()) if(n.type == super_object_type::actor) actors.push_back(n.at.address());
 vm.set_actors(actors); vm.update_activation(actors);
 auto creator = tree.node(40).at.address();
 auto placement = *game::global_placement(m, creator);
 placement.m[0][3] = 71.327f; placement.m[1][3] = 55.504f; placement.m[2][3] = -30.721f;
 game::set_global_placement(m, creator, placement);
 vm.update_moved_actor_sector(creator);
 auto creator_sectors = vm.collision_sectors(creator); REQUIRE_FALSE(creator_sectors.empty());
 CHECK(creator_sectors.front() == tree.node(208).at.address());
 const auto* templates = files.memory.find({4, 1}); REQUIRE(templates);
 auto barrel = vm.generated().create(m, templates->base + 0x1F04, creator, {71.327f, 55.504f, -30.721f}, 0);
 REQUIRE(barrel);
 vm.initialize_generated_sector(barrel, creator);
 vm.update_activation(actors);
 auto barrel_sectors = vm.collision_sectors(barrel); REQUIRE_FALSE(barrel_sectors.empty());
 CHECK(barrel_sectors.front() == creator_sectors.front());
}
TEST_CASE("real data: Bast_20 cave-directed barrels hit the upper rock")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files); scene tree(files.memory, header);
	game::live_memory m(files.memory);
	const auto rayman = header.placements.at(0).super_object.address();
	const auto pirate = tree.node(40).at.address();
	const std::array actors{rayman, pirate};
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	vm.set_world(game::world_collision(static_collision(files.memory, tree), m));
	vm.set_actors({actors.begin(), actors.end()});
	vm.update_activation(actors);
	// Use the recorded body position for the creator and leave its saved sector in place.
	// The spawn is at the hand, above the containing sector of the body.
	game::write_transform(m, pirate, {69.098f, 55.505f, -36.121f}, {1,0,0, 0,1,0, 0,0,1});
	game::write_transform(m, rayman, {80.7f, 74.9f, -52}, {1,0,0, 0,1,0, 0,0,1});
	for(auto self : actors)
	{
		const auto standard = m.u32(vm.actor_of(self) + 4);
		m.write(standard + 0x24, m.u32(standard + 0x24) | 0x1800); // hold both actors in place
	}
	REQUIRE(vm.actor_sector(pirate) == tree.node(201).at.address());
	const auto* templates = files.memory.find({4, 1}); REQUIRE(templates);
	vec3 launch{71.327f, 55.504f, -30.721f};
	vec3 aim{80.7f, 74.9f, -52};
	SUBCASE("recorded hand position") {}
	SUBCASE("slightly left of Rayman") { launch[1] = 55.37f; aim[0] = 79.5f; }
	SUBCASE("slightly right of Rayman") { launch[1] = 56.0f; aim[0] = 82.0f; }
	const auto barrel = vm.generated().create(m, templates->base + 0x1F04, pirate, launch, vm.clock());
	REQUIRE(barrel);
	vm.initialize_generated_sector(barrel, pirate);
	REQUIRE(vm.actor_sector(barrel) == tree.node(215).at.address());
	vm.set_variable(barrel, 0, game::value::vector(aim[0], aim[1], aim[2]));
	const auto base = m.u32(m.u32(vm.actor_of(barrel) + 8));
	const auto report = m.u32(base + 0x150);
	REQUIRE(report);
	bool hit_upper_rock = false;
	for(int tick = 0; tick < 125 && !vm.removed(barrel); ++tick)
	{
		game::step(vm, actors);
		const auto p = game::global_placement(m, barrel); REQUIRE(p);
		const float x = p->m[0][3], y = p->m[1][3], z = p->m[2][3];
		CHECK_FALSE((x > 76.5f && y > 69.5f && z < -46)); // beneath the cave roof
		const float dx = x - 80.7f, dy = y - 74.9f, dz = z + 52.0f;
		CHECK(dx * dx + dy * dy + dz * dz > 1.5f * 1.5f); // barrel behaviour's damage radius
		hit_upper_rock |= z > -33 && (m.u32(report + 4) & 5) != 0;
	}
	CHECK(hit_upper_rock);
}

TEST_CASE("real data: Bast_20 basic movement publishes its offset sector after the update")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files); scene tree(files.memory, header);
	game::live_memory m(files.memory);
	const auto creator = tree.node(40).at.address();
	const std::array actors{creator};
	game::interpreter vm(m, creator);
	vm.set_actors({creator});
	vm.update_activation(actors);
	const auto outside = tree.node(215).at.address();
	const auto inside = tree.node(208).at.address();
	const float edge = m.f32(m.u32(inside + 4) + 0x6C);
	const vec3 launch{edge - 0.1f, 55.5f, -30.721f};
	game::write_transform(m, creator, {launch[0], launch[1], launch[2]}, {1,0,0, 0,1,0, 0,0,1});
	vm.update_activation(actors);
	REQUIRE(vm.actor_sector(creator) == inside);
	const auto* templates = files.memory.find({4, 1}); REQUIRE(templates);
	const auto barrel = vm.generated().create(m, templates->base + 0x1F04, creator, launch, vm.clock());
	REQUIRE(barrel);
	vm.initialize_generated_sector(barrel, creator);
	const auto actor = vm.actor_of(barrel);
	m.write(m.u32(actor) + 4, templates->base + 0x228C);
	game::reinstall_state_mechanics(m, actor);
	REQUIRE(vm.follows_sector_after_update(barrel));
	// Rotate local Z to world +X. The origin is still in 208, while the offset is in 215.
	affine placement;
	placement.m = {{{0,0,1,launch[0]}, {0,1,0,launch[1]}, {-1,0,0,launch[2]}}};
	game::set_global_placement(m, barrel, placement);
	const auto base = m.u32(m.u32(actor + 8));
	m.write<std::uint32_t>(base + 8, 2); // leave this test barrel at its initial placement
	bool freeze_sector = false;
	SUBCASE("follow across the edge") {}
	SUBCASE("native basic resolver exception") { freeze_sector = true; }
	m.write<std::uint8_t>(base + 0x1D8, freeze_sector ? 1 : 0);
	bool updated = false;
	vm.before_think = [&](std::uint32_t self) {
		if(self == barrel)
		{
			updated = true;
			CHECK(vm.actor_sector(barrel) == inside);
		}
		return true;
	};
	game::step(vm, actors);
	REQUIRE(updated);
	CHECK(vm.actor_sector(barrel) == (freeze_sector ? inside : outside));
	CHECK(m.u32(m.u32(actor + 0x20)) == vm.actor_sector(barrel));
}

TEST_CASE("real data: Bast_20 offset sector handoff enters sector 204 over the cave shell")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files); scene tree(files.memory, header);
	game::live_memory m(files.memory);
	const auto rayman = header.placements.at(0).super_object.address();
	const auto pirate = tree.node(40).at.address();
	std::vector<std::uint32_t> actors;
	for(const auto& n : tree.nodes())
		if(n.type == super_object_type::actor) actors.push_back(n.at.address());
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	vm.set_world(game::world_collision(static_collision(files.memory, tree), m));
	vm.set_actors(actors);
	vm.update_activation(actors);
	game::write_transform(m, rayman, {80.7f, 74.9f, -52}, {1,0,0, 0,1,0, 0,0,1});
	game::write_transform(m, pirate, {69.098f, 55.505f, -30.721f}, {1,0,0, 0,1,0, 0,0,1});
	vm.update_activation(actors);
	vm.update_moved_actor_sector(pirate);
	REQUIRE(vm.actor_sector(pirate) == tree.node(208).at.address());
	const auto* templates = files.memory.find({4, 1}); REQUIRE(templates);
	float vx = 5.4f;
	SUBCASE("5.4 units per second east") {}
	SUBCASE("5.7 units per second east") { vx = 5.7f; }
	SUBCASE("6.0 units per second east") { vx = 6.0f; }
	const auto barrel = vm.generated().create(m, templates->base + 0x1F04, pirate,
		{70.8f, 54.9f, -30.721f}, vm.clock());
	REQUIRE(barrel);
	vm.initialize_generated_sector(barrel, pirate);
	REQUIRE(vm.actor_sector(barrel) == tree.node(208).at.address());
	vm.set_variable(barrel, 0, game::value::vector(80.7f, 74.9f, -52));
	const auto actor = vm.actor_of(barrel), base = m.u32(m.u32(actor + 8));
	const auto report = m.u32(base + 0x150);
	REQUIRE(report);
	const auto sector_229 = tree.node(229).at.address();
	const auto sector_204 = tree.node(204).at.address();
	bool saw_fallback = false, entered_204_high = false, landed = false;
	for(int tick = 0; tick < 125 && !vm.removed(barrel); ++tick)
	{
		vm.next_tick();
		vm.think(barrel);
		if(vm.removed(barrel)) break;
		// Vary the first imposed velocity while keeping the real barrel state, spin and gravity.
		if(tick == 0) m.write(base + 0x24, vec3{vx, 10.4f, 18});
		game::move_actor(m, barrel, actor, 1000.0 / 60, vm.world(), &vm);
		vm.update_moved_actor_sector(barrel);
		const auto p = game::global_placement(m, barrel); REQUIRE(p);
		if(vm.actor_sector(barrel) == sector_229) saw_fallback = true;
		// This start is constructed (the pirate forced into sector 208, skipping the upper rock that
		// stops real throws: "cave-directed barrels hit the upper rock"). Node 205's cave shell faces
		// inward: 0x437520 discards those contacts (dot(dn, n) > 0.707), so the exe lets this arc pass
		// to the cave floor. Only an invented radial edge normal stopped it before (card #208).
		if(vm.actor_sector(barrel) == sector_204 && p->m[2][3] > -44) entered_204_high = true;
		landed |= (m.u32(report + 4) & 1) != 0;
	}
	CHECK(saw_fallback);
	CHECK(entered_204_high);
	CHECK(landed);
}


TEST_CASE("real data: Rayman rests still on Learn_31's overhanging side vines")
{
	auto dir = real_game_dir(); if(!dir) return;
	// Hanging with no keys, he kept rising 0.025 a tick: the hold pulled him in towards the
	// overhanging vine (a little upwards) and the wall push shoved him back out off the bark
	// beside it, sideways only (F10 2026-11-23, about 1.5 units a second).
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Learn_31");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	auto rayman = tree.node(75).at.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::start_story_bits("Learn_31", false)) vm.set_story_bit(actors, bit);
	game::apply_revisit_state(vm, tree, "Learn_31");
	game::input keys(m, read_input_actions(files));
	bool attached_once = false, attached_end = false;
	float low = 1e6f, high = -1e6f;
	for(int tick = 0; tick < 420; ++tick)
	{
		if(tick == 150)
		{
			game::write_transform(m, rayman, {-122.27f, 502.33f, 16.4f}, {0.272f, 0.947f, 0, -0.947f, 0.272f, -0.170f, -0.161f, 0.046f, 0.971f});
			vm.camera_motion().tracked_target = 0;
		}
		keys.step(); game::step(vm, actors);
		if(tick < 150) continue;
		const bool attached = vm.get_variable(rayman, 9).as_int() == 22;
		attached_once |= attached;
		attached_end = attached;
		auto pose = game::global_placement(m, rayman);
		if(pose && attached && tick >= 200) { low = std::min(low, pose->m[2][3]); high = std::max(high, pose->m[2][3]); }
	}
	CHECK(attached_end);
	CHECK(high - low < 0.05f);
}


TEST_CASE("real data: stopping a sideways climb on Learn_31 doesn't flip left and right")
{
	auto dir = real_game_dir(); if(!dir) return;
	// After a sideways move the hold's rounding left a speed of about 0.001 that changed direction
	// every tick, and the climb script (behaviour 27, field_17 from the speed) switched between its
	// two sideways states with it for about 0.1 s (F10 2026-11-23). The exe stops him exactly.
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Learn_31");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	auto rayman = tree.node(75).at.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::start_story_bits("Learn_31", false)) vm.set_story_bit(actors, bit);
	game::apply_revisit_state(vm, tree, "Learn_31");
	game::input keys(m, read_input_actions(files));
	bool attached_once = false, attached_end = false;
	std::uint32_t last_state = 0;
	int flips = 0, moved = 0;
	for(int tick = 0; tick < 420; ++tick)
	{
		if(tick == 150)
		{
			game::write_transform(m, rayman, {-176.85f, 492.33f, 15.9f}, {0.797f, -0.603f, 0, 0.603f, 0.797f, -0.017f, 0, 0.017f, 1});
			vm.camera_motion().tracked_target = 0;
		}
		keys.set_key(0xCB, tick >= 200 && tick < 240);
		keys.step(); game::step(vm, actors);
		if(tick < 150) continue;
		const bool attached = vm.get_variable(rayman, 9).as_int() == 22;
		attached_once |= attached;
		attached_end = attached;
		const std::uint32_t state = m.u32(m.u32(m.u32(rayman + 4)) + 4);
		const vec3 speed{ m.f32(m.u32(m.u32(m.u32(rayman + 4) + 8)) + 0x3C), m.f32(m.u32(m.u32(m.u32(rayman + 4) + 8)) + 0x40), 0 };
		if(tick >= 200 && tick < 240 && std::abs(speed[0]) + std::abs(speed[1]) > 1) ++moved;
		if(tick > 241 && tick < 290 && state != last_state) ++flips;
		last_state = state;
	}
	CHECK(attached_end);
	CHECK(moved > 20);
	CHECK(flips <= 2);
}

TEST_CASE("real data: every Fairy Glade level rebuilds the chapter's cage counter")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	for(const char* level : { "Learn_31", "Bast_20", "Bast_22", "Learn_60" })
	{
		INFO(level);
		auto files = load_level_files(*data, level);
		auto header = read_level_header(files);
		game::live_memory memory(files.memory);
		game::interpreter vm(memory, header.placements.at(0).super_object.address());
		game::register_handlers(vm);
		REQUIRE(header.fix_actors.size() >= 3);
		const auto global = vm.super_object_of(header.fix_actors[2].address());
		REQUIRE(global);
		const std::array fix{global};
		REQUIRE(vm.set_story_bit(fix, 843));
		REQUIRE(vm.set_story_bit(fix, 846));
		game::initialize_level_cage_counter(vm, header, level);
		CHECK(vm.get_variable(global, 4).as_int() == 7); // was 0/0 in Bast_20 (user, 2026-11-28)
		CHECK(vm.get_variable(global, 5).as_int() == 2);
	}
}

TEST_CASE("condition 55 tests standard game activable bit on target actor")
{
	handler_fixture f;
	f.m.write<std::uint8_t>(f.standard + 0x29, 0x08);
	CHECK_FALSE(f.condition(55));
	f.m.write<std::uint8_t>(f.standard + 0x29, 0x0A);
	CHECK(f.condition(55));
	// Target override (actor: condition_55()) tests the named actor, not self.
	std::uint32_t other_so = f.m.allocate(0x48), other_actor = f.m.allocate(0x38), other_std = f.m.allocate(0x34);
	f.m.write<std::uint32_t>(other_so, 2);
	f.m.write(other_so + 4, other_actor);
	f.m.write(other_actor + 4, other_std);
	f.m.write(other_std + 0xC, other_so);
	f.vm.set_actors({ f.so, other_so });
	f.m.write<std::uint8_t>(other_std + 0x29, 0x08);
	CHECK_FALSE(f.invoke(node_type::condition, 55, {}, other_actor).word() != 0);
	f.m.write<std::uint8_t>(other_std + 0x29, 0x0E);
	CHECK(f.invoke(node_type::condition, 55, {}, other_actor).word() != 0);
}

TEST_CASE("real data: Bast_22 purple Lum grapple swings for over 2 seconds and lets go on jump (card 217)")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Bast_22");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	const std::uint32_t rayman = header.placements.at(0).super_object.address();
	const std::uint32_t lum = tree.node(2).at.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree, true), m));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor)
			actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	// Story bit 953: Ly's Bast_22 cutscene done (leaves purple Lum node 2 active);
	// story bit 1095: Silver Lum power (grapple purple Lums).
	REQUIRE(vm.set_story_bit(actors, 953));
	REQUIRE(vm.set_story_bit(actors, 1095));
	const std::uint32_t camera = vm.camera_motion().super_object;
	game::input keys(m, read_input_actions(files));

	int grab_tick = -1, swing_ticks = 0, release_tick = -1;
	int grab_tugs = 0; // rumble: the catch tugs the pad once
	game::swing_track swing_rhythm; std::vector<float> swing_pulses; // a soft pulse at each arc's bottom
	float min_y = 1e6f, max_y = -1e6f, min_z = 1e6f, max_z = -1e6f;
	float release_z = 0.0f, post_release_max_z = -1e6f;
	std::size_t max_tether_particles = 0;
	std::uint32_t anim_clock_start = 0, anim_clock_end = 0;
	int anim_sample_start = -1, anim_sample_end = -1;

	for(int tick = 0; tick < 720; ++tick)
	{
		if(tick == 200)
		{
			if(camera)
			{
				if(auto pose = game::global_placement(m, camera))
				{
					pose->m[0][3] = 152.6f;
					pose->m[1][3] = -128.0f;
					pose->m[2][3] = -24.5f;
					game::set_global_placement(m, camera, *pose);
				}
			}
			vm.camera_motion().tracked_target = 0;
			const float at[3] = { 152.6f, -135.6f, -28.5f };
			const float axes[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 }; // facing -Y toward the purple Lum
			game::write_transform(m, rayman, at, axes);
		}
		const bool jump_start = tick >= 435 && tick < 445;
		const bool jump_release = grab_tick >= 0 && tick >= grab_tick + 134 && tick < grab_tick + 142;
		keys.set_key(0x1E, jump_start || jump_release); // A (Jump)
		keys.set_key(0xC8, tick >= 435 && tick < 475);  // Up
		keys.set_key(0x39, tick >= 455 && tick < 460);  // Space (Shoot)
		keys.step();
		const auto rumble_before = game::sample_rumble(vm, rayman, 0);
		game::step(vm, actors);
		if(auto pulse = game::detect_rumble(rumble_before, game::sample_rumble(vm, rayman, 0), 0); pulse && pulse->moment == game::rumble_moment::grab)
			grab_tugs++;
		if(auto pulse = game::swing_pulse(swing_rhythm, rumble_before, game::sample_rumble(vm, rayman, 0)))
			swing_pulses.push_back(pulse->intensity);

		const bool hanging = vm.get_variable(rayman, 9).as_int() == 20;
		const auto pos = game::global_placement(m, rayman);
		REQUIRE(pos);
		if(hanging)
		{
			if(grab_tick < 0) grab_tick = tick;
			++swing_ticks;
			min_y = std::min(min_y, pos->m[1][3]);
			max_y = std::max(max_y, pos->m[1][3]);
			min_z = std::min(min_z, pos->m[2][3]);
			max_z = std::max(max_z, pos->m[2][3]);
			std::size_t tether = 0;
			for(const auto& p : vm.particles().all())
				if(p.flags == 0x6000) ++tether;
			max_tether_particles = std::max(max_tether_particles, tether);
			// Verify animation advances at 1x speed (not 2x) while procedure_91 reruns Rayman each tick.
			const std::uint32_t data3d = m.u32(vm.actor_of(rayman));
			if(m.u8(data3d + 0xE0) == 35 && tick >= grab_tick + 85 && tick <= grab_tick + 115)
			{
				const std::uint32_t elapsed = m.u32(data3d + 0xC0);
				if(anim_sample_start < 0 && elapsed > 0 && elapsed < 300)
				{
					anim_sample_start = tick;
					anim_clock_start = elapsed;
				}
				else if(anim_sample_start >= 0 && tick == anim_sample_start + 20)
				{
					anim_sample_end = tick;
					anim_clock_end = elapsed;
				}
			}
		}
		else if(grab_tick >= 0 && release_tick < 0)
		{
			release_tick = tick;
			release_z = pos->m[2][3];
		}
		if(release_tick >= 0 && tick <= release_tick + 30)
			post_release_max_z = std::max(post_release_max_z, pos->m[2][3]);
	}

	const auto lum_pos = game::global_placement(m, lum);
	REQUIRE(lum_pos);
	CHECK(grab_tick >= 0);
	CHECK(swing_ticks >= 120); // hangs and swings for at least 2 seconds (120 ticks at 60 Hz)
	CHECK(min_y < lum_pos->m[1][3] - 4.0f); // swung past the Lum to the far side
	CHECK(max_y > lum_pos->m[1][3] + 4.0f); // started on the near side
	CHECK(min_z < lum_pos->m[2][3] - 5.0f); // dipped below the Lum at the bottom of the arc
	CHECK(max_z > lum_pos->m[2][3]);        // rose above the Lum on the upswing
	CHECK(max_tether_particles > 0);        // energy tether beam emitted (procedure 503 kind 21)
	REQUIRE(anim_sample_end > anim_sample_start);
	const std::uint32_t delta_ms = anim_clock_end - anim_clock_start;
	CHECK(delta_ms >= 300);
	CHECK(delta_ms <= 370); // 20 ticks at 16.67 ms/tick = ~333 ms (would be ~667 ms at 2x speed)
	CHECK(release_tick >= grab_tick + 134); // let go when Jump was pressed, not before
	CHECK(post_release_max_z > release_z + 2.0f); // launched upward after letting go
	CHECK(grab_tugs == 1);
	// One bottom of the arc in this swing (it lets go on the far side), at speed: a full soft pulse.
	REQUIRE(swing_pulses.size() == 1);
	CHECK(swing_pulses[0] > 0.9f);
	CHECK(vm.missing.empty());
}

TEST_CASE("real data: Bast_20 laser door's mechanic stream shoves Rayman back 2 units from its beam (card 222)")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	REQUIRE(header.main_actor);
	const std::uint32_t rayman = header.main_actor->address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::install_exe_reads(vm, *dir);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree, true), m));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor)
			actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	const bool first_visit = game::start_as_new_game("Bast_20");
	for(auto bit : game::start_story_bits("Bast_20", first_visit)) vm.set_story_bit(actors, bit);
	if(first_visit)
		game::apply_first_visit_hand_over(m, vm, tree, "Bast_20", rayman, header.placements.size() > 1 ? header.placements[1].super_object.address() : 0);

	// The door (node 8) stands at y -61.94; Rayman is put 0.74 in front of it, on the +y side,
	// once the level's opening scene is over. After the hit, while his var78 is set, the door
	// renews a 20 units/s mechanic stream each tick he is within 2 of its plane; the exe uses
	// the stream up every tick. The real game (r2live, 2026-12-05): hit at 0.86 from the door,
	// 4 ticks of stream, stopped at 2.2, then a 0.03 slide back towards the door.
	const float start_y = -61.2f;
	bool hit = false;
	float farthest = start_y;
	for(int tick = 0; tick < 2140; ++tick)
	{
		if(tick == 2000)
		{
			const float at[3] = { 69.68f, start_y, -3.83f };
			const float axes[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
			game::write_transform(m, rayman, at, axes);
		}
		vm.update_activation(actors);
		game::step(vm, actors);
		// No visibility pass here: clear the fresh-wake bit as ortool run does, so the door thinks.
		for(auto so : actors)
			if(vm.active(so))
				if(std::uint32_t standard = m.u32(vm.actor_of(so) + 4))
					m.write<std::uint32_t>(standard + 0x24, m.u32(standard + 0x24) & ~0x800u);
		if(tick > 2000 && vm.get_variable(rayman, 78).as_int() == 1)
			hit = true;
		if(auto now = game::global_placement(m, rayman); now && tick >= 2000)
			farthest = std::max(farthest, now->m[1][3]);
	}
	const auto pos = game::global_placement(m, rayman);
	REQUIRE(pos);
	CHECK(hit);
	const float door_y = -61.94f;
	CHECK(farthest - door_y > 2.0f);  // pushed out of the door's 2-unit reach
	CHECK(farthest - door_y < 2.6f);  // and no farther: the stream doesn't linger
	CHECK(pos->m[1][3] > start_y + 0.5f);
}

TEST_CASE("real data: Bast_20 stairs cutscene camera keeps Rayman in view (card 215)")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	REQUIRE(header.main_actor);
	const std::uint32_t rayman = header.main_actor->address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::install_exe_reads(vm, *dir);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree, true), m));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor)
			actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	const bool first_visit = game::start_as_new_game("Bast_20");
	for(auto bit : game::start_story_bits("Bast_20", first_visit)) vm.set_story_bit(actors, bit);
	if(first_visit)
		game::apply_first_visit_hand_over(m, vm, tree, "Bast_20", rayman, header.placements.size() > 1 ? header.placements[1].super_object.address() : 0);
	game::input keys(m, read_input_actions(files));

	// Rayman walks from past the laser door into the stairs trigger (y -65); the cutscene runs him
	// down the stairs while the camera settles at (69.78, -64.25, 0.88). The real game (r2record,
	// 2026-12-05) keeps aiming at him, 29..37 degrees down. Ours used to freeze its tracked point
	// where he started (his mechanics skipped their tick while scripts moved him), so it ended up
	// looking 75 degrees down at the floor.
	float worst = 0;
	int cutscene_ticks = 0;
	for(int tick = 0; tick < 2080; ++tick)
	{
		if(tick == 2000)
		{
			const float at[3] = { 69.68f, -63.6f, -3.83f };
			const float axes[9] = { 1, 0, 0, 0, 1, 0, 0, 0, 1 }; // facing -Y, down the corridor
			game::write_transform(m, rayman, at, axes);
		}
		keys.set_key(0xC8, tick >= 2005); // Up
		keys.step();
		vm.update_activation(actors);
		game::step(vm, actors);
		for(auto so : actors)
			if(vm.active(so))
				if(std::uint32_t standard = m.u32(vm.actor_of(so) + 4))
					m.write<std::uint32_t>(standard + 0x24, m.u32(standard + 0x24) & ~0x800u);
		const std::uint32_t camera = vm.camera_motion().super_object;
		const auto eye = camera ? game::global_placement(m, camera) : std::nullopt;
		const auto him = game::global_placement(m, rayman);
		if(tick < 2030 || !eye || !him)
			continue;
		cutscene_ticks++;
		// The view looks along the camera's -Y axis (the game's camera convention).
		float view[3] = { -eye->m[0][1], -eye->m[1][1], -eye->m[2][1] }, to[3];
		float length = 0, view_length = 0, dot = 0;
		for(int k = 0; k < 3; k++)
		{
			to[k] = him->m[k][3] - eye->m[k][3];
			length += to[k] * to[k];
			view_length += view[k] * view[k];
		}
		for(int k = 0; k < 3; k++)
			dot += to[k] * view[k];
		const float angle = std::acos(std::clamp(dot / std::sqrt(length * view_length), -1.0f, 1.0f)) * 57.2958f;
		worst = std::max(worst, angle);
	}
	CHECK(cutscene_ticks > 40);
	CHECK(worst < 15.0f);
}

TEST_CASE("real data: Learn_31 piranha bite knocks Rayman off the overhanging vine (card 223)")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Learn_31");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	const std::uint32_t rayman = tree.node(75).at.address();
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	game::install_exe_reads(vm, *dir);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree, true), m));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor)
			actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::start_story_bits("Learn_31", false))
		vm.set_story_bit(actors, bit);
	game::apply_revisit_state(vm, tree, "Learn_31");
	game::input keys(m, read_input_actions(files));

	// Hanging still on the overhanging vine (n ~= (0.497, 0.833, -0.244)) where the piranha
	// (node 18) bites him around tick 501. In the real game (r2live, wall_hit_still.txt):
	// tick 1 speed (0.461, 0.775, 3.589), tick 2 (0.393, 0.668, 3.089) from 0x437E60's 3D wall
	// slide with flag 0x100 preserving vz; then he separates cleanly into behaviour 2 (falling)
	// without re-grabbing the vine.
	const std::uint32_t base = m.u32(m.u32(vm.actor_of(rayman) + 8));
	bool climbed = false, fell = false, regrabbed = false;
	int hit_tick = -1;
	vec3 speed_hit{}, speed_next{};
	for(int tick = 0; tick < 575; ++tick)
	{
		if(tick == 300)
		{
			vm.camera_motion().tracked_target = 0;
			const float at[3] = { -145.541f, 468.919f, 27.404f };
			const float yaw = 239.2f * 0.01745329f;
			const float fx = std::cos(yaw), fy = std::sin(yaw);
			const float axes[9] = { -fy, fx, 0, -fx, -fy, 0, 0, 0, 1 };
			game::write_transform(m, rayman, at, axes);
		}
		keys.step();
		vm.update_activation(actors);
		game::step(vm, actors);
		for(auto so : actors)
			if(vm.active(so))
				if(std::uint32_t standard = m.u32(vm.actor_of(so) + 4))
					m.write<std::uint32_t>(standard + 0x24, m.u32(standard + 0x24) & ~0x800u);
		if(tick < 300) continue;
		const int mode = vm.get_variable(rayman, 9).as_int();
		if(hit_tick < 0)
		{
			if(mode == 22) climbed = true;
			if(climbed && mode == 11)
			{
				hit_tick = tick;
				speed_hit = { m.f32(base + 0x3C), m.f32(base + 0x40), m.f32(base + 0x44) };
			}
		}
		else
		{
			if(tick == hit_tick + 1)
				speed_next = { m.f32(base + 0x3C), m.f32(base + 0x40), m.f32(base + 0x44) };
			if(mode == 13) fell = true;
			if(tick <= hit_tick + 60 && mode == 22) regrabbed = true;
		}
	}
	const auto end_pose = game::global_placement(m, rayman);
	REQUIRE(end_pose);
	REQUIRE(climbed);
	REQUIRE(hit_tick >= 0);
	CHECK(speed_hit[0] == doctest::Approx(0.461f).epsilon(0.05));
	CHECK(speed_hit[1] == doctest::Approx(0.775f).epsilon(0.05));
	CHECK(speed_hit[2] == doctest::Approx(3.589f).epsilon(0.05));
	CHECK(speed_next[0] == doctest::Approx(0.393f).epsilon(0.05));
	CHECK(speed_next[1] == doctest::Approx(0.668f).epsilon(0.05));
	CHECK(speed_next[2] == doctest::Approx(3.089f).epsilon(0.05));
	CHECK(fell);
	CHECK_FALSE(regrabbed);
	CHECK(end_pose->m[2][3] < 20.0f);
}

TEST_CASE("real data: Bast_20 piranha makes a circular ripple ring on both take-off and landing")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	auto files = load_level_files(*data, "Bast_20");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(m, rayman);
	vm.particles().richer_water = true;
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor) actors.push_back(node.at.address());
	vm.set_actors(actors);
	for(const auto& e : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	for(auto bit : game::start_story_bits("Bast_20", false)) vm.set_story_bit(actors, bit);
	game::apply_revisit_state(vm, tree, "Bast_20");
	game::initialize_level_cage_counter(vm, header, "Bast_20");

	const auto fish = tree.node(32).at.address();
	const auto fish_actor = vm.actor_of(fish);
	const auto fish_brain = m.u32(fish_actor + 0xC);
	const auto fish_mind = fish_brain ? m.u32(fish_brain) : 0;
	const auto fish_intel = fish_mind ? m.u32(fish_mind + 4) : 0;
	const auto fish_model = fish_mind ? m.u32(fish_mind) : 0;
	const auto beh_array = fish_model ? m.u32(m.u32(fish_model)) : 0;
	REQUIRE(fish_intel);
	REQUIRE(beh_array);
	const auto beh_flight = beh_array + 3 * 12;
	const auto beh_submerged = beh_array + 5 * 12;

	game::input keys(m, read_input_actions(files));
	int takeoff_rings = 0, landing_rings = 0;
	int takeoffs = 0, landings = 0;
	std::uint32_t prev_beh = m.u32(fish_intel + 8);
	for(int tick = 0; tick < 400; ++tick)
	{
		if(tick == 1)
			game::write_transform(m, rayman, { 138.103f, 43.203f, -55.432f }, { 0, 1, 0, -1, 0, 0, 0, 0, 1 });
		keys.step();
		vm.update_activation(actors);
		game::step(vm, actors);
		const std::uint32_t beh = m.u32(fish_intel + 8);
		const double now = vm.clock() / 1000.0;
		const auto pose = game::global_placement(m, fish);
		auto ring_here = [&]() {
			if(!pose) return false;
			for(const auto& p : vm.particles().all())
			{
				if(p.flags != 0x10003300) continue;
				if(std::abs(p.born - now) > 0.02) continue;
				const float dx = p.position[0] - pose->m[0][3];
				const float dy = p.position[1] - pose->m[1][3];
				if(dx * dx + dy * dy < 1.0f) return true;
			}
			return false;
		};
		if(prev_beh != beh_flight && beh == beh_flight)
		{
			++takeoffs;
			if(ring_here()) ++takeoff_rings;
		}
		if(prev_beh != beh_submerged && beh == beh_submerged)
		{
			++landings;
			if(ring_here()) ++landing_rings;
		}
		prev_beh = beh;
	}
	REQUIRE(takeoffs >= 2);
	REQUIRE(landings >= 2);
	CHECK(takeoff_rings == takeoffs);
	CHECK(landing_rings == landings);
}

TEST_CASE("procedure 22 skips actors without the in-world flag")
{
	handler_fixture f;
	auto make_sphere_zone = [&]() {
		auto zone = f.m.allocate(0x30), vertices = f.m.allocate(12), kinds = f.m.allocate(2), elements = f.m.allocate(4);
		auto element = f.m.allocate(8), sphere = f.m.allocate(12), material = f.m.allocate(16), collide = f.m.allocate(4);
		f.m.write(zone, vertices); f.m.write(zone + 0x10, kinds); f.m.write(zone + 0x14, elements);
		f.m.write<std::uint16_t>(zone + 0x2E, 1); f.m.write<std::uint16_t>(kinds, 7);
		f.m.write(elements, element); f.m.write(element, sphere); f.m.write<std::uint16_t>(element + 4, 1);
		f.m.write<float>(sphere, 1.0f); f.m.write(sphere + 4, material); f.m.write(material + 0xC, collide);
		f.m.write<std::uint16_t>(collide + 2, 1);
		return zone;
	};
	auto zone = make_sphere_zone();
	auto head = f.m.allocate(12), link = f.m.allocate(8);
	f.m.write(f.collision + 4, head); f.m.write(head, link); f.m.write<std::uint32_t>(head + 8, 1);
	f.m.write(link + 4, zone); f.m.write<std::uint32_t>(f.collision + 0x34, 1);

	auto make_target = [&](std::uint8_t flags) {
		auto so = f.m.allocate(0x48), actor = f.m.allocate(0x38), standard = f.m.allocate(0x34), transform = f.m.allocate(0x58);
		f.m.write<std::uint32_t>(so, 2); f.m.write(so + 4, actor); f.m.write(so + 0x24, transform);
		f.m.write(actor + 4, standard); f.m.write(actor + 0x14, f.collision);
		f.m.write<std::uint8_t>(standard + 0x29, flags);
		affine identity; game::set_global_placement(f.m, so, identity);
		return std::pair{ so, standard };
	};
	auto self_transform = f.m.allocate(0x58);
	f.m.write(f.so + 0x24, self_transform);
	affine identity; game::set_global_placement(f.m, f.so, identity);
	auto [inactive_so, inactive_std] = make_target(0x08); // deactivated via procedure 85 (bit 2 clear)
	auto [active_so, active_std] = make_target(0x0E);     // active in-world (bit 2 set)
	f.vm.set_actors({ f.so, inactive_so, active_so });

	auto list = f.m.allocate(4 + 4 * 4);
	f.m.write<std::uint8_t>(list + 1, 4); // capacity
	auto query = [&]() {
		f.procedure(22, { f.integer(std::int32_t(list)), f.integer(1), f.integer(1) });
		return f.m.u8(list);
	};
	CHECK(query() == 1);
	CHECK(f.m.u32(list + 4) == active_so);

	// Activating the first target (setting standard +0x29 bit 2) admits it.
	f.m.write<std::uint8_t>(inactive_std + 0x29, 0x0E);
	CHECK(query() == 2);
	CHECK(f.m.u32(list + 4) == inactive_so);
	CHECK(f.m.u32(list + 8) == active_so);

	// Deactivating the second target excludes it.
	f.m.write<std::uint8_t>(active_std + 0x29, 0x08);
	CHECK(query() == 1);
	CHECK(f.m.u32(list + 4) == inactive_so);
}

TEST_CASE("real data: Ski_10 chicken pauses at its camera depth limit and resumes in range")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Ski_10");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	game::live_memory m(files.memory);
	const auto rayman = header.placements.at(0).super_object.address();
	const auto chicken = tree.node(33).at.address();
	const auto camera = m.allocate(0x40);
	m.write(camera + 0x24, m.allocate(0x58));
	game::interpreter vm(m, rayman);
	game::register_handlers(vm);
	const std::array actors{chicken};
	vm.set_actors({chicken});
	vm.set_always_wake({chicken});
	vm.update_activation(actors);
	REQUIRE(vm.active(chicken));
	auto height = [&] { return game::global_placement(m, chicken)->m[2][3]; };
	const float start = height();
	// Look straight up so the rising actor stays between the side planes.
	// Its radius is 5, so a centre at depth 30 can travel one more unit.
	auto look_up = [&](float z) {
		game::write_transform(m, camera, {57.54f, 108.87f, z}, {1,0,0, 0,0,-1, 0,1,0});
		game::update_camera_visibility(vm, camera, 4.f / 3.f);
	};
	// Card 245: between the fade start (+0x2A) and the limit (+0x2B) it fades (0x41EE90).
	look_up(start - 30);
	REQUIRE(vm.distance_alpha.contains(chicken));
	CHECK(vm.distance_alpha.at(chicken) > 0.0f);
	CHECK(vm.distance_alpha.at(chicken) < 0.2f);
	look_up(start - 8);
	CHECK_FALSE(vm.distance_alpha.contains(chicken));
	for(int tick = 0; tick < 120; ++tick)
	{
		look_up(start - 30);
		game::step(vm, actors);
	}
	// Tick 43 (716 ms) first clears the plane. Later ticks must leave Z alone.
	CHECK(height() - start == doctest::Approx(0.716 * 1.4).epsilon(0.0001));
	CHECK_FALSE(vm.brain_runs(chicken));
	CHECK_FALSE(vm.mechanics_runs(chicken));
	look_up(start - 28);
	CHECK(vm.brain_runs(chicken));
	CHECK(vm.mechanics_runs(chicken));
	game::step(vm, actors);
	CHECK(height() - start == doctest::Approx((716 + vm.frame_ms()) * 0.0014).epsilon(0.0001));
}

TEST_CASE("real data: the path-jumping piranhas keep the game's distance pause")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	// Their script switches the pause itself: Rayman coming near is what makes them jump.
	for(const auto& [name, piranhas] : std::vector<std::pair<std::string, std::vector<std::size_t>>>{
		{ "Ski_10", { 19, 28 } }, { "Ski_60", { 30, 40 } }, { "Earth_10", { 60 } } })
	{
		CAPTURE(name);
		auto files = load_level_files(*data, name);
		auto header = read_level_header(files);
		scene tree(files.memory, header);
		game::live_memory m(files.memory);
		game::interpreter vm(m, header.placements.at(0).super_object.address());
		vm.run_far = true;
		game::install_gameplay_fixes(vm, tree, name);
		auto model = [&](std::size_t node) -> std::uint32_t {
			const std::uint32_t actor = vm.actor_of(tree.node(node).at.address());
			const std::uint32_t brain = actor && m.contains(actor + 0x0C, 4) ? m.u32(actor + 0x0C) : 0;
			const std::uint32_t mind = brain && m.contains(brain, 4) ? m.u32(brain) : 0;
			return mind && m.contains(mind, 4) ? m.u32(mind) : 0;
		};
		const std::uint32_t script = model(piranhas.front());
		REQUIRE(script);
		std::vector<std::size_t> sharing;
		for(std::size_t node = 0; node < tree.nodes().size(); ++node)
			if(tree.node(node).type == 2 && model(node) == script)
			{
				sharing.push_back(node);
				CHECK_FALSE(vm.far_pause_lifted(tree.node(node).at.address()));
			}
		CHECK(sharing == piranhas);
		CHECK(vm.far_pause_lifted(tree.node(0).at.address())); // everything else still keeps running
	}
}

TEST_CASE("real data: Ski_10 side-tunnel chickens rise clear of the ground and switch to chase")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Ski_10");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	const auto world = game::world_collision(static_collision(files.memory, tree));

	auto behaviour_index = [](const game::live_memory& m, const game::interpreter& vm, std::uint32_t so) -> int {
		const std::uint32_t actor = vm.actor_of(so);
		const std::uint32_t brain = actor ? m.u32(actor + 0x0C) : 0;
		const std::uint32_t mind = brain ? m.u32(brain) : 0;
		const std::uint32_t model = mind ? m.u32(mind) : 0;
		const std::uint32_t normal = mind ? m.u32(mind + 4) : 0;
		const std::uint32_t list = model ? m.u32(model) : 0;
		const std::uint32_t array = list ? m.u32(list) : 0;
		const std::uint32_t current = normal ? m.u32(normal + 8) : 0;
		if(!array || current < array) return -1;
		return int((current - array) / 0x0C);
	};
	auto distance_to = [](const game::live_memory& m, std::uint32_t a, std::uint32_t b) -> float {
		auto pa = game::global_placement(m, a), pb = game::global_placement(m, b);
		REQUIRE(pa); REQUIRE(pb);
		const float dx = pa->m[0][3] - pb->m[0][3];
		const float dy = pa->m[1][3] - pb->m[1][3];
		const float dz = pa->m[2][3] - pb->m[2][3];
		return std::sqrt(dx * dx + dy * dy + dz * dz);
	};

	// Side-tunnel chickens (nodes 33, 34): launch out of the ground, then switch to behaviour 2
	// and home in on Rayman. Each is viewed by a camera within its 26-unit far limit so the
	// real visibility gate (custom bits 0x201000) runs throughout.
	auto test_rising_chicken = [&](std::size_t node, const float (&cam_pos)[3], float min_switch_z, int min_switch_tick, float min_approach) {
		game::live_memory m(files.memory);
		const auto rayman = header.placements.at(0).super_object.address();
		const auto chicken = tree.node(node).at.address();
		const auto camera = m.allocate(0x40);
		m.write(camera + 0x24, m.allocate(0x58));
		game::write_transform(m, rayman, { 60.70f, 108.10f, -5.13f }, { 1,0,0, 0,1,0, 0,0,1 });
		// Camera looks along +X (its -Y axis is forward).
		game::write_transform(m, camera, cam_pos, { 0,1,0, -1,0,0, 0,0,1 });
		game::interpreter vm(m, rayman);
		game::register_handlers(vm);
		vm.set_world(world);
		const std::array actors{ chicken };
		vm.set_actors({ chicken });
		vm.set_always_wake({ chicken });
		game::install_gameplay_fixes(vm, tree, "Ski_10");
		vm.update_activation(actors);
		REQUIRE(vm.active(chicken));

		CHECK(behaviour_index(m, vm, chicken) == 0);
		game::update_camera_visibility(vm, camera, 4.f / 3.f);
		game::step(vm, actors);
		CHECK(behaviour_index(m, vm, chicken) == 1);

		int switch_tick = -1;
		float z_at_switch = 0;
		float dist_at_switch = 0;
		for(int tick = 2; tick <= 340; ++tick)
		{
			game::update_camera_visibility(vm, camera, 4.f / 3.f);
			game::step(vm, actors);
			if(switch_tick < 0 && behaviour_index(m, vm, chicken) == 2)
			{
				switch_tick = tick;
				z_at_switch = game::global_placement(m, chicken)->m[2][3];
				dist_at_switch = distance_to(m, chicken, rayman);
			}
		}
		REQUIRE(switch_tick > min_switch_tick);
		CHECK(z_at_switch > min_switch_z);
		CHECK(behaviour_index(m, vm, chicken) == 2);
		CHECK(distance_to(m, chicken, rayman) < dist_at_switch - min_approach);
	};

	test_rising_chicken(33, { 45.0f, 108.0f, -4.0f }, -4.0f, 100, 1.5f);
	test_rising_chicken(34, { 60.7f, 108.1f, -1.0f },  2.0f,  40, 5.0f);

	// River chickens (nodes 25, 26, 27): left unchanged (25 and 27 stay in behaviour 1; 26 enters
	// behaviour 2 immediately via var0 != 0).
	{
		game::live_memory m(files.memory);
		const auto rayman = header.placements.at(0).super_object.address();
		const auto n25 = tree.node(25).at.address();
		const auto n26 = tree.node(26).at.address();
		const auto n27 = tree.node(27).at.address();
		game::write_transform(m, rayman, { 410.0f, -300.0f, -26.0f }, { 1,0,0, 0,1,0, 0,0,1 });
		game::interpreter vm(m, rayman);
		game::register_handlers(vm);
		vm.set_world(world);
		const std::array actors{ n25, n26, n27 };
		vm.set_actors({ n25, n26, n27 });
		vm.set_always_wake({ n25, n26, n27 });
		game::install_gameplay_fixes(vm, tree, "Ski_10");
		vm.update_activation(actors);
		REQUIRE(vm.active(n25));
		REQUIRE(vm.active(n26));
		REQUIRE(vm.active(n27));

		const float dist26_start = distance_to(m, n26, rayman);
		for(int tick = 0; tick < 180; ++tick)
		{
			// Keep all three marked in view (same as headless ortool without visibility).
			for(std::uint32_t so : actors)
			{
				const std::uint32_t standard = m.u32(vm.actor_of(so) + 4);
				m.write<std::uint32_t>(standard + 0x24, m.u32(standard + 0x24) & ~0x800u);
			}
			game::step(vm, actors);
		}
		CHECK(behaviour_index(m, vm, n25) == 1);
		CHECK(behaviour_index(m, vm, n26) == 2);
		CHECK(behaviour_index(m, vm, n27) == 1);
		CHECK(distance_to(m, n26, rayman) < dist26_start - 3.0f);
	}
}

TEST_CASE("real data: shots kill chasing Ski_10 side-tunnel chickens")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Ski_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	const auto world = game::world_collision(static_collision(files.memory, tree));
	const auto actions = read_input_actions(files);
	const auto initial_actors = read_actors(files.memory, tree, bank);

	auto behaviour_index = [](const game::live_memory& m, const game::interpreter& vm, std::uint32_t so) -> int {
		const std::uint32_t actor = vm.actor_of(so);
		const std::uint32_t brain = actor ? m.u32(actor + 0x0C) : 0;
		const std::uint32_t mind = brain ? m.u32(brain) : 0;
		const std::uint32_t model = mind ? m.u32(mind) : 0;
		const std::uint32_t normal = mind ? m.u32(mind + 4) : 0;
		const std::uint32_t list = model ? m.u32(model) : 0;
		const std::uint32_t array = list ? m.u32(list) : 0;
		const std::uint32_t current = normal ? m.u32(normal + 8) : 0;
		if(!array || current < array) return -1;
		return int((current - array) / 0x0C);
	};
	auto state_anim = [](const game::live_memory& m, std::uint32_t data) -> std::uint16_t {
		const std::uint32_t state = m.u32(data + 4);
		const std::uint32_t anim_ref = state ? m.u32(state + 4) : 0;
		return anim_ref ? m.read<std::uint16_t>(anim_ref + 0x18) : 0xFFFF;
	};

	struct target { std::size_t node; vec3 rayman_pos; };
	constexpr target targets[] = {
		{ 33, { 48.0f, 108.9f, -4.5f } },
		{ 34, { 72.0f, 108.6f,  0.5f } },
	};

	for(const target& t : targets)
	{
		CAPTURE(t.node);
		game::live_memory m(files.memory);
		const std::uint32_t rayman = header.placements.at(0).super_object.address();
		game::interpreter vm(m, rayman);
		game::register_handlers(vm);
		game::register_dialog_handlers(vm);
		game::set_dialog_resolver(vm, files);
		vm.set_world(world);
		vm.set_animations(&bank);
		game::install_level_events(m, bank);
		std::vector<std::uint32_t> actors;
		for(const scene_node& n : tree.nodes())
			if(n.type == super_object_type::actor)
				actors.push_back(n.at.address());
		vm.set_actors(actors);
		for(const actor_set::entry& e : initial_actors.actors)
			game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
		game::install_gameplay_fixes(vm, tree, "Ski_10");

		game::input keys(m, actions);
		const std::uint32_t chicken_so = tree.node(t.node).at.address();
		const std::uint32_t chicken = vm.actor_of(chicken_so);
		const std::uint32_t chicken_data = m.u32(chicken);
		const std::uint32_t chicken_standard = m.u32(chicken + 4);
		const std::uint32_t chicken_set = m.u32(chicken + 0x14);

		// Its part of the level wakes when Rayman comes (tick 280), and 34 has further to rise.
		const int shot = t.node == 33 ? 340 : 490;
		bool chased = false;
		int hit_tick = -1;
		int die_tick = -1;
		int stiff_ticks = 0;
		bool saw_wings = false, saw_glide = false;
		bool saw_particle = false;
		vec3 death_pos{};
		std::size_t errors = 0;

		for(int tick = 0; tick < shot + 160; ++tick)
		{
			if(tick == 280)
				game::write_transform(m, rayman, { t.rayman_pos[0], t.rayman_pos[1], t.rayman_pos[2] }, { 0, 1, 0, -1, 0, 0, 0, 0, 1 });
			keys.set_key(0x39, tick >= shot && tick < shot + 5); // Space shot
			keys.step();
			vm.update_activation(actors);
			game::step(vm, actors, [&](std::uint32_t, const std::exception& e) {
				if(errors++ == 0) MESSAGE(e.what());
			});
			// Headless test: keep chicken in view (clear out-of-view bit 0x800).
			m.write<std::uint32_t>(chicken_standard + 0x24, m.u32(chicken_standard + 0x24) & ~0x800u);

			if(tick <= shot + 5 && behaviour_index(m, vm, chicken_so) == 2)
				chased = true;
			// Rears up (animation 325) while rising, then spreads its wings (324) into the glide
			// (323), from the tick after its first script pass, with the animation not frozen.
			if(const int b = hit_tick < 0 ? behaviour_index(m, vm, chicken_so) : 0; b >= 1)
			{
				const int anim = state_anim(m, chicken_data);
				if((b == 1 ? anim != 325 : anim != 324 && anim != 323) || (m.u32(chicken_standard + 0x24) & 0x2000u))
					++stiff_ticks;
				saw_wings |= anim == 324;
				saw_glide |= anim == 323; // state 2 only gets here by playing out
			}
			if(hit_tick < 0 && tick >= shot && m.u8(chicken_set + 0x65) != 0)
			{
				hit_tick = tick;
				CHECK(behaviour_index(m, vm, chicken_so) == 2);
			}
			if(hit_tick >= 0 && die_tick < 0 && state_anim(m, chicken_data) == 331)
			{
				die_tick = tick;
				saw_particle = !vm.particles().all().empty();
				const auto placed = game::global_placement(m, chicken_so);
				REQUIRE(placed);
				death_pos = { placed->m[0][3], placed->m[1][3], placed->m[2][3] };
			}
		}

		CHECK(errors == 0);
		REQUIRE(chased);
		CHECK(stiff_ticks <= 1);
		CHECK(saw_wings);
		if(t.node == 33) CHECK(saw_glide); // 34 is shot soon after its chase starts
		REQUIRE(hit_tick > shot);
		REQUIRE(die_tick == hit_tick + 1);
		CHECK(saw_particle);
		CHECK(m.u8(chicken_set + 0x65) == 0);
		const std::uint32_t custom = m.u32(chicken_standard + 0x24);
		CHECK((custom & 0x38000u) == 0x38000u);
		CHECK((custom & 0x2000u) == 0u);
		CHECK_FALSE(vm.brain_runs(chicken_so));
		CHECK_FALSE(vm.mechanics_runs(chicken_so));
		// Death animation 331 (50 frames) finishes and moves to state 10 (animation 330) without moving further.
		CHECK(state_anim(m, chicken_data) == 330);
		const auto final_pos = game::global_placement(m, chicken_so);
		REQUIRE(final_pos);
		CHECK(final_pos->m[0][3] == doctest::Approx(death_pos[0]).epsilon(0.01));
		CHECK(final_pos->m[1][3] == doctest::Approx(death_pos[1]).epsilon(0.01));
		CHECK(final_pos->m[2][3] == doctest::Approx(death_pos[2]).epsilon(0.01));
	}
}

TEST_CASE("real data: the bonus race shows its instructions, takes fewer presses and restarts on A")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Bonux");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	const auto initial_actors = read_actors(files.memory, tree, bank);
	game::live_memory m(files.memory);
	game::interpreter vm(m, header.main_actor->address());
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor)
			actors.push_back(n.at.address());
	vm.set_actors(actors);
	vm.lift_view_pause = true; // no camera looks here
	for(const actor_set::entry& e : initial_actors.actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	game::install_gameplay_fixes(vm, tree, "Bonux");
	game::input keys(m, read_input_actions(files));

	const std::uint32_t leader = tree.node(5).at.address(), runner = tree.node(8).at.address();
	auto behaviour = [&] {
		const std::uint32_t mind = m.u32(m.u32(vm.actor_of(leader) + 0x0C));
		return int((m.u32(m.u32(mind + 4) + 8) - m.u32(m.u32(m.u32(mind)))) / 0x0C);
	};
	// The pad's A goes through the same rule as in the engine (feed_pad): a press on a page may not
	// jump, and once that took the button these instructions wait for (user, 2026-12-25).
	constexpr std::size_t pad_b = 10, pad_a = 11;
	game::dialogue_button page_a;
	bool a_down = false;
	keys.set_extra_button(21, 0, game::input::page_button, true);
	auto step = [&](int ticks) {
		for(int i = 0; i < ticks; ++i)
		{
			const bool held_page = game::page_holds_player(vm);
			const auto a_does = page_a.update(held_page, game::page_takes_jump(vm), a_down);
			keys.set_pad_button(0, game::input::page_button, a_does.page);
			keys.set_pad_button(0, pad_a, a_does.jump);
			keys.step();
			vm.update_activation(actors);
			game::step(vm, actors, [](std::uint32_t, const std::exception& e) { FAIL(e.what()); });
			vm.take_sounds();
		}
	};
	auto press = [&](std::size_t button, int ticks) {
		if(button == pad_a) a_down = true;
		else keys.set_pad_button(0, button, true);
		step(ticks);
		if(button == pad_a) a_down = false;
		else keys.set_pad_button(0, button, false);
		step(3);
	};
	auto page = [&] { return vm.get_variable(leader, 10).as_int(); };

	step(30);
	REQUIRE(behaviour() == 1);
	press(pad_a, 20); // held on: still only leaves the title
	CHECK(behaviour() == 2);
	CHECK(page() == 0);
	press(pad_b, 20);
	CHECK(behaviour() == 2);
	CHECK(page() == 1);
	press(pad_a, 5);
	CHECK(behaviour() == 2);
	CHECK(page() == 2);
	press(pad_a, 5);
	CHECK(behaviour() == 3); // the race

	// Five presses a second, B and A in turn, keep up with the rival (9).
	double total = 0;
	int samples = 0, ticks = 0;
	for(int i = 0; behaviour() == 3 && ticks < 60 * 120; ++i)
	{
		press(i % 2 ? pad_a : pad_b, 9);
		ticks += 12;
		if(i > 25) { total += vm.get_variable(runner, 2).as_float(); ++samples; }
	}
	CHECK(total / std::max(samples, 1) > 9.0);
	CHECK(behaviour() == 11); // won

	// The prizes are counted, then after nine seconds the game offers another race: A takes it, and
	// from the title one press starts, the instructions being known.
	for(int i = 0; behaviour() != 4 && i < 60 * 60; ++i) step(1);
	REQUIRE(behaviour() == 4);
	step(60 * 10);
	REQUIRE(behaviour() == 4);
	press(pad_a, 5);
	step(30);
	CHECK(behaviour() == 1);
	press(pad_a, 5);
	CHECK(behaviour() == 3);

	// Esc, then "Try again": neither the menu's lines nor the last race's time stay on screen.
	auto key = [&](std::uint8_t code) {
		keys.set_key(code, true);
		step(5);
		keys.set_key(code, false);
		step(20);
	};
	step(60);
	key(0x01);
	REQUIRE(vm.paused());
	REQUIRE(vm.screen_text().at(0).used);
	REQUIRE(vm.screen_text().at(1).used);
	const auto restarts = vm.restart_count;
	key(0x1C);
	CHECK(vm.restart_count == restarts + 1);
	CHECK_FALSE(vm.paused());
	CHECK(behaviour() == 1);
	CHECK(vm.screen_text().used() == 0);
}

TEST_CASE("real data: a Hall of Doors bomb explodes near Rayman and its sound outlives it (#249)")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Mapmonde");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	game::interpreter vm(m, header.main_actor->address());
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	game::apply_sound_slots(m, *game, "Mapmonde");
	const std::uint32_t bomb = tree.node(42).at.address(), hall_rayman = tree.node(28).at.address();
	std::vector<std::uint32_t> actors{ bomb };
	vm.set_actors(actors);
	const auto initial_actors = read_actors(files.memory, tree, bank);
	for(const actor_set::entry& e : initial_actors.actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	const std::uint32_t standard = m.u32(vm.actor_of(bomb) + 4);

	auto run = [&](int ticks) {
		std::vector<std::uint32_t> events;
		for(int i = 0; i < ticks; ++i)
		{
			game::step(vm, actors, [](std::uint32_t, const std::exception& e) { FAIL(e.what()); });
			for(const auto& sound : vm.take_sounds())
				if(sound.source == bomb) events.push_back(sound.event);
		}
		return events;
	};
	run(1); // the first step puts far actors to sleep
	m.write<std::uint8_t>(standard + 0x29, m.u8(standard + 0x29) | 0x6); // as procedure 84 does
	vm.restore(bomb);
	const auto before = run(30);
	CHECK(std::ranges::find(before, 0x00500000u) == before.end());
	CHECK(vm.active(bomb));
	CHECK(vm.particles().all().empty());

	const auto at = game::global_placement(m, bomb);
	REQUIRE(at);
	game::write_transform(m, hall_rayman, { at->m[0][3] + 1, at->m[1][3], at->m[2][3] }, { 1, 0, 0, 0, 1, 0, 0, 0, 1 });
	const auto after = run(8);
	CHECK(std::ranges::count(after, 0x00500000u) == 1);
	CHECK_FALSE(vm.active(bomb)); // it switches itself off in the same tick
	CHECK(vm.particles().all().size() == 22); // 2 x 9 sparks, 2 puffs, a flash, a ring

	// Its sound is one that a stop leaves to finish; the crying of the caged kids is cut.
	auto plays_out = [&](std::uint32_t id) {
		auto path = game->sound_bank(id >> 16);
		REQUIRE(path);
		const auto sounds = bnm_bank::load(*path);
		REQUIRE(sounds.event(id & 0xFFFF));
		return sounds.event(id & 0xFFFF)->plays_out();
	};
	CHECK(plays_out(0x00500000));
	CHECK_FALSE(plays_out(0x00C30000));
}

TEST_CASE("real data: shots from multiple dock angles break Ski_10's Sam cage")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Ski_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	const auto world = game::world_collision(static_collision(files.memory, tree));
	const auto actions = read_input_actions(files);
	const auto initial_actors = read_actors(files.memory, tree, bank);

	// Five positions spanning the wooden dock (including the recording's spots) facing cage node 6.
	struct vantage { const char* name; vec3 pos; };
	constexpr vantage vantages[] = {
		{ "front (recording)",     {  7.16f, -21.56f, -27.75f } },
		{ "right (recording)",     {  8.85f, -19.77f, -27.75f } },
		{ "left (recording)",      {  4.22f, -22.88f, -27.75f } },
		{ "far left dock edge",    {  2.60f, -24.80f, -27.75f } },
		{ "far right dock",        { 12.00f, -17.50f, -27.75f } },
	};
	constexpr vec3 cage_pos{ 8.71f, -32.06f, -27.03f };

	for(const vantage& v : vantages)
	{
		CAPTURE(v.name);
		game::live_memory m(files.memory);
		const std::uint32_t rayman = header.placements.at(0).super_object.address();
		game::interpreter vm(m, rayman);
		game::register_handlers(vm);
		game::register_dialog_handlers(vm);
		game::set_dialog_resolver(vm, files);
		vm.set_world(world);
		vm.set_animations(&bank);
		game::install_level_events(m, bank);
		std::vector<std::uint32_t> actors;
		for(const scene_node& n : tree.nodes())
			if(n.type == super_object_type::actor)
				actors.push_back(n.at.address());
		vm.set_actors(actors);
		for(const actor_set::entry& e : initial_actors.actors)
			game::set_global_placement(m, tree.node(e.node).at.address(), e.world);

		game::input keys(m, actions);
		const std::uint32_t cage_so = tree.node(6).at.address(), cage = vm.actor_of(cage_so);
		const std::uint32_t cage_standard = m.u32(cage + 4), cage_data = m.u32(cage);
		const std::uint32_t snake_so = tree.node(18).at.address(), snake = vm.actor_of(snake_so);
		const std::uint32_t snake_standard = m.u32(snake + 4), snake_set = m.u32(snake + 0x14);
		const float yaw = std::atan2(cage_pos[1] - v.pos[1], cage_pos[0] - v.pos[0]);
		const float c = std::cos(yaw), s = std::sin(yaw);

		std::uint32_t waiting_state = 0;
		bool damaged = false, broken = false, snake_hit = false;
		std::size_t errors = 0;
		for(int tick = 0; tick < 400; ++tick)
		{
			if(tick == 240)
			{
				// Actor front is -Y, so facing yaw has Y = (-cos, -sin, 0), X = (-sin, cos, 0).
				game::write_transform(m, rayman, { v.pos[0], v.pos[1], v.pos[2] }, { -s, c, 0, -c, -s, 0, 0, 0, 1 });
				waiting_state = m.u32(cage_data + 4);
				// Node 50 switched off the rideable Sam snake (node 18) via procedure 85.
				CHECK((m.u8(snake_standard + 0x29) & 4) == 0);
				CHECK(m.u8(cage_standard + 0x21) == 2);
			}
			keys.set_key(0x39, (tick >= 280 && tick < 285) || (tick >= 340 && tick < 345)); // two Space shots
			keys.step();
			vm.update_activation(actors);
			game::step(vm, actors, [&](std::uint32_t, const std::exception& e) {
				if(errors++ == 0) MESSAGE(e.what());
			});
			// Headless test: keep cage in view by clearing fresh-wake bit 0x800.
			m.write<std::uint32_t>(cage_standard + 0x24, m.u32(cage_standard + 0x24) & ~0x800u);
			if(tick > 240)
			{
				if(m.u8(snake_set + 0x65) != 0) snake_hit = true;
				const std::uint8_t hp = m.u8(cage_standard + 0x21);
				if(hp == 1) damaged = true;
				if(hp == 0 && m.u32(cage_data + 4) != waiting_state) broken = true;
			}
		}
		CHECK(errors == 0);
		CHECK_FALSE(snake_hit);
		CHECK(damaged);
		CHECK(broken);
	}
}

TEST_CASE("always-wake list and flag-8 sector tracking survive main actor swap")
{
	handler_fixture f;
	auto root = f.m.allocate(0x48);
	auto a = f.m.allocate(0x48), b = f.m.allocate(0x48);
	auto ad = f.m.allocate(0x88), bd = f.m.allocate(0x88);
	f.m.write<std::uint32_t>(a, 4); f.m.write(a + 4, ad);
	f.m.write<std::uint32_t>(b, 4); f.m.write(b + 4, bd);
	f.m.write(root + 8, a); f.m.write(a + 0x14, b);
	f.m.write(a + 0x1C, root); f.m.write(b + 0x1C, root);
	f.m.write(f.so + 0x1C, root);
	f.m.write(ad + 0x60, vec3{ 0.0f, -5.0f, -5.0f }); f.m.write(ad + 0x6C, vec3{ 9.0f, 5.0f, 5.0f });
	f.m.write(bd + 0x60, vec3{ 10.0f, -5.0f, -5.0f }); f.m.write(bd + 0x6C, vec3{ 20.0f, 5.0f, 5.0f });

	auto ray_t = f.m.allocate(0x58);
	f.m.write(f.so + 0x24, ray_t);
	f.m.write<std::uint32_t>(f.so + 0x30, 8); // Rayman carries super-object flag 8
	f.m.write<std::uint8_t>(f.standard + 0x29, 0x0A); // no bit 0x40 in Fix.sna

	auto ride = f.m.allocate(0x48), ride_actor = f.m.allocate(0x38), ride_std = f.m.allocate(0x34), ride_t = f.m.allocate(0x58);
	f.m.write<std::uint32_t>(ride, 2); f.m.write(ride + 4, ride_actor); f.m.write(ride_actor + 4, ride_std);
	f.m.write(ride + 0x24, ride_t); f.m.write(ride + 0x1C, root);
	f.m.write<std::uint8_t>(ride_std + 0x29, 0x02);

	auto place = [&](std::uint32_t so, float x) {
		affine p; p.m[0][3] = x;
		game::set_global_placement(f.m, so, p);
	};
	place(f.so, 1.0f);
	place(ride, 1.0f);

	std::vector<std::uint32_t> actors{ f.so, ride };
	f.vm.set_actors(actors);

	SUBCASE("GPT always-wake list (0x50056C) keeps Rayman active even if left in old sector")
	{
		f.vm.set_always_wake({ f.so });
		f.vm.update_activation(actors);
		CHECK(f.vm.active(f.so));
		f.vm.request_main_actor(ride);
		f.vm.apply_pending_main_actor();
		place(ride, 15.0f); // ride crosses into sector B while f.so stays in sector A
		f.vm.update_activation(actors);
		CHECK(f.vm.active(ride));
		CHECK(f.vm.active(f.so));
	}

	SUBCASE("flag-8 actor without always-wake still updates live sector when carried after swap")
	{
		f.vm.update_activation(actors);
		CHECK(f.vm.active(f.so));
		f.vm.request_main_actor(ride);
		f.vm.apply_pending_main_actor();
		place(ride, 15.0f);
		place(f.so, 15.0f); // carried along with ride (e.g. Ski_60)
		f.vm.update_activation(actors);
		CHECK(f.vm.active(ride));
		CHECK(f.vm.active(f.so));
	}
}

TEST_CASE("real data: GPT always-wake list (0x50056C) parses across all 70 levels")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	int populated = 0;
	for(const std::string& level : game->game_dsb().levels)
	{
		CAPTURE(level);
		level_files files = load_level_files(*game, level);
		level_header header = read_level_header(files);
		if(!header.always_wake.empty()) ++populated;
		if(level == "Rodeo_40" || level == "Morb_10") REQUIRE_FALSE(header.always_wake.empty());
		for(const memory_location& so : header.always_wake)
			CHECK(files.memory.read_u32(so) == 2);
		if(level == "Ski_10")
		{
			REQUIRE(header.main_actor);
			CHECK(header.always_wake.size() == 12);
			CHECK(std::ranges::find(header.always_wake, *header.main_actor) != header.always_wake.end());
			CHECK(std::ranges::find(header.always_wake, header.placements.at(2).super_object) != header.always_wake.end());
		}
		else if(level == "Chase_10" || level == "Chase_22")
		{
			REQUIRE(header.main_actor);
			CHECK(std::ranges::find(header.always_wake, *header.main_actor) != header.always_wake.end());
		}
	}
	CHECK(populated == 70);
}

TEST_CASE("real data: Ski_60 returns to the tow after a bomb or pole impact")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Ski_60");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	const auto world = game::world_collision(static_collision(files.memory, tree));
	const auto actions = read_input_actions(files);
	const auto initial_actors = read_actors(files.memory, tree, bank);

	game::live_memory m(files.memory);
	REQUIRE(header.main_actor);
	const std::uint32_t rayman = header.main_actor->address();
	game::interpreter vm(m, rayman);
	{
		std::vector<std::uint32_t> always_wake;
		always_wake.reserve(header.always_wake.size());
		for(const auto& so : header.always_wake) always_wake.push_back(so.address());
		vm.set_always_wake(std::move(always_wake));
	}
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(world);
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor)
			actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const actor_set::entry& e : initial_actors.actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);

	game::input keys(m, actions);
	const auto rider = tree.node(23).at.address();
	const auto snake = tree.node(24).at.address();
	const auto mind = m.u32(m.u32(vm.actor_of(rider) + 0xC));
	const auto normal = m.u32(mind + 4);
	const auto behaviours = m.u32(m.u32(m.u32(mind)));
	auto riding = [&](unsigned index) { return m.u32(normal + 8) == behaviours + 12 * index; };
	auto step = [&] {
		keys.step();
		game::step(vm, actors, [](std::uint32_t, const std::exception& e) { FAIL(e.what()); });
	};

	game::install_gameplay_fixes(vm, tree, "Ski_60");
	bool pole = false, bitten = false;
	SUBCASE("first falling bomb, then steer clear") {}
	SUBCASE("bitten in the tick Rayman is given back") { bitten = true; }
	SUBCASE("recorded L4 pole approach, then jump the bomb") { pole = true; }
	for(int attempt = 0; attempt < 2; ++attempt)
	{
		for(int i = 0; i < 75; ++i) step();
		REQUIRE(vm.main_actor() == rider);
		REQUIRE(riding(3));
		// The tow's drone runs while Ssssam pulls him, and stops with the crash (below).
		auto towed = [&] {
			const double sprayed = vm.particles().last_streaks(rider);
			return game::on_tow("Ski_60", 23, sprayed < 0 ? -1.0 : vm.clock() / 1000.0 - sprayed);
		};
		for(int i = 0; i < 12; ++i)
		{
			CHECK(towed());
			step();
		}
		auto p = game::global_placement(m, rider);
		auto sam = game::global_placement(m, snake);
		REQUIRE(p);
		REQUIRE(sam);
		CHECK(p->m[1][3] < -4830);
		CHECK(p->m[2][3] == doctest::Approx(-3505.552).epsilon(0.000001));
		CHECK(p->m[1][3] - sam->m[1][3] == doctest::Approx(14).epsilon(0.1));

		for(int i = 87; i < 360 && !riding(10); ++i)
		{
			if(pole && i == 280)
				game::write_transform(m, rider, {-2843.131f, -4934.696f, -3505.552f},
					{0.991f, 0.136f, 0, -0.136f, 0.991f, 0, 0, 0, 1});
			step();
		}
		REQUIRE(riding(10));
		p = game::global_placement(m, rider);
		REQUIRE(p);
		CHECK(std::abs(p->m[1][3] - (pole ? -4934.906f : -4957.797f)) < 1);
		if(bitten)
		{
			// What a hit in that tick leaves behind: Rayman a passenger again (behaviour 10).
			step();
			const auto his_mind = m.u32(m.u32(vm.actor_of(rayman) + 0xC)), his = m.u32(his_mind + 4), list = m.u32(m.u32(m.u32(his_mind)));
			REQUIRE(m.u32(his + 8) == list + 12 * 9);
			vm.change_behaviour(his, list + 12 * 10, true);
		}
		for(int i = 0; i < 150 && !vm.restart_requested; ++i) step();
		CHECK_FALSE(towed());
		REQUIRE(vm.main_actor() == rayman);
		REQUIRE(vm.restart_requested);
		step();
		CHECK(vm.restart_count == attempt + 1);
		CHECK(vm.clock() == 16);
		CHECK(vm.frame_number() == 1);
		CHECK(vm.missing.empty());
	}

	// On the third ride, avoid the first bomb with the normal controls.
	int quiet_in_air = 0;
	for(int tick = 1; tick <= 480; ++tick)
	{
		keys.set_key(0xCD, !pole && tick >= 300 && tick < 350); // Right
		keys.set_key(0x1E, pole && tick >= 305 && tick < 345); // A
		step();
		if(tick == 330)
		{
			auto p = game::global_placement(m, rider);
			REQUIRE(p);
			if(pole)
			{
				CHECK(p->m[2][3] > -3503);
				if(vm.clock() / 1000.0 - vm.particles().last_streaks(rider) > game::spray_gap) ++quiet_in_air;
			}
			else CHECK(p->m[0][3] < -2846);
		}
	}
	auto beyond = game::global_placement(m, rider);
	REQUIRE(beyond);
	CHECK(beyond->m[1][3] < -5000);
	CHECK(quiet_in_air == (pole ? 1 : 0)); // the drone pauses in the jump
	CHECK(vm.main_actor() == rider);
	CHECK(vm.restart_count == 2);
	CHECK(vm.missing.empty());
}

TEST_CASE("real data: falling off Ssssam in Ski_10 plays water death and respawns Rayman")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Ski_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	const auto world = game::world_collision(static_collision(files.memory, tree));
	const auto actions = read_input_actions(files);
	const auto initial_actors = read_actors(files.memory, tree, bank);

	game::live_memory m(files.memory);
	REQUIRE(header.main_actor);
	const std::uint32_t rayman = header.main_actor->address();
	game::interpreter vm(m, rayman);
	{
		std::vector<std::uint32_t> always_wake;
		always_wake.reserve(header.always_wake.size());
		for(const auto& so : header.always_wake) always_wake.push_back(so.address());
		vm.set_always_wake(std::move(always_wake));
	}
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(world);
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor)
			actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const actor_set::entry& e : initial_actors.actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);

	// Story bit 852 marks Sam freed from the dock cage (node 50 removes itself and leaves node 18 active).
	REQUIRE(vm.set_story_bit(actors, 852));

	game::input keys(m, actions);
	const std::uint32_t cage_so = tree.node(6).at.address();
	const std::uint32_t sam_so = tree.node(18).at.address();
	const std::uint32_t ski_so = tree.node(24).at.address();
	const std::uint32_t rayman_actor = vm.actor_of(rayman);
	const std::uint32_t rayman_data = m.u32(rayman_actor);
	const std::uint32_t rayman_std = m.u32(rayman_actor + 4);
	constexpr float yaw = -79.0f * 3.14159265f / 180.0f;
	const float c = std::cos(yaw), s = std::sin(yaw);

	bool started_ride = false, rayman_ever_slept = false, returned_to_rayman = false;
	bool saw_water_death = false, respawned_idle = false;
	std::size_t errors = 0;
	for(int tick = 0; tick < 1200; ++tick)
	{
		if(tick == 240)
			vm.remove(cage_so);
		if(tick == 250)
			game::write_transform(m, rayman, { 7.51f, -20.90f, -27.75f }, { -s, c, 0, -c, -s, 0, 0, 0, 1 });
		keys.set_key(0x39, tick >= 260 && tick < 275); // Space shot to grab Sam
		keys.step();
		game::step(vm, actors, [&](std::uint32_t, const std::exception& e) {
			if(errors++ == 0) MESSAGE(e.what());
		});
		// Headless test: clear fresh-wake bit 0x800 on active actors, matching ortool run.
		for(std::uint32_t so : actors)
			if(vm.active(so))
				if(auto a = vm.actor_of(so); a && m.contains(a + 4, 4))
					if(auto st = m.u32(a + 4); st && m.contains(st + 0x24, 4))
						m.write<std::uint32_t>(st + 0x24, m.u32(st + 0x24) & ~0x800u);

		if(vm.main_actor() == ski_so)
			started_ride = true;
		if(started_ride && (m.u8(rayman_std + 0x29) & 4) == 0)
			rayman_ever_slept = true;
		if(started_ride && vm.main_actor() == rayman)
		{
			returned_to_rayman = true;
			const std::uint32_t state = m.u32(rayman_data + 4);
			if(state == 0x001A9538u) // water death state
				saw_water_death = true;
			if(saw_water_death && state == 0x001A2510u) // standing idle back at the dock
			{
				auto p = game::global_placement(m, rayman);
				if(p && std::hypot(p->m[0][3] - 4.13f, p->m[1][3] - (-21.88f)) < 2.0f)
				{
					respawned_idle = true;
					break;
				}
			}
		}
	}
	CHECK(errors == 0);
	CHECK(started_ride);
	CHECK_FALSE(rayman_ever_slept);
	CHECK(returned_to_rayman);
	CHECK(saw_water_death);
	CHECK(respawned_idle);
	auto sam_pos = game::global_placement(m, sam_so);
	REQUIRE(sam_pos);
	CHECK(std::hypot(sam_pos->m[0][3] - 8.93f, sam_pos->m[1][3] - (-28.47f)) < 1.0f);
}

TEST_CASE("real data: Ski_60 rider steering lateral speed, swing and return behind Ssssam")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Ski_60");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	const auto world = game::world_collision(static_collision(files.memory, tree));
	const auto actions = read_input_actions(files);
	const auto initial_actors = read_actors(files.memory, tree, bank);
	REQUIRE(header.main_actor);

	auto run = [&](std::uint8_t hold_key) {
		game::live_memory m(files.memory);
		const std::uint32_t rayman = header.main_actor->address();
		game::interpreter vm(m, rayman);
		std::vector<std::uint32_t> always_wake;
		for(const auto& so : header.always_wake) always_wake.push_back(so.address());
		vm.set_always_wake(std::move(always_wake));
		game::register_handlers(vm);
		game::register_dialog_handlers(vm);
		game::set_dialog_resolver(vm, files);
		vm.set_world(world);
		vm.set_animations(&bank);
		game::install_level_events(m, bank);
		std::vector<std::uint32_t> actors;
		for(const scene_node& n : tree.nodes())
			if(n.type == super_object_type::actor)
				actors.push_back(n.at.address());
		vm.set_actors(actors);
		for(const actor_set::entry& e : initial_actors.actors)
			game::set_global_placement(m, tree.node(e.node).at.address(), e.world);

		game::input keys(m, actions);
		const std::uint32_t rider = tree.node(23).at.address();
		const std::uint32_t snake = tree.node(24).at.address();
		const std::uint32_t rider_base = m.u32(m.u32(vm.actor_of(rider) + 8));

		struct sample { float x = 0, y = 0, z = 0, vx = 0, vy = 0, dist_to_sam = 0; };
		std::map<int, sample> out;
		for(int tick = 0; tick <= 150; ++tick)
		{
			if(hold_key) keys.set_key(hold_key, tick >= 80 && tick < 120);
			keys.step();
			game::step(vm, actors, [](std::uint32_t, const std::exception& e) { FAIL(e.what()); });
			if(tick == 75 || tick == 90 || tick == 100 || tick == 120 || tick == 130 || tick == 150)
			{
				auto p = game::global_placement(m, rider);
				auto s = game::global_placement(m, snake);
				REQUIRE(p);
				REQUIRE(s);
				out[tick] = {
					p->m[0][3], p->m[1][3], p->m[2][3],
					m.f32(rider_base + 0x3C), m.f32(rider_base + 0x40),
					std::hypot(p->m[0][3] - s->m[0][3], p->m[1][3] - s->m[1][3])
				};
			}
		}
		REQUIRE(vm.main_actor() == rider);
		CHECK(vm.missing.empty());
		return out;
	};

	const auto straight = run(0);
	const auto left = run(0xCB);
	const auto right = run(0xCD);

	// Straight tow behind Ssssam: ~14 units trailing distance at ~29 units/s on the water surface.
	CHECK(straight.at(75).z == doctest::Approx(-3505.552f).epsilon(0.001));
	CHECK(straight.at(120).dist_to_sam == doctest::Approx(14.0f).epsilon(0.25));
	CHECK(straight.at(120).vy == doctest::Approx(-28.98f).epsilon(0.5));
	// Holding Left for 10 ticks (80..90) swings laterally (+X) at ~+8.40 units/s (+12.5 over straight),
	// reaching ~+6.05 units lateral offset at release (tick 120) and swinging back after release.
	CHECK(left.at(90).vx == doctest::Approx(8.40f).epsilon(0.3));
	CHECK(left.at(90).x - straight.at(90).x == doctest::Approx(1.52f).epsilon(0.15));
	CHECK(left.at(120).x - straight.at(120).x == doctest::Approx(6.05f).epsilon(0.25));
	CHECK(left.at(150).vx < -10.0f);
	CHECK(left.at(150).x - straight.at(150).x < left.at(130).x - straight.at(130).x);
	// Holding Right for 10 ticks (80..90) swings symmetrically (-X) at ~-16.17 units/s (-12.1 over straight).
	CHECK(right.at(90).vx == doctest::Approx(-16.17f).epsilon(0.3));
	CHECK(right.at(90).x - straight.at(90).x == doctest::Approx(-1.53f).epsilon(0.15));
	CHECK(right.at(120).x - straight.at(120).x == doctest::Approx(-6.74f).epsilon(0.25));
}

TEST_CASE("real data: Chase_22 opening ride hands Rayman over on the walkway like the real game")
{
	// The level starts with a scripted ride (a generated double of Rayman) that carries him from
	// y 6.1 to about y 17.5 along the walkway and then gives control back. Real game
	// (r2record bayou_full, 2026-12-20): spawned at z 2.146, gone after ~0.93 s with Rayman at
	// (0.119, 17.491, 1.764). Before 0064a83 ours flew off along -Z and softlocked (#70).
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Chase_22");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	const auto world = game::world_collision(static_collision(files.memory, tree));
	const auto initial_actors = read_actors(files.memory, tree, bank);
	REQUIRE(header.main_actor);

	game::live_memory m(files.memory);
	const std::uint32_t rayman = header.main_actor->address();
	game::interpreter vm(m, rayman);
	std::vector<std::uint32_t> always_wake;
	for(const auto& so : header.always_wake) always_wake.push_back(so.address());
	vm.set_always_wake(std::move(always_wake));
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(world);
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor)
			actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const actor_set::entry& e : initial_actors.actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);

	for(int tick = 0; tick < 150; ++tick)
		game::step(vm, actors, [](std::uint32_t, const std::exception& e) { FAIL(e.what()); });

	auto p = game::global_placement(m, rayman);
	REQUIRE(p);
	// Ours ends at (0.13, 17.30, 1.77).
	CHECK(std::abs(p->m[0][3] - 0.12f) < 0.1f);
	CHECK(std::abs(p->m[1][3] - 17.49f) < 0.35f);
	CHECK(std::abs(p->m[2][3] - 1.76f) < 0.1f);
	CHECK(vm.main_actor() == rayman);
}

TEST_CASE("real data: Ski_10 rider climbs Ramp 1 via swept-sphere dynamics without spinning backwards")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Ski_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	const auto world = game::world_collision(static_collision(files.memory, tree));
	const auto actions = read_input_actions(files);
	const auto initial_actors = read_actors(files.memory, tree, bank);

	game::live_memory m(files.memory);
	REQUIRE(header.main_actor);
	const std::uint32_t rayman = header.main_actor->address();
	game::interpreter vm(m, rayman);
	{
		std::vector<std::uint32_t> always_wake;
		for(const auto& so : header.always_wake) always_wake.push_back(so.address());
		vm.set_always_wake(std::move(always_wake));
	}
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(world);
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor)
			actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const actor_set::entry& e : initial_actors.actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	REQUIRE(vm.set_story_bit(actors, 852));

	game::input keys(m, actions);
	const std::uint32_t cage_so = tree.node(6).at.address();
	const std::uint32_t ski_so = tree.node(24).at.address();
	const std::uint32_t ski_actor = vm.actor_of(ski_so);
	const std::uint32_t ski_base = m.u32(m.u32(ski_actor + 8));
	const std::uint32_t ski_mind = m.u32(m.u32(ski_actor + 0xC));
	const std::uint32_t ski_normal = m.u32(ski_mind + 4);
	const std::uint32_t ski_behaviours = m.u32(m.u32(m.u32(ski_mind)));
	auto ski_beh = [&](unsigned index) { return m.u32(ski_normal + 8) == ski_behaviours + 12 * index; };

	// Recorded ski10_ride_full keyboard spans from dock grab through Ramp 1 landing.
	struct span { std::uint8_t key; int from, to; };
	const span spans[] = {
		{ 0x39, 260, 275 }, // Space: grab Ssssam
		{ 0xCB, 410, 417 }, // Left turn
		{ 0xCD, 436, 441 }, // Right
		{ 0xCB, 448, 457 }, // Left
		{ 0xCB, 482, 489 }, // Left
		{ 0xCB, 506, 512 }, // Left
		{ 0x1E, 518, 523 }, // A: jump onto Ramp 1
		{ 0xCB, 534, 567 }, // Left
		{ 0xCD, 578, 620 }, // Right
	};
	constexpr float rad = -54.0f * 0.01745329f;
	const float fx = std::cos(rad), fy = std::sin(rad);

	int ramp_enter_tick = -1, ramp_launch_tick = -1;
	float peak_ramp_vz = 0.0f, launch_vz = 0.0f, launch_yaw_deg = 180.0f;
	float left_turn_yaw = 0.0f, left_turn_vx = 0.0f;
	bool landed_after_ramp = false, died = false;
	for(int tick = 0; tick <= 615; ++tick)
	{
		if(tick == 240) vm.remove(cage_so);
		if(tick == 250)
			game::write_transform(m, rayman, { 4.253f, -22.078f, -27.749f }, { -fy, fx, 0, -fx, -fy, 0, 0, 0, 1 });
		std::array<bool, 256> down{};
		for(const auto& s : spans)
			if(tick >= s.from && tick < s.to) down[s.key] = true;
		for(std::uint8_t k : { std::uint8_t(0x39), std::uint8_t(0xCB), std::uint8_t(0xCD), std::uint8_t(0x1E) })
			keys.set_key(k, down[k]);
		keys.step();
		game::step(vm, actors, [](std::uint32_t, const std::exception& e) { FAIL(e.what()); });
		for(std::uint32_t so : actors)
			if(vm.active(so))
				if(auto a = vm.actor_of(so); a && m.contains(a + 4, 4))
					if(auto st = m.u32(a + 4); st && m.contains(st + 0x24, 4))
						m.write<std::uint32_t>(st + 0x24, m.u32(st + 0x24) & ~0x800u);

		if(tick == 416) // end of 7-tick Left turn (real ski10_ride_full rt=130: yaw +23.64 deg, vx +10.76)
		{
			auto p = game::global_placement(m, ski_so);
			REQUIRE(p);
			left_turn_yaw = std::atan2(p->m[1][0], p->m[0][0]) * 57.29578f;
			left_turn_vx = m.f32(ski_base + 0x3C);
		}
		if(tick >= 540 && tick <= 560)
		{
			const float vz = m.f32(ski_base + 0x44);
			if(ski_beh(4))
			{
				if(ramp_enter_tick < 0) ramp_enter_tick = tick;
				peak_ramp_vz = std::max(peak_ramp_vz, vz);
			}
			else if(ramp_enter_tick >= 0 && ramp_launch_tick < 0 && ski_beh(1))
			{
				ramp_launch_tick = tick;
				launch_vz = vz;
				auto p = game::global_placement(m, ski_so);
				REQUIRE(p);
				launch_yaw_deg = std::atan2(p->m[1][0], p->m[0][0]) * 57.29578f;
			}
		}
		if(ramp_launch_tick >= 0 && tick > ramp_launch_tick + 20 && ski_beh(9))
			landed_after_ramp = true;
		if(ski_beh(10))
			died = true;
	}
	CHECK(left_turn_yaw == doctest::Approx(23.74f).epsilon(0.5));
	CHECK(left_turn_vx == doctest::Approx(10.82f).epsilon(0.4));
	REQUIRE(ramp_enter_tick >= 544);
	REQUIRE(ramp_enter_tick <= 550);
	REQUIRE(ramp_launch_tick > ramp_enter_tick);
	CHECK(ramp_launch_tick - ramp_enter_tick <= 6); // leaves ramp lip cleanly (real: 4 ticks)
	CHECK(peak_ramp_vz > 10.0f); // 0x437E60 3D ramp climb (real peak +14.04; old vertical raycast gave 0)
	CHECK(launch_vz >= 20.0f); // beh 4 -> beh 1 jump launch (+23 u/s)
	CHECK(std::abs(launch_yaw_deg - (-30.4f)) < 5.0f); // real -30.2 deg (old raycast spun to -178 deg)
	CHECK(landed_after_ramp);
	CHECK_FALSE(died);
}

TEST_CASE("screen-pass procedures 409/410/411 set super-object flag 0x21, skip sector following, and wake across sector changes")
{
	handler_fixture f;
	auto root = f.m.allocate(0x48);
	auto sec_a = f.m.allocate(0x48), sec_b = f.m.allocate(0x48);
	auto da = f.m.allocate(0x88), db = f.m.allocate(0x88);
	f.m.write<std::uint32_t>(sec_a, 4); f.m.write(sec_a + 4, da);
	f.m.write<std::uint32_t>(sec_b, 4); f.m.write(sec_b + 4, db);
	f.m.write(root + 8, sec_a); f.m.write(sec_a + 0x14, sec_b);
	f.m.write(sec_a + 0x1C, root); f.m.write(sec_b + 0x1C, root);
	f.m.write(f.so + 0x1C, root);
	f.m.write(da + 0x60, vec3{ 0.0f, -5.0f, -5.0f }); f.m.write(da + 0x6C, vec3{ 9.0f, 5.0f, 5.0f });
	f.m.write(db + 0x60, vec3{ 10.0f, -5.0f, -5.0f }); f.m.write(db + 0x6C, vec3{ 20.0f, 5.0f, 5.0f });

	auto ray_t = f.m.allocate(0x58);
	f.m.write(f.so + 0x24, ray_t);
	f.m.write<std::uint8_t>(f.standard + 0x29, 0x0A);

	auto make_actor = [&](std::uint32_t so_flags) {
		auto so = f.m.allocate(0x48), actor = f.m.allocate(0x38), std_g = f.m.allocate(0x34), tr = f.m.allocate(0x58);
		f.m.write<std::uint32_t>(so, 2); f.m.write(so + 4, actor); f.m.write(actor + 4, std_g);
		f.m.write(so + 0x24, tr); f.m.write(so + 0x1C, root); f.m.write(so + 0x30, so_flags);
		f.m.write(std_g + 0x0C, so);
		f.m.write<std::uint8_t>(std_g + 0x29, 0x0A); // present, no bit 0x40
		return so;
	};
	// Neither actor is in always_wake or carries bit 0x40; screen_plain has no mask 8 (like Morb_00 node 60),
	// screen_mask8 carries mask 8 (like Jail_10 node 4), bystander stays in sector A without entering screen pass.
	auto screen_plain = make_actor(0);
	auto screen_mask8 = make_actor(8);
	auto third = make_actor(0), fourth = make_actor(0);
	auto bystander = make_actor(0);
	// Save screen_mask8 in sec_a's actor list (matching level actors like Jail_10 node 4).
	auto sec_a_entry = f.m.allocate(8);
	f.m.write(sec_a_entry, screen_mask8);
	f.m.write<std::uint32_t>(sec_a_entry + 4, 0);
	f.m.write(da, sec_a_entry);
	f.m.write<std::uint32_t>(da + 8, 1);

	auto place = [&](std::uint32_t so, float x) {
		affine p; p.m[0][3] = x;
		game::set_global_placement(f.m, so, p);
	};
	place(f.so, 1.0f);
	place(screen_plain, 1.0f);
	place(screen_mask8, 1.0f);
	place(third, 1.0f);
	place(fourth, 1.0f);
	place(bystander, 1.0f);

	std::vector<std::uint32_t> actors{ f.so, screen_plain, screen_mask8, bystander, third, fourth };
	f.vm.set_actors(actors);
	f.vm.update_activation(actors);
	REQUIRE(f.vm.active(screen_plain));
	REQUIRE(f.vm.active(screen_mask8));
	REQUIRE(f.vm.active(bystander));

	// Register in a different order from allocation (via actor: override).
	auto call_on = [&](std::uint32_t target_so, std::uint32_t proc, std::initializer_list<game::value> args) {
		auto prev = f.so;
		f.so = target_so;
		f.procedure(proc, args);
		f.so = prev;
	};
	call_on(screen_plain, 409, { f.integer(-5), f.integer(-5), f.integer(0) });
	call_on(fourth, 409, { f.integer(-5), f.integer(-5), f.integer(0) });
	call_on(screen_mask8, 409, { f.integer(-5), f.integer(-5), f.integer(0) });
	call_on(third, 409, { f.integer(-5), f.integer(-5), f.integer(0) });
	auto check_order = [&](std::vector<std::uint32_t> expected) {
		std::vector<std::uint32_t> actual;
		for(auto so : f.vm.run_order)
			if(f.vm.screen_objects().contains(so)) actual.push_back(so);
		CHECK(actual == expected);
	};
	CHECK((f.m.u32(screen_plain + 0x30) & 0x21u) == 0x21u);
	CHECK((f.m.u32(screen_mask8 + 0x30) & 0x21u) == 0x21u);

	// Reprojecting both screen objects into sector B (outside Rayman's wake region) must NOT sleep them.
	place(screen_plain, 15.0f);
	place(screen_mask8, 15.0f);
	place(bystander, 15.0f);
	f.vm.update_activation(actors);
	CHECK(f.vm.active(screen_plain));
	CHECK(f.vm.active(screen_mask8));
	CHECK_FALSE(f.vm.active(bystander));

	// When Rayman crosses into sector B, screen-pass actors wake via 0x40B620 -> 0x45B990 even without always_wake.
	place(bystander, 1.0f);
	place(f.so, 15.0f);
	f.vm.update_activation(actors);
	CHECK(f.vm.active(screen_plain));
	CHECK(f.vm.active(screen_mask8));
	CHECK_FALSE(f.vm.active(bystander));

	check_order({screen_plain, fourth, screen_mask8, third});

	// Procedure 411 clears 0x21 and reattaches to Rayman's current sector (sector B).
	call_on(screen_plain, 411, {});
	CHECK((f.m.u32(screen_plain + 0x30) & 0x21u) == 0u);
	CHECK_FALSE(f.vm.screen_objects().contains(screen_plain));
	CHECK(f.vm.actor_sector(screen_plain) == sec_b);

	// Moving Rayman back to sector A now sleeps screen_plain (left in sector B), while screen_mask8 stays awake.
	place(f.so, 1.0f);
	f.vm.update_activation(actors);
	CHECK_FALSE(f.vm.active(screen_plain));
	CHECK(f.vm.active(screen_mask8));

	check_order({third, fourth, screen_mask8}); // last replaces the removed first entry
	f.procedure(413, { f.integer(1) });
	CHECK(f.vm.screen_object_stacked(third));
	f.vm.remove(fourth);
	call_on(bystander, 409, { f.integer(-5), f.integer(-5), f.integer(0) });
	f.procedure(413, { f.integer(0) });
	CHECK_FALSE(f.vm.screen_object_stacked(third));
	CHECK_FALSE(f.vm.screen_objects().contains(bystander));
	place(f.so, 15.0f);
	f.vm.update_activation(actors);
	check_order({screen_mask8, third});

	// Procedure 410 also sets 0x21, and vm.remove() clears 0x21 (0x40C0C0 -> 0x45B9F0).
	call_on(bystander, 410, { game::value::real(0.0f), game::value::real(-1.2f), game::value::real(1.0f) });
	CHECK((f.m.u32(bystander + 0x30) & 0x21u) == 0x21u);
	f.vm.remove(bystander);
	CHECK((f.m.u32(bystander + 0x30) & 0x21u) == 0u);
}

TEST_CASE("real data: Jail_10 intro submits the Rayman 2 title logo tiles (kinds 170/171) at ~72 s")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Jail_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	const auto world = game::world_collision(static_collision(files.memory, tree, true));
	const auto actions = read_input_actions(files);
	const auto initial_actors = read_actors(files.memory, tree, bank);

	game::live_memory m(files.memory);
	REQUIRE(header.main_actor);
	const std::uint32_t rayman = header.main_actor->address();
	game::interpreter vm(m, rayman);
	{
		std::vector<std::uint32_t> always_wake;
		always_wake.reserve(header.always_wake.size());
		for(const auto& so : header.always_wake) always_wake.push_back(so.address());
		vm.set_always_wake(std::move(always_wake));
	}
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(world);
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor)
			actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const actor_set::entry& e : initial_actors.actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);

	game::input keys(m, actions);
	const std::uint32_t director = tree.node(4).at.address();
	bool saw_tiles_before = false, saw_full_logo = false, director_ever_slept = false;
	std::size_t errors = 0;
	for(int tick = 0; tick < 4600; ++tick)
	{
		keys.step();
		game::step(vm, actors, [&](std::uint32_t, const std::exception& e) {
			if(errors++ == 0) MESSAGE(e.what());
		});
		for(std::uint32_t so : actors)
			if(vm.active(so))
				if(auto a = vm.actor_of(so); a && m.contains(a + 4, 4))
					if(auto st = m.u32(a + 4); st && m.contains(st + 0x24, 4))
						m.write<std::uint32_t>(st + 0x24, m.u32(st + 0x24) & ~0x800u);
		if(tick >= 1)
		{
			if(!vm.active(director)) director_ever_slept = true;
			if(tick == 1) CHECK((m.u32(director + 0x30) & 0x21u) == 0x21u);
		}
		if(tick == 4100)
			saw_tiles_before = !vm.particles().screen_tile_images().empty();
		if(tick == 4320) // 72 s: Rayman 2 logo at full visibility
		{
			const auto tiles = vm.particles().screen_tile_images();
			CHECK(tiles.size() == 18);
			bool all_valid = tiles.size() == 18;
			for(const auto& tile : tiles)
				all_valid = all_valid && tile.material != 0 && tile.second[2] > 200.0f;
			saw_full_logo = all_valid;
		}
	}
	CHECK(errors == 0);
	CHECK_FALSE(director_ever_slept);
	CHECK_FALSE(saw_tiles_before);
	CHECK(saw_full_logo);
	CHECK(vm.particles().screen_tile_images().empty()); // faded out by 4600 ticks (~76.7 s)
}

TEST_CASE("real data: Jail_10 intro shows the ship prisoner counter and requests jail_20 at the end")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Jail_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	const auto world = game::world_collision(static_collision(files.memory, tree, true));
	const auto actions = read_input_actions(files);
	const auto initial_actors = read_actors(files.memory, tree, bank);

	game::live_memory m(files.memory);
	REQUIRE(header.main_actor);
	const std::uint32_t rayman = header.main_actor->address();
	game::interpreter vm(m, rayman);
	{
		std::vector<std::uint32_t> always_wake;
		always_wake.reserve(header.always_wake.size());
		for(const auto& so : header.always_wake) always_wake.push_back(so.address());
		vm.set_always_wake(std::move(always_wake));
	}
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(world);
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor)
			actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const actor_set::entry& e : initial_actors.actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);

	game::input keys(m, actions);
	const std::uint32_t director = tree.node(4).at.address();
	int counter_min = 0, counter_max = 0;
	bool saw_counter_visible = false, rayman_fell = false;
	int requested_tick = -1;
	std::size_t errors = 0;
	for(int tick = 0; tick < 6000; ++tick)
	{
		keys.step();
		game::step(vm, actors, [&](std::uint32_t, const std::exception& e) {
			if(errors++ == 0) MESSAGE(e.what());
		});
		for(std::uint32_t so : actors)
			if(vm.active(so))
				if(auto a = vm.actor_of(so); a && m.contains(a + 4, 4))
					if(auto st = m.u32(a + 4); st && m.contains(st + 0x24, 4))
						m.write<std::uint32_t>(st + 0x24, m.u32(st + 0x24) & ~0x800u);
		if(tick >= 5180 && tick <= 5520) // ~86.3..92 s: ship prisoner counter in slot 26
		{
			const auto& slot = vm.screen_text().at(26);
			if(slot.used && slot.alpha > 0 && slot.x == 700 && slot.y == 620 && slot.size == 20 && !slot.text.empty())
			{
				const int value = std::atoi(slot.text.c_str());
				if(value >= 18900)
				{
					saw_counter_visible = true;
					if(counter_min == 0 || value < counter_min) counter_min = value;
					if(value > counter_max) counter_max = value;
				}
			}
		}
		if(auto p = game::global_placement(m, rayman); p && p->m[2][3] < 320.0f)
			rayman_fell = true;
		if(!vm.level_request.empty())
		{
			requested_tick = tick;
			break;
		}
	}
	CHECK(errors == 0);
	CHECK(vm.active(director));
	CHECK(saw_counter_visible);
	CHECK(counter_min >= 18900);
	CHECK(counter_max > counter_min);
	CHECK(counter_max >= 18915);
	CHECK_FALSE(rayman_fell);
	CHECK(requested_tick >= 5900);
	CHECK(requested_tick <= 5960);
	CHECK(vm.level_request == "jail_20");
}

TEST_CASE("real data: Rodeo_10 camera follows Rayman down the narrow hole (cards 9, 13)")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	level_files files = load_level_files(*data, "Rodeo_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	game::live_memory memory(files.memory);
	const auto rayman = header.placements.at(0).super_object.address();
	game::interpreter vm(memory, rayman);
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(memory, bank);
	game::apply_sound_slots(memory, *data, "Rodeo_10");
	std::vector<std::uint32_t> actors;
	std::uint32_t camera_so = 0;
	for(const auto& node : tree.nodes())
		if(node.type == super_object_type::actor)
		{
			actors.push_back(node.at.address());
			std::uint32_t a = memory.u32(node.at.address() + 4);
			if(!camera_so && a && memory.contains(a + 0x10, 4) && memory.u32(a + 0x10))
				camera_so = node.at.address();
		}
	REQUIRE(camera_so != 0);
	vm.set_actors(actors);
	for(const auto& entry : read_actors(files.memory, tree, bank).actors)
		game::set_global_placement(memory, tree.node(entry.node).at.address(), entry.world);
	game::input keys(memory, read_input_actions(files));

	bool saw_mode1_search = false, saw_relocation = false;
	for(int tick = 0; tick < 1650; ++tick)
	{
		if(tick == 1)
		{
			// Open sliding hatch node 20 naturally via its trigger actor's custom bit 28.
			std::uint32_t hatch = tree.node(20).at.address();
			std::uint32_t trigger = vm.get_variable(hatch, 1).word();
			if(vm.actor_of(trigger)) trigger = vm.actor_of(trigger);
			std::uint32_t standard = trigger && memory.contains(trigger + 4, 4) ? memory.u32(trigger + 4) : 0;
			REQUIRE(standard != 0);
			memory.write<std::uint32_t>(standard + 0x24, memory.u32(standard + 0x24) | (1u << 27));
		}
		if(tick == 1300)
		{
			// Place Rayman just before the open hole at (20, 18, -12.5) and seed the card #9 camera spot.
			const vec3 eye_pos{ 14.1f, 10.4f, -4.9f }, aim_pos{ 17.5f, 14.5f, -11.15f };
			if(auto pose = game::global_placement(memory, camera_so))
			{
				vec3 y{ eye_pos[0] - aim_pos[0], eye_pos[1] - aim_pos[1], eye_pos[2] - aim_pos[2] };
				float len = std::sqrt(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]);
				for(float& c : y) c /= len;
				float horiz = std::hypot(y[0], y[1]);
				vec3 x{ y[1] / horiz, -y[0] / horiz, 0 };
				vec3 z{ x[1] * y[2], -x[0] * y[2], x[0] * y[1] - x[1] * y[0] };
				for(unsigned k = 0; k < 3; ++k)
				{
					pose->m[k][0] = x[k]; pose->m[k][1] = y[k];
					pose->m[k][2] = z[k]; pose->m[k][3] = eye_pos[k];
				}
				game::set_global_placement(memory, camera_so, *pose);
				auto& motion = vm.camera_motion();
				motion.aim = motion.look_at = motion.off = aim_pos;
				motion.previous_move = motion.previous_aim = {};
				motion.carry_angle = 0;
			}
			vm.camera_motion().tracked_target = 0;
			const float at[3] = { 17.5f, 14.5f, -12.4f };
			const float fx = std::cos(53.0f * 0.01745329f), fy = std::sin(53.0f * 0.01745329f);
			const float axes[9] = { -fy, fx, 0, -fx, -fy, 0, 0, 0, 1 };
			game::write_transform(memory, rayman, at, axes);
		}
		keys.set_key(0xC8, tick >= 1310 && tick <= 1355); // Up
		keys.step();
		game::step(vm, actors);
		if(tick >= 1300)
		{
			const auto& tr = vm.camera_motion().trace;
			if(tr.search_mask == 3 && tr.search_candidates == 32 && tr.mode == 1) saw_mode1_search = true;
			if(tr.relocated && tr.search_mask == 5 && tr.search_candidates == 40) saw_relocation = true;
		}
	}
	auto ray_pose = game::global_placement(memory, rayman);
	auto cam_pose = game::global_placement(memory, camera_so);
	REQUIRE(ray_pose);
	REQUIRE(cam_pose);
	CHECK(ray_pose->m[2][3] < -30.0f);
	CHECK(saw_mode1_search);
	CHECK(saw_relocation);
	// Camera must follow Rayman down into the shaft/cave instead of staying above z = -12.5.
	CHECK(cam_pose->m[2][3] < -25.0f);
	CHECK(vm.camera_motion().trace.mode == 0);
	const vec3 anchor{ ray_pose->m[0][3], ray_pose->m[1][3], ray_pose->m[2][3] + 1.4f };
	const vec3 eye{ cam_pose->m[0][3], cam_pose->m[1][3], cam_pose->m[2][3] };
	CHECK_FALSE(vm.world().first_hit(anchor, eye, 0, false, 0, true).has_value());
}

TEST_CASE("restart_level uses mode 2 at 0 HP (0x403150/0x4032A0/0x4132A0) and mode 4 otherwise")
{
	memory_image base;
	game::live_memory m(base);
	auto make_actor = [&](std::uint32_t type, std::uint8_t flags, std::uint8_t init_flags, std::uint8_t hp, vec3 pos) {
		const std::uint32_t so = m.allocate(0x48), actor = m.allocate(0x38), standard = m.allocate(0x34);
		const std::uint32_t xform = m.allocate(0x58);
		m.write<std::uint32_t>(so, 2);
		m.write<std::uint32_t>(so + 4, actor);
		m.write<std::uint32_t>(so + 0x24, xform);
		m.write<std::uint32_t>(actor + 4, standard);
		m.write<std::uint32_t>(standard + 0x0C, so);
		m.write<std::uint32_t>(standard + 0x14, type);
		m.write<std::uint8_t>(standard + 0x21, hp);
		m.write<std::uint8_t>(standard + 0x30, hp);
		m.write<std::uint8_t>(standard + 0x29, flags);
		m.write<std::uint8_t>(standard + 0x32, init_flags);
		game::write_transform(m, so, { pos[0], pos[1], pos[2] }, { 1, 0, 0, 0, 1, 0, 0, 0, 1 });
		return std::tuple{ so, actor, standard };
	};
	auto attach_vars = [&](std::uint32_t actor) {
		const std::uint32_t brain = m.allocate(0x10), mind = m.allocate(0x20), vars = m.allocate(0x10);
		const std::uint32_t decl_ptr = m.allocate(4), decl = m.allocate(0x10), info = m.allocate(0x30);
		const std::uint32_t initial = m.allocate(12), current = m.allocate(12);
		m.write<std::uint32_t>(actor + 0x0C, brain);
		m.write<std::uint32_t>(brain, mind);
		m.write<std::uint32_t>(mind + 0x0C, vars);
		m.write<std::uint32_t>(vars, decl_ptr);
		m.write<std::uint32_t>(decl_ptr, decl);
		m.write<std::uint32_t>(vars + 4, initial);
		m.write<std::uint32_t>(vars + 8, current);
		m.write<std::uint32_t>(decl + 4, info);
		m.write<std::uint8_t>(decl + 0x0C, 3);
		// var0: reset level 0 (persistent), var1: reset level 2, var2: reset level 4.
		const std::uint32_t levels[3] = { 0, 2, 4 };
		for(std::uint32_t i = 0; i < 3; ++i)
		{
			m.write<std::uint32_t>(info + i * 0x10 + 0, i * 4);
			m.write<std::uint32_t>(info + i * 0x10 + 4, 5); // int32
			m.write<std::uint32_t>(info + i * 0x10 + 0x0C, levels[i]);
			m.write<std::int32_t>(initial + i * 4, std::int32_t(10 + i));
			m.write<std::int32_t>(current + i * 4, std::int32_t(10 + i));
		}
		return current;
	};

	const auto [player, player_actor, player_std] = make_actor(1, 0x0A, 0x02, 12, { 1, 2, 3 });
	const auto [marker, marker_actor, marker_std] = make_actor(0, 0x0A, 0x02, 0, { 9, 8, 7 });
	const auto [type3, type3_actor, type3_std] = make_actor(3, 0x0A, 0x02, 0, { 4, 5, 6 });
	const auto [inactive_start, inactive_actor, inactive_std] = make_actor(0, 0x08, 0x00, 0, { 7, 8, 9 });
	(void)marker_actor; (void)marker_std; (void)inactive_actor;
	const std::uint32_t player_vars = attach_vars(player_actor);
	const std::uint32_t type3_vars = attach_vars(type3_actor);
	(void)type3_vars;

	game::interpreter vm(m, player);
	const std::vector<std::uint32_t> actors{ player, marker, type3, inactive_start };
	vm.set_actors(actors);
	vm.update_activation(actors);

	// Mutate variables and remove the type-3 actor.
	for(std::uint32_t i = 0; i < 3; ++i) m.write<std::int32_t>(player_vars + i * 4, std::int32_t(99));
	vm.remove(type3);
	REQUIRE(vm.removed(type3));
	CHECK((m.u8(type3_std + 0x29) & 1) != 0);

	// Mode 4 (HP > 0): checkpoint marker applies, reset level 4 only, removed type-3 actor stays out.
	vm.request_checkpoint_return(marker, 0);
	vm.restart_level();
	CHECK(vm.removed(type3));
	CHECK(m.read<std::int32_t>(player_vars + 0) == 99); // level 0 survives
	CHECK(m.read<std::int32_t>(player_vars + 4) == 99); // level 2 survives mode 4
	CHECK(m.read<std::int32_t>(player_vars + 8) == 12); // level 4 resets
	auto p4 = game::global_placement(m, player);
	REQUIRE(p4);
	CHECK(p4->m[0][3] == doctest::Approx(9.0f));

	// Mode 2 (0 HP): checkpoint marker is discarded (returns to level start), removed type-3 actor
	// is restored, reset level 2 resets (level 0 still survives), and +0x32 restores initial flags.
	m.write<std::int32_t>(player_vars + 8, 99);
	m.write<std::uint8_t>(inactive_std + 0x29, 0x0E); // turned on during play
	m.write<std::uint8_t>(player_std + 0x21, 0);      // 0 HP -> 0x403150 selects mode 2
	vm.request_checkpoint_return(marker, 0);
	vm.restart_level();
	CHECK_FALSE(vm.removed(type3));
	CHECK((m.u8(type3_std + 0x29) & 7) == 0x02);
	CHECK((m.u8(inactive_std + 0x29) & 7) == 0x00); // copied from standard +0x32
	CHECK(m.read<std::int32_t>(player_vars + 0) == 99); // level 0 still survives
	CHECK(m.read<std::int32_t>(player_vars + 4) == 11); // level 2 resets in mode 2
	CHECK(m.read<std::int32_t>(player_vars + 8) == 12); // level 4 resets in mode 2
	auto p2 = game::global_placement(m, player);
	REQUIRE(p2);
	CHECK(p2->m[0][3] == doctest::Approx(1.0f));
}

TEST_CASE("real data: Ski_10 0-HP death restart revives type-3 red Lum and keeps collected yellow Lum gone")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Ski_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	const auto world = game::world_collision(static_collision(files.memory, tree));
	const auto actions = read_input_actions(files);
	const auto initial_actors = read_actors(files.memory, tree, bank);

	game::live_memory m(files.memory);
	REQUIRE(header.main_actor);
	const std::uint32_t rayman = header.main_actor->address();
	game::interpreter vm(m, rayman);
	{
		std::vector<std::uint32_t> always_wake;
		always_wake.reserve(header.always_wake.size());
		for(const auto& so : header.always_wake) always_wake.push_back(so.address());
		vm.set_always_wake(std::move(always_wake));
	}
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(world);
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor)
			actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const actor_set::entry& e : initial_actors.actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);

	const std::uint32_t director = tree.node(9).at.address();
	const std::uint32_t red_lum = tree.node(20).at.address();
	const std::uint32_t yellow_lum = tree.node(39).at.address();
	const std::uint32_t rayman_std = m.u32(vm.actor_of(rayman) + 4);
	const std::uint32_t red_std = m.u32(vm.actor_of(red_lum) + 4);
	const std::uint32_t yellow_std = m.u32(vm.actor_of(yellow_lum) + 4);
	REQUIRE(m.u32(red_std + 0x14) == 3);
	REQUIRE(m.u32(yellow_std + 0x14) == 3);
	const auto start_pose = game::global_placement(m, rayman);
	const auto red_pose = game::global_placement(m, red_lum);
	const auto yellow_pose = game::global_placement(m, yellow_lum);
	REQUIRE(start_pose);
	REQUIRE(red_pose);
	REQUIRE(yellow_pose);

	game::input keys(m, actions);
	auto place_rayman = [&](const affine& p) {
		const float at[3] = { p.m[0][3], p.m[1][3], p.m[2][3] };
		const float axes[9] = { 0, 1, 0, -1, 0, 0, 0, 0, 1 };
		game::write_transform(m, rayman, at, axes);
	};
	auto step_once = [&]() {
		keys.step();
		game::step(vm, actors);
		for(std::uint32_t so : actors)
			if(vm.active(so))
				if(auto a = vm.actor_of(so); a && m.contains(a + 4, 4))
					if(auto st = m.u32(a + 4); st && m.contains(st + 0x24, 4))
						m.write<std::uint32_t>(st + 0x24, m.u32(st + 0x24) & ~0x800u);
	};

	for(int tick = 0; tick < 300; ++tick) step_once();
	REQUIRE(vm.get_variable(director, 44).as_int() == 50);
	REQUIRE(vm.get_variable(director, 43).as_int() == 50);
	REQUIRE_FALSE(vm.removed(yellow_lum));
	REQUIRE_FALSE(vm.removed(red_lum));

	// Collect yellow Lum (node 39, var0=1, var3=76).
	place_rayman(*yellow_pose);
	for(int i = 0; i < 10; ++i) step_once();
	CHECK(vm.removed(yellow_lum));
	CHECK(vm.get_variable(director, 43).as_int() == 49);

	// Collect red Lum (node 20, var0=0, type 3).
	place_rayman(*red_pose);
	for(int i = 0; i < 10; ++i) step_once();
	CHECK(vm.removed(red_lum));
	CHECK(vm.get_variable(director, 43).as_int() == 49);

	// Trigger a 0-HP death restart (0x403150 -> 0x4032A0 -> 0x406470 -> 0x406310(2)).
	// Pass yellow_lum as a checkpoint marker to verify mode 2 discards it and returns to start.
	m.write<std::uint8_t>(rayman_std + 0x21, 0);
	vm.request_checkpoint_return(yellow_lum, 0);
	step_once();
	CHECK(vm.restart_count == 1);
	CHECK_FALSE(vm.restart_requested);
	CHECK(m.u8(rayman_std + 0x21) > 0); // Rayman's behaviour 0 restores HP via procedure 2
	const auto after_restart = game::global_placement(m, rayman);
	REQUIRE(after_restart);
	CHECK(std::hypot(after_restart->m[0][3] - start_pose->m[0][3], after_restart->m[1][3] - start_pose->m[1][3]) < 5.0f);

	// Mode 2 revived the type-3 red Lum, while the type-3 yellow Lum's behaviour-0 guard removed it.
	CHECK_FALSE(vm.removed(red_lum));
	CHECK((m.u8(red_std + 0x29) & 3) == 2);
	CHECK(vm.removed(yellow_lum));
	CHECK(vm.get_variable(director, 43).as_int() == 49);

	// Let the post-restart intro finish, then revisit the yellow Lum spot: var43 must stay 49.
	for(int i = 0; i < 300; ++i) step_once();
	place_rayman(*yellow_pose);
	for(int i = 0; i < 15; ++i) step_once();
	CHECK(vm.removed(yellow_lum));
	CHECK(vm.get_variable(director, 43).as_int() == 49);

	// Revisit the revived red Lum spot: it can be collected again without changing var43.
	place_rayman(*red_pose);
	for(int i = 0; i < 15; ++i) step_once();
	CHECK(vm.removed(red_lum));
	CHECK(vm.get_variable(director, 43).as_int() == 49);
}

// Card 244: an actor's own light (actor +0x1C holder: +0 on, +0x38 colour-set mode, +0x2C light),
// pushed by 0x45C450 on top of its sector's lights. The Ski_10 dream keeper (node 67) carries a
// grey 0.8 parallel light; it is why the game shows him evenly lit in a sector without actor lights.
TEST_CASE("real data: actors' own lights, the Ski_10 dream keeper's grey parallel light")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	auto byte = [](const memory_image& m, const memory_location& at) { return std::uint8_t(m.read_u32(at) & 0xFF); };
	auto real = [](const memory_image& m, const memory_location& at) { return std::bit_cast<float>(m.read_u32(at)); };
	std::size_t total = 0, levels_with = 0;
	bool keeper = false;
	for(const std::string& level : game->game_dsb().levels)
	{
		INFO(level);
		level_files files = load_level_files(*game, level);
		scene tree(files.memory, read_level_header(files));
		std::size_t here = 0;
		std::string which;
		for(std::size_t n = 0; n < tree.nodes().size(); n++)
		{
			const auto& node = tree.nodes()[n];
			if(node.type != 2 || !node.data) continue;
			const auto holder = files.memory.follow(*node.data + 0x1C);
			if(!holder || !byte(files.memory, *holder) || byte(files.memory, *holder + 0x38)) continue;
			const auto light = files.memory.follow(*holder + 0x2C);
			if(!light || !byte(files.memory, *light)) continue;
			here++;
			const std::uint32_t type = files.memory.read_u32(*light + 8);
			which += std::format(" {}:t{}({:.2f},{:.2f},{:.2f})", n, type, real(files.memory, *light + 0x94),
				real(files.memory, *light + 0x98), real(files.memory, *light + 0x9C));
			if(level == "Ski_10" && n == 67)
			{
				keeper = true;
				CHECK(type == 1);
				CHECK(real(files.memory, *light + 0x94) == doctest::Approx(0.8f));
				CHECK(byte(files.memory, *light + 0xA5) == 3);
				CHECK(byte(files.memory, *light + 0xA6) == 0);
			}
		}
		if(here) { levels_with++; MESSAGE(level << ":" << which); }
		total += here;
	}
	CHECK(keeper);
	MESSAGE("actors with an own light: " << total << " in " << levels_with << " levels");
}

TEST_CASE("real data: a death early in Ski_10 restarts with the camera behind Rayman")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Ski_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	const auto world = game::world_collision(static_collision(files.memory, tree));
	const auto actions = read_input_actions(files);
	const auto initial_actors = read_actors(files.memory, tree, bank);

	game::live_memory m(files.memory);
	REQUIRE(header.main_actor);
	const std::uint32_t rayman = header.main_actor->address();
	game::interpreter vm(m, rayman);
	{
		std::vector<std::uint32_t> always_wake;
		always_wake.reserve(header.always_wake.size());
		for(const auto& so : header.always_wake) always_wake.push_back(so.address());
		vm.set_always_wake(std::move(always_wake));
	}
	game::register_handlers(vm);
	game::install_exe_reads(vm, *dir);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(world);
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor)
			actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const actor_set::entry& e : initial_actors.actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);

	game::input keys(m, actions);
	std::uint32_t camera = 0;
	int since = -1;
	std::uint64_t count = 0;
	std::array<float, 3> first{};
	for(int tick = 0; tick < 1500 && since < 120; ++tick)
	{
		keys.step();
		if(tick == 400) game::write_transform(m, rayman, { -29, 11.6f, -27 }, { 0, 1, 0, -1, 0, 0, 0, 0, 1 });
		game::step(vm, actors);
		for(std::uint32_t so : actors)
			if(vm.active(so))
				if(auto a = vm.actor_of(so); a && m.contains(a + 4, 4))
					if(auto st = m.u32(a + 4); st && m.contains(st + 0x24, 4))
						m.write<std::uint32_t>(st + 0x24, m.u32(st + 0x24) & ~0x800u);
		if(auto c = vm.camera_motion().super_object) camera = c;
		if(vm.restart_count != count)
		{
			count = vm.restart_count;
			since = 0;
		}
		else if(since >= 0) ++since;
		if(since < 0) continue;
		REQUIRE(camera);
		const auto eye = *game::global_placement(m, camera), ray = *game::global_placement(m, vm.main_actor());
		const std::array<float, 3> at{ eye.m[0][3], eye.m[1][3], eye.m[2][3] };
		if(since == 0)
		{
			// At once behind him, not where the camera stood when he fell (0x413EE0).
			first = at;
			CHECK(std::hypot(at[0] - ray.m[0][3], at[1] - ray.m[1][3]) == doctest::Approx(7.5f).epsilon(0.05));
		}
		INFO("tick ", since, " after the restart");
		CHECK(std::hypot(at[0] - first[0], at[1] - first[1], at[2] - first[2]) < 0.1f); // and no slow pan
	}
	CHECK(since == 120);
}

TEST_CASE("real data: Ski_10's small fishes splash out of the water and back in")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Ski_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	const auto world = game::world_collision(static_collision(files.memory, tree));
	const auto actions = read_input_actions(files);
	const auto initial_actors = read_actors(files.memory, tree, bank);

	game::live_memory m(files.memory);
	REQUIRE(header.main_actor);
	const std::uint32_t rayman = header.main_actor->address();
	game::interpreter vm(m, rayman);
	{
		std::vector<std::uint32_t> always_wake;
		always_wake.reserve(header.always_wake.size());
		for(const auto& so : header.always_wake) always_wake.push_back(so.address());
		vm.set_always_wake(std::move(always_wake));
	}
	game::register_handlers(vm);
	game::install_exe_reads(vm, *dir);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(world);
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor)
			actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const actor_set::entry& e : initial_actors.actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);

	vm.set_oxygen_pickup_material(files.memory);
	game::install_gameplay_fixes(vm, tree, "Ski_10");

	bool richer = true;
	SUBCASE("with Visual improvements") {}
	SUBCASE("never without them") { richer = false; }
	vm.particles().richer_water = richer;

	// Five loops of its 37 frames at 30 a second; then every fish's jumps, in view all the time.
	const std::uint32_t fish = tree.node(16).at.address();
	const auto near = game::global_placement(m, fish);
	REQUIRE(near);
	game::input keys(m, actions);
	int rings = 0, drops = 0;
	std::set<int> spots; // where it came out or fell in, to a tenth of a unit
	std::set<int> starts; // ticks
	for(int tick = 0; tick < 1200; ++tick)
	{
		keys.step();
		// In view, as the camera would mark it: out of view its animation stands still.
		for(std::size_t node = 12; node <= 17; ++node)
			if(auto st = m.u32(vm.actor_of(tree.node(node).at.address()) + 4))
				m.write<std::uint32_t>(st + 0x24, m.u32(st + 0x24) & ~0x800u);
		game::step(vm, actors);
		for(const auto& p : vm.particles().all())
		{
			if(std::abs(p.born - vm.clock() / 1000.0) > 0.001) continue;
			if(p.flags == 0x10004100)
			{
				// None on a lily pad or at Rayman's cage (as circles).
				INFO("tick ", tick);
				CHECK(std::hypot(p.position[0] + 27.57f, p.position[1] - 16.74f) > 4.9f);
				CHECK(std::hypot(p.position[0] + 15.88f, p.position[1] - 2.45f) > 5.27f);
				CHECK(std::hypot(p.position[0] - 8.71f, p.position[1] + 32.06f) > 3.47f);
			}
			if(std::hypot(p.position[0] - near->m[0][3], p.position[1] - near->m[1][3]) > 2.5f) continue;
			CHECK(p.flags != 0x10003100); // its drops leave no rings of their own
			if(p.flags == 0x10004100)
			{
				++rings;
				spots.insert(int(std::floor(p.position[0] * 10)) * 10000 + int(std::floor(p.position[1] * 10)));
				starts.insert(tick);
				CHECK(p.position[2] == doctest::Approx(-28.847f).epsilon(0.0001)); // on the drawn water
			}
			if(p.flags == 0x21001) ++drops;
		}
	}
	INFO("rings ", rings, ", drops ", drops);
	if(richer)
	{
		CHECK(rings >= 12); // up and down again in each loop, with waits of up to 2 s
		CHECK(rings <= 32);
		CHECK(spots.size() > 8); // not the same two spots over and over
		std::set<int> gaps;
		for(auto at = starts.begin(); std::next(at) != starts.end(); ++at) gaps.insert(*std::next(at) - *at);
		CHECK(gaps.size() > 4); // nor in a fixed rhythm
		CHECK_FALSE(*game::global_placement(m, fish) == *near);
		CHECK(drops >= rings * 4);
	}
	else
	{
		CHECK(rings + drops == 0);
		// Stays where the game puts it (its script only turns it).
		const auto still = game::global_placement(m, fish);
		for(int i = 0; i < 3; ++i) CHECK(still->m[i][3] == doctest::Approx(near->m[i][3]));
	}
}

TEST_CASE("real data: bitten off Ssssam's rope by the Ski_10 piranha, Rayman falls and rides again")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Ski_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	const auto world = game::world_collision(static_collision(files.memory, tree));
	const auto actions = read_input_actions(files);
	const auto initial_actors = read_actors(files.memory, tree, bank);

	game::live_memory m(files.memory);
	REQUIRE(header.main_actor);
	const std::uint32_t rayman = header.main_actor->address();
	game::interpreter vm(m, rayman);
	{
		std::vector<std::uint32_t> always_wake;
		always_wake.reserve(header.always_wake.size());
		for(const auto& so : header.always_wake) always_wake.push_back(so.address());
		vm.set_always_wake(std::move(always_wake));
	}
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(world);
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor)
			actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const actor_set::entry& e : initial_actors.actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);

	// Story bit 852 marks Sam freed from the dock cage (node 50 removes itself and leaves node 18 active).
	REQUIRE(vm.set_story_bit(actors, 852));

	game::input keys(m, actions);
	const std::uint32_t cage_so = tree.node(6).at.address();
	const std::uint32_t ski_so = tree.node(24).at.address();
	const std::uint32_t rayman_actor = vm.actor_of(rayman);
	const std::uint32_t rayman_std = m.u32(rayman_actor + 4);
	constexpr float yaw = -79.0f * 3.14159265f / 180.0f;
	const float c = std::cos(yaw), s = std::sin(yaw);

	game::install_gameplay_fixes(vm, tree, "Ski_10");

	auto step = [&] {
		keys.step();
		game::step(vm, actors, [](std::uint32_t, const std::exception& e) { FAIL(e.what()); });
		for(std::uint32_t so : actors)
			if(vm.active(so))
				if(auto a = vm.actor_of(so); a && m.contains(a + 4, 4))
					if(auto st = m.u32(a + 4); st && m.contains(st + 0x24, 4))
						m.write<std::uint32_t>(st + 0x24, m.u32(st + 0x24) & ~0x800u);
	};
	const auto normal = m.u32(m.u32(m.u32(vm.actor_of(ski_so) + 0xC)) + 4);
	const auto behaviours = m.u32(m.u32(m.u32(m.u32(m.u32(vm.actor_of(ski_so) + 0xC)))));
	auto behaviour = [&] { return int(m.u32(normal + 8) - behaviours) / 12; };
	int tick = 0;
	for(; tick < 900 && !(vm.main_actor() == ski_so && behaviour() == 3); ++tick)
	{
		if(tick == 240) vm.remove(cage_so);
		if(tick == 250)
			game::write_transform(m, rayman, { 7.51f, -20.90f, -27.75f }, { -s, c, 0, -c, -s, 0, 0, 0, 1 });
		keys.set_key(0x39, tick >= 260 && tick < 275);
		step();
	}
	REQUIRE(vm.main_actor() == ski_so);
	REQUIRE(behaviour() == 3);

	const std::uint32_t ray_mind = m.u32(m.u32(rayman_actor + 0xC)), ray_normal = m.u32(ray_mind + 4), ray_behaviours = m.u32(m.u32(m.u32(ray_mind)));
	auto rayman_behaviour = [&] { return int(m.u32(ray_normal + 8) - ray_behaviours) / 12; };
	// How long Left is held just before the fish decides whether its second bite falls in the tick
	// Rayman is given back, still a passenger (behaviour 10): he then hung there for good (user, 2026-12-25).
	int left = 0;
	SUBCASE("one bite") {}
	SUBCASE("bitten again in the tick he is given back") { left = 8; }
	const int health = m.u8(rayman_std + 0x21);
	int as_passenger = 0;
	for(int i = 0; i < 1000 && vm.restart_count == 0; ++i)
	{
		keys.set_key(0xCB, i >= 420 && i < 420 + left);
		step();
		if(vm.main_actor() == rayman && rayman_behaviour() == 10 && vm.get_variable(rayman, 9).as_int() == 100) ++as_passenger;
	}
	INFO("behaviour ", rayman_behaviour(), " passenger ticks ", as_passenger);
	CHECK(vm.restart_count == 1);
	CHECK(as_passenger < 10); // the fall into the water passes through it for a moment too
	CHECK(m.u8(rayman_std + 0x21) < health);
	const auto back = game::global_placement(m, rayman);
	REQUIRE(back);
	CHECK(std::hypot(back->m[0][3] - 4.13f, back->m[1][3] + 21.88f) < 2.0f); // at the dock again
}

TEST_CASE("real data: Ski_10's swinging axe knocks the water-ski rider back, no more")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	level_files files = load_level_files(*game, "Ski_10");
	level_header header = read_level_header(files);
	scene tree(files.memory, header);
	animation_bank bank = read_animation_bank(files);
	const auto world = game::world_collision(static_collision(files.memory, tree));
	const auto actions = read_input_actions(files);
	const auto initial_actors = read_actors(files.memory, tree, bank);

	game::live_memory m(files.memory);
	REQUIRE(header.main_actor);
	const std::uint32_t rayman = header.main_actor->address();
	game::interpreter vm(m, rayman);
	{
		std::vector<std::uint32_t> always_wake;
		always_wake.reserve(header.always_wake.size());
		for(const auto& so : header.always_wake) always_wake.push_back(so.address());
		vm.set_always_wake(std::move(always_wake));
	}
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(world);
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor)
			actors.push_back(n.at.address());
	vm.set_actors(actors);
	for(const actor_set::entry& e : initial_actors.actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);

	// Story bit 852 marks Sam freed from the dock cage (node 50 removes itself and leaves node 18 active).
	REQUIRE(vm.set_story_bit(actors, 852));

	game::input keys(m, actions);
	const std::uint32_t cage_so = tree.node(6).at.address();
	const std::uint32_t sam_so = tree.node(18).at.address();
	const std::uint32_t ski_so = tree.node(24).at.address();
	const std::uint32_t rayman_actor = vm.actor_of(rayman);
	const std::uint32_t rayman_data = m.u32(rayman_actor);
	const std::uint32_t rayman_std = m.u32(rayman_actor + 4);
	constexpr float yaw = -79.0f * 3.14159265f / 180.0f;
	const float c = std::cos(yaw), s = std::sin(yaw);

	game::install_gameplay_fixes(vm, tree, "Ski_10");
	const std::uint32_t axe = tree.node(29).at.address();
	bool low = true;
	SUBCASE("the blade at the bottom of its swing") {}
	SUBCASE("the blade up at the side") { low = false; }

	auto step = [&] {
		keys.step();
		game::step(vm, actors, [](std::uint32_t, const std::exception& e) { FAIL(e.what()); });
		for(std::uint32_t so : actors)
			if(vm.active(so))
				if(auto a = vm.actor_of(so); a && m.contains(a + 4, 4))
					if(auto st = m.u32(a + 4); st && m.contains(st + 0x24, 4))
						m.write<std::uint32_t>(st + 0x24, m.u32(st + 0x24) & ~0x800u);
	};
	const auto normal = m.u32(m.u32(m.u32(vm.actor_of(ski_so) + 0xC)) + 4);
	const auto behaviours = m.u32(m.u32(m.u32(m.u32(m.u32(vm.actor_of(ski_so) + 0xC)))));
	auto behaviour = [&] { return int(m.u32(normal + 8) - behaviours) / 12; };
	int tick = 0;
	for(; tick < 900 && !(vm.main_actor() == ski_so && behaviour() == 3); ++tick)
	{
		if(tick == 240) vm.remove(cage_so);
		if(tick == 250)
			game::write_transform(m, rayman, { 7.51f, -20.90f, -27.75f }, { -s, c, 0, -c, -s, 0, 0, 0, 1 });
		keys.set_key(0x39, tick >= 260 && tick < 275);
		step();
	}
	REQUIRE(vm.main_actor() == ski_so);
	REQUIRE(behaviour() == 3);

	// Down the river until the axe's zone is awake: moved within it, nobody starts over.
	for(int i = 0; i < 300 && !vm.active(axe); ++i) step();
	REQUIRE(vm.active(axe));
	REQUIRE(behaviour() == 3);

	// Ssssam and the rider, as they are to each other, moved to put the rider under the axe.
	const auto rider_at = game::global_placement(m, ski_so), sam_at = game::global_placement(m, sam_so);
	const auto axe_at = game::global_placement(m, axe);
	REQUIRE(rider_at);
	REQUIRE(sam_at);
	REQUIRE(axe_at);
	// Turned to face down the passage, which the blade hangs across.
	const float heading = std::atan2(sam_at->m[1][3] - rider_at->m[1][3], sam_at->m[0][3] - rider_at->m[0][3]);
	const float turn = -31.0f * 3.14159265f / 180.0f - heading, tc = std::cos(turn), ts = std::sin(turn);
	affine turned;
	turned.m = { { { tc, -ts, 0, 0 }, { ts, tc, 0, 0 }, { 0, 0, 1, 0 } } };
	const auto pivot = turned.apply({ rider_at->m[0][3], rider_at->m[1][3], 0 });
	turned.m[0][3] = axe_at->m[0][3] - pivot[0];
	turned.m[1][3] = axe_at->m[1][3] - pivot[1];
	auto put = [&](std::uint32_t so, affine at) {
		game::set_global_placement(m, so, turned * at);
	};
	put(sam_so, *sam_at);
	put(ski_so, *rider_at);
	// He judges the rope by where the rider was the tick before (his variable 16).
	const auto last = vm.get_variable(sam_so, 16);
	const auto was = turned.apply({ last.component(0), last.component(1), last.component(2) });
	vm.set_variable(sam_so, 16, game::value::vector(was[0], was[1], was[2]));
	const std::uint32_t axe_data = m.u32(vm.actor_of(axe));
	auto swing = [&](std::uint32_t frame) {
		m.write<std::uint32_t>(axe_data + 0xC0, frame * 1000 / 60);
		m.write<std::uint16_t>(axe_data + 0x74, std::uint16_t(frame));
	};
	std::vector<int> seen;
	std::string trail;
	const int health = m.u8(m.u32(vm.actor_of(rayman) + 4) + 0x21);
	for(int i = 0; i < 90; ++i)
	{
		if(i < 3) swing(low ? 0 : 40);
		step();
		if(seen.empty() || seen.back() != behaviour()) seen.push_back(behaviour());
		if(i % 10 == 0 && i < 90)
			if(const auto p = game::global_placement(m, ski_so)) trail += std::format("{}:b{} {:.1f},{:.1f},{:.1f} ", i, behaviour(), p->m[0][3], p->m[1][3], p->m[2][3]);
	}
	std::string path;
	for(int b : seen) path += std::to_string(b) + " ";
	INFO("behaviours ", path, "active ", vm.active(axe), " ", trail);
	CHECK((std::ranges::find(seen, 5) != seen.end()) == low); // 5: thrown back
	CHECK(std::ranges::find(seen, 10) == seen.end()); // 10: off the rope for good
	CHECK(vm.restart_count == 0);
	CHECK(m.u8(m.u32(vm.actor_of(rayman) + 4) + 0x21) == health);
	CHECK(vm.main_actor() == ski_so);
	CHECK(behaviour() == 3); // skiing on
}

TEST_CASE("real data: Ski_10's tunnel chickens wait in the ground, forget early shots and keep coming")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	auto files = load_level_files(*data, "Ski_10");
	auto header = read_level_header(files);
	scene tree(files.memory, header);
	const animation_bank bank = read_animation_bank(files);
	const auto world = game::world_collision(static_collision(files.memory, tree));
	const actor_set set = read_actors(files.memory, tree, bank);
	for(const std::size_t node : { 33u, 34u })
	{
		CAPTURE(node);
		const auto found = std::ranges::find_if(set.actors, [&](const auto& e) { return e.node == node; });
		REQUIRE(found != set.actors.end());
		game::live_memory m(files.memory);
		const auto rayman = header.placements.at(0).super_object.address();
		const auto chicken = tree.node(node).at.address();
		const auto camera = m.allocate(0x40);
		m.write(camera + 0x24, m.allocate(0x58));
		game::interpreter vm(m, rayman);
		game::register_handlers(vm);
		vm.set_world(world);
		vm.set_animations(&bank);
		vm.run_far = true; // Visual improvements
		const std::array actors{ chicken };
		vm.set_actors({ chicken });
		vm.set_always_wake({ chicken });
		game::set_global_placement(m, chicken, found->world);
		game::install_gameplay_fixes(vm, tree, "Ski_10");
		vm.update_activation(actors);
		const vec3 start{ found->world.m[0][3], found->world.m[1][3], found->world.m[2][3] };
		game::write_transform(m, rayman, { start[0] - 20, start[1], start[2] + 2 }, { 1,0,0, 0,1,0, 0,0,1 });
		auto z = [&] { return game::global_placement(m, chicken)->m[2][3]; };
		// The camera looks along +X from this far before the chicken's place.
		auto tick = [&](float back) {
			game::write_transform(m, camera, { start[0] - back, start[1], start[2] + 3 }, { 0,1,0, -1,0,0, 0,0,1 });
			game::update_camera_visibility(vm, camera, 4.f / 3.f);
			game::step(vm, actors);
		};
		// How far its highest point is above the floor there, in the poses it has while it can be seen.
		auto above_floor = [&](std::uint16_t animation) {
			auto e = *found;
			e.animation = animation;
			e.world = *game::global_placement(m, chicken);
			float most = -100;
			for(int frame = 0; frame < 20; ++frame)
			{
				std::vector<posed_part> parts;
				pose_actor(e, bank, frame, parts);
				for(const posed_part& p : parts)
					for(const vec3& v : set.meshes.at(p.mesh).vertices)
					{
						const vec3 w = p.world.apply(v);
						if(const auto floor = world.floor_at(w[0], w[1], start[2] + 6, start[2] - 6))
							most = std::max(most, w[2] - floor->height);
					}
			}
			return most;
		};
		const std::uint32_t event = m.u32(vm.actor_of(chicken) + 0x14) + 0x65;
		for(int round = 0; round < 2; ++round) // the second after a restart
		{
			CAPTURE(round);
			for(int i = 0; i < 60; ++i) tick(60);
			const float rest = z();
			CHECK(above_floor(332) < 0);
			CHECK_FALSE(vm.far_pause_lifted(chicken));
			// A shot at it now does nothing, also not later.
			m.write<std::uint8_t>(event, 10);
			for(int i = 0; i < 10; ++i) tick(60);
			CHECK(z() == rest);
			CHECK(m.u8(event) == 0);
			// Awake it comes up, and backing off neither stops nor hides it.
			for(int i = 0; i < 30; ++i) tick(20);
			CHECK(above_floor(325) < 1.5f);
			const float risen = z();
			CHECK(risen > rest + 1);
			for(int i = 0; i < 60; ++i) tick(60);
			CHECK(z() > risen + 1);
			CHECK_FALSE(vm.frozen_in_motion(chicken));
			CHECK(vm.brain_runs(chicken));
			vm.restart_level(4u);
			vm.update_activation(actors);
		}
	}
}

TEST_CASE("real data: the pirate ship's one brighter panel takes the colours of the rest")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	for(const char* name : { "Batam_10", "Batam_20", "Jail_10", "Rhop_10" })
	{
		CAPTURE(name);
		const auto files = load_level_files(*data, name);
		const auto header = read_level_header(files);
		const scene tree(files.memory, header);
		const animation_bank bank = read_animation_bank(files);
		const actor_set set = read_actors(files.memory, tree, bank);
		const auto still = static_geometry(files.memory, tree);
		std::vector<const geometric_object*> objects;
		for(const auto& o : set.meshes) objects.push_back(&o);
		for(const auto& placed : still) objects.push_back(&placed.object);
		int ships = 0, changed = 0;
		for(const geometric_object* o : objects)
			for(const triangle_element& e : o->elements)
			{
				if(!e.material) continue;
				const visual_material* c = game::evened_ship_material(*o, e);
				if(e.material->texture && e.material->texture->name.ends_with("bat_amiral_cok03txy.tga"))
				{
					++ships;

					CHECK(c->ambient[0] == 0.0f);
					CHECK(c->diffuse[0] == doctest::Approx(0.5f).epsilon(0.01)); // or 128 of 255
				}
				else if(c != &*e.material)
					++changed;
			}
		CHECK(ships >= 1);
		CHECK(changed == 0);
	}
}

TEST_CASE("real data: Ly_10's pool trap doesn't kill Rayman below the next ledge")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	const auto files = load_level_files(*data, "Ly_10");
	const auto header = read_level_header(files);
	const scene tree(files.memory, header);
	const auto rayman = header.placements.at(0).super_object.address(), trap = tree.node(37).at.address();
	// Behaviours 0 to 2 wait; 3 and on are the kill (0xC bytes each from the model's list).
	const auto trap_behaviour = [](const game::live_memory& m, const game::interpreter& vm, std::uint32_t so) {
		const auto mind = m.u32(m.u32(vm.actor_of(so) + 0xC));
		return int((m.u32(m.u32(mind + 4) + 8) - m.u32(m.u32(m.u32(mind)))) / 0xC);
	};
	// The trap kills below its height, z -8271.63, wherever he is, but only within 40 units
	// (standard +0x33). The user's fall was 92 units away (2026-12-25).
	struct fall { float at[3]; bool deadly; };
	for(const bool improvements : { false, true })
		for(const fall& f : { fall{ { -5010.4f, -8628.3f, -8272.0f }, false }, fall{ { -4945.0f, -8595.0f, -8272.0f }, true } })
		{
			CAPTURE(improvements); CAPTURE(f.deadly);
			game::live_memory m(files.memory);
			game::interpreter vm(m, rayman);
			game::register_handlers(vm);
			vm.run_far = improvements;
			const std::array actors{ trap };
			vm.set_actors({ trap });
			vm.set_always_wake({ trap });
			game::install_gameplay_fixes(vm, tree, "Ly_10");
			vm.update_activation(actors);
			game::write_transform(m, rayman, f.at, { 1,0,0, 0,1,0, 0,0,1 });
			for(int tick = 0; tick < 5; ++tick) game::step(vm, actors);
			const int behaviour = trap_behaviour(m, vm, trap);
			CHECK((behaviour > 2) == f.deadly);
		}
}

TEST_CASE("real data: Ly_10's far valley holds scenery only")
{
	const auto recipe = std::ranges::find(backdrop_recipes, std::string_view("Ly_10"), &backdrop_recipe::level);
	REQUIRE(recipe != std::end(backdrop_recipes));
	REQUIRE(recipe->sectors.size() == 1);
	CHECK(recipe->skies.empty());
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	const auto files = load_level_files(*data, "Ly_10");
	const scene tree(files.memory, read_level_header(files));
	const auto lights = read_lights(files.memory, tree);
	std::size_t valley = 0;
	for(const auto& placed : static_geometry(files.memory, tree))
		if(lights.sector_of(tree, placed.node) == recipe->sectors[0]) ++valley;
	CHECK(valley == 1); // the bowl, alone in its sector
}

TEST_CASE("real data: Ly_10's finish page waits for the page button")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	const auto files = load_level_files(*data, "Ly_10");
	const auto header = read_level_header(files);
	const scene tree(files.memory, header);
	const auto page = tree.node(113).at.address();
	game::live_memory m(files.memory);
	game::interpreter vm(m, header.placements.at(0).super_object.address());
	game::register_handlers(vm);
	game::input keys(m, read_input_actions(files));
	vm.page_action = keys.action(21);
	vm.enter_action = keys.action(20);
	vm.jump_action = keys.action(10);
	keys.set_extra_button(21, 0, game::input::page_button, true);
	const std::array actors{ page };
	vm.set_actors({ page });
	vm.set_always_wake({ page });
	vm.update_activation(actors);
	const auto mind = m.u32(m.u32(vm.actor_of(page) + 0xC));
	const auto normal = m.u32(mind + 4), first = m.u32(m.u32(m.u32(mind)));
	const auto behaviour = [&] { return int((m.u32(normal + 8) - first) / 0xC); };
	const auto tick = [&] { keys.step(); game::step(vm, actors); };
	tick();
	CHECK_FALSE(vm.page_waits()); // the finish isn't reached
	m.write<std::uint32_t>(normal + 8, first + 5 * 0xC); // the page is up
	tick(); tick();
	CHECK(behaviour() == 5);
	CHECK(vm.page_waits());
	keys.set_pad_button(0, game::input::page_button, true); // the pad's A, as feed_pad gives it
	tick();
	CHECK(behaviour() != 5);
	tick(); tick();
	CHECK_FALSE(vm.page_waits());
}

TEST_CASE("real data: Murfy's sphere hint in Water_10 names the button that throws")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	const auto files = load_level_files(*data, "Water_10");
	const auto header = read_level_header(files);
	const scene tree(files.memory, header);
	const auto bank = read_animation_bank(files);
	game::live_memory m(files.memory);
	game::interpreter vm(m, header.main_actor->address());
	game::register_handlers(vm);
	game::register_dialog_handlers(vm);
	game::set_dialog_resolver(vm, files);
	vm.set_world(game::world_collision(static_collision(files.memory, tree)));
	vm.set_animations(&bank);
	game::install_level_events(m, bank);
	std::vector<std::uint32_t> actors;
	for(const scene_node& n : tree.nodes())
		if(n.type == super_object_type::actor) actors.push_back(n.at.address());
	vm.set_actors(actors);
	vm.lift_view_pause = true;
	const auto placed = read_actors(files.memory, tree, bank);
	for(const auto& e : placed.actors)
		game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
	game::input keys(m, read_input_actions(files));
	std::set<std::string> hints; // the hint pages that name a button, as an Xbox pad shows them
	for(int tick = 0; tick < 60 * 60 && hints.size() < 2; ++tick)
	{
		if(tick < 60) game::write_transform(m, vm.main_actor(), { 33.2f, -93.8f, -7.8f }, { 1,0,0, 0,1,0, 0,0,1 });
		keys.set_pad_button(0, 10, tick % 20 < 4); // B turns the pages
		keys.step();
		vm.update_activation(actors);
		game::step(vm, actors);
		vm.take_sounds();
		for(auto text : game::visible_dialogs(vm))
		{
			const auto shown = game::rewrite_control_text(text.prepared, text.revealed, game::glyph_device::xbox, 0, text.text_id).prepared;
			if(shown.find("/g") != std::string::npos) hints.insert(std::format("{} {}", text.text_id, shown));
		}
	}
	CHECK(std::ranges::any_of(hints, [](const auto& h) { return h.starts_with("565 ") && (h.find("/g0:") != std::string::npos); })); // up: A
	CHECK(std::ranges::any_of(hints, [](const auto& h) { return h.starts_with("566 ") && (h.find("/g1:") != std::string::npos) && !(h.find("/g0:") != std::string::npos); })); // forward: B
}

namespace
{
	// A level with its scripts and collision, ready to step.
	struct running_level
	{
		level_files files;
		level_header header;
		scene tree;
		animation_bank bank;
		game::live_memory m;
		game::interpreter vm;
		std::vector<std::uint32_t> actors;
		running_level(const game_data& data, const char* level) : files(load_level_files(data, level)), header(read_level_header(files)),
			tree(files.memory, header), bank(read_animation_bank(files)), m(files.memory), vm(m, header.main_actor->address())
		{
			game::register_handlers(vm);
			game::register_dialog_handlers(vm);
			game::set_dialog_resolver(vm, files);
			vm.set_world(game::world_collision(static_collision(files.memory, tree)));
			vm.set_animations(&bank);
			game::install_level_events(m, bank);
			for(const scene_node& n : tree.nodes())
				if(n.type == super_object_type::actor) actors.push_back(n.at.address());
			vm.set_actors(actors);
			vm.lift_view_pause = true;
			vm.level_name = level;
			vm.entrances = header.entrances;
			for(const auto& e : read_actors(files.memory, tree, bank).actors)
				game::set_global_placement(m, tree.node(e.node).at.address(), e.world);
		}
		void put(const vec3& at) { game::write_transform(m, vm.main_actor(), { at[0], at[1], at[2] }, { 1,0,0, 0,1,0, 0,0,1 }); }
		void step()
		{
			game::step(vm, actors);
			vm.take_sounds();
		}
		std::uint32_t node(std::size_t n) const { return tree.node(n).at.address(); }
		// The behaviour the main actor is in.
		std::size_t behaviour() const
		{
			const auto mind = m.u32(m.u32(vm.actor_of(vm.main_actor()) + 0x0C)), normal = m.u32(mind + 4);
			return (m.u32(normal + 8) - m.u32(m.u32(m.u32(mind)))) / 0x0C;
		}
	};
}

TEST_CASE("real data: the planes under the pits kill Rayman as he passes them")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	// Collide flags 0x8200. Chase_22's: the real game starts the death (behaviour 23) at -36.7 and
	// -37.0, just past the plane (recording bayou_full). Water_20's lies under its slides, where he
	// used to fall on for five seconds (user, 2026-12-25).
	struct pit { const char* level; vec3 from; float plane; };
	for(const pit& p : { pit{ "Chase_22", { 3.7f, 197.5f, -21.4f }, -35.304f }, pit{ "Water_20", { -41.7f, -352.6f, -112 }, -126.103f } })
	{
		CAPTURE(p.level);
		running_level r(*data, p.level);
		for(int tick = 0; tick < 120; ++tick) r.step();
		r.put(p.from);
		std::optional<float> died;
		for(int tick = 0; tick < 200 && !died; ++tick)
		{
			r.step();
			if(r.behaviour() == 23) died = game::global_placement(r.m, r.vm.main_actor())->m[2][3];
		}
		REQUIRE(died);
		CHECK(*died < p.plane + 1);
		CHECK(*died > p.plane - 3);
	}
}

TEST_CASE("real data: Water_10 opens with the camera in the cave, not above it")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	running_level r(*data, "Water_10");
	const auto lights = read_lights(r.files.memory, r.tree);
	std::optional<std::size_t> sector;
	for(int tick = 0; tick < 60; ++tick)
	{
		r.step();
		const auto& camera = r.vm.camera_motion();
		if(!camera.valid) continue;
		const auto placed = game::global_placement(r.m, camera.super_object);
		REQUIRE(placed);
		const vec3 eye{ placed->m[0][3], placed->m[1][3], placed->m[2][3] };
		const auto rayman = game::global_placement(r.m, r.vm.main_actor());
		REQUIRE(rayman);
		CAPTURE(tick);
		CAPTURE(eye[2]);
		CHECK(std::fabs(eye[2] - rayman->m[2][3]) < 20); // it began at height 0, 74 units over him
		sector = lights.follow(sector, eye);
		REQUIRE(sector);
		CHECK_FALSE(lights.sectors[*sector].is_virtual); // the virtual one draws no scenery: a black picture
	}
	CHECK(r.vm.camera_motion().valid);
	CHECK(sector);
}

TEST_CASE("real data: the drilling pirate puffs dust as he dives into the ground, wherever his script is used")
{
	// The dive is forced here: on their own routes only those in Water_10, Learn_40 (48, 49) and Plum_00 (24) dive.
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	for(const auto& [name, nodes] : std::vector<std::pair<const char*, std::vector<std::size_t>>>{
		{ "Water_10", { 8 } }, { "Bast_20", { 40, 46 } }, { "Learn_31", { 20 } }, { "Learn_40", { 48, 49, 51 } },
		{ "Plum_00", { 24, 25, 65 } }, { "Whale_00", { 24 } }, { "GLob_20", { 27 } } })
	{
		CAPTURE(name);
		running_level r(*data, name);
		game::install_gameplay_fixes(r.vm, r.tree, name);
		REQUIRE(r.vm.on_think);
		for(const std::size_t node : nodes)
		{
			CAPTURE(node);
			const std::uint32_t so = r.node(node), at = r.m.u32(r.vm.actor_of(so)), family = r.m.u32(at + 0x14);
			// The dive is the family's only state with 57 frames.
			std::uint32_t dive = 0, state = r.m.u32(family + 0x10);
			for(std::uint32_t i = 0; i < r.m.u32(family + 0x18) && state && !dive; ++i, state = r.m.u32(state))
				if(const auto reference = r.m.u32(state + 4); reference && r.m.read<std::uint16_t>(reference) == 57) dive = state;
			REQUIRE(dive);
			auto puffs_at = [&](std::uint16_t frame) {
				const auto before = r.vm.particles().all().size();
				r.m.write<std::uint32_t>(at + 4, dive);
				r.m.write<std::uint16_t>(at + 0x74, frame);
				r.m.write<std::uint8_t>(at + 0xE0, 0); // pose him at that very frame
				r.vm.on_think(so);
				const auto& all = r.vm.particles().all();
				if(all.size() <= before) return false;
				// Where his body goes in, 3.26 units beside his position, not at the position.
				const auto placed = *game::global_placement(r.m, so);
				const auto body = r.vm.posed_part(so, 4);
				REQUIRE(body);
				CHECK(std::hypot(body->world.m[0][3] - placed.m[0][3], body->world.m[1][3] - placed.m[1][3]) == doctest::Approx(3.26).epsilon(0.02));
				float x = 0, y = 0;
				for(std::size_t i = before; i < all.size(); ++i) x += all[i].position[0], y += all[i].position[1];
				const float count = float(all.size() - before);
				CHECK(std::hypot(x / count - body->world.m[0][3], y / count - body->world.m[1][3]) < 0.5f);
				return true;
			};
			r.vm.visual_improvements = true;
			CHECK_FALSE(puffs_at(48));
			CHECK(puffs_at(50)); // a frame may be passed over
			CHECK_FALSE(puffs_at(51)); // once a dive
			CHECK_FALSE(puffs_at(0));
			CHECK(puffs_at(49)); // the next dive
			CHECK_FALSE(puffs_at(0));
			r.vm.visual_improvements = false;
			CHECK_FALSE(puffs_at(49));
		}
	}
}

TEST_CASE("real data: Lums wake with the first look at their room (Water_10)")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	running_level r(*data, "Water_10");
	r.vm.run_far = true;
	const vec3 before{ -30.8f, -89.45f, -13.27f }, behind_him{ -30.4f, -96.96f, -9.14f };
	auto pass = [&](const vec3& rayman) { r.put(rayman); r.vm.update_activation(r.actors); };
	// The camera looks into the next cave (sector 17), Rayman still stands in his own.
	pass(before);
	const auto lum = r.node(52), other = r.node(46);
	REQUIRE(r.vm.is_plain_lum(lum));
	CHECK_FALSE(r.vm.active(lum));
	r.vm.seen_from = behind_him;
	pass(before);
	CHECK(r.vm.active(lum));
	CHECK(r.vm.active(other));
	// Nothing but Lums: whatever else waits there still wakes when Rayman comes.
	for(auto so : r.actors)
		if(!r.vm.is_plain_lum(so) && r.vm.actor_sector(so) == r.vm.actor_sector(lum)) CHECK_FALSE(r.vm.active(so));
	// Rayman going in doesn't start an awake Lum over: it stays where it has flown to.
	auto placed = *game::global_placement(r.m, lum);
	placed.m[2][3] += 0.5f;
	game::set_global_placement(r.m, lum, placed);
	pass({ -31.5f, -60, -8 });
	CHECK(r.vm.active(lum));
	CHECK(game::global_placement(r.m, lum)->m[2][3] == placed.m[2][3]);
	// A collected one stays gone.
	r.vm.remove(other);
	pass(before);
	CHECK(r.vm.active(lum));
	CHECK_FALSE(r.vm.active(other));
	// Out of view and away from Rayman they sleep again.
	r.vm.seen_from = vec3{ 40, -100, 0 };
	pass({ 33.2f, -93.8f, -7.8f });
	CHECK_FALSE(r.vm.active(lum));
	// Without Visual improvements nothing changes.
	r.vm.run_far = false;
	r.vm.seen_from = behind_him;
	pass(before);
	CHECK_FALSE(r.vm.active(lum));
	// Turned off while one is awake by the camera alone: it sleeps again.
	r.vm.run_far = true;
	pass(before);
	REQUIRE(r.vm.active(lum));
	r.vm.run_far = false;
	pass(before);
	CHECK_FALSE(r.vm.active(lum));
	// Starting the level over starts the frame count over: a page that waited then waits no more.
	r.vm.page_action = 1; r.vm.enter_action = 2;
	r.vm.restart_level(4);
	r.vm.asked_just_pressed(lum, 1); r.vm.asked_just_pressed(lum, 2);
	REQUIRE(r.vm.page_waits());
	r.vm.restart_level(4);
	CHECK_FALSE(r.vm.page_waits());
}

TEST_CASE("real data: a Hall of Doors bomb's propeller starts each time it is switched on")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	running_level r(*data, "Mapmonde");
	game::apply_sound_slots(r.m, *data, "Mapmonde");
	// Its animation starts the propeller's loop (BOMVOL1.WAV) once. The bomb is switched off as the
	// level begins and by its own explosion; a plate (its variable 0 is the bomb) switches it on while
	// the player stands there. It stayed silent from then on (user, 2026-12-25).
	const std::uint32_t bomb = r.node(42), standard = r.m.u32(r.vm.actor_of(bomb) + 4), player = r.node(90);
	std::uint32_t plate = 0;
	for(std::size_t n : { 40u, 43u, 44u, 47u, 49u, 52u, 53u })
		if(const auto of = std::uint32_t(r.vm.get_variable(r.node(n), 0).as_int()); of == r.vm.actor_of(bomb) || of == bomb)
			plate = r.node(n);
	REQUIRE(plate);
	const auto place = game::global_placement(r.m, plate);
	REQUIRE(place);
	auto propellers = [&](int ticks, bool on_plate) {
		int started = 0;
		for(int tick = 0; tick < ticks; ++tick)
		{
			const float away = on_plate ? 0.0f : 50.0f;
			game::write_transform(r.m, player, { place->m[0][3], place->m[1][3], place->m[2][3] + away }, { 1,0,0, 0,1,0, 0,0,1 });
			game::step(r.vm, r.actors);
			for(const auto& s : r.vm.take_sounds()) started += s.source == bomb && s.event == 0x00010002;
		}
		return started;
	};
	auto on = [&] { return (r.m.u8(standard + 0x29) & 4) != 0; };
	propellers(120, false);
	REQUIRE_FALSE(on());
	for(int visit = 0; visit < 2; ++visit)
	{
		CAPTURE(visit);
		CHECK(propellers(60, true) >= 1);
		CHECK(on());
		propellers(600, false);
		CHECK_FALSE(on());
	}
}

TEST_CASE("real data: Rodeo_10's opening takes Rayman's stand-in away; the shell keeps the jump button")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	running_level r(*data, "Rodeo_10");
	game::install_gameplay_fixes(r.vm, r.tree, "Rodeo_10");
	game::input keys(r.m, read_input_actions(r.files));
	r.vm.jump_action = keys.action(10);
	const std::uint32_t stand_in = r.node(30), standard = r.m.u32(r.vm.actor_of(stand_in) + 4), shell = r.node(9);
	auto there = [&] { return (r.m.u8(standard + 0x29) & 4) != 0; };
	auto step = [&](int ticks) { for(int i = 0; i < ticks; ++i) { keys.step(); r.step(); } };
	step(300);
	CHECK(there());
	step(1100); // the talk ends at 1266
	CHECK_FALSE(there());

	// A real ride: the tired shell next to Rayman takes him, and becomes the main actor. Murfy's page
	// stays up all through it. The pad's A, by the engine's own rule (feed_pad), lets Rayman off and
	// neither turns the page nor presses the boost, B's action (user, 2026-12-25: A did nothing).
	const std::uint32_t rayman = r.vm.main_actor();
	const auto mind = r.m.u32(r.m.u32(r.vm.actor_of(shell) + 0x0C)), first = r.m.u32(r.m.u32(r.m.u32(mind)));
	auto rides = [&] { return r.m.u32(r.m.u32(mind + 4) + 8) == first + 5 * 0x0C; };
	keys.set_extra_button(21, 0, game::input::page_button, true);
	game::dialogue_button page_a;
	int pages = 0;
	auto pad = [&](bool a, int ticks) {
		for(int i = 0; i < ticks; ++i)
		{
			const bool held_page = game::page_holds_player(r.vm);
			const auto a_does = page_a.update(held_page, held_page && game::page_takes_jump(r.vm), a);
			pages += a_does.page;
			keys.set_pad_button(0, game::input::page_button, a_does.page);
			keys.set_pad_button(0, 11, a_does.jump);
			step(1);
		}
	};
	CHECK_FALSE(r.vm.jump_read_elsewhere());
	r.put({ 49.9f, 17.0f, -13.9f });
	pad(false, 60);
	const auto feet = game::global_placement(r.m, rayman);
	REQUIRE(feet);
	game::write_transform(r.m, shell, { feet->m[0][3] + 0.3f, feet->m[1][3], feet->m[2][3] }, { 1,0,0, 0,1,0, 0,0,1 });
	r.m.write<std::uint32_t>(r.m.u32(mind + 4) + 8, first + 10 * 0x0C); // tired
	for(int i = 0; i < 300 && !rides(); ++i) pad(false, 1);
	REQUIRE(rides());
	pad(false, 60);
	REQUIRE(rides());
	CHECK(r.vm.main_actor() == shell);
	CHECK(game::dialog_showing(r.vm));
	// The jump keeps the shell's speed (1.2 times it, 16.8), as in the original: his speed on each tick
	// from the take-off on, and its upward part, from a recording of the real game with the button
	// held (user, 2026-12-25).
	constexpr std::array<std::pair<float, float>, 8> real{ { { 4.10f, 11.5f }, { 5.74f, 11 }, { 7.18f, 10.5f }, { 8.42f, 10 },
		{ 9.50f, 9.5f }, { 10.45f, 9 }, { 11.27f, 8.5f }, { 11.98f, 8 } } };
	const std::uint32_t moves = r.m.u32(r.m.u32(r.vm.actor_of(rayman) + 8));
	for(int i = 0; i < 6 && r.vm.main_actor() != rayman; ++i) pad(true, 1);
	REQUIRE(r.vm.main_actor() == rayman);
	for(int i = 0; i < 3 && r.m.f32(moves + 0x44) != doctest::Approx(real[0].second).epsilon(0.01); ++i) pad(true, 1);
	for(const auto& [along, up] : real)
	{
		CAPTURE(up);
		CHECK(std::hypot(r.m.f32(moves + 0x3C), r.m.f32(moves + 0x40)) == doctest::Approx(along).epsilon(0.01));
		CHECK(r.m.f32(moves + 0x44) == doctest::Approx(up).epsilon(0.01));
		pad(true, 1);
	}
	CHECK(pages == 0);
	CHECK_FALSE(rides());
	CHECK(r.vm.main_actor() == rayman);
	// Ours: right on top of it in the air, well past the half second, it doesn't take him again.
	const auto rayman_does = [&] {
		const auto brain = r.m.u32(r.m.u32(r.vm.actor_of(rayman) + 0x0C));
		return (r.m.u32(r.m.u32(brain + 4) + 8) - r.m.u32(r.m.u32(r.m.u32(brain)))) / 0x0C;
	};
	for(int i = 0; i < 60; ++i)
	{
		const auto at = game::global_placement(r.m, shell);
		game::write_transform(r.m, rayman, { at->m[0][3], at->m[1][3], at->m[2][3] + 0.8f }, { 1,0,0, 0,1,0, 0,0,1 });
		pad(true, 1);
		CAPTURE(i);
		CAPTURE(rayman_does());
		REQUIRE_FALSE(rides());
	}

	// The Hall of Doors' player reads the button too, but as Rayman does: pages keep the press there.
	running_level hall(*data, "Mapmonde");
	game::input hall_keys(hall.m, read_input_actions(hall.files));
	CHECK(game::ridden_jump_action("Rodeo_10", 5) == 5);
	hall.vm.jump_action = game::ridden_jump_action("MAPMONDE", hall_keys.action(10));
	bool read = false;
	for(int i = 0; i < 600; ++i) { hall_keys.step(); hall.step(); read |= hall.vm.jump_read_elsewhere(); }
	CHECK(hall.vm.main_actor() != hall.node(28));
	CHECK_FALSE(read);
}

TEST_CASE("real data: Ly_10's finish goes on when Rayman gets there without Ly")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	running_level r(*data, "Ly_10");
	game::install_gameplay_fixes(r.vm, r.tree, "Ly_10");
	game::input keys(r.m, read_input_actions(r.files));
	auto step = [&](int ticks) { for(int i = 0; i < ticks; ++i) { keys.step(); r.step(); } };
	step(360); // "Run!" has gone
	r.put({ -5269.3f, -8559.9f, -8293.0f }); // Ly is still at the start
	const auto director = [&] {
		const auto mind = r.m.u32(r.m.u32(r.vm.actor_of(r.node(42)) + 0x0C)), normal = r.m.u32(mind + 4);
		return (r.m.u32(normal + 8) - r.m.u32(r.m.u32(r.m.u32(mind)))) / 0x0C;
	};
	for(int i = 0; i < 1200 && director() != 6; ++i) step(1);
	REQUIRE(director() == 6); // waiting for the page
	int presses = 0;
	for(; presses < 8 && director() == 6; ++presses) // Space turns its pages
	{
		step(260);
		keys.set_key(0x39, true);
		step(5);
		keys.set_key(0x39, false);
		step(5);
	}
	CHECK(presses >= 2); // it did show, and wait
	CHECK(director() != 6);
}

TEST_CASE("real data: the Hall of Doors' scenes wait for the player, and the shell goes out with a bang")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	// A save made at Rodeo_10's door starts there (user, 2026-12-25): bomb 46 is awake, its plate not.
	for(const bool improved : { false, true })
	{
		CAPTURE(improved);
		running_level r(*data, "Mapmonde");
		game::apply_sound_slots(r.m, *data, "Mapmonde");
		game::install_gameplay_fixes(r.vm, r.tree, "Mapmonde");
		r.vm.visual_improvements = improved;
		const std::uint32_t player = r.node(90), shell = r.node(37);
		auto on = [&](std::uint32_t so) { return (r.m.u8(r.m.u32(r.vm.actor_of(so) + 4) + 0x29) & 4) != 0; };
		int propellers = 0, blasts = 0, shell_ticks = 0, bomb_ticks = 0;
		for(int tick = 0; tick < 900; ++tick)
		{
			game::write_transform(r.m, player, { 3.32f, -84.30f, -7.86f }, { 1,0,0, 0,1,0, 0,0,1 });
			game::step(r.vm, r.actors);
			for(const auto& s : r.vm.take_sounds())
			{
				propellers += s.event == 0x00010002;
				blasts += s.event == 0x00500000 && s.source == shell;
			}
			shell_ticks += on(shell);
			if(tick) for(const std::size_t bomb : { 42u, 45u, 46u }) bomb_ticks += on(r.node(bomb));
		}
		CHECK(propellers == 0);
		CHECK(bomb_ticks == 0);
		CHECK(shell_ticks > 60); // it does run past, once
		CHECK_FALSE(on(shell));
		CHECK(blasts == (improved ? 1 : 0));
		// Coming back: it is switched on where it ended, then runs again. It blew up at once there
		// (user, 2026-12-25).
		for(int visit = 0; visit < 2; ++visit)
		{
			CAPTURE(visit);
			int ran = 0, blew = 0, blown_after = 0;
			for(int tick = 0; tick < 1000; ++tick)
			{
				game::write_transform(r.m, player, { 3.32f, tick < 200 ? -70.0f : -84.30f, -7.86f }, { 1,0,0, 0,1,0, 0,0,1 });
				game::step(r.vm, r.actors);
				ran += on(shell);
				for(const auto& s : r.vm.take_sounds())
					if(s.event == 0x00500000 && s.source == shell) { ++blew; blown_after = ran; }
			}
			CHECK(ran > 60);
			CHECK_FALSE(on(shell));
			CHECK(blew == (improved ? 1 : 0));
			if(improved) CHECK(blown_after > 60);
		}
	}
}

TEST_CASE("a script's level name may carry an entrance (0x4054D0)")
{
	const std::vector<std::string> levels{ "Rodeo_10", "Rodeo_40", "Plum_00" };
	CHECK(game::requested_level(levels, "rodeo_40$01") == 1u);
	CHECK(game::requested_level(levels, "Plum_00$01$00") == 2u);
	CHECK(game::requested_level(levels, "RODEO_10") == 0u);
	CHECK_FALSE(game::requested_level(levels, "rodeo_4"));
	CHECK_FALSE(game::requested_level(levels, "$01"));
	CHECK(game::named_entrance("rodeo_40$02") == 0x20000);
	CHECK(game::named_entrance("plum_10$02$01") == 0x20001);
	CHECK(game::named_entrance("Rodeo_10") == 0);
	// The first number only counts when the word wasn't zero (0x404D00).
	CHECK(game::remembered_entrance(0, "rodeo_40$01") == 0);
	CHECK(game::remembered_entrance(0, "plum_10$02$01") == 1);
	CHECK(game::remembered_entrance(1, "plum_10$02$02") == 0x20002);
	CHECK(game::remembered_entrance(0x20002, "whale_10") == 0);
}

TEST_CASE("real data: every level name with an entrance leads to a level (#273)")
{
	auto dir = real_game_dir();
	if(!dir) return;
	auto game = game_data::locate(*dir);
	REQUIRE(game);
	const auto& levels = game->game_dsb().levels;
	std::map<std::string, std::set<std::string>> asked;
	std::map<std::string, std::set<std::uint32_t>> entrances;
	for(std::size_t index = 0; index < levels.size(); ++index)
	{
		const level_files files = load_level_files(*game, levels[index]);
		for(const level_entrance& e : read_level_header(files).entrances)
			entrances[levels[index]].insert(std::uint32_t(e.number) << 16 | e.part);
		for(const sna_block* block : files.memory.blocks())
		{
			const std::string_view text(reinterpret_cast<const char*>(block->data.data()), block->data.size());
			for(auto at = text.find("$0"); at != text.npos; at = text.find("$0", at + 1))
			{
				const auto part = [&](std::size_t i) { return std::isalnum(static_cast<unsigned char>(text[i])) || text[i] == '_' || text[i] == '$'; };
				std::size_t from = at, to = at;
				while(from && part(from - 1)) --from;
				while(to < text.size() && part(to)) ++to;
				if(at - from < 4 || to >= text.size() || text[to] != 0) continue;
				asked[std::string(text.substr(from, to - from))].insert(levels[index]);
			}
		}
	}
	for(const auto& [name, from] : asked)
	{
		CAPTURE(name);
		const auto target = game::requested_level(levels, name);
		REQUIRE(target);
		// The original has no such entrance either; asking for it does nothing.
		if(name != "morb_10$02$01") CHECK(entrances[levels[*target]].contains(game::named_entrance(name)));
	}
	CHECK(asked.size() == 18);
	CHECK(entrances.size() == 4); // Rodeo_40, Plum_00, Plum_10, Morb_10
	CHECK(asked["rodeo_40$01"].contains("Rodeo_10"));
}

TEST_CASE("real data: Rodeo_40's second exit moves Rayman on in the same level")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	running_level r(*data, "Rodeo_40");
	for(int tick = 0; tick < 200; ++tick) r.step();
	const auto rayman = r.vm.main_actor();
	const auto standard = r.m.u32(r.vm.actor_of(rayman) + 4);
	const auto where = [&](std::uint32_t so) { const auto p = game::global_placement(r.m, so); return vec3{ p->m[0][3], p->m[1][3], p->m[2][3] }; };
	std::uint32_t camera = 0;
	for(auto so : r.actors) if(auto a = r.vm.actor_of(so); !camera && a && r.m.u32(a + 0x10)) camera = so;
	// Where the real game's exit took him (recording hills_full, user, 2026-12-26).
	r.put({ -1632.824f, -18218.748f, -8041.438f });
	r.m.write<std::uint8_t>(standard + 0x21, 7);
	int moved = -1;
	for(int tick = 0; tick < 400 && moved < 0; ++tick)
	{
		r.step();
		if(where(rayman)[1] < -18280) moved = tick;
	}
	REQUIRE(moved >= 0);
	const auto at = [&](std::uint32_t so, const vec3& expected) {
		const auto p = where(so);
		for(int i = 0; i < 3; ++i) CHECK(std::abs(p[i] - expected[i]) < 0.01f);
	};
	at(rayman, { -1641.154f, -18288.793f, -8054.773f });
	at(camera, { -1641.154f, -18281.277f, -8050.630f });
	CHECK(r.vm.level_request.empty()); // nothing to load
	CHECK(r.m.u8(standard + 0x21) == 7); // his health stays
	// Then the scene there puts him in his place.
	for(int tick = 0; tick < 12; ++tick) r.step();
	at(rayman, { -1639.837f, -18311.613f, -8055.506f });
	// A later return starts at the entrance.
	r.vm.restart_level(4);
	at(rayman, { -1641.154f, -18288.793f, -8054.773f });
}

TEST_CASE("real data: Clark's talk after Rodeo_40's second exit has no running stand-in and keeps its bars (#274)")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	for(const bool improved : { true, false })
	{
		CAPTURE(improved);
		running_level r(*data, "Rodeo_40");
		r.vm.visual_improvements = improved;
		std::vector<std::uint32_t> wake;
		for(const auto& so : r.header.always_wake) wake.push_back(so.address());
		r.vm.set_always_wake(wake);
		game::install_gameplay_fixes(r.vm, r.tree, "Rodeo_40");
		const std::uint32_t exit = r.node(94);
		const auto shown = [&](std::uint32_t node, std::uint32_t variable) {
			const auto v = r.vm.get_variable(r.node(node), variable);
			return (v.type == game::value_type::integer ? float(v.as_int()) : v.as_float()) > 0;
		};
		int jumped = -1, steps_after = 0, health = 0, bars = 0, stand_ins = 0;
		const auto player_y = [&] { return game::global_placement(r.m, r.vm.main_actor())->m[1][3]; };
		constexpr int talk = 600;
		for(int tick = 0; tick < 700 || (jumped >= 0 && tick < jumped + talk); ++tick)
		{
			if(tick == 200) r.put({ -1632.824f, -18218.748f, -8041.438f });
			game::step(r.vm, r.actors);
			const auto sounds = r.vm.take_sounds();
			if(jumped < 0 && player_y() < -18280) jumped = tick;
			if(jumped < 0 || tick < jumped + 5) continue;
			for(const auto& s : sounds) steps_after += s.event == 0x4D || s.event == 0x49;
			health += shown(17, 24); // the health gauge
			bars += shown(19, 60);
			for(const auto& g : r.vm.generated().slots()) stand_ins += g.creator == exit;
		}
		REQUIRE(jumped > 200);
		CAPTURE(jumped); CAPTURE(steps_after); CAPTURE(health); CAPTURE(bars); CAPTURE(stand_ins);
		CHECK((stand_ins == 0) == improved);
		CHECK((health == 0) == improved);
		if(improved) { CHECK(steps_after == 0); CHECK(bars > talk - 10); }
		else CHECK(bars < 60);
		// The talk still runs to its end and leaves for the Hall of Doors.
		// Its later pages wait for a press.
		game::input keys(r.m, read_input_actions(r.files));
		int left = -1;
		for(int tick = 0; tick < 6000 && left < 0; ++tick)
		{
			keys.set_key(0x39, tick % 150 < 8); // Space
			keys.step();
			r.step();
			if(!r.vm.level_request.empty()) left = tick;
		}
		CHECK(left > 0);
		CHECK(r.vm.level_request == "mapmonde");
	}
}

TEST_CASE("real data: the hills' cages send their Lums to Rayman from where he breaks them")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	struct spot { const char* level; std::size_t cage; vec3 rayman; };
	for(const spot& s : { spot{ "Rodeo_40", 34, { -2196.0f, -18016.0f, -8010.5f } }, spot{ "Rodeo_10", 7, { 104.0f, -16.0f, -12.0f } } })
	{
		CAPTURE(s.level);
		running_level r(*data, s.level);
		game::install_gameplay_fixes(r.vm, r.tree, s.level);
		const std::uint32_t cage = r.node(s.cage);
		for(int i = 0; i < 60; ++i) { r.put(s.rayman); r.step(); }
		const auto mind = r.m.u32(r.m.u32(r.vm.actor_of(cage) + 0x0C)), first = r.m.u32(r.m.u32(r.m.u32(mind)));
		// Only what this cage makes from here on, also in a slot used before.
		std::map<std::uint32_t, std::uint64_t> before; // how often each slot was filled
		for(const auto& made : r.vm.generated().slots()) before[made.super_object] = made.generation;
		r.m.write<std::uint32_t>(r.m.u32(mind + 4) + 8, first + 2 * 0x0C); // broken
		float nearest = 1000;
		for(int i = 0; i < 300; ++i)
		{
			r.put(s.rayman); r.step();
			for(const auto& made : r.vm.generated().slots())
				if(const auto p = made.creator == cage && made.generation > before[made.super_object] ? game::global_placement(r.m, made.super_object) : std::nullopt)
					nearest = std::min(nearest, std::hypot(p->m[0][3] - s.rayman[0], p->m[1][3] - s.rayman[1], p->m[2][3] - s.rayman[2]));
		}
		CHECK(nearest < 3.0f); // they are taken within 2 units of him
	}
}

TEST_CASE("real data: a skull sinking in Vulca_10's lava holds Rayman until it goes under")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	running_level r(*data, "Vulca_10");
	const std::uint32_t skull = r.node(19), rayman = r.vm.main_actor();
	const auto where = [&](std::uint32_t so) { const auto p = game::global_placement(r.m, so); return vec3{ p->m[0][3], p->m[1][3], p->m[2][3] }; };
	const auto behaviour = [&] {
		const auto mind = r.m.u32(r.m.u32(r.vm.actor_of(skull) + 0x0C)), normal = r.m.u32(mind + 4);
		return (r.m.u32(normal + 8) - r.m.u32(r.m.u32(r.m.u32(mind)))) / 0x0C;
	};
	// It drops from above, bobs up and then sinks slowly (behaviour 2) to 2 units under its mark.
	vec3 beside = where(skull);
	beside[0] += 6; beside[2] += 12;
	int tick = 0;
	for(; tick < 600 && behaviour() != 2; ++tick) { r.put(beside); r.step(); }
	REQUIRE(behaviour() == 2);
	auto above = where(skull);
	above[2] += 3;
	r.put(above);
	for(int i = 0; i < 30; ++i) r.step();
	const float start = where(skull)[2], over = where(rayman)[2] - start;
	CHECK(over > 1.0f);
	// The lava's own sector ends at -102.29. He stays on top as the skull's centre passes it.
	int held = 0;
	float lowest = start;
	for(int i = 0; i < 500 && behaviour() == 2 && where(skull)[2] > -102.7f; ++i)
	{
		r.step();
		lowest = where(skull)[2];
		if(std::abs(where(rayman)[2] - lowest - over) < 0.2f) ++held;
		else break;
	}
	CAPTURE(held); CAPTURE(over); CAPTURE(where(rayman)[2]);
	CHECK(lowest < -102.5f);
}

TEST_CASE("the portals in the dream keeper's and Rayman's eyes are drawn before the heads they stand in")
{
	// The same place on the screen, 0.5 closer; not from behind, where the head is in the way.
	const vec3 at{ 10, 0, 0 }, front_to_origin{ 1, 0, 0 };
	CHECK(pulled_scale(at, front_to_origin, { 0, 0, 0 }, 0.5f) == doctest::Approx(0.95f));
	CHECK(pulled_scale(at, front_to_origin, { 20, 0, 0 }, 0.5f) == 1.0f);
	CHECK(pulled_scale(at, front_to_origin, { 0, 0, 0 }, 0.0f) == 1.0f);

	auto dir = real_game_dir();
	if(!dir)
		return;
	auto data = game_data::locate(*dir);
	REQUIRE(data);
	running_level r(*data, "Ski_10");
	const auto set = read_actors(r.files.memory, r.tree, r.bank);
	const auto keeper = std::ranges::find(set.actors, std::size_t(67), &actor_set::entry::node);
	REQUIRE(keeper != set.actors.end());
	// States 29 (the skull's eyes), 33 and 35 (Rayman's) show two each; 31 and 32 the big portal.
	struct expected { std::size_t state; int eyes, big; };
	for(const auto& [state, eyes, big] : { expected{ 29, 2, 0 }, { 33, 2, 0 }, { 35, 2, 0 }, { 31, 0, 1 }, { 32, 0, 1 } })
	{
		CAPTURE(state);
		auto entry = *keeper;
		entry.animation = entry.states.at(state);
		std::vector<posed_part> parts;
		pose_actor(entry, r.bank, 0, parts);
		int pulled = 0, still = 0;
		for(const posed_part& part : parts)
		{
			const auto object = std::size_t(std::ranges::find(entry.meshes, std::optional<std::size_t>(part.mesh)) - entry.meshes.begin());
			if(eye_portal_pull("Ski_10", 67, object, part.world.uniform_scale()) > 0) pulled++;
			else if(object == 21) still++;
		}
		CHECK(pulled == eyes);
		CHECK(still == big);
	}
}

TEST_CASE("real data: the streaks of a skid run along Rayman's slide, on the ice (Water_20)")
{
	auto dir = real_game_dir(); if(!dir) return;
	auto data = game_data::locate(*dir); REQUIRE(data);
	for(const bool ours : { true, false })
	{
		CAPTURE(ours);
		running_level r(*data, "Water_20");
		r.vm.visual_improvements = ours;
		for(int i = 0; i < 120; ++i) r.step();
		r.put({ 5.768f, -341.05f, -84.5f }); // the steep part, 36 degrees
		const std::uint32_t me = r.vm.main_actor();
		std::size_t streaks = 0;
		for(int i = 0; i < 100 && !streaks; ++i)
		{
			const auto before = game::global_placement(r.m, me);
			if(i > 40) r.vm.set_variable(me, 93, game::value::real(100)); // as after a long skid
			r.step();
			const auto after = game::global_placement(r.m, me);
			REQUIRE(before); REQUIRE(after);
			for(const auto& p : r.vm.particles().all())
			{
				if((p.flags & 0xF0000000) != 0x30000000) continue;
				++streaks;
				if(!ours) { CHECK(p.ground[2] == 1.0f); continue; }
				float dot = 0, moved = 0, along = 0, off = 0;
				for(int k = 0; k < 3; ++k)
				{
					const float d = after->m[k][3] - before->m[k][3];
					dot += d * p.motion[k]; moved += d * d; along += p.motion[k] * p.motion[k];
					off += p.ground[k] * p.motion[k];
				}
				CHECK(dot / std::sqrt(moved * along) > 0.99f);
				CHECK(std::abs(off) < 0.05f); // in the plane of the ice
			}
		}
		CHECK(streaks == 2);
	}
}
