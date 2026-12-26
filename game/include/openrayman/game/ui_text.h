#pragma once
#include <array>
#include <string>
#include <string_view>
#include <openrayman/game/device_glyphs.h>

namespace openrayman::game
{
	// Columns are English, French, German, Spanish, Italian. VM language order differs.
	enum class ui_key { sound, display, game, back, music, effects, fullscreen, display_mode,
		vsync, fps, loading, language, autosave, visual_improvements, cutscene_skip, rumble, rumble_strength, antialiasing, renderer, graphics, button_prompts, hdr, hdr_colours, options, sound_title, display_title, game_title, graphics_title,
		windowed, borderless, exclusive, desktop, on, strict, off, no_save, save_error, display_error,
		yes, no, cancel, exists, load_question, delete_question, save_question, save_abandon_question, abandon_question, quit_question,
		overwrite_question, autosave_question, lum_hint, saving_hint, power_hint, continue_hint, saving,
		name_hint, english_name, french_name, spanish_name, italian_name, german_name, skip_prompt, restart_to_apply, off_in_windows, off_in_system,
		name_title, name_pad_hint, name_letters, name_accents, name_space, name_delete, name_done, continue_game, launcher_play, launcher_folder, launcher_updates, launcher_quit, launcher_choose, launcher_invalid, launcher_start_error, launcher_check, launcher_release, launcher_open_release, needs_vulkan, count };
	using ui_translation = std::array<std::string_view, 5>;
	const std::array<ui_translation, std::size_t(ui_key::count)>& ui_translations();
	std::string ui_text(ui_key key, unsigned language, glyph_device device = glyph_device::keyboard);
	std::string ui_language_name(unsigned language);
}
