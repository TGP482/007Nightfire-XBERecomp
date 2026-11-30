#pragma once
#include <cstddef>
#include <string>

// the F10 settings panel, drawn by DrawUi (GameInfo::ui)
namespace app {

bool MenuOpen();
bool Capturing();  // a key binding waits for a key
bool CapturingPad();  // the binding waits for a controller button
bool BindingHeld();  // a binding waits, or the key or button that ended it is still down
void ToggleMenu();
void ToggleTextureReplacement();  // the bind's: flips and saves the setting
void RefreshCursor();  // Windows asks for the cursor only when the mouse moves
void DrawUi(double fps);  // fps: the host's presents a second, for the game's counter
// the game menus' cursor (HCURSOR): cursor.png or cursor.dds beside the exe sized to the frame, else the system arrow
void* CursorImage();

// the panel's rows, for the game's own pause menu
namespace rows {

enum class Kind { Heading, Value, Bind, PadBind, Level };
struct Row {
    Kind kind;
    int id;  // a value row's setting, a bind row's input action, a pad bind row's controller action, a level's index
    const char* label;
};
const Row* Page(int page, size_t* count);         // 0 the settings, 1 mouse and keyboard, 2 controller, 3 debug
std::string Value(const Row& row, int step = 0);  // what the row shows, stepped first when step is not zero
void Defaults(int page);
void Bind(const Row& row);  // a bind row waits for the next key or controller button, as the panel's does; Escape cancels

}  // namespace rows

}  // namespace app
