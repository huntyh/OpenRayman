// OpenRayman is free software under the GNU General Public License, version 3.
#include <doctest/doctest.h>

#include <openrayman/game/lum_lights.h>
#include <openrayman/game/shot_lights.h>

#include <vector>

using namespace openrayman::game;

TEST_CASE("shot lights: each picture has its own kind of light")
{
	CHECK(shot_kind_of("textures_personnages\\divers\\shoot_white_ad.tga") == shot_kind::white);
	CHECK(shot_kind_of("shoot_silver_ad.tga") == shot_kind::silver);
	CHECK(shot_kind_of("SHOOT_GOLD_AD.TGA") == shot_kind::gold);
	CHECK(shot_kind_of("shoot_mega_ad.tga") == shot_kind::mega);
	CHECK_FALSE(shot_kind_of("lums_corps_ad_mxy.tga"));
	// Stronger shots shine further.
	CHECK(light_of(shot_kind::white).reach < light_of(shot_kind::silver).reach);
	CHECK(light_of(shot_kind::silver).reach < light_of(shot_kind::gold).reach);
	CHECK(light_of(shot_kind::gold).reach < light_of(shot_kind::mega).reach);
}

TEST_CASE("shot lights: never more than the cap, however many shots")
{
	shot_lights lights;
	std::vector<shot_lights::shot> shots;
	for(std::uint32_t i = 0; i < 40; i++)
		shots.push_back({ 100 + i, 1, shot_kind::gold, { float(i), 0, 0 }, 1.0f, false });
	double t = 1;
	CHECK(lights.update(shots, t).size() <= shot_lights::capacity);
	// All gone at once: the flashes are capped too, and end.
	CHECK(lights.update({}, t += 1.0 / 60).size() <= shot_lights::capacity);
	CHECK(lights.update({}, t += 2 * shot_lights::flash_seconds).empty());
}

TEST_CASE("shot lights: a hit flashes, a faded shot doesn't, a charged one is stronger")
{
	const auto one = [](float size, bool charged) { return std::vector<shot_lights::shot>{ { 7, 1, shot_kind::white, { 1, 2, 3 }, size, charged } }; };
	shot_lights lights;
	CHECK(lights.update(one(1.0f, false), 1.0).size() == 1);
	const auto flash = lights.update({}, 1.0 + 1.0 / 60);
	REQUIRE(flash.size() == 1);
	CHECK(flash[0].at[1] == doctest::Approx(2));

	lights.clear();
	lights.update(one(1.0f, false), 1.0);
	lights.update(one(0.05f, false), 1.0 + 1.0 / 60);
	CHECK(lights.update({}, 1.0 + 2.0 / 60).empty());

	shot_lights plain, charged;
	const auto a = plain.update(one(1.0f, false), 1.0), b = charged.update(one(1.0f, true), 1.0);
	REQUIRE(a.size() == 1);
	REQUIRE(b.size() == 1);
	CHECK(b[0].reach > a[0].reach);
	CHECK(b[0].color[0] > a[0].color[0]);
}

TEST_CASE("Lum lights: every halo picture shines in its own colour, other pictures don't")
{
	const auto strongest = [](const char* name) {
		const auto c = lum_glow_of(name);
		REQUIRE(c);
		return std::ranges::max_element(*c) - c->begin();
	};
	for(const char* red : { "lums_corps_rouge_ad_mxy.tga", "gra01r_my_ad.tga", "gra03r_my_ad.tga" })
		CHECK(strongest(red) == 0);
	for(const char* green : { "lums_corpsvert_ad_mxy.tga", "GRA02V_MY_AD.TGA" })
		CHECK(strongest(green) == 1);
	for(const char* blue : { "lums_corps_bleu_ad_mxy.tga", "gra01b_my_ad.tga" })
		CHECK(strongest(blue) == 2);
	const auto yellow = lum_glow_of("textures_personnages\\divers\\gra01j_my_ad.tga"), violet = lum_glow_of("gra01_lum_my_ad.tga"), ring = lum_glow_of("gra01_lumbl_my_ad.tga");
	REQUIRE(yellow);
	REQUIRE(violet);
	CHECK(violet == ring);
	CHECK((*yellow)[2] < 0.3f);
	CHECK((*violet)[1] < 0.5f);
	for(const char* other : { "lums_corps_mxy.tga", "lums_corpsvert_mxy.tga", "lums_aile_adnzw.tga", "lums_anneau_mxy_ad.tga", "tower_my_ad.tga", "shoot_gold_ad.tga" })
		CHECK_FALSE(lum_glow_of(other));
}

TEST_CASE("Lum lights: the nearest few in front of the camera, fading as they change")
{
	const std::array<float, 3> eye{ 0, 0, 0 }, ahead{ 1, 0, 0 };
	std::vector<lum_lights::lum> lums;
	for(std::uint64_t i = 0; i < 30; i++)
		lums.push_back({ i + 1, { 1, 1, 0 }, { 2.0f + float(i) * 0.5f, 0, 0 }, 1.1f });
	lums.push_back({ 99, { 1, 1, 0 }, { -12, 0, 0 }, 1.1f }); // behind
	lum_lights lights;
	auto lit = lights.update(lums, eye, ahead, 1.0);
	REQUIRE(lit.size() == lum_lights::capacity);
	for(const auto& l : lit)
	{
		CHECK(l.at[0] > 0);
		CHECK(l.at[0] < 2.0f + 0.5f * lum_lights::capacity);
	}

	// One comes up: it starts dark and reaches its full light within the fade.
	lights.clear();
	const std::vector<lum_lights::lum> none, one{ lums[0] };
	CHECK(lights.update(none, eye, ahead, 2.0).empty());
	const auto start = lights.update(one, eye, ahead, 2.05);
	const auto full = lights.update(one, eye, ahead, 2.05 + lum_lights::fade_seconds);
	REQUIRE(start.size() == 1);
	REQUIRE(full.size() == 1);
	CHECK(start[0].color[0] < 0.3f * full[0].color[0]);
	CHECK(full[0].color[0] == doctest::Approx(lum_lights::strength));

	// A camera cut shows it at once; far away it gives none.
	lights.clear();
	lights.update(none, { 500, 0, 0 }, ahead, 3.0);
	const auto cut = lights.update(one, eye, ahead, 3.02);
	REQUIRE(cut.size() == 1);
	CHECK(cut[0].color[0] == doctest::Approx(lum_lights::strength));
	CHECK(lights.update(one, { -100, 0, 0 }, ahead, 3.04).empty());
}
