# celosia nx

Native Nintendo Switch port of **Shadow of the Colossus** (PS2, NTSC-U), recompiled from the PS2 executable and drawn
with deko3d.

## Thanks to the original Celosia team

celosia nx exists because of the work of the **[Celosia team](https://henrykun55.github.io/celosia/)**. Their
recompilation of Shadow of the Colossus is the base this port is built on, and its name is a tribute to theirs. Thank
you for making this possible.

## The in-game menu

Open it at any time by pressing **− and +** together. Switch tabs with **L** and **R**. The menu is in English,
Spanish, Brazilian Portuguese, French, German and Italian. Settings are saved to the SD card when the menu closes and
kept across restarts.

### Graphics

These options are always visible:

- **Preset**: sets every graphics option at once.
  - *Performance*: PS2 resolution (720p docked) with the extras off. Helps reach 60 FPS.
  - *Balanced*: 540p (900p docked), hard shadows, the sliders at their minimum. For 45 FPS.
  - *Quality*: maximum resolution, the other options at their middle, detail distance 1x. For 30 FPS.
  - *PS3 quality*: everything at its maximum plus the Panda Venom HD textures. For 30 FPS; some scenes may need
    overclocking.
  - *Remaster mode*: everything at its maximum, plus the sophisticated graphics and the Panda Venom HD textures. For
    30 FPS; needs overclocking or dynamic resolution.
  - *PS2 graphics*: the game as it looked on PS2. Original resolution (720p docked) and textures, no extras, a light
    CRT filter and a 4:3 picture.
  - *Custom*: your own settings. Changing any option after picking a preset switches to Custom.
- **Field of view**: from −20 % to +40 %. How much of the world the camera takes in. Wider shows more around Wander
  and costs a little more GPU.
- **Aspect ratio**: *16:9* is the game's widescreen mode. *4:3* is the original picture, with black bars at the sides.
- **Contrast**: from −3 to +3.
  - Positive values give deeper blacks and more contrast in the midtones, without burning the whites.
  - Negative values give a softer picture with lifted blacks.
- **Frame generation (LSFG)**: Lossless Scaling frame generation, using your own copy of `Lossless.dll`. When the game
  falls below the target rate, it doubles the real FPS.
  - *60 FPS (30 x2)*, *90 FPS (45 x2)* or *120 FPS (60 x2)*.
  - 90 and 120 FPS only work if the display is set up for a 90 or 120 Hz output.
- **Frame generation quality**: performance, balanced or quality. Sets the resolution of the motion estimate: higher
  looks better and costs more GPU.
- **Frame generation performance mode**: Lossless Scaling's lighter network. Less GPU, slightly less precise. On by
  default.
- **Advanced graphics**: shows or hides the options below. The presets set them for you.

The frame generation options need the LSFG folder (`/switch/celosia_nx/lsfg`) that the installer prepares.

#### Advanced graphics

- **Frame cap**: 30, 45 or 60 real frames per second. At 45, frames last one, one and two refreshes in turn.
- **Resolution (handheld)**: Original (the PS2's 448 lines), 540p or 720p. Changes at once.
- **Resolution (docked)**: 720p, 900p or 1080p. Above 720p the game is drawn sharper and scaled to the output.
- **Dynamic resolution**: lowers the resolution only while the GPU is above 87 %.
  - The lowest it goes depends on the mode: Quality 80 %, Balanced 70 %, Performance 60 %.
- **Upscaling filter**: how a picture drawn below the output's resolution is enlarged.
  - *Bilinear*, or *Bicubic* for a sharper picture.
  - *FSR 1*: AMD's edge-adaptive upscaling. Cleaner edges, at a little more GPU.
- **Anti-aliasing**: smooths jagged edges.
  - *FXAA* is light.
  - *SMAA* is sharper than FXAA and costs a little more.
  - *MSAA 2x* and *MSAA 4x* cost more GPU, especially at high resolutions.
  - *MSAA 4x + FXAA* and *MSAA 4x + SMAA* combine both.
- **Sharpening**: low, medium or high. Adaptive sharpening of the final picture, without halos.
- **Anisotropic filtering**: 2x to 16x. Sharper ground and walls seen at an angle. Off is as on PS2.
- **Texture detail**: PS2, high or maximum. Sharper textures in the distance (finer mipmaps). May shimmer a little
  more.
- **Detail distance**: 1x, 1.5x, 2x or 3x. Models keep their full detail farther away, and textures a little too. 1x
  is as on PS2. Costs more GPU and CPU.
- **HD textures (Panda Venom)**: loads the Panda Venom pack from `sd:/switch/celosia_nx/textures/pandavenom`. Uses
  more memory. Changes after restarting the game.
- **PS2 effects**: the PS2's own effects, redrawn on the Switch. Sky bloom, motion blur, heat haze, glow, depth of
  field, water reflections and refraction, and the sky and fog.
- **Sophisticated graphics**: effects beyond the PS2. Ambient occlusion, bounced light, screen reflections, soft
  cut-out edges, detailed character shadows, very intense light shafts and less colour banding. Costs GPU: turn it
  on with overclocking or dynamic resolution.
- **Shadows**: *Soft* (as on PS2, costs more GPU), *Hard* or off.
- **Character shadows**: Wander, Agro and the colossi on the ground.
- **Colour grading**:
  - *PS2*: the original colours.
  - *Cinematic*: richer contrast, warm light and softer shadows.
  - *Vivid*: stronger colours.
- **Soft cut-out edges**: smooth edges on leaves, grass, hair and the colossi's fur. Needs MSAA.
- **Anisotropic filtering on foliage**: leaves and branches with gaps also get the anisotropic filtering. Turning it
  off is faster in forests; leaves seen edge-on look a little softer. On by default.
- **Detailed character shadows**: soft shadows that keep the shape of legs, arms and hair. Needs soft shadows.
- **Light shafts**: *PS2*, *Intense* or *Very intense*. The sun's shafts through the trees and the clouds, and the
  shrines' glows.
- **Reduce colour banding**: a very fine dither for smooth gradients in the sky and the fog.
- **CRT filter**: *Light* or *Strong*. Scanlines, a phosphor mask and a slightly curved screen, like an old TV. It
  replaces FXAA and sharpening.
- **Skip empty additive light**: same final colour, saves GPU on glows.

#### Separate effects

With **Menu > Separate effects** on, *PS2 effects* and *Sophisticated graphics* are replaced by one option for each
of their parts:

- **Sky bloom**: the bright glow of the sky and the light.
- **Motion blur**: the blur when the camera turns fast.
- **Heat haze**: the air that ripples, in the heat and under water.
- **Glow**: the soft halo around bright things, such as the sigils and the colossi's eyes.
- **Depth of field**: the far scenery out of focus.
- **Water reflections**: the world mirrored in the water.
- **Water refraction**: what is under the water, seen through it.
- **Sky and fog**: the far scenery fading into the sky (the PS2's fog).
- **Ambient occlusion**: soft shadows in corners and under things. Costs GPU.
- **Bounced light**: light and colour bouncing off nearby surfaces. Costs GPU.
- **Screen reflections**: shiny surfaces reflect what is on screen. Costs GPU.

#### Separate profiles per mode

With **Menu > Separate profiles per mode** on, handheld and docked each keep their own preset and advanced graphics.
The Graphics tab then shows the docked copy of every option after the handheld one. Docking or undocking the console
switches profile at once.

### Cheats

- **Infinite health**: Wander's health stays full.
- **Infinite grip**: the grip gauge never runs out.
- **All items**: every item unlocked and equipped (masks, cloaks, arrows, maps).
- **All items equipped**: every item unlocked and worn at once.
- **Story skip to colossus 15**: with it on, press **R1 + Down** in the game. The story jumps ahead and colossus 15
  becomes the next one; the earlier colossi count as beaten.
- **Story skip to colossus 16**: the same with **R1 + Left**, for colossus 16.
- **Colossi with half health**: each stab on a weak point does twice the damage.
- **Agro x2 speed**: Agro gallops twice as fast.

The cheats are not available while hard mode is on.

### Extras

- **Hard mode**: half health, grip spent 1.16 times faster, 30 % less damage to the colossi, and health refills more
  slowly. Once on, it stays on until you save the game.
- **One hit**: any damage kills Wander.
- **Agro always near**: whistle and Agro appears a few steps from Wander, wherever he was.
- **Mirror mode**: the whole world mirrored left to right, the controls too. The menus and the HUD stay as they are.

### States

Full save states, kept on the SD card.

- **Slot**: picks one of the three slots.
- **Save state**: saves the whole game to the SD. Your memory card saves are not touched.
- **Load state**: returns to the state saved in that slot.

States saved with older builds still load in newer ones.

### Menu

- **Photo mode**: freezes the game without the HUD and gives you a free camera.
  - Left stick moves, right stick looks.
  - A goes up, B goes down.
  - ZR is faster, ZL is slower.
  - L and R tilt the camera.
  - X resets the camera.
  - Y takes a photo, saved to `/switch/celosia_nx/Modo foto`.
  - \+ goes back to the game.
- **Separate effects**: shows each part of the PS2 effects and of the sophisticated graphics as its own option (see
  above).
- **Separate profiles per mode**: one graphics profile for handheld and another for docked (see above).
- **Language**: the menu's language. *Console* follows the Switch's language, or English if it is not one of these.
  English, Spanish, Brazilian Portuguese, French, German or Italian.
- **Game language**: the game's own text and menus, in English, French, German, Spanish or Italian.
  - *Same as the menu* uses the menu's language (English for Portuguese).
  - Each part changes the next time it loads (an area, a menu, a scene). Restart the game to change everything at
    once.
  - Needs the language pack (`/switch/celosia_nx/assets/LANG.PAK`), which the installer builds from your European
    disc (piece IV). Without it the game stays in English.
- **Switch button layout**: swaps A with B and X with Y in the game, so you confirm with A as on the Switch. The menu
  and photo mode keep their own buttons.
- **Invert camera X axis**: moving the right stick left or right turns the camera the other way.
- **Invert camera Y axis**: moving the right stick up or down moves the camera the other way.
- **4-core boost**: moves the helper threads (models, textures, disc, audio, logs, presentation) to the fourth core.
  Only usable if your forwarder was created with 4 cores.
- **Save settings**: writes every setting to the SD now. This also happens whenever the menu closes.

## Installer

**[Open the celosia nx installer](https://lemasterxar5.github.io/celosia-nx/)**

The installer is a web page that prepares everything you need into a single ZIP. It runs entirely in your browser:
nothing is uploaded anywhere.

1. Open the page in **Chrome or Edge** on a computer. Other browsers can't save a file this large straight to disk.
2. Add the pieces you have. Each one is optional and independent:
   - **Game disc**: your Shadow of the Colossus ISO (NTSC-U, SCUS-97472). It is verified and its files are
     extracted.
   - **Frame generation**: your own `Lossless.dll` from Lossless Scaling. The LSFG shaders are prepared for the
     Switch right on the page, with the same tools the port uses.
   - **Panda Venom textures**: the folder of the extracted pack. If it contains the optional PlayStation or Xbox
     button sets, you can choose one.
   - **Language pack**: your European Shadow of the Colossus ISO (SCES-53326). The page takes the game's French,
     Spanish, German and Italian text from it, fits it to the NTSC-U game and adds it to the game's folder
     (`assets/LANG.PAK` and `assets/LANG.SKIP`). It needs the game disc too, and nothing else: the game language is
     then chosen in the Menu tab.
3. Press **Create ZIP** and choose where to save it. The page writes the ZIP to that place; it does not appear as a
   browser download.
4. Extract the ZIP to the root of your microSD. Everything goes into `switch/celosia_nx/`. If the folder already
   exists, accept merging.
5. Launch `celosia_nx.nro` from the homebrew menu through a game (application mode), not from the album.

The port itself (`celosia_nx.nro`) is always included in the ZIP. A ZIP with every piece is about 4.6 GB (3.7 GB
without the language pack).

## Performance

celosia nx never raises the clocks on its own to hide performance problems. The only clock it requests is the GPU's:
384 MHz normally, and 460.8 MHz while frame generation, the Panda Venom textures, the PS3 quality preset or the
remaster mode is on.

The CPU clock is up to you, through your overclocking tool:

| Target | CPU clock |
|---|---|
| 45 FPS | 1224 MHz |
| 60 FPS | at least 1581 MHz |

- **HD textures**: running the RAM at 1600 MHz helps when the Panda Venom textures are on.
- **Frame generation at 90 FPS (45 x2) or 120 FPS (60 x2)**: raise everything to the maximum of Horizon OC's default
  profile.

## Credits

celosia nx is built on these projects. Thank you to all of their authors.

- **[Celosia](https://henrykun55.github.io/celosia/)**: the Shadow of the Colossus recompilation this port is based on.
- **[PS2Recomp](https://github.com/ran-j/PS2Recomp)**: the PS2 static recompiler and runtime.
- **[devkitPro](https://devkitpro.org/)**: the Switch toolchain, [libnx](https://github.com/switchbrew/libnx),
  [deko3d](https://github.com/devkitPro/deko3d) and [uam](https://github.com/devkitPro/uam), the shader compiler.
- **lsfg-deko3d** by **[NaGaa95](https://github.com/NaGaa95)**, from [Cemu-nx](https://github.com/NaGaa95/Cemu-nx): Lossless Scaling frame generation on
  deko3d.
- **[AMD FidelityFX Super Resolution 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR)**: the FSR 1 upscaling
  filter, through the deko3d port in
  [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) by ChanseyIsTheBest, whose
  patched `uam` compiles it.
- **[SMAA](https://github.com/iryoku/smaa)** by Jorge Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro and
  Diego Gutierrez: the SMAA anti-aliasing.
- **[SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross)**: shader translation for the LSFG preparation.
- **[Lossless Scaling](https://store.steampowered.com/app/993090/Lossless_Scaling/)**: the frame generation itself.
  You need your own copy.
- **Panda Venom**: the HD texture pack.
- **[xxHash](https://github.com/Cyan4973/xxHash)**: fast hashing.
- **[Emscripten](https://emscripten.org/)**: runs the LSFG preparation inside the installer page.
- **alexyt2021es**: the design idea for the installer page.
- **Kow Otani**: the Shadow of the Colossus soundtrack on the installer page.

Shadow of the Colossus is a trademark of Sony Interactive Entertainment. celosia nx is an unaffiliated fan project.
You need your own copy of the game.

Made by [lemasterxar5](https://github.com/lemasterxar5). If you have problems with the installation, contact me on
[Discord](https://discord.com/users/1108525615793045564).
