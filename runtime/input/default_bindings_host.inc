// Default bindings.ini for this disc, from its manual (CLAUDE.md §0.4). Included by bindings.cpp.
R"BKBINDINGS(# Silent Hill Downpour (host-only build) keyboard and mouse bindings (user 0). Edit and restart the game.
# Each line: Control = input[, input...]. Inputs are SDL key names (W, Space, Left Ctrl,
# Left Shift, Return, Escape, Up, ...) or Mouse Left / Mouse Right / Mouse Middle / Mouse X1 /
# Mouse X2. A control left empty is unbound. A gamepad works at the same time.

A = Space
B = Backspace
Start = Escape
MoveForward = W
MoveBack = S
MoveLeft = A
MoveRight = D
MenuBack = Escape

# Mouse camera. stick: the mouse drives the right stick by its speed, full deflection at
# 1500 / MouseSensitivity counts per second. direct (each count turns the camera by a fixed
# angle) needs this game's camera hook, which is not written yet; until then it acts as stick.
MouseAim = stick
MouseSensitivity = 1.0
InvertY = false

# Gamepads with a gyroscope (DualSense, DualShock 4, Switch Pro, Steam Deck): turning the
# controller moves the camera, GyroSensitivity degrees per degree. InvertY applies too.
GyroAim = on
GyroSensitivity = 1.0
# DualSense adaptive triggers: resistance on both triggers, and a vibrating trigger while the
# game rumbles the controller.
AdaptiveTriggers = on
# The mouse in the game's menus: the row under the cursor is selected, a left click picks it,
# right click goes back, the wheel moves up and down.
MenuMouse = on
# Split Screen with the keyboard and one controller. on: the keyboard is player 1 and the first
# controller is player 2. off: the keyboard and the first controller are both player 1.
KeyboardSeparate = off
# Button prompts in the menus and on screen: auto (the symbols of the gamepad last used:
# PlayStation for a DualShock 4 or DualSense, Xbox for others), xbox or playstation.
ButtonPrompts = auto
)BKBINDINGS"
