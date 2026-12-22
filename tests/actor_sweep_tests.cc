#include <openrayman/game/mechanics.h>
#include <openrayman/game/animation_player.h>
#include <openrayman/game/interpreter.h>
#include <doctest/doctest.h>
#include <cmath>

using namespace openrayman;

namespace
{
	collision_triangle floor_triangle(float z = 0)
	{
		collision_triangle t;
		t.corners = { vec3{ -4, -4, z }, vec3{ 4, -4, z }, vec3{ 0, 4, z } };
		t.normal = { 0, 0, 1 };
		t.material = 123;
		return t;
	}

	struct projectile
	{
		game::live_memory m{ memory_image{} };
		std::uint32_t so, actor, transform, base, report, set, sphere;
		projectile()
		{
			so = m.allocate(0x48); actor = m.allocate(0x38); transform = m.allocate(0x58);
			auto dynamics = m.allocate(4);
			base = m.allocate(0x1DC); report = m.allocate(0x16C); set = m.allocate(0x48);
			auto head = m.allocate(12), node = m.allocate(12), zone = m.allocate(0x34);
			auto vertices = m.allocate(12), kinds = m.allocate(2), data = m.allocate(4), list = m.allocate(8);
			sphere = m.allocate(12);
			m.write<std::uint32_t>(so, 2); m.write(so + 4, actor); m.write(so + 0x24, transform);
			m.write(actor + 8, dynamics); m.write(dynamics, base); m.write(actor + 0x14, set);
			m.write(set + 8, head); m.write(head, node); m.write(node + 4, zone);
			m.write<std::uint32_t>(set + 0x38, 1); // force kind-1 zone 0 on
			m.write(zone, vertices); m.write(zone + 0x10, kinds); m.write(zone + 0x14, data);
			m.write<std::uint16_t>(zone + 0x2E, 1); m.write<std::uint16_t>(kinds, 7);
			m.write(data, list); m.write(list, sphere); m.write<std::uint16_t>(list + 4, 1);
			m.write<float>(sphere, 0.25f);
			// The centre is above the actor origin, so stopping the origin on the plane is wrong.
			m.write(vertices, vec3{ 0, 0, 0.5f });
			m.write<std::uint32_t>(base + 8, 2 | 0xE4000);
			m.write<std::uint32_t>(base + 0xC, 2 | 0x4000);
			m.write(base + 0x150, report);
			affine pose; pose.m[2][3] = 4;
			game::set_global_placement(m, so, pose);
			m.write(base + 0x7C, vec3{ 0, 0, 4 });
			m.write(base + 0x24, vec3{ 0, 0, -12 });
		}
		void move(const game::world_collision& world) { game::move_actor(m, so, actor, 1000, world); }
	};
}

TEST_CASE("sphere sweep hits the first thin floor along a diagonal move")
{
	auto top = floor_triangle(2), bottom = floor_triangle(-2);
	game::world_collision world({ bottom, top }); // deliberately reverse contact order
	auto hit = world.sweep_sphere({ -1, 0, 5 }, { 1, 0, -5 }, 0.25f);
	REQUIRE(hit);
	CHECK(hit->fraction == doctest::Approx(0.275f));
	CHECK(hit->point[2] == doctest::Approx(2));
	CHECK(hit->point[0] == doctest::Approx(-0.45f));
	CHECK(hit->normal == vec3{ 0, 0, 1 });
	CHECK(hit->material == 123);
	CHECK_FALSE(world.sweep_sphere({ 0, 0, 2.25f }, { 0, 0, 5 }, 0.25f));
	CHECK_FALSE(world.sweep_sphere({ 0, 0, 5 }, { 0, 0, 5 }, 0.25f));
	auto point = world.sweep_sphere({ 0, 0, 5 }, { 0, 0, -5 }, 0);
	REQUIRE(point);
	CHECK(point->fraction == doctest::Approx(0.3f));
}

TEST_CASE("sphere sweep catches triangle edges and vertices outside the face")
{
	auto t = floor_triangle();
	t.corners = { vec3{ 0, 0, 0 }, vec3{ 4, 0, 0 }, vec3{ 0, 4, 0 } };
	game::world_collision world({ t });
	auto edge = world.sweep_sphere({ 2, -0.3f, 2 }, { 2, -0.3f, -2 }, 0.5f);
	REQUIRE(edge);
	CHECK(edge->fraction == doctest::Approx(0.4f));
	CHECK(edge->point == vec3{ 2, 0, 0 });
	auto vertex = world.sweep_sphere({ -0.3f, -0.3f, 2 }, { -0.3f, -0.3f, -2 }, 0.5f);
	REQUIRE(vertex);
	CHECK(vertex->point == vec3{ 0, 0, 0 });
	CHECK(vertex->fraction == doctest::Approx((2 - std::sqrt(0.07f)) / 4));
	CHECK_FALSE(world.sweep_sphere({ -0.6f, -0.6f, 2 }, { -0.6f, -0.6f, -2 }, 0.5f));
}

TEST_CASE("sphere sweep respects sectors, pass-through flags and actor surface ownership")
{
	auto solid = floor_triangle(); solid.sector = 10; solid.node = 456;
	auto water = floor_triangle(2); water.flags = surface::water;
	auto pass = floor_triangle(3); pass.flags = 0x8000;
	game::world_collision world({ solid, water, pass });
	const std::uint32_t excluded[] = { 20 };
	CHECK_FALSE(world.in_sectors(excluded).sweep_sphere({ 0, 0, 5 }, { 0, 0, -5 }, 0.1f));
	auto hit = world.sweep_sphere({ 0, 0, 5 }, { 0, 0, -5 }, 0.1f);
	REQUIRE(hit); CHECK(hit->point[2] == doctest::Approx(0)); CHECK(hit->actor == 0);
	game::world_collision actors({ solid }, true);
	hit = actors.sweep_sphere({ 0, 0, 5 }, { 0, 0, -5 }, 0.1f);
	REQUIRE(hit); CHECK(hit->actor == 456);
}

TEST_CASE("grounded body sphere follows a finite ledge down and then loses support")
{
	auto t = floor_triangle();
	t.corners = { vec3{ 0, -4, 0 }, vec3{ 0, 4, 0 }, vec3{ -4, 0, 0 } };
	game::world_collision world({ t });
	projectile mover;
	auto& m = mover.m;
	const auto material = m.allocate(0x10), collide = m.allocate(4);
	m.write(material + 0xC, collide);
	m.write<std::uint16_t>(collide + 2, 1);
	m.write(mover.sphere + 4, material);
	m.write<float>(mover.sphere, 0.5f);
	m.write<std::uint32_t>(mover.base + 8, 0x20 | 4 | 0x24000); // full gravity, imposed world X
	m.write<std::uint32_t>(mover.base + 0xC, 0x4004);
	m.write<float>(mover.base + 0x10, 10);
	m.write<std::uint32_t>(mover.report + 4, 1);
	affine pose;
	pose.m[0][3] = -0.1f;
	game::set_global_placement(m, mover.so, pose);
	m.write(mover.base + 0x7C, vec3{ -0.1f, 0, 0 });
	auto advance = [&](float speed) {
		m.write(mover.base + 8, m.u32(mover.base + 8) | 0x24000);
		m.write(mover.base + 0x24, vec3{ speed, 0, 0 });
		game::move_actor(m, mover.so, mover.actor, 50, world);
	};
	advance(8);
	CHECK(m.f32(mover.transform + 4) == doctest::Approx(0.3f));
	CHECK(m.f32(mover.transform + 12) == doctest::Approx(-0.1f));
	CHECK((m.u32(mover.report + 4) & 1) != 0);
	CHECK(m.f32(mover.report + 0x40) == doctest::Approx(0)); // slot 1 contact point X
	CHECK(m.f32(mover.base + 0x44) == doctest::Approx(-2));
	advance(8);
	CHECK(m.f32(mover.transform + 4) == doctest::Approx(0.7f));
	CHECK(m.f32(mover.transform + 12) < -0.1f);
	CHECK((m.u32(mover.report + 4) & 1) == 0);
}

TEST_CASE("ordinary body sphere clears the Jail_20 chute edge and meets the same triangle face")
{
	collision_triangle wall;
	wall.corners = { vec3{ 733.61127f, 152.70929f, 471.2969f },
		vec3{ 711.21094f, 144.83376f, 455.36887f }, vec3{ 711.45154f, 145.23062f, 456.98914f } };
	const auto& [a, b, c] = wall.corners;
	const vec3 ab{ b[0] - a[0], b[1] - a[1], b[2] - a[2] };
	const vec3 ac{ c[0] - a[0], c[1] - a[1], c[2] - a[2] };
	vec3 n{ ab[1] * ac[2] - ab[2] * ac[1], ab[2] * ac[0] - ab[0] * ac[2], ab[0] * ac[1] - ab[1] * ac[0] };
	const float length = std::hypot(n[0], n[1], n[2]);
	for(float& component : n) component /= length;
	REQUIRE(n[1] > 0.9f);
	wall.normal = n;
	wall.material = 123;
	const game::world_collision world({ wall });

	CHECK(world.wall_push({ 710.38f, 144.98f, 456.18f }, 0.8f, 455.88f) == std::array<float, 2>{});
	const vec3 face{ (a[0] + b[0] + c[0]) / 3, (a[1] + b[1] + c[1]) / 3, (a[2] + b[2] + c[2]) / 3 };
	game::world_collision::wall_hit hit;
	const vec3 front{ face[0] + 0.4f * n[0], face[1] + 0.4f * n[1], face[2] + 0.4f * n[2] };
	const auto push = world.wall_push(front, 0.8f, front[2] - 0.3f, &hit);
	CHECK(push[0] * n[0] + push[1] * n[1] == doctest::Approx(0.4f).epsilon(0.001));
	CHECK(hit.normal == n);
	CHECK(hit.material == 123);
	for(int i = 0; i < 3; i++) CHECK(hit.point[i] == doctest::Approx(face[i]).epsilon(0.00001));

	const vec3 back{ face[0] - 0.4f * n[0], face[1] - 0.4f * n[1], face[2] - 0.4f * n[2] };
	CHECK(world.wall_push(back, 0.8f, back[2] - 0.3f) == std::array<float, 2>{});
}

TEST_CASE("ordinary wall sphere resolves finite edges and applies pull-up and grip filters")
{
	collision_triangle wall;
	wall.corners = { vec3{ 0, -2, 1 }, vec3{ 0, 0, -2 }, vec3{ 0, 2, 1 } };
	wall.normal = { 1, 0, 0 };
	wall.flags = 0x40; // climbable wall
	const game::world_collision world({ wall });

	// The centre is behind the plane but above the triangle, so the top edge can touch.
	game::world_collision::wall_hit hit;
	const vec3 centre{ -0.1f, 0, 1.3f };
	CHECK(world.wall_push(centre, 0.8f, 0.9f, &hit)[0] == doctest::Approx(0.1f - std::sqrt(0.55f)));
	CHECK(hit.point == vec3{ 0, 0, 1 });
	CHECK(hit.normal == wall.normal);
	CHECK(world.wall_push(centre, 0.8f, 1.1f) == std::array<float, 2>{});
	CHECK(world.wall_push(centre, 0.8f, 0.9f, nullptr, true) == std::array<float, 2>{});
	CHECK(world.wall_hold_push(centre[0], centre[1], 0.9f, 1.8f, 0.8f, nullptr, &wall.normal) == std::array<float, 2>{});

	// A tangent corner above the body cannot invent a horizontal correction.
	CHECK(world.wall_push({ 0, 2, 1.8f }, 0.8f, 0.9f) == std::array<float, 2>{});
}

TEST_CASE("ordinary actor substeps across a thin wall and reports slot 2")
{
	projectile p;
	p.m.write<std::uint32_t>(p.base + 0xC, 4 | 0x4000); // full dynamics
	p.m.write(p.transform + 4, vec3{ -2, 0, 0 });
	p.m.write(p.base + 0x7C, vec3{ -2, 0, 0 });
	p.m.write(p.base + 0x24, vec3{ 4, 0, 0 });
	collision_triangle wall;
	wall.corners = { vec3{ 0, -5, -5 }, vec3{ 0, 0, 8 }, vec3{ 0, 5, -5 } };
	wall.normal = { -1, 0, 0 };
	wall.material = 123;
	wall.node = 456;
	p.move(game::world_collision({ wall }, true));
	CHECK(p.m.f32(p.transform + 4) == doctest::Approx(-0.25f));
	CHECK(p.m.u32(p.report + 4) == 4);
	const auto slot = p.report + 8 + 2 * 0x28;
	CHECK(p.m.f32(slot + 4) == -1);
	CHECK(p.m.f32(slot + 0x10) == 0);
	CHECK(p.m.u32(slot + 0x20) == 123);
	CHECK(p.m.u32(slot + 0x24) == 456);
}

TEST_CASE("basic actor crossing a thin floor stops its offset sphere and reports contact")
{
	projectile p;
	p.m.write<std::uint32_t>(p.sphere + 4, 234);
	p.move(game::world_collision({ floor_triangle() }));
	CHECK(p.m.f32(p.transform + 12) == doctest::Approx(-0.25f));
	CHECK(p.m.f32(p.base + 0x44) == doctest::Approx(0));
	CHECK(p.m.u32(p.report + 4) == 1);
	CHECK(p.m.f32(p.report + 8 + 0x10 + 8) == doctest::Approx(0));
	CHECK(p.m.u32(p.report + 8 + 0x20) == 123);
	CHECK(p.m.u32(p.report + 8 + 0x1C) == 234);
	CHECK(p.m.u32(p.report + 8 + 0x28 + 0x20) == 123);
}

TEST_CASE("a swept landing on a face leaves no edge-slip flag (0x431AD0, 0x43FF20)")
{
	// Jail_20's chute: Rayman slips off the lip (0x40 set), falls on the swept path and lands.
	projectile p;
	p.m.write<std::uint32_t>(p.base + 0xC, p.m.u32(p.base + 0xC) | 0x40);
	p.move(game::world_collision{}); // nothing touched: the tick's start still drops it (0x431AD0)
	CHECK((p.m.u32(p.base + 0xC) & 0x40) == 0);
	projectile q;
	q.m.write<std::uint32_t>(q.base + 0xC, q.m.u32(q.base + 0xC) | 0x40);
	q.move(game::world_collision({ floor_triangle() }));
	CHECK(q.m.u32(q.report + 4) == 1);
	CHECK((q.m.u32(q.base + 0xC) & 0x40) == 0);
}

TEST_CASE("basic actor sweep includes receiving actor surfaces along a long move")
{
	projectile p;
	auto& m = p.m;
	auto owner = m.allocate(0x48), actor = m.allocate(0x38), standard = m.allocate(0x34), transform = m.allocate(0x58);
	m.write<std::uint32_t>(owner, 2); m.write(owner + 4, actor); m.write(owner + 0x24, transform);
	m.write(actor + 4, standard); m.write(standard + 0xC, owner);
	affine pose; pose.m[0][3] = 20;
	game::set_global_placement(m, owner, pose);
	auto set = m.allocate(0x48), head = m.allocate(12), node = m.allocate(8), zone = m.allocate(0x30);
	auto vertices = m.allocate(36), kinds = m.allocate(2), elements = m.allocate(4), element = m.allocate(0x14), indices = m.allocate(6);
	m.write(actor + 0x14, set); m.write(set + 0xC, head); m.write(head, node); m.write(node + 4, zone);
	m.write<std::uint32_t>(set + 0x3C, 1);
	m.write(zone, vertices); m.write(zone + 0x10, kinds); m.write(zone + 0x14, elements);
	m.write<std::uint16_t>(zone + 0x2C, 3); m.write<std::uint16_t>(zone + 0x2E, 1);
	m.write<std::uint16_t>(kinds, 1); m.write(elements, element);
	m.write<std::uint16_t>(element + 4, 1); m.write(element + 8, indices);
	const vec3 corners[] = { {0,-5,-5}, {0,0,8}, {0,5,-5} };
	for(std::uint32_t i = 0; i < 3; i++) { m.write(vertices + i * 12, corners[i]); m.write<std::uint16_t>(indices + i * 2, std::uint16_t(i)); }
	m.write(p.transform + 4, vec3{});
	m.write(p.base + 0x24, vec3{40,0,0});
	game::interpreter vm(m, p.so); vm.set_actors({ p.so, owner });
	CHECK(game::actor_collision_triangles(vm, p.so).empty()); // outside old point-based reach
	game::move_actor(m, p.so, p.actor, 1000, {}, &vm);
	CHECK(m.f32(p.transform + 4) == doctest::Approx(19.75f));
	// A wall, and an actor contact: the surface belongs to another actor (0x494420 sweeps it as
	// source 1, record type 2, 0x43F510 sets 0x10000), moving or not.
	CHECK(m.u32(p.report + 4) == (0x10000u | 4u));
	CHECK(m.u32(p.report + 8 + 0x24) == owner);
}

TEST_CASE("basic actor sweep selects all spheres in the state group")
{
	projectile p;
	auto& m = p.m;
	auto head = m.u32(p.set + 8), node = m.u32(head), zone = m.u32(node + 4), list = m.u32(m.u32(zone + 0x14));
	auto vertices = m.allocate(24), spheres = m.allocate(24), group = m.allocate(12), link = m.allocate(8);
	m.write(vertices, vec3{0,0,0.5f}); m.write(vertices + 12, vec3{0,0,-1});
	m.write(zone, vertices); m.write(list, spheres); m.write<std::uint16_t>(list + 4, 2);
	m.write<float>(spheres, 0.25f); m.write<float>(spheres + 12, 0.5f);
	m.write<std::uint16_t>(spheres + 12 + 8, 1);
	m.write<std::uint32_t>(p.set + 0x38, 0); m.write(p.set + 0x2C, group);
	m.write(group, link); m.write<std::uint32_t>(group + 8, 1); // group selects zone 0
	p.move(game::world_collision({floor_triangle()}));
	CHECK(m.f32(p.transform + 12) == doctest::Approx(1.5f)); // the second sphere arrives first
	CHECK(m.u32(p.report + 4) == 1);
}

TEST_CASE("basic actor sweep reports walls and ceilings and clears old contact")
{
	projectile p;
	auto t = floor_triangle();
	SUBCASE("wall")
	{
		t.corners = { vec3{ 0, -5, -5 }, vec3{ 0, 5, -5 }, vec3{ 0, 0, 8 } };
		t.normal = { -1, 0, 0 };
		p.m.write(p.transform + 4, vec3{ -3, 0, 0 });
		p.m.write(p.base + 0x24, vec3{ 10, 0, 0 });
		p.move(game::world_collision({ t }));
		CHECK(p.m.f32(p.transform + 4) == doctest::Approx(-0.25f));
		CHECK(p.m.u32(p.report + 4) == 4);
		CHECK(p.m.u32(p.report + 8 + 2 * 0x28 + 0x20) == 123);
	}
	SUBCASE("ceiling")
	{
		t.normal = { 0, 0, -1 };
		p.m.write(p.transform + 12, -4.0f);
		p.m.write(p.base + 0x24, vec3{ 0, 0, 10 });
		p.move(game::world_collision({ t }));
		CHECK(p.m.f32(p.transform + 12) == doctest::Approx(-0.75f));
		CHECK(p.m.u32(p.report + 4) == 0x10);
		CHECK(p.m.u32(p.report + 8 + 5 * 0x28 + 0x20) == 123);
	}
	p.m.write(p.base + 8, std::uint32_t(2 | 0xE4000));
	p.m.write(p.base + 0x24, vec3{ 1, 0, 0 });
	p.move({});
	CHECK(p.m.u32(p.report + 4) == 0);
	CHECK(p.m.u32(p.report + 8 + 0x20) == 0);
}

TEST_CASE("disabled zones and non-colliding fast projectiles pass through scenery")
{
	projectile p;
	SUBCASE("disabled zone") { p.m.write<std::uint32_t>(p.set + 0x38, 2); }
	SUBCASE("fast projectile without collision bit")
	{
		p.m.write<std::uint32_t>(p.base + 0xC, 0x4202);
		p.m.write<std::uint32_t>(p.base + 8, 0xE4000);
	}
	SUBCASE("fast projectile with collision bit")
	{
		p.m.write<std::uint32_t>(p.base + 0xC, 0x4202);
		p.move(game::world_collision({ floor_triangle() }));
		CHECK(p.m.f32(p.transform + 12) == doctest::Approx(-0.25f));
		CHECK(p.m.u32(p.report + 4) == 1);
		return;
	}
	p.move(game::world_collision({ floor_triangle() }));
	CHECK(p.m.f32(p.transform + 12) == doctest::Approx(-8));
	CHECK(p.m.u32(p.report + 4) == 0);
}

TEST_CASE("body sphere edge support sets end flag 0x40 and horizontal outward direction (0x43FF20)")
{
	projectile p;
	auto& m = p.m;
	// Full dynamics (end flag 0x4) with base >= 0x208 bytes and a solid body sphere (flag 1, radius 0.8 at z=+0.8).
	auto base = m.allocate(0x210);
	m.write(m.u32(p.actor + 8), base);
	m.write(base + 0x150, p.report);
	m.write<std::uint32_t>(base + 8, 0x26);         // collision + gravity + slope resolver
	m.write<std::uint32_t>(base + 0xC, 0x4007);     // full dynamics + contact report
	m.write<float>(base + 0x10, 9.81f);
	m.write<float>(base + 0x18, 0.5f);
	auto mat = m.allocate(0x10), collide_mat = m.allocate(4);
	m.write(mat + 0xC, collide_mat);
	m.write<std::uint16_t>(collide_mat + 2, 0x4001);
	m.write<float>(p.sphere, 0.8f);
	m.write(p.sphere + 4, mat);
	auto head = m.u32(p.set + 8), node = m.u32(head), zone = m.u32(node + 4), vertices = m.u32(zone);
	m.write(vertices, vec3{ 0, 0, 0.8f });

	// Flat floor ending at y = 0.
	collision_triangle ledge;
	ledge.corners = { vec3{ -4, -4, 0 }, vec3{ 4, 0, 0 }, vec3{ -4, 0, 0 } };
	ledge.normal = { 0, 0, 1 };
	game::world_collision world({ ledge });

	// First tick on the flat face: grounded, end flag 0x40 clear.
	m.write(p.transform + 4, vec3{ 0, -0.5f, 0 });
	m.write(base + 0x7C, vec3{ 0, -0.5f, 0 });
	game::move_actor(m, p.so, p.actor, 16.6667, world);
	CHECK((m.u32(p.report + 4) & 1) != 0);
	CHECK((m.u32(base + 0xC) & 0x40) == 0);

	// Step 0.25 past the y = 0 edge (> 0.8 * sin 10 deg ~= 0.139): edge support sets 0x40 and +0x1FC = (0, 1, 0).
	m.write(p.transform + 4, vec3{ 0, 0.25f, 0 });
	m.write(base + 0x7C, vec3{ 0, 0.25f, 0 });
	game::move_actor(m, p.so, p.actor, 16.6667, world);
	CHECK((m.u32(p.report + 4) & 1) != 0);
	CHECK((m.u32(base + 0xC) & 0x40) != 0);
	CHECK(m.f32(base + 0x1FC) == doctest::Approx(0.0f));
	CHECK(m.f32(base + 0x200) == doctest::Approx(1.0f));
	CHECK(m.f32(base + 0x204) == doctest::Approx(0.0f));

	// Step past the sphere radius (airborne): 0x40 clears.
	m.write(p.transform + 4, vec3{ 0, 1.5f, 0 });
	m.write(base + 0x7C, vec3{ 0, 1.5f, 0 });
	game::move_actor(m, p.so, p.actor, 16.6667, world);
	CHECK((m.u32(p.report + 4) & 1) == 0);
	CHECK((m.u32(base + 0xC) & 0x40) == 0);
}

TEST_CASE("the edge-slip flag 0x40 doesn't outlive the tick it was set in (0x431AD0)")
{
	// Rayman's jump (flags 0x786: gravity, inertia, limit, no floor resolver) away from an edge he
	// was slipping off: nothing is touched, and the flag must go, or the slip push steers the jump.
	projectile p;
	auto& m = p.m;
	const auto base = m.allocate(0x290);
	m.write(m.u32(p.actor + 8), base);
	m.write(base + 0x150, p.report);
	m.write<std::uint32_t>(base + 8, 0x786);
	m.write<float>(base + 0x10, 25.0f);
	m.write<float>(base + 0x18, 0.5f);
	for(std::uint32_t k = 0; k < 3; k++) m.write<float>(base + 0x178 + k * 4, 50.0f);
	const game::world_collision world({ floor_triangle() });
	SUBCASE("normal movement clears it, contacts or not")
	{
		m.write<std::uint32_t>(base + 0xC, 0x4047);
		m.write(base + 0x3C, vec3{ 0, 0, 12 });
		game::move_actor(m, p.so, p.actor, 16.6667, world);
		CHECK((m.u32(p.report + 4) & 1) == 0);
		CHECK((m.u32(base + 0xC) & 0x40) == 0);
		CHECK((m.u32(base + 0xC) & 0x4007) == 0x4007);
	}
	SUBCASE("the fast mechanics return before the clear")
	{
		m.write<std::uint32_t>(base + 8, 0);
		m.write<std::uint32_t>(base + 0xC, 0x4247);
		game::move_actor(m, p.so, p.actor, 16.6667, world);
		CHECK((m.u32(base + 0xC) & 0x40) != 0);
	}
}

TEST_CASE("sphere sweep reports face normal on edges and ignores internal wall edges while exiting")
{
	// Two coplanar vertical wall triangles at x = 0 facing -X, sharing a diagonal edge.
	collision_triangle a, b;
	a.corners = { vec3{ 0, -10, 0 }, vec3{ 0, -10, 8 }, vec3{ 0, 10, 0 } };
	b.corners = { vec3{ 0, -10, 8 }, vec3{ 0, 10, 8 }, vec3{ 0, 10, 0 } };
	a.normal = b.normal = { -1, 0, 0 };
	a.material = b.material = 321;
	const game::world_collision wall({ a, b });

	// A sphere emerging in -X while falling in -Z crosses the diagonal edge from the front side
	// while moving away from the wall: it must not snag or invent an upward floor normal.
	CHECK_FALSE(wall.sweep_sphere({ -0.14f, 0.0f, 4.6f }, { -0.24f, 0.0f, 4.45f }, 0.6f));

	// Approaching a horizontal ledge's edge reports the triangle's face normal in `normal`
	// (0x49AA20 -> 0x43F510) and the radial vector in `outward` (0x43FF20).
	auto ledge = floor_triangle();
	ledge.corners = { vec3{ 0, 0, 0 }, vec3{ 4, 0, 0 }, vec3{ 0, 4, 0 } };
	const game::world_collision floor({ ledge });
	auto hit = floor.sweep_sphere({ 2, -0.3f, 2 }, { 2, -0.3f, -2 }, 0.5f);
	REQUIRE(hit);
	CHECK(hit->edge);
	CHECK(hit->normal == vec3{ 0, 0, 1 });
	CHECK(hit->outward[0] == doctest::Approx(0.0f));
	CHECK(hit->outward[1] == doctest::Approx(-0.6f));
	CHECK(hit->outward[2] == doctest::Approx(0.8f));
}

TEST_CASE("sphere sweep moving parallel to a face still meets its edge (0x437520 keeps it)")
{
	// A floor at z = 0; a sphere slightly above it slides sideways (no vertical motion) into the
	// floor's edge along y = 0. The move is parallel to the face, so only the edge can stop it;
	// skipping every triangle with dot(move, normal) == 0 let it pass straight through.
	auto ledge = floor_triangle();
	ledge.corners = { vec3{ 0, 0, 0 }, vec3{ 4, 0, 0 }, vec3{ 0, 4, 0 } };
	const game::world_collision floor({ ledge });
	auto hit = floor.sweep_sphere({ 2, -1, 0.3f }, { 2, 1, 0.3f }, 0.5f);
	REQUIRE(hit);
	CHECK(hit->edge);
	CHECK(hit->normal == vec3{ 0, 0, 1 });
	CHECK(hit->fraction == doctest::Approx(0.3f));
}
