#pragma once
#include <SDL3/SDL.h>
#include "Engine.h"
#include "InputManager.h"
#include "GravitySystem.h"
#include "GravityCenterDataModule.h"
#include "GravitationalLensDataModule.h"
#include "GameUISet.h"
#include "ResourceId.h"

class Game {
public:
	Game(Engine* engine);
	SDL_AppResult MainInit();
	SDL_AppResult MainIterate();

private:
	Engine* engine = nullptr;

	ObjectManager* objectManager;
	CameraManager* cameraManager;
	InputManager* input;

	EngineContext* ctx;
	std::vector<InputManager::KeyEvent> key_events_scratch;
	std::vector<SDL_Scancode> held_keys_scratch;

	void UpdateKeyboardControls();
	void UpdateUIHover();
	void UpdateCursorText();
	void UpdateHotbar();

	GravitySystem gravity;
	GravityCenterDataModule gravity_center_data;
	GravitationalLensDataModule gravitational_lens_data;
	UIVarId button_state_var;
	UIVarId cursor_x_var;
	UIVarId cursor_y_var;
	UIVarId hint_display_var;
	UIVarId slots_var;
	UIVarId slot_frame_var;
	HotbarState hotbar;
	std::string player_name;

	float width;
	float height;
	float mouse_x = 0;
	float mouse_y = 0;
	bool camera_rotating = false;
};
