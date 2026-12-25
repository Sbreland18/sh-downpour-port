// Default bindings.ini, from the owner's Xbox 360 control list (docs/controls.md). Which key does what is
// the port's choice; docs/controls.md lists what was checked in the game. Included by bindings.cpp.
R"BKBINDINGS(# Silent Hill: Downpour keyboard and mouse bindings (user 0). Edit and restart the game.
# Each line: Control = input[, input...]. Inputs are SDL key names (W, Space, Left Ctrl,
# Left Shift, Return, Escape, Up, ...) or Mouse Left / Mouse Right / Mouse Middle / Mouse X1 /
# Mouse X2. A control left empty is unbound. A gamepad works at the same time.

# Move, select items, shake off enemies
MoveForward = W
MoveBack = S
MoveLeft = A
MoveRight = D
# Run (held with a direction)
RB = Left Shift
# Look behind you
LB = C
# Flashlight on / off
LeftStickClick = F
# Zoom the camera
RightStickClick = Z

# Attack (hold for a strong attack)
X = Mouse Left
# Block
Y = Space
# Lock on, aim
LeftTrigger = Mouse Right
# Throw item, fire gun, toggle display
RightTrigger = R, Mouse Middle
# Interact, select
A = E, Return
# Cancel, discard item, put away flashlight
B = Q, Backspace

# Item menu; quick heal; holster gun; lighter
DpadUp = Up, 1
DpadRight = Right, 2
DpadLeft = Left, 3
DpadDown = Down, 4
# Pause menu
Start = Escape
# Journal
Back = Tab, J
MenuBack = Escape

# Moving the mouse turns the camera: 90 degrees for 1364 counts at sensitivity 1.
# off: the mouse does nothing during play.
MouseCamera = on
MouseSensitivity = 1.0
InvertY = false

# Run and aim: hold (while the button is down) or toggle (one press starts, the next stops). Running
# also stops when you stand still.
RunMode = hold
AimMode = hold

# DualSense adaptive triggers: resistance on both triggers, and a vibrating trigger while the
# game rumbles the controller.
AdaptiveTriggers = on
# The mouse in the game's menus: the row under the cursor is selected, a left click picks it,
# right click goes back, the wheel moves up and down.
MenuMouse = on
# Button prompts in the menus and on screen: auto (what was used last: PlayStation symbols for a
# DualShock 4 or DualSense, Xbox letters for other gamepads, your keys for the keyboard and mouse),
# xbox, playstation or keyboard.
ButtonPrompts = auto
)BKBINDINGS"
