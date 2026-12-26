# Phase 8: coverage

What the title's code consists of, and what has a native replacement. The table is written by `python -I tools/coverage_map.py`,
which also writes the list of all functions to `build/coverage.csv` (local). Replacements are listed in `native/coverage.toml`.

<!-- map -->
| Subsystem | Functions by evidence | Inferred | Code, KB | Native, verified |
| :--- | ---: | ---: | ---: | ---: |
| AI and navigation | 2,924 | 1,971 | 1,083 | 131 |
| Animation | 1,648 | 1,611 | 1,038 | 214 |
| PhysX (library) | 717 | 4,041 | 1,013 | 0 |
| Downpour gameplay | 2,273 | 1,551 | 780 | 155 |
| Actors and gameplay framework | 1,699 | 1,002 | 780 | 176 |
| Rendering | 1,669 | 1,258 | 679 | 50 |
| Level scripting (Kismet, Matinee) | 1,472 | 741 | 468 | 209 |
| Engine source files | 219 | 1,146 | 426 | 16 |
| Interface (Scaleform) | 891 | 654 | 386 | 14 |
| World and levels | 524 | 664 | 340 | 41 |
| Particles | 774 | 540 | 306 | 0 |
| Input and control | 772 | 419 | 229 | 48 |
| Online and network | 572 | 411 | 220 | 3 |
| Objects and scripts | 532 | 286 | 185 | 186 |
| Sound | 385 | 275 | 136 | 66 |
| Physics | 260 | 159 | 126 | 9 |
| Camera | 327 | 153 | 125 | 83 |
| Saves | 260 | 193 | 109 | 1 |
| Editor remains | 243 | 88 | 55 | 2 |
| Console kernel calls | 282 | 0 | 4 | 0 |
| Unplaced | 0 | 30,487 | 8,080 | 258 |
| **All** | **18,443** | **47,650** | **16,576** | **1,662** |
<!-- /map -->

"By evidence" comes from the executable itself: the engine's tables of script function names, class registrations with their
method tables, source file names and kernel call stubs. "Inferred" means that all callers, or the neighbours on both sides, belong to one
subsystem. It is a guide for planning, not proof. Grouping of classes into subsystems goes by their names.

"Unplaced" is where the engine's inner code without class names is, with the console's libraries (graphics, sound, C runtime), Scaleform
and FaceFX. The Xbox libraries need no reconstruction: the native game calls the PC runtime instead.

## Verified

| Subsystem | Functions | Test | Result (2026-12-25) |
| :--- | ---: | :--- | :--- |
| Core: memory, text and maths | 17 | `native_parity`, `native_core` | 0 differences; 1 million inputs or more each for Sin, Cos, Exp, Log, Asin, Acos and Atan2, 200,000 to 2 million for the others, all 16,384 sine table entries |
| Script machine (`native/script/machine`, `states`) | 95 | `native_layouts` (`NativeScriptTest`) | See below |
| The engine's script functions (`native/engine`) | 202 | `native_layouts` (`NativeScriptTest`), `native_engine` | See below |
| Collision tree (`native/engine/collision_tree`) | 15 | `native_collision_tree`, `native_layouts` (`NativeScriptTest`) | See below |
| Collisions with meshes (`native/engine/mesh_checks`, `world_checks`) | 42 | `native_mesh_checks`, `native_layouts` (`NativeScriptTest`) | See below |
| Collisions with meshes that have bones (`native/engine/world_checks`, `mesh_checks`) | 5 | `native_mesh_checks`, `native_layouts` (`NativeScriptTest`) | See below |
| Collisions with the ground (`native/engine/mesh_checks`, `world_checks`) | 17 | `native_mesh_checks`, `native_layouts` (`NativeScriptTest`) | See below |
| Moving, touching and pushing (`native/engine/placing`, `actor_moves`, `actor_collision`, `world_checks`) | 45 | `native_moves`, `native_layouts` (`NativeScriptTest`) | See below |
| The object class's script functions (`native/script/object_functions`) | 146 | `native_layouts` (`NativeScriptTest`) | 147 of the 149 written ones called directly with 100 sets of random parameters each, 0 differences. `&&` and `\|\|` only run as part of scripts |

`NativeScriptTest` calls the title's own functions in the original script machine and in the native one, on the objects of a memory file of
the running game (13,233 objects with variables at the main menu, 4,500 of them default objects), with the same random parameters and the
same random seed. It compares the result, the parameters that come back, every variable and the state of every object that either side
changed, and the number of warnings; numbers must agree in every bit. Afterwards it puts the original's memory back. Result: of 5,451
functions, states and classes that tick (the rest are in interfaces or have no object), **4,771 do the same in all 351,396 runs, none differs**, and 680 are not compared
because they need something that is not native yet, mostly engine functions. That is the long run, with 60 parameter sets (600 for engine
functions); `ctest` does a shorter one. Limits: the main menu
has few actors, so many runs take the short way through a function; 52,013 single runs were left out because the native side met something
unwritten. `--list` prints which instructions the runs reached.

In the monastery level: 5,634 functions, 4,908 the same in all 85,507 runs, 726 not compared yet. One of these differed there at first (attaching a door's
map mark to something else); it was corrected and gave the same in 926 further runs.

In the crashed-bus level: 5,616 functions, 4,882 the same in all 69,921 runs, 734 not compared yet.

The engine's own functions (`native/engine/engine_functions.cpp`): the loops over actors, controllers, pawns, touching and attached
actors and components run the statements of a `foreach` themselves, as in the original. Timers, owners, visibility, scale and the way to
the engine's single objects are called directly with random parameters; the loops only run as part of scripts. Not written: a `foreach` on
an object that is not there (the original then runs the loop's own numbers as code). `GetAdditionalFont` is written, but no run had a valid number for it.
In collision and physics (`actor_collision.cpp`, `actor_physics.cpp`) a base with bones ends a run as not written.

Components (`components.cpp`) enter the world, follow their actor and leave: their place, size, lighting channels, shadow parent, the lists
that they stand in, and the collision tree. That is written for cylinders, static meshes and the plain kinds. What the renderer keeps about
them (`SceneInfo`, `LastSubmitTime`, the two `DetachFence`) and the cubes of the tree (`OctreeNodes`) are not compared; whether a component is
in the tree is. Meshes with a box or capsule for a shape, decals, particles and a level's strongest lights (`Dominant...LightComponent`) end a run as not written.

Actors (`actor_moves.cpp`) are put somewhere (`SetLocation`), turned (`SetRotation`), removed (`Destroy`) and made (`Spawn`). A new object
gets its own copies of its template's components, by the rules of the original: which ones it needs, what they are called and which values
come from the class. The comparison of `Spawn` picks classes that scripts can make three times out of four; in 1,212 runs 287 actors with 29
components were made, and the levels' lists of actors are compared too. Not written, and ending a run: levels with walls, and the
classes that do more at these moments (pawns, controllers, emitters, triggers, pickups and others).

An actor on its way (`MoveActor`) stops at what blocks it, touches what does not, and tells both. What stands on it comes along and is turned with
it; if something cannot, all goes back. One that pushes moves others out of its way (`placing.cpp`), and may refuse to be where somebody is. An
actor that is put somewhere looks for a free place close by first: up, down, or towards the free quarters of the place. Sliding follows one or two
walls. The comparison does each of these with random actors near pawns, volumes, triggers and films' movers in three saved moments: 3,300 moves,
places, slides, touches and searches, and none differs. Not written, and ending a run: stepping over something, water
and meshes that break. `NativeMovesTest` has about 80 checks on actors made there. 
Of 143 errors put in on purpose the tests notice 55, and a short comparison (10 to 30 rounds) 37 more. The other 51 are open: some change nothing that shows,
because the same is checked or done again elsewhere, but that was not proven for each.

The ground of a level (Unreal's terrain) is a grid of heights cut into parts, each with a tree of boxes. Lines, moving boxes and boxes at rest go through that
tree and meet the two triangles of each square, except where the ground has a hole. The bus level has ten such parts: 64,000 lines and 64,000 boxes at rest,
47,000 of which meet something, give the same result as the original in every bit, with the material of the layer that counts most at that place. Of 33 errors
put in on purpose the tests notice 18 and the comparison 11 more; the other 4 only leave out shortcuts.

Meshes with bones, such as doors and characters, are met by the few boxes, capsules and hulls that hang on their bones (`Engine.PhysicsAsset`). On the 32
that stand in the bus and monastery levels' trees, 224,000 lines and 224,000 boxes at rest, 340,000 of which meet something, give the original's result in
every bit, with the bone and the material. Of 24 errors put in on purpose the tests notice 16 and the comparison 6 more. Of the other two, one changes a value
that is always worked out again; the other would only show with an unevenly scaled hull, which no test has. Not written, and ending a run: a mesh's own
triangles, cloth, and lines through things that can be smashed.

Solid bodies (`solid_bodies.cpp`) are what PhysX pushes about: each thing that can be met has one, and a character or a door one for some of its bones. The
native code makes them of the same shapes, weight and kind, leads them where the original does, holds them or sets them free, and ends them. The comparison lets the
original's PhysX and the native side do this with every one of the 949 bodies' components in the bus and monastery levels, and then asks both what each body is: place, goal,
whether it moves, is led, is met and by what, and its weight. All nine kinds of change were the same in all 2,359 runs in the bus level and all 3,719 in the monastery (33 more ended at something unwritten). Weights agree to 1 %, except for bodies made of
convex hulls that are no boxes (up to 10 %), because PhysX makes its hulls simpler. How a free body falls, rests and is pushed is worked out by Jolt
(`solid_world.cpp`), so it will look alike but not be the same in every number. `native_solid_bodies` and `native_solid_world` have about 130 checks; of 126 errors put in on
purpose they notice 124; the other two change nothing. The world of bodies does not tick yet. Not written, and ending a run: bones that fall or pull on the animation, springs, cloth.

`DynamicLoadObject` reads nothing from the disc while the game plays: a level's packages are loaded as wholes, and the original only looks for
what is there. The comparison gives it and `FindObject` paths of real objects most of the time (found in 501 of 1,999 and 1,006 of 1,997 runs).
A few sound cues have the name of the wave inside them; which of the two the original finds depends on the order of loading, so that ends a run.

The collision tree (`collision_tree.cpp`) is a cube of the world that is cut into eight as it fills, as in the original. A test without game
data compares it with a plain search of 3,000 boxes in 4,000 rounds of thin lines, thick lines and places, after some boxes left and others
moved. Lines through the world (`world_checks.cpp`: `Trace`, `FastTrace`, `TraceComponent`, `PointCheckComponent`), the size of an actor and
the searches for the ground and for touching actors use it. For the comparison it holds the 72 components of the main menu, and a third of the
places lie near one of them: in 1,000 parameter sets `Trace` met something 154 times, `TraceComponent` 157 times and `PointCheckComponent` 103 times,
with the same place, direction and time in every bit. Besides cylinders they meet meshes without bones and the
shapes of volumes. Skeletons, meshes that break and levels with walls end a run as not written. The number that a search leaves in each component (`Tag`) is not kept.

Meshes (`mesh_checks.cpp`) are met at their triangles, which lie in a tree of boxes, or at a few simple bodies made for them: balls, boxes,
capsules and hulls. Lines have no width or are moving boxes; a box at rest gets the shortest way out. The comparison sends 40 of these at a time
at every mesh of three saved moments, directly at the original's two functions
for it: more than a million lines and boxes, with the same time, place, normal and material in every bit. `Trace` through the whole world, in
400 rounds for each level, never differs either. For that, the native tree of the comparison gets the original's exact arrangement: of two things
at the same time a line keeps the first one it finds and a box the last one, and the order depends on all that has come and gone since the level
began. `NativeMeshChecksTest` has about 60 checks on shapes made there. Of 118 errors put in on purpose the tests and a short comparison notice
all but 22; by reading them, those change no result (they only skip work early, or repeat another check).
In the comparison no blocked `FastTrace` came up.
`native_engine` runs loops, timers, owners, bases, collision switches, lines past a pillar and a component that enters, follows its actor and leaves, and an actor that is made, moved, turned and removed on a small made-up package, so that they are also checked without the game's files.
One class is spelled `BRUSH` in its package and `Brush` in the running game, because the executable names it first; the native name table
starts with the executable's spelling.

States (`native/script/states.cpp`): `GotoState`, `PushState`, `PopState`, labels, the events that go with them, and which events a state
wants. Objects in level packages store their state before their variables (8236BB7C); that is read too. The code of a state is found and its
position compared, but it does not run yet, because the engine's waiting functions are not native.

New objects (`new`, 8233CD90 and 82374580) are matched with the original's in the order they are made, and all their variables compared
except the engine's own pointers. Not written yet: objects that bring others of their own, classes whose settings are per object, local
players (their constructor makes effect chains), and an object that takes the place of another.

`native_machine` checks the machine without game data, on a small package that it makes itself.

The comparison runs the original on the game's own thread with an empty stack. Before, the original took it for an unknown thread, kept a list at
address 8 that no run put back, and could stop in a later one.

What the comparison corrected: a loop over a list of objects passes over empty places and leaves its variable empty; a failed assertion
warns twice; an assignment to a missing object still evaluates its right side; a search for nothing finds the place where it starts; `default.` values come from the object's archetype; a function that the engine
knows as an event does nothing when the object's state does not want it.

## Written, not yet compared with the original functions

| Subsystem | What it does | Checked so far (2026-12-25) |
| :--- | :--- | :--- |
| Package reader (`native/package/`) | Unpacks the title's `.xxx` packages and reads their names, imports, exports and object data | Opens all 1,293 packages (7.0 GB unpacked, 42 s). `tools/check_packages.py`: same bytes and tables as `tools/upk.py`, which has its own decoder, on all 1,293. `native_package`: 200,000 damaged packages survived, every shortened one refused |
| Script code reader (`native/script/`) | Turns the bytecode of functions, states, classes and structures into a tree of instructions | `NativePackageList --scripts`: all 12,590 blocks (8,065 not empty, 153,191 instructions) end exactly on both stored sizes, and every jump lands on an instruction. `native_package`: 200,000 damaged functions survived. Whether each instruction *means* what its name says is only shown by running it |
| Classes and variables (`native/script/definitions`, `script_program`) | Reads what the scripts declare, and works out the size of each type and the place of each variable | All 50,902 definitions read to their last byte; the member lists of all 10,224 owners end. `native_layouts` compares with the running original: all 12,144 types and 35,422 variables of the 17 script packages have the same size, alignment, offset and bit. 89 types exist only in the executable and are not compared |
| Objects (`native/script/objects`) | Makes script objects in ordinary host memory and fills them from the packages: a copy of the template, then the stored values | `native_layouts` also loads the default objects of all classes in those packages, with the objects inside them, and compares with the running original: 4,477 objects, 64,247 values that are not zero, no difference. The 4,899 values of settings variables are the same too. Apart from that: 67 values of `CollisionType`, `BlockRigidBody` and one `ProviderClass` that the original changes after loading (its code for that is not native yet); variables marked native, which only engine code uses. 100 of the original's default objects come from elsewhere and are not compared. Objects in levels: every object of the title's 1,293 packages loads; see Start of a level |
| Tick of an actor (`native/engine/actor_tick`, `RunStateCode` in `native/script/states`) | What a tick does to an actor: its Tick event, the code of its state with sleeping, waiting for an animation and for a landing, its timers, the end of its life, leaving the world, and the extra steps of things on the map, trigger volumes and emitters | `NativeScriptTest --only tick` and `--only state` with the memory of the crashed-bus level: the original's tick and the native one run from the same moment, 1 to 27 times, half of the runs with three timers set and a quarter with a life of half a second. 33 of the 46 classes with actors there are the same in 787 runs, none is different. 10 of the 15 states with code that apply are the same (0 to 5 ticks more), none is different; in 34 more there is no code or no object. `native_machine` and `native_engine` need no game data. Not written: pawns, controllers, the game's own rules, doors, action points in use, things that break, water, decals, pools of emitters, footsteps; movement by physics; waiting for `MoveTo` and turning |
| Event graphs (`native/engine/sequences`, `sequence_steps`) | What a tick does to the graphs of a level: events happen, impulses go from step to step, some of them later, values go between variables and steps, steps call functions in their targets, and graphs inside each other. Written steps: delays, gates, switches, comparisons, setting numbers and flags, switching over, events by name, finishing a graph, camera fades, sounds, loading and showing parts of the world, weather | `NativeScriptTest --only sequence` with the memory of the crashed-bus level: every kind of step there gets an impulse in the original and in the native code from the same moment, and so do the steps that follow from it. 89 of 173 entries are the same in 5,368 runs (2,359 of them films), none is different; 1,254 runs were left out because they met something unwritten. With the graphs' script functions the level gives 66,875 runs, none different. `native_sequences` needs no game data; what only that test covers is listed in `native/coverage.toml`. Not written: speech, the making of actors itself, orders to enemies, effects on the picture, saving, tips, doors, weapons and inventory, music |
| Input layers and sets of commands (`native/engine/input_sets`) | Which keys do what: layers switched on and off by whom, sets of commands on a pile, sets that build on another, and the keys that follow | `NativeScriptTest --only OurInputController` with random layers and sets: 6,460 runs are the same, none is different, 142 were left out, nearly all for a missing function of the force feedback. `native_input_sets` needs no game data; what only that test covers is listed in `native/coverage.toml`. Not written: letting go of held keys, layers with rules at work, and the input itself |
| Films (`native/engine/films`) | The game's cutscene films: finding their data and actors, starting, stepping, pausing, turning round, jumping, looping and ending, for one player or all; tracks that move an actor along curves, change a number, place, colour or switch of an actor or its components, show and hide it, and set off events; camera cuts with the game's own camera, fades, colour scale and slow motion; sounds (`native/engine/sounds`); animations (`native/engine/animations`): which sequence plays from where, in which slot, and the sounds that it sets off; for the poses see below | Each film of the crashed-bus level in six settings, with every input, six steps long with the physics of the actors after each step, a second input in between: 2,359 of 2,520 runs are the same, none is different, and 161 were left out. Few of them play a sound, and none halts one; that has only tests without game data. `native_films` needs no game data; what only that test covers is listed in `native/coverage.toml`. Of animations the runs reach those that loop; those that play once, slots and the slow change from one sequence to the next have only tests without game data. Not written: films that show the new poses (nothing puts a whole mesh in its pose yet), particles and the other kinds of tracks, looking at something, movement through quaternions, groups of enemies, actors that want to know of a changed value, moving solid bodies |
| Poses of meshes with bones (`native/engine/poses`, `animation_keys`, `animation_poses`, `aims`) | Which bones a mesh needs and in which order, its resting pose, the places and turns that an animation stores, what the nodes of an animation tree make of them (one animation, mixtures, additions, parts of the body, stages, speed, turning, walking to a side, looking and aiming), how an animation moves its actor, and putting the bones together from parent to child | `NativeScriptTest --only pose` with the memory of the crashed-bus level: 4,296 poses of nodes and whole meshes are the same, none is different, and 30 were left out; stored animations at 80,352 moments, all the same. Many of the runs of nodes that look and aim have settings and animations made up by the test, because the level has none ready at that moment. The console's vector unit turns numbers below 1.2e-38 into zero and the native code keeps them, so values there may differ by less than 1e-36; nothing else is let through. `native_poses` needs no game data, and notices 80 of 81 deliberate errors; the other changes nothing. Not written: reaching for things (inverse kinematics), mirrors, slots, some of the nodes for fights and doors, aiming with a held weapon to the other side, and the pose of a mesh as a whole with its physics and faces |
| Start of an animation tree (`native/engine/animation_trees`, `animation_stages`) | What happens when a mesh gets its tree: which nodes it has and in which order they work, who their parents are, which bones the branches of the body take, first animations and random choices, the states of the stages of the body with their first animations, controls that take hold of a bone or let go, the left hand on a weapon and the look | `NativeScriptTest --only start` with the memory of the crashed-bus level: 7,116 starts of nodes and whole trees with random settings are the same, none is different and none was left out. `native_animation_trees` needs no game data, and notices 94 of 95 deliberate errors; the other changes nothing yet. Not written: some of the nodes for mixtures, slots and mirrors, animations of cameras, and the beginnings of the states that no tree of the level starts in |
| Copies of animation trees (`native/engine/tree_copies`, `ik_skeletons`) | A mesh gets a tree of its own: a copy of the tree that its template names, with all nodes, controls and the states of its stages, in place of the one it had, and then the start of that tree. Also the start of the node that puts hands and feet on objects: its bones find theirs in the mesh, and its tasks remember where they are | `NativeScriptTest --only copy` with the memory of the crashed-bus level: copies of all 12 trees and 296 meshes that get a tree or none are the same, none is different; 24 were left out because of states, controls and places on other meshes that are not written yet. New objects are compared one by one with those of the original. `native_animation_trees` notices 86 of 89 deliberate errors; the others change nothing or only the last digit of a sum. Not written: trees that change the shape of a mesh, aiming by profiles, animations of cameras, and tasks that turn a bone or limits for bones, which no level read so far has |
| Meshes with bones in the world (`native/engine/bone_meshes`) | A mesh with bones enters the world: its level of detail, its tree, which bones of another mesh lead it, and its first pose. Its whole pose at a moment: from its tree or as it was built, put together from the root outwards. What hangs on its bones, or on what hangs there, enters, follows and leaves with it; actors that stand on its bones are carried. The two kinds of the title, which characters and weapons use, enter and move too. Scripts hang things on bones and sockets and take them off | `NativeScriptTest --only attach` with the memory of the crashed-bus level: every mesh with bones leaves, enters, is posed, renewed and moved in 20 situations each, most of them made up (hidden, other levels of detail, a rider and an object on a random bone, another mesh that leads): 3,815 comparisons are the same, none is different; 685 were left out. Deliberate errors: of the first 69 the comparison notices 58; the test `native_bone_meshes` and the comparison together all of 98 but 5 that change nothing. Not written: solid bodies, faces, shapes that animations change, cloth, animations that move their actor, how high a person's mesh is, how fast sockets move, three states that place their person |
| Orders, speech and sounds from event graphs and scripts (`native/engine/ai_orders`, `speech`, `sound_functions`) | A step of an event graph orders a character to do something and waits until it is done, called off or has failed. Lines are found by name in the language tables, spoken for as long as they last, and everything else gets quieter for thoughts. Scripts play, stop, fade and change sounds; who hears one, and how far it is heard | `NativeScriptTest` with the memory of the crashed-bus level: the steps SetEnemy, SetHumanAbilities, SetPatrolPoints and PlaySpeech (46 runs, none left out), 17 functions of the sound component, `PlaySound` and its like in 600 runs: none differs. `native_orders` notices all 131 deliberate errors. Not written: orders for scripted input and for looking at something, sounds heard at a place, other players' ears |
| Sound modes (`native/engine/sound_modes`) | Which of the modes counts, how loud and high each class of sounds becomes, with those above it and with what the mode changes, when that is reached, the equaliser's aims, and the sway of the other world | The 6 script functions in 803 runs and the step SetSoundMode, with all tables of the sound device compared: none differs. `native_orders` notices 66 of 67 deliberate errors; the other one leaves out a shortcut for a name that no line has. Not written: the passage from one mode to the next in every frame |
| More steps of event graphs (`native/engine/value_steps`, `level_steps`, `material_values`, `entities`) | Steps that work with a graph's own values: arithmetic, vectors, comparisons, switches, lists of objects, values that change over time, where things are and how fast. Steps that change something in the game: health around a place, frights, what people carry and show, who is in a room, music, values of materials, things in a level that are on or off, what friends see of the player | `NativeScriptTest --only loose` with the memory of the crashed-bus level: every kind of step gets random values, variables and impulses, runs, and goes on four times, outside of any level's graph. 190 functions in 4,896 runs, with the kinds written before: none differs; 5,844 runs end at something that is not written, most of them at the kinds that are missing. The scripts' functions for materials, things that are on or off, the fog and the noted sounds: 2,462 runs, none differs. `native_steps` and `native_orders` notice all 125 deliberate errors. The comparison corrected three steps from before: one that hides a part of the world leaves a flag alone, a sound from several places counts a player twice, and the step for input sets answers at an output. Not written: lamps that people carry, radios, the effects of places for actions, how hard the settings say that the game is |
| The player's camera (`native/engine/player_camera`) | Its ways to look at the player and how one fades into the next, limits, zoom and variants for the Otherworld, distance, width and tilt that a level asks for, paths that it follows at a distance or from point to point, films for a camera, and shaking | `NativeScriptTest --only Camera`: 178 of 199 functions in 20,855 runs are the same, none different, 21 not written. The step `SeqAct_PlayerCamera`: 5,907 of 6,000 runs, none different, with every kind of path laid out around the player at random. `native_player_camera`. Not written: views of a struggle past meshes with a simple shape, solid bodies, the camera's work of each frame |
| Teleporting (`native/engine/teleport`) | An event graph puts actors somewhere else at once: to a place, to a mark or beside it, turned with their speed, onto the ground, with what stands on them and what is in a volume. The camera and the mesh go along, and the volumes at the feet and head are told | The step `SeqAct_SHTeleport`: 340 of 600 runs in two levels, none different, the rest left out. `native_teleport`. A better comparison (see the next line) found that the original puts an actor at the place even if something is in the way, and that it stays on what it stood on. Not written: solid bodies, people in the middle of an action |
| People and the scene around them (`native/engine/scene_steps`) | Whether the player looks at something: with the camera, another camera of the level, their body, or the lamp; how near, how straight, zoomed or not, and for how long. Steps that hide people and stop their minds, choose what a place for actions offers, know keywords, wait for texts, and clear up memory | Seven kinds of steps, 200 or more runs each in two levels, none different. Before, the comparison could not see which exit a step takes; now every exit leads back to the step with a delay of its own. That also showed that a delayed step that is asked for again counts as asked by its graph. `native_scenes` and the comparison notice every one of 78 deliberate errors. No saved moment has a lamp that shines, so that part is only in `native_scenes` |
| Marks on the player's map (`native/engine/map_marks`) | The marks of things, tasks, people and what can break enter the list of the map with their place, picture, colour and turn, get back what was known of them, and leave it or stay if they are saved | `NativeScriptTest --only marks`: every mark of two levels leaves and enters with random settings; 1,317 runs are the same, none different, 51 left out for the difficulty. `native_scenes` and the comparison notice all 37 deliberate errors, but not that the picture of a task was taken from the wrong one of the two difficulties: only the map's update with random difficulties showed that, and it is corrected. Not written: marks that get a number of their own, the difficulty from the player's settings. |
| Doors (`native/engine/doors`) | Whether the player could do something with a door, from which side it opens and closes, trying, locking, looking through it bit by bit with its creak, latch and fall, how a movement begins, saving and loading, what scripts do with it, and its mark on the map | `NativeScriptTest --only SHGame.Door`: 19 functions in 21,050 runs in two levels, none different. The step `SeqAct_Door`: 120 runs, and 1,317 of 1,368 marks, none different. `native_doors` and the comparison together notice 90 of 91 deliberate errors; the last one changes nothing. A slip of the original is kept: a door that was just given its tree finds no list to move it with. In each frame a door that nobody is at closes after a while, and one that somebody looks through squeaks as fast as it moves: 4,800 runs of up to 6 frames, none different. Not written: beginning to use it |
| Cameras of a level (`native/engine/static_cameras`) | A script shows another camera, or ties the player's to a thing and plays films with it. Several wait in a line; each enters, shows for a time, leaves, and says so at its exits. The player's person can fade away meanwhile | The step `SeqAct_StaticCamera`: 1,121 of 1,200 runs in two levels, none different, the rest left out. `native_player_camera` and the comparison notice all 86 deliberate errors. Not written: cameras that take the player's controls, and those with their own effects on the picture |
| Lights, and the light around actors (`native/core/light_waves`, `native/engine/light_environments`) | Lamps, torches, suns and skies enter the world's lists, move and leave; what each reaches, and how strong it is at a point. A light environment gathers the light around an actor that moves, from lights that never change, from those that may, and from the light stored in a level, looks from several points whether something is in the way, and makes a few simple lights of it: one for the strongest, one for the rest, one for the shadow. As time passes it looks again now and then, and turns slowly to what it found | `NativeScriptTest --only lights`: every light and light environment of the main menu and two levels, with random settings, places and times: 2,037 runs, none different, none left out, all numbers alike. `native_light_environments`. This test and the comparison notice 47 of 49 deliberate errors; the other two change nothing. Not written: the strongest lights of a level, which none of the three saved moments has in use, and lights that only shine inside volumes. |
| A frame of the world (`native/engine/frame`) | Actors have their turns in five groups: before, while and after the solid bodies move, after what moved is renewed, and effects. Each in its own time, with its components, which may wait for a later group; actors that are made meanwhile come last; whose time was stopped leaves the lists at the end. Of the components: the light around actors, and sounds whose pitch or loudness slides | `NativeScriptTest --only frame`: whole frames with one actor or up to 31 at once, with random groups, times and components, and also who waits for which group: 13,975 runs in the main menu and two levels, none different; 2,265 left out, because an actor or component in them is not written. `native_engine`. This test and the comparison notice all 23 deliberate errors. Not written: the turns of meshes with bones, particles and water, a world in which only the players move, and the parts of a frame between the groups as one whole (event graphs, solid bodies, the players' view, loading) |
| Classes with work of their own in each frame (`native/engine/actor_tick`, `native/engine/doors`) | Doors (above), things to smash that break after their last step, things that only show in ultraviolet light and tell a level's script when they were lit for long enough, and places at doors, where paths are closed while the door is | `NativeScriptTest --only turns`: 9,920 runs of up to 6 frames in two levels, in random states, none different, none left out. The comparison notices all 44 deliberate errors in these and in what squeaks at a door. Not written: the player and characters, rain, pools of particles, decals, footsteps |
| The game's own turn in each frame (`native/engine/game_turn`, `native/engine/weather`) | The game's clocks, the lists of what a person may use, what lies around and waits for ground below it, things that glow because they can be used, where characters can be hit, action points that wait until the player goes forward, the wind, how far things have dissolved, and where the camera looks, which materials know | `NativeScriptTest --only turns`: 6,650 runs in three levels, in random states, none different. Of 4,080 of the game's own turn 1,398 were left out, most of them because the player's map was due, which is written since (next row). The comparison notices 62 of 65 deliberate errors, and `native_turns`, 68 checks on small packages made here, the other three. Not written: something to pick up that appears, sounds of what falls and of what somebody does, rain on the screen, lightning, a camera below the water |
| Bringing the player's map up to date (`native/engine/map_marks`) | Five times a second, or when something changed: where each mark is and in which area, the smallest around it; which marks each area shows, depending on what the player found, on hidden owners, on tasks and on which of the two worlds it is; and in which area the player is, for the diary | `NativeScriptTest --only "turns:the turns of the game"`: 2,739 runs of up to 6 frames in three levels with random areas, marks and places, none different, and 46,639 marks in areas compared; 261 left out for other reasons. One mark in one run is in an area that the original loses it from. `--only "turns:the areas"`: of 600,000 random places in the areas of two levels, 599,977 give the same; the other 23 are inside, and the original misses them. The native check asks the faces of the brush instead of coming closer step by step, which is meant to stay so. `native_map`, 47 checks on small packages made here, and the comparison together notice all 50 deliberate errors. Not written: a map that the player gets by going there |
| How characters think, what all share (`native/engine/thinking`) | Once in each frame, the brain that all characters share: behaviours that begin, go on and end, at the same time or one after the other; what an agent stands for and whether it is still there; which areas concern somebody and where they will soon be; who may attack next, drawn by weight and waiting time; requests that are answered; and which searches for a way go on | `NativeScriptTest --only "turns:how characters think"`: 2,661 runs in three levels with random requests, agents, areas and behaviours, none different; 339 left out, because they need what is not written yet or because the original reads behind an empty list. The comparison notices 95 of 107 deliberate errors, and `native_thinking`, 85 checks on small packages made here, nine of the other twelve. The last three change nothing: they are checks that an earlier one makes needless. Not written: commands and actions, characters' own behaviours, how those around an enemy share the room, characters that appear on their own, whether an attack goes on |
| Start of a level (`native/engine/level_start`) | What the engine does to a level's objects between reading them and the first tick: what each class does after loading (actors, components with a shape, collections of meshes, event graphs), own components in place of the template's, the event graphs of streamed levels inside those around them, variables that stand for others, events that their actors know | `tools/check_levels.py` against the original's memory in the crashed-bus level, 64 s in: 44 packages, 23,654 objects, 1,975,793 values the same, 2,661 different, 49 objects not in memory. All links of all event graphs are the same. What differs is what play has changed since (580 times only that an actor's script has begun), what the renderer keeps or drops (textures, light maps, chunks, films, terrain), decals (hit vectors, tiny differences) and references to streamed levels. The start runs over all 1,293 packages without a failure. `native_level_start` and `native_settings` need no game data. Not written: films that already run, which meshes take no light because of their materials (only the renderer knows), where the lights of a collection are when their class keeps that the other way round, events that begin with the level, their first scripts |
| Settings files (`native/package/settings_files`, `native/script/value_text`, `settings_functions`) | Reads the title's `.ini` files (all in `Coalesced_<language>.bin`), sets the variables of the default objects from them, and saves an object's settings back into them, in memory as the original does | Reading: see Objects. Saving: `SaveConfig` and `StaticSaveConfig` on an object of every class with settings, 646 runs, leave the same settings and the same default objects as the original. `native_package`: 100,000 damaged files survived, every shortened one refused. Not written: objects with a section of their own, components, interfaces and delegates as text, and the language files |

The first comparison failed in `upk.py`: its decoder expected a padding byte that the console's encoder leaves out after an uncompressed
block of odd size. The C++ decoder already allowed for that.

How the original places variables, as its own code and memory show (`UStruct::Link`, sub_8231AE78): a type starts where its parent ends;
neighbouring Bools share a word from the highest bit down, but each Bool parameter of a function has a word of its own; `Vector4`, `Plane`,
`Quat`, `Matrix` and `SHVector` are aligned to 16 bytes, everything else to at least 4; and the four bytes of `Color` run backwards.

`--save-memory FILE` makes the reference build write its memory when its time is up; `tools/live_objects.py` finds the engine's objects in
such a file (64,410 at the front end). These files hold game data and stay in `build/`.

Nothing native is used by the running game yet, so every subsystem still depends on the recompiled code.

## Scale

1,662 of 66,093 functions are done. The phase asks for the whole game, including Unreal Engine 3's script machine and renderer, PhysX and
Scaleform. PhysX and Scaleform are third-party libraries whose sources are not available to this project; how to replace them is
open. PhysX is replaced by Jolt Physics 5.7.0 (MIT), which Spencer approved.

## Order

1. Core: lists, text, names, files and archives, maths.
2. Objects: classes, properties, loading of objects, then the script machine (its 79 kinds of instruction are decoded; the original's
   handlers are known by address for each script function it calls). Most of Downpour's own gameplay is script inside the
   game's packages, so a native script machine carries it without rewriting each script.
3. World, actors, collision and physics; animation; AI; level scripting.
4. Renderer straight onto the RHI, sound, interface, input, saves.

Repeatable play: the comparison runs the original and the native code from the same moment of a level (see [phase8-baseline.md](phase8-baseline.md)).
