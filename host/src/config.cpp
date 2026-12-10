// The settings menus (RecompFrontend): General, Controls, Graphics (RT64: internal
// resolution, aspect ratio, MSAA, frame rate...), Sound and Mods.

#include <filesystem>
#include <fstream>
#include <variant>
#include <vector>

#include "recompinput/input_types.h"
#include "recompinput/input_mapping.h"
#include "recompinput/recompinput.h"
#include "recompui/config.h"
#include "util/file.h"

#include "mkt.hpp"

namespace {
    void set_control_descriptions() {
        using recompinput::GameInput;
        using recompinput::set_game_input_description;
        const char* stick = "Moves the fighter, and moves through the menus.";
        set_game_input_description(GameInput::Y_AXIS_POS, stick);
        set_game_input_description(GameInput::Y_AXIS_NEG, stick);
        set_game_input_description(GameInput::X_AXIS_NEG, stick);
        set_game_input_description(GameInput::X_AXIS_POS, stick);
        set_game_input_description(GameInput::DPAD_UP, stick);
        set_game_input_description(GameInput::DPAD_DOWN, stick);
        set_game_input_description(GameInput::DPAD_LEFT, stick);
        set_game_input_description(GameInput::DPAD_RIGHT, stick);
        // What each N64 input does in a fight: the game's own default Kontrol Konfigure (options
        // menu), the same for both players (NOTES.md "Controls").
        set_game_input_description(GameInput::B, "High Punch.");
        set_game_input_description(GameInput::A, "Low Punch.");
        set_game_input_description(GameInput::C_UP, "High Kick.");
        set_game_input_description(GameInput::C_RIGHT, "Low Kick.");
        set_game_input_description(GameInput::C_LEFT, "Block.");
        set_game_input_description(GameInput::R, "Block.");
        set_game_input_description(GameInput::C_DOWN, "Run.");
        set_game_input_description(GameInput::L, "Run.");
        set_game_input_description(GameInput::START, "Confirms in menus, joins a fight, pauses.");
    }

    // Default buttons laid out like the arcade panel (HP BL HK / LP RN LK): face buttons punch and
    // kick, shoulders block and run. All can be changed in Controls.
    void set_default_controls() {
        using recompinput::GameInput;
        using recompinput::InputField;
        using recompinput::set_default_mapping_for_controller;
        using recompinput::set_default_mapping_for_keyboard;
        // pad: Y High Punch, X Low Punch, B High Kick, A Low Kick, RB/RT Block, LB/LT Run
        set_default_mapping_for_controller(GameInput::B,       { InputField::controller_digital(SDL_CONTROLLER_BUTTON_Y) });
        set_default_mapping_for_controller(GameInput::A,       { InputField::controller_digital(SDL_CONTROLLER_BUTTON_X) });
        set_default_mapping_for_controller(GameInput::C_UP,    { InputField::controller_digital(SDL_CONTROLLER_BUTTON_B) });
        set_default_mapping_for_controller(GameInput::C_RIGHT, { InputField::controller_digital(SDL_CONTROLLER_BUTTON_A) });
        set_default_mapping_for_controller(GameInput::C_LEFT,  { InputField::controller_digital(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) });
        set_default_mapping_for_controller(GameInput::R,       { InputField::controller_analog(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, true) });
        set_default_mapping_for_controller(GameInput::C_DOWN,  { InputField::controller_digital(SDL_CONTROLLER_BUTTON_LEFTSHOULDER) });
        set_default_mapping_for_controller(GameInput::L,       { InputField::controller_analog(SDL_CONTROLLER_AXIS_TRIGGERLEFT, true) });
        set_default_mapping_for_controller(GameInput::Z,       { InputField::controller_digital(SDL_CONTROLLER_BUTTON_RIGHTSTICK) });

        // keyboard: U/J High/Low Punch, O/L High/Low Kick, I/Space Block, K/Shift Run, arrows or WASD move
        set_default_mapping_for_keyboard(GameInput::B,          { InputField::keyboard(SDL_SCANCODE_U) });
        set_default_mapping_for_keyboard(GameInput::A,          { InputField::keyboard(SDL_SCANCODE_J) });
        set_default_mapping_for_keyboard(GameInput::C_UP,       { InputField::keyboard(SDL_SCANCODE_O) });
        set_default_mapping_for_keyboard(GameInput::C_RIGHT,    { InputField::keyboard(SDL_SCANCODE_L) });
        set_default_mapping_for_keyboard(GameInput::C_LEFT,     { InputField::keyboard(SDL_SCANCODE_I) });
        set_default_mapping_for_keyboard(GameInput::R,          { InputField::keyboard(SDL_SCANCODE_SPACE) });
        set_default_mapping_for_keyboard(GameInput::C_DOWN,     { InputField::keyboard(SDL_SCANCODE_K) });
        set_default_mapping_for_keyboard(GameInput::L,          { InputField::keyboard(SDL_SCANCODE_LSHIFT) });
        set_default_mapping_for_keyboard(GameInput::Z,          { InputField::keyboard(SDL_SCANCODE_Q) });
        set_default_mapping_for_keyboard(GameInput::DPAD_UP,    { InputField::keyboard(SDL_SCANCODE_UP) });
        set_default_mapping_for_keyboard(GameInput::DPAD_DOWN,  { InputField::keyboard(SDL_SCANCODE_DOWN) });
        set_default_mapping_for_keyboard(GameInput::DPAD_LEFT,  { InputField::keyboard(SDL_SCANCODE_LEFT) });
        set_default_mapping_for_keyboard(GameInput::DPAD_RIGHT, { InputField::keyboard(SDL_SCANCODE_RIGHT) });
    }
}

bool mkt::two_player_mode() {
    try {
        auto v = recompui::config::get_general_config().get_option_value("two_players");
        if (const uint32_t* m = std::get_if<uint32_t>(&v)) {
            return *m == 1;
        }
    }
    catch (const std::exception&) {
    }
    return false;
}

void mkt::init_config() {
    set_default_controls();   // before the frontend reads any default mapping
    std::filesystem::path app_folder = recompui::file::get_app_folder_path();
    if (!app_folder.empty()) {
        std::filesystem::create_directories(app_folder);
    }
    recompui::config::GeneralTabOptions general_options{};
    recomp::config::Config& general = recompui::config::create_general_tab(general_options);
    // Off: every pad and the keyboard drive player 1. On: the frontend's multiplayer input,
    // players assigned with Controls > Assign players.
    static const std::vector<recomp::config::ConfigOptionEnumOption> two_player_choices = {
        {0u, "Off", "Off"},
        {1u, "On", "On"},
    };
    general.add_enum_option("two_players", "Two-player mode",
        "Lets a second controller play as player 2 on this PC. After turning it on, open "
        "<recomp-color primary>Controls</recomp-color> and press <recomp-color primary>Assign players</recomp-color>, "
        "then a button on each controller. Until players are assigned, every controller drives player 1.",
        two_player_choices, 0u);
    recompui::config::create_graphics_tab();
    set_control_descriptions();
    recompui::config::create_controls_tab();
    recompui::config::create_sound_tab();
    recompui::config::create_mods_tab();
    recompui::config::finalize();

    // Frame rate: Original, set once per install (RT64's frame interpolation is for 3D scenes;
    // MKT draws 2D sprites in strips).
    std::filesystem::path marker = app_folder / "mkt_framerate_v1";
    std::error_code ec;
    if (!app_folder.empty() && !std::filesystem::exists(marker, ec)) {
        recomp::config::Config& graphics = recompui::config::get_graphics_config();
        graphics.set_option_value(recompui::config::graphics::options::rr_option,
            (uint32_t)ultramodern::renderer::RefreshRate::Original);
        graphics.save_config();
        std::ofstream(marker) << "frame rate set to Original\n";
    }
}
