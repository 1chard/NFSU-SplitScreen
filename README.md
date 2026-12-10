# NFSU Split Screen

NFSU Split Screen adds local split-screen races and modern gamepad support to Need for Speed: Underground 1.4 for PC. Two players use the horizontal layout by default. Three or four players can race in a 2×2 layout in Circuit, Sprint, Drag and Drift. Xbox controllers use Windows.Gaming.Input with XInput as a fallback. DualShock 4, DualSense, and DualSense Edge use native HID over USB or Bluetooth.

## Installation

1. Install [Widescreen Fix](https://github.com/ThirteenAG/WidescreenFixesPack/releases/tag/nfsu) or [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) in the folder containing `Speed.exe`. The tested setup uses Ultimate ASI Loader 9.7.4 as bundled with Widescreen Fix.
2. With the game closed, copy `NFSUSplitScreen.asi` and `NFSUSplitScreen.ini` into the `scripts` folder next to `Speed.exe`. The mod builds the split-screen menu, HUD, and shaders from the original game assets in memory.

Disable XtendedInput while using this mod. To restore the game's original controller enumeration, close the game and remove `scripts/NFSUSplitScreen.asi`.

## Split-screen races

![Two players racing in a Circuit event with one view per player](docs/media/split-screen-circuit.gif)

1. Connect the controllers you want to use.
2. Open **Options → Controller → Controller Setup** to configure each controller's race controls.
3. In the main menu, choose **Split-Screen**, directly below **Quick Race**. Choose **Circuit**, **Sprint**, **Drag** or **Drift** on the next screen.
4. At car selection, the player named on screen presses **Start** (Xbox) or **Options** (PlayStation) on their controller. One player per session can join with the keyboard by pressing **Enter** when prompted. After joining, each player can choose a car and transmission while the next player joins. Then select the track and race options.

Player 1 races in the top half and Player 2 in the bottom half. Each player sees the starting countdown in their own view. The chase camera keeps the car at a scale similar to single-player races. The player who pauses controls the menu until the race resumes or ends.

In **Circuit**, **Sprint**, and **Drag**, the split-screen grid has four spots. Use **Opponents** to add up to two computer drivers with two local players, or one with three local players. With four local players, **Opponents** is fixed at zero. **Opponent Skill** uses the same difficulty levels as Quick Race. The AI uses the leading human driver's progress to adjust its pace.

In single-player **Quick Race**, set **Opponents** in **Mode Options**. Circuit, Sprint, Drag, and Drift allow zero to three opponents and default to three. Lap Knockout allows one to three opponents and runs one lap per opponent.

### Three- and four-player races

![Four players on the starting grid in Sprint](docs/media/four-player-sprint.webp)

1. Open **Split-Screen** and set the player count to **3** or **4** on the race mode screen. The default is **2**.
2. Choose **Circuit**, **Sprint**, **Drag** or **Drift**. Each pair assigns its controllers with **Start** when prompted in the garage.
3. P1 and P2 choose their cars first. P3 then chooses alone in a three-player race. With four players, P3 and P4 choose together. Each pair also selects its transmissions in modes that offer a gearbox choice.
4. After everyone is ready, controllers in positions 3–5 can also navigate the shared track selection and race options.

The top row belongs to P1 and P2. P3 races on the bottom left. The bottom right is used only when P4 joins. Each driver's controls follow the controller used to join. Each driver has a separate camera and HUD. Choose **2** on the race mode screen to return to the horizontal split.

The game mixes engine audio from the extra cars along with P1 and P2. In Drift, each HUD shows that player's score, multiplier and score gap. The garage picks contrasting paint for stock cars selected by P3 and P4. Customized cars keep their paint.

## Gamepads

A DualSense and an Xbox 360 controller can be used together. Both appear as separate tabs in **Controller Setup**.

![The Joypad Configuration menu showing both the DualSense and Xbox 360 tabs](docs/media/dualsense-xbox-360.png)

The mod supports five controller slots and up to four local racers. Use **Options → Controller → Controller Setup** to edit a connected controller. On the tab bar, move right past the last native controller to see the connected controllers in positions 3–5. Select a tab and press the desired button on that controller when prompted. In the garage, pressing Start assigns that controller to a driver for the race and keeps its own bindings. Underground stores the first two controller layouts in the game profile. The mod saves edited layouts for controller slots 3–5 in `NFSUSplitScreen.controllers.ini` alongside the ASI.

When a controller disconnects, controllers after it move up one position in Controller Setup. This can move an extra controller into one of the two native slots. A controller that reconnects goes to the next free position at the end of the list.

On PlayStation controllers, Cross, Circle, Square, and Triangle correspond to A, B, X, and Y. Options maps to Start, and Share or Create maps to Back. The D-pad is exposed as a POV hat, and both sticks retain both axes. The DirectInput adapter exposes a combined Z axis and separate channels for R2/RT and L2/LT. The game profile determines which axes control acceleration and braking.

## Configuration

Race feedback uses Underground's own vibration effects. In solo races it follows the
last controller used. In split-screen, each player's effects go to their own controller. Xbox controllers
use Windows.Gaming.Input or XInput, and native PlayStation controllers receive
motor commands over USB or Bluetooth.

Edit `scripts/NFSUSplitScreen.ini` with the game closed.

Choose a gamepad layout with `DefaultControllerPreset` in `[INPUT]`.

| Value | Layout | How it drives |
| --- | --- | --- |
| `0` | PC Original | Uses Underground's original PC bindings. They vary by device and can feel unintuitive on modern gamepads. |
| `1` | PS2 Type 1 | Accelerate with **Cross (A on Xbox)** and brake with **Square (X on Xbox)**. |
| `2` | Xbox Type 1 | Accelerate with **RT/R2** and brake with **LT/L2**. Shift up with **X/Square**, the left face button, and shift down with **Y/Triangle**, the top face button. **LB** takes the place of White and **RB** takes the place of Black. |
| `3` | PS2 Type 3 (default) | Accelerate with **RT/R2** and brake with **LT/L2**. Shift up with **RB/R1** and down with **LB/L1**. The trigger and bumper layout is closer to modern racing games. |

The game uses these presets when it creates a gamepad mapping or when you
choose **Restore Defaults** on that gamepad's tab. Saved bindings take
precedence, so changing the setting leaves your existing profiles intact.

| Section | Key | Default | Effect |
| --- | --- | --- | --- |
| `[INPUT]` | `Rumble` | `1` | `1` enables Vibration by default for both players in new profiles. `0` uses the game's original default. Both modes respect saved settings and the in-game Vibration toggle. |
| `[INPUT]` | `RumbleStrength` | `100` | Gamepad vibration intensity from `0` (off) to `100` (full strength). |
| `[MAIN]` | `Debug` | `0` | Set to `1` to write startup and input diagnostics to `scripts/NFSUSplitScreen.log`. |
| `[INPUT]` | `NativeDualSense` | `1` | Enables native DualShock 4, DualSense, and DualSense Edge input. Set to `0` to disable native Sony input. |

The mod checks whether `DS4Windows.exe` is running and whether any ViGEm virtual controller is present. When both are detected, the mod suspends native input for all Sony controllers. With DS4Windows set to Xbox 360 output, the mod can read the virtual controller through its Xbox input support.

## Build and test

You need CMake, Git, Visual Studio with the x86 C++ tools, the Windows SDK, and Zig with `zig clang` available. Run these commands from the project root.

```powershell
cmake -S . -B build -A Win32
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
cmake --install build --config Release --prefix build/dist
```

The Release binary is `build/Release/NFSUSplitScreen.asi`. The install command puts the ASI and INI together in `build/dist/scripts`.

CMake fetches pinned revisions of the Underground and Underground 2 split-screen projects. To use local copies, set `FETCHCONTENT_SOURCE_DIR_U1SPLIT` and `FETCHCONTENT_SOURCE_DIR_U2`. To point CMake at a Zig executable, pass `-DNFSU_ZIG=C:/path/to/zig.exe`.

The plugin contains eight binary deltas. Ultimate ASI Loader's virtual file API supplies the reconstructed assets to the game during the session. To regenerate the deltas on Windows, run `python tools/build_deltas.py <game-directory> <u1split-source> src/deltas` and rebuild.

## Compatibility and verification

The reference executable is the 32-bit Underground 1.4 `Speed.exe` (3,178,496 bytes, SHA-256 `c0fad450912952f53809a54690d235aa8b4e25b9f46650693c7cbee1b4c074b7`). The plugin checks the executable header and the import instruction before installing the input adapter. The table uses virtual addresses based at `0x400000`.

| Executable location | Behavior |
| --- | --- |
| `0x405630` and `0x4056A7` | Semantic enumeration selects the keyboard (type `0x13`). The adapter forwards the call to the original DirectInput implementation. |
| `0x418E2A → 0x61DF40 → [0x697024]` | Joystick initialization calls the `DirectInput8Create` import. The adapter wraps the ANSI interface returned by that call. |
| `0x418E56`, `0x418EE0`, and `0x419EDA` | The game enumerates controllers, creates up to two slots, and enumerates again during input updates. |
| `0x419180` and `0x4193B1` | The game sets the range of axes by object ID to −10000 through +10000 and reads 272 bytes of `DIJOYSTATE2`. |

The automated input test uses the Windows DirectInput factory to enumerate both virtual controllers, create a keyboard through the original path, and apply the game's axis range. It checks buttons, POV, steering, pedals, buffered input, disconnects, and controller replacement. It also exercises the native HID decoder with synthetic DualShock 4 and DualSense reports for USB and Bluetooth.

Physical testing covered Xbox 360 and DualSense controllers. It also identified unintended vertical camera movement with the earlier adapter. At Widescreen Fix revision `dd0d6c9`, the analog stick reader interprets a byte offset as an integer index and reads past both joystick states when accessing the second controller. The mod corrects the offset in memory. Widescreen Fix applies the dead zone to both controllers and reads the single-player camera from the first. [Widescreen Fix controller code](https://github.com/ThirteenAG/WidescreenFixesPack/blob/dd0d6c9e52433647315ffee9c5aba6023178dc9a/source/NFSUnderground.WidescreenFix/Controller.ixx#L286-L313)

To run the compatibility regression test for that revision, pass the original Widescreen Fix ASI path to `build/Release/InputTest.exe`. The test checks two-device enumeration, independent single-player camera input, both vertical directions, and return to center with both triggers pressed.

## Credits and licenses

- Nuvsyakoetakoe's Underground split-screen project provides the two-camera implementation, track projection, lighting effects, and menu package transformation. This mod reuses the original game's simultaneous car selection packages. [Underground split-screen source](https://github.com/nuvsyakoetakoe/nfs-underground-splitscreen/tree/4b0a07b1d43353fcaa6fc8efcf264c4e6a2211bc/src)
- Mihaits's Underground 2 split-screen project provides the original virtual device implementation in `XInputDevices.cpp` and the `DualSense.cpp` and `XboxWgi.cpp` modules. [Underground 2 input implementation](https://github.com/mihaits/NFSU2-SplitScreen/blob/efde99898dee6ac65acf0b186f31e71ca7039635/docs/input.md)
- Four-player races follow Mihaits's approach of expanding the local player tables and assigning each extra seat a human driver, car and camera. [Underground 2 player implementation](https://github.com/mihaits/NFSU2-SplitScreen/blob/main/docs/players.md)
- The XtendedInput address map helped locate controller enumeration and polling. [NFSU_Addresses.h](https://github.com/xan1242/NFSU-XtendedInput/blob/0b88532a99a06334e2385a5f251ea502dd9d7555/NFSU_Addresses.h)
- The Underground research dump documents the PC executable and virtual addresses. [nfsu-research-dump](https://github.com/dmitriymolokov/nfsu-research-dump)

The Underground 2 mod and libopus license notices are in [licenses/](licenses/).
