# Migrating

The log of **breaking changes**, what changed between versions, and the action to take.

The firmware ships **no migration code**, with one temporary exception: it moves each preset's pad out of the preset's file (see the pads entry), since a pad lost is a show rearranged by hand.
Its persistence layer is robust by default: an absent key keeps the control's default, a stale value clamps to the new bounds, and an unknown key is ignored.
That absorbs almost all schema drift, and the rare change a robust reader *cannot* absorb is **documented here instead of migrated**.

**The File Manager's Backup (⤓) / Restore (⟲) carries config across these breaks.**
[src/ui/migrate.js](https://github.com/MoonModules/MoonLight/blob/main/src/ui/migrate.js) is the **authoritative, dated log of every machine-mappable break**: renames, controls moved onto a child module, and older preset files converted to documents.
Restore applies it in the browser and reports what did not carry over, as [Backup and restore](backup-and-restore.md) shows.
The entries below therefore describe only what a map cannot express: behavior changes, semantics to re-check, and erase-flash moves.
It works even on a freshly erased device: join its `MM-XXXX` access point, whose UI opens by itself as a sign-in screen or at `http://4.3.2.1`, restore there, and take the offered restart.
The bundle carries the WiFi credentials, so the device comes back on your network.
For a device still on old firmware (no Backup button yet), the [installer page](https://moonmodules.org/MoonLight/install/) offers the same backup as a bookmarklet.

**From v9.0.0, an upgrade goes one major release at a time.** A device or a backup reaches vX.0.0 from v(X-1).0.0, so a device on v7 or older updates to v8.0.0 before it moves on to v9, and a backup from v7 or older is restored on v8.0.0 first.
v8.1.0 drops the network settings move and the config file conversion; v9.0.0 drops the migrate.js entries older than v8.0.0; v10.0.0 drops the pad move, which a v8 file reaching v9 still needs.

**Read this when upgrading a device that already holds persisted state.** Entries are newest first. Each says what changed and what to do; most need nothing at all, because the lost value re-populates on next use.

**Action legend**, how much work an entry costs you:

| Action | Meaning |
|---|---|
| *none* | Self-heals. The value re-populates on next use, or the default is correct. |
| *re-set a control* | One value resets to its default; set it again in the UI if you had changed it. |
| *re-add a module* | The module vanishes from the tree on boot; add it again and re-enter its controls. |
| *update a file* | An on-device file must be edited or replaced. |
| *install over USB* | The update cannot come over the air: one install from the installer page with a cable, after which updates over the air work again. |
| *erase flash* | A full flash erase is required (the heaviest, a full reconfigure follows). |

---

## v8.1.0

### A light's current counts every LED of the light

**Action: *re-set a control* on a strip with a white LED and a budget: set `lightCurrent` to one light with all its LEDs at full, 80 mA for an SK6812 RGBW. An RGB strip stays as it is.**

`lightCurrent` is every LED of one light at full, and the driver counts the most of them one color lights: all three on an RGB strip, three of four on RGBW with `whiteMode` None, all four with Min, and two of four with Accurate, rising toward three for a white warmer than 2,700 K.
The budget priced a light at `lightCurrent` whatever it showed. With a white LED that held for one white mode at one temperature: in Accurate a full white lights the white LED alone at 6,500 K and nearly two LEDs at 3,000 K, and a yellow lights two.
A strip with a white LED left at the default 42 mA gets a higher brightness ceiling in None and Accurate than it had, so set its `lightCurrent` before trusting the budget.

### A preset whose module name is taken still applies

**Action: *none*.**

A look that adds a module under a name another module holds, such as an effect saved as `Picture-2` on a device whose Picture service has that name now, applies, and the module takes the next free name. It was refused with `that name is used elsewhere in the tree`. The same holds for a gallery look and for any document whose container carries `"$patch": "replace"`; a merge keeps the refusal.

### Rainbow is Gradient on the diagonal

**Action: *re-add a module*: add a Gradient where a Rainbow ran, or restore a backup through the File Manager, which brings it back that way. Set the Effects card's `tempo` to 8 times Rainbow's `speed`, 255 at most.**

Gradient spreads the palette across the picture, and its `xRepeat` and `yRepeat` at 1 run it on the diagonal, as Rainbow did; `zRepeat` at 0 gives a cube the same picture in every layer, and `minRGB` at 0 keeps a palette's dark entries. A restored Rainbow comes back with those four.
Its `speed` goes: a turn took Rainbow one beat of its `speed`, and takes Gradient 8 beats of the Effects card's `tempo`, so Rainbow's 20 is a tempo of 160, and a `speed` above 31 turns slower at the tempo's top of 255.
The colors travel the other way, and a panel shows the palette twice from corner to corner where Rainbow showed it once.
On a wall of devices Gradient spreads one palette across the whole wall, where each device drew its own Rainbow.

### DemoReel is a playlist's tag item

**Action: *re-add a module*. A saved DemoReel effect is gone from its layer: add a playlist item with the tag `all effects`.**

The playlist plays every effect in turn, each alone on one layer at its defaults for the item's seconds, with the playlist's transitions, its shuffle and its device group, where DemoReel ran them inside one effect on one device. The name it drew over the effect and the palette it picked per effect go with it: the playlist shows what plays, and the palette is the Drivers card's.

### A script function returns its value on every path

**Action: *update a file*: a script of your own whose `int`, `string`, `RGB` or `Coord3D` function can reach its closing brace gets a `return` there.**

The compiler refuses such a script with `this function must return a value on every path`, shown on its card. It compiled before, and the path with no `return` answered with whatever the call before it left: on a `light()` the previous light's color. Every script in the library returns on every path.

### A v6.0.0 device updates through v8.0.0

**Action: *none* on a device on v7.0.0 or later. A device on v6.0.0 installs v8.0.0 first, then this release, or is backed up before the update and restored after it.**

Every conversion of an older config has one home, the browser: a backup restored through the File Manager is converted to this release, whatever release saved it.
The firmware reads each config file as the state document it is, so the two steps v7.0.0 and v8.0.0 ran at their first boot are gone: reading v6.0.0's flat files, and moving its network settings onto the Ethernet and WiFi cards.
A device updated straight from v6.0.0 to this release starts from its defaults and opens its access point.

### A pin's warning and Art-Net read by their one name

**Action: *update a file*: a script that matches a pin row's `severity` on `warn`, or the stream protocol on the name `ArtNet`, uses `warning` and `Art-Net`.**

A row of the Pins card names its severity as a module's status does, `warning` or `error`. Network Send and Network Receive list their protocols as Art-Net, E1.31 and DDP, the names a status line and a network flow show. A saved protocol is stored by its place in the list and stays as it was.

### A playlist steps its whole group, and an item may play a tag

**Action: *none*. Update the members of a group in one go, and play a playlist on one of them.**

A playlist's step reaches the device's groups as the look it is, with the transition drawn on the device playing it, and stays unsaved on every member. One member plays a playlist for its group, where each member ran its own before. A saved effects preset applied on one member comes in on the others by the same transition. The look message carries that transition, so a member on an older build and a newer one refuse each other's looks until both are updated; their shared controls keep working.

A playlist item names a preset or a `tag`. With a tag it steps through every effect carrying it, each alone on one layer at its defaults for the item's seconds; `all effects` plays every effect. A playlist holds up to 255 items, where it held 64, and its memory follows the items it holds.

### A device group shares every effect control

**Action: *none*.**

The members of a device group follow a change to any number, switch or choice an effects preset may set: an effect's, a modifier's or a layer's control, and the Effects and Drivers cards' own, such as the tempo, the density, the brightness and the palette. A text stays on its device, and an expert control tunes one board and stays on it. A change counts wherever it is made, on a card, a desk, the API or a script, and at its full width, so a color or a temperature travels whole. Before, only a value a Control slot drove was shared, and only as far as its byte reached. A change that WiFi drops is sent again within 60 ms.

### Noise follows the tempo and the density, and counts its scale across the picture

**Action: *re-set a control*: set Noise's `scale`, and the `tempo` and `density` on the Effects card.**

Noise is a reference effect: a wall of devices shows one field, and it runs alike on a single light, a strip, a panel and a cube. `scale` counts the blobs across the picture's longest side, where it counted the lights a blob spans, so one setting looks alike on every size and a saved value reads differently: 4, the default, shows four blobs, and fewer on a strip too short to give each blob two lights. `bpm` retires: the Effects card's `tempo` moves the field, one blob a beat, and 0 holds it still. The card's `density` is the share of the lights lit: 100% lights every light, as before, and lower leaves islands with soft edges, 10% a tenth of the lights. The lights lit run through the whole palette, from its first color at an island's edge to its last at the core, where the middle of the palette showed most.

### One tempo and one density for every effect

**Action: *re-set a control*: set `tempo` and `density` on the Effects card.**

The effects have one `tempo`, in beats a minute, and one `density`, the share of its lights an effect lights, in percent. They are on the Effects card alone, as the palette is on the Drivers card, and are the device's own state, so a preset leaves them as they are and they stay when the effect changes. Twinkle, Lissajous, Gradient and Noise follow them, each saying what a beat moves: Twinkle a twinkle in 2 beats, Lissajous a lap in 4, Gradient a turn of the palette in 8, Noise a blob in 1. A saved Twinkle `bpm` or `density` and a saved Lissajous `length` or `speed` retire: set the two on the Effects card, where Twinkle's `density` of 128 is 50%.

Encoders 2 and 3 drive the two wherever those slots are unassigned, on a device that saved its Control card before as well. A slot with a default returns to it when cleared: fader 1, switch 1 and encoders 1 to 3 can be pointed elsewhere, and an empty one drives its default.

### Solid is one color, and Gradient spreads the palette

**Action: *re-set a control*: pick Solid's `color` and its `colorMode` again, and add a Gradient where Solid spread the palette.**

One `color` control replaces `red`, `green` and `blue`, so a saved Solid starts on the default color. `white` and `brightness` retire: a driver's `whiteMode` sets the white LED from the color, and the layer's `opacity` dims it. The mode list reads Color and Palette avg, where `minRGB` filters the average. `whiteness` blends either toward a white of `temperature`: 0 shows the color and 255 the white alone, which replaces the White mode of the development builds. A look saved in that mode loads as Palette avg: pick Color and set `whiteness` to 255.

The former Palette, Palette rows and Palette cols modes are the Gradient effect, with `randomColors` and `minRGB` on its card. `xRepeat`, `yRepeat` and `zRepeat` say how often the palette repeats across each axis: all three start at 1, the palette on the diagonal, `yRepeat` 1 with the other two at 0 is the former Palette rows, `xRepeat` 1 with `yRepeat` at 0 Palette cols, and `zRepeat` runs through the depth. The Effects card's `tempo` turns the palette through the lights, 0 holding it still, and on a wall of devices the palette spreads across the whole wall.

### Two white LEDs share a color by its warmth

**Action: *re-set a control*: set `whiteMode` to Min on a driver that should keep the brighter, paler look; set `whiteTemperature` and `warmWhiteTemperature` where the LEDs differ from 6,500 K and 2,700 K.**

`whiteMode` starts on Accurate, where it started on Min: the white LED takes its part off red, green and blue, so a color stays as the effect drew it. That part is taken from the light each LED emits, after brightness and the curve, so on the CIE and gamma curves a light with a white LED shows a color as a light with red, green and blue alone shows it. A driver still on the default changes with it. A driver holds the color temperature of each white LED its fixture profile carries. A profile with a cold and a warm white, RGBCCT among them, lit both alike; now a cold white goes to the cold LED, a warm white to the warm one and a color between them to both. A profile with only a warm white takes its part out of red, green and blue under Accurate, as a cold white does. An RGBW strip at 6,500 K splits a color between its LEDs as it did. One already on Accurate shows what it showed on the linear curve, and on the CIE and gamma curves a mixed color shifts, since its white part is now taken after the curve: check the colors of a tuned show.

### LavaLamp is Metaballs' lava mode

**Action: *re-add a module*: add a Metaballs with `mode` lava where a LavaLamp ran, or restore a backup through the File Manager, which brings it back that way.**

Metaballs draws the lamp: `mode` lava runs up to three blobs on the lamp's slow rising orbits and reads the field as the palette index. `bpm`, `radius` and `intensity` carry over; the lamp's own values are `bpm` 8, `radius` 36 and `intensity` 200. Metaballs' gain is `intensity` + 1 of 256 where the lamp's was `intensity` of 256, one step, below what the eye sees.

### Random and StarSky are Twinkle

**Action: *re-add a module*: add a Twinkle where a Random or a StarSky ran, or restore a backup through the File Manager, which brings each back as a Twinkle in its mode.**

Twinkle merges both: `mode` random is Random's look, and twinklefox with `floor` 40 is StarSky's. Random's `fade` and StarSky's `star_fill_ratio`, `usePalette` and `speed` retire; set the Effects card's `density` and `tempo` instead. A night sky is twinklefox, a low `tempo`, `density` near 4%, `floor` near 40, the Starlight palette on the Drivers card, and a Rotate modifier. Twinkle is the effect a fresh device starts with, in `mode` colortwinkles, the first of the list; random is the last. A `mode` is saved as its place in the list, so a saved Twinkle shows another curve now: pick its `mode` again.

### The Rubik's cube solves order 3 by the beginner's method

**Action: *none*: a cube of another order turns at random.**

With `randomTurning` off, a 3 x 3 x 3 cube scrambles and then solves itself by the beginner's method, layer by layer. A cube of order 1, 2 or 4 to 8 turns at random, where it played its scramble backwards before.

### Lissajous runs a comet along its curve

**Action: *re-set a control*: set the Effects card's `density` and Lissajous's `xFrequency`.**

The Effects card's `density` replaces `fadeRate`: it sets how much of the curve is lit behind the head, from a dot to the whole figure, and the Effects card's `tempo` replaces `speed`. `xFrequency` runs 1 to 8 beside the new `yFrequency` and `zFrequency`, so a saved value above 8 clamps to 8, the old default of 64 among them: every saved Lissajous holds its `xFrequency`.

### The live palettes number one higher

**Action: *update a file*: a script that picks a live palette by number adds one.**

The Starlight palette joins the built-in palettes, which number before the live ones, so live palette 66 is 67. A palette saved on a card is stored by its name and stays as it was.

### A new playlist shuffles and draws its transitions

**Action: *none*: a saved playlist keeps the shuffle and the transitions it was saved with.**

A new playlist plays its items in a fresh order each pass, and a new item comes in by a transition drawn at random each time. Turn `shuffle` off for a fixed order, and pick an item's transition to fix its style.

### The FSEQ Player plays one file

**Action: *re-set a control*: pick the file in the FSEQ Player's `file` control. A show of several files becomes a playlist: save a look per file and give each item a duration of 0, which plays it until its file ends or fails to read, so a broken file is skipped.**

The FSEQ Player's own playlist, `shuffle`, `loopMode`, `crossfade` and the previous and next buttons are gone; the Playlist module sequences looks, FSEQ shows among them, with its own order, shuffle, repeat and transitions. The player keeps `file`, saved as its path, and `loop`, on by default; off, the file stops dark at its end. A saved player plays the first file by name until one is picked.

### HUB75 uses the same blanking controls on every output

**Action: *re-set a control*.**

Pi 5 PIO drops `latchBlank`. The driver ignores the old key. If you used it, start with that many clocks in `blankBefore` and 0 in `blankAfter`. Retune on the panel because the encoder now scales every bit plane. Both controls default to 0 and accept 0–16, and a change applies on the next frame.

Check the driver's status after upgrading. The current budget now counts [blanked duty](hardware/hub75-panels.md#power), including the Pi outputs' lit time even at 0/0. A current-limited panel may run brighter.

### A preset's pad lives in the Control module's file

**Action: *none*.**

A preset file holds the document alone; which pad holds which preset, by name, and the preset each container applied last are the Control module's own, in `/.config/ControlModule.json`. The first scan after the update moves the `"$slot"` each file names there and rewrites the file to hold the document alone, and puts each preset left off the grid, its file naming no pad or one another holds, on a free one, as the older build did at every scan. A preset copied in from the File Manager arrives on no pad the same way; the gallery puts its own on the first free pad. An older build reads each pad from the preset's own file, which now holds the document alone, so going back to an older build takes a backup made before the update to bring the layout back.

### The container runs as an ordinary user

**Action: *update a file* on a Docker volume made before this release: give it to the new user once, `docker run --rm -v moonlight-data:/data busybox chown -R 65534:65534 /data` (the volume's name as `docker volume ls` shows it). A new volume is ready as it is.**

The image runs MoonLight as `nobody`, uid 65534, rather than root, so the machine's D-Bus, mounted for mDNS, sees an unprivileged caller with an account on the machine, which the system bus requires. A volume made by an older image belongs to root, and the program then keeps its config in memory alone: the log reads `FilesystemModule: cannot use /data/MoonLight/.config, persistence disabled`.

### A custom C++ effect draws at positions in its picture

**Action: *update a file*, for out-of-tree C++ effects that call `Canvas::local()`.**

A `draw::` call that takes a position takes one in the effect's picture, and the canvas maps it to this device's lights, so `Canvas::local()` retires: pass the position itself where `cv.local(p)` went. On a device alone the picture is its own grid, and a position means what it did. A call that takes a light's index, such as `draw::get(cv, i)`, counts this device's lights as before.

## v8.0.0

### A 4 MB ESP32-S3 on v7.0.0 updates MoonBase before the app

**Action: install MoonBase from the Firmware card's MoonBase tab, then the app from its App tab**, on a board running `esp32s3-zero`.

v7.0.0's MoonBase compares the flash mode built into an app with its own and refuses an app built for quad I/O flash, which every ESP32-S3 app is: the install stops at "the download failed (0x1508)" and leaves the board in MoonBase with no app. MoonBase from this release installs the app in whichever mode it was built. On the MoonBase tab, pick `latest` and install, then install the app as usual. A board already in MoonBase with no app takes it as a file on MoonBase's own page: download `moonlight-esp32s3-qspi-lite-v<version>.bin` from the release and upload it there.

### A light or audio stream reaches only receivers on this device's networks

**Action: *re-set a control* only where a receiver sits behind a router: a routed lighting network, a VPN peer, or MoonLight in a container on a bridge network. Turn on the Network card's `routedReceivers` (expert).**

Network Send and Audio sync in unicast skip a receiver outside the network of every interface the device holds, its station, cable or own access point, and the card names it: "192.168.1.156 not on this network: skipped". A receiver behind the gateway is almost always a stale address, such as a laptop carried from its bench to another network, which otherwise floods that network's uplink. OSC feedback and discovery still go anywhere.

### A driver saves its fixture profile only by name

**Action: *re-set a control* only on a device updated over the air straight from a build before 2026-10-05: pick each driver's `fixture` again. A Backup from such a build restores the profiles by name.**

A driver saves its fixture profile's name in `fixture`, and reads only that. Restore maps an older backup's hidden `fixtureRef`, the name saved beside a row number, onto `fixture`, the name winning over the row ([migrate.js](https://github.com/MoonModules/MoonLight/blob/main/src/ui/migrate.js)).

### A panel card shows the layout's picture, each light at its position

**Action: *re-set a control* only where a Panels layout's wiring was set to suit a card and its panels now show out of order: set the chain order in LEDVision instead.**

The Panel Card driver draws each light where the layout puts it, as the HDMI and stream drivers do, so a layout's `position` and `rotate` reach the card as they show in the preview. A Panels layout's wiring order sets how the lights are numbered and leaves the card's picture as it is ([panel cards](hardware/panel-cards.md#4-describe-the-wall)).

### A screen, a video stream, a HUB75 panel and a panel card send their fixture profile as set

**Action: *re-set a control*, on an HDMI, DSI, NDI, HLS, RTSP, HUB75 or Panel Card driver whose `fixture` is not the output's own order: set RGB, or the panel's order.**

A pixel output takes each light's first three channels as its profile lays them out, the way a strip driver sends every channel. A 3-channel profile goes out in its own order, so a BGR panel shows true colors on BGR, and a screen on GRB shows green as red. A wider profile gives its first three channels, a white-first one its white, red and green. Each of these drivers starts on RGB.

### A screen and a video stream start on the linear curve

**Action: *re-set a control*, on an HDMI, DSI, NDI, HLS or RTSP driver added before this release: set `curve` to linear.**

A screen applies its own gamma, so an LED curve on top darkens every mid-tone a second time: a value of 128 shows at about 47 under CIE 1931. A new screen or stream driver starts linear, as a network output does; a saved one keeps its curve.

### Every LED driver on a board keeps its lights within a current budget, 2 A by default

**Action: *re-set a control*. On a driver whose lights at full white pass 2 A, brightness stops rising at the level 2 A carries, and one past the floor lights only its first lights, until `maxCurrent` is set to its supply's rating, or to 0 for no limit.**

Each LED driver's card carries `maxCurrent` (mA, the supply's rating less the board's own draw; a device model sets it for a board sold with its supply) and, in expert mode, `lightCurrent` (one light at full white: 42 mA, a WS2812's measured draw; 24 mA on HUB75 and panel cards, a panel pixel's measured peak; a card saved on a 7.1.0 development build keeps the value it saved). The driver pays the lights' idle draw first, about 1 mA each, and the brightness that fills what is left is the ceiling: below it the slider acts as with no budget, which is brighter than before where the old budget scaled every level, above it brightness holds, and the status names that level. Network outputs and panel cards start at 0, no budget, since their receivers and panels take their own supply; setting `maxCurrent` budgets them too. At 0 the limit is off, with no work per frame, and the card shows `maxCurrent` alone: `lightCurrent` appears once a budget is set. Below a tenth of full white it lights the first lights in wire order, as many as the budget carries, and its status names the count; a budget at or below the lights' idle draw shows an error: the idle draw alone passes it, so fewer lights on the output or a supply rated for their idle draw ends it. A HUB75 panel counts one row in its scan for the duty its drive lights, and a panel card the scan of the layout's panels. Screens, streams, Hue, PWM lights and DMX heads carry no budget, a head being a fixture profile with motion or a dimmer channel, whose own supply is sized for every channel at full.

### The preview's positions travel in chunks, as real 16-bit coordinates

**Action: *none*. A browser tab opened before the update draws no preview until it is reloaded.**

The `0x03` message carries one chunk of a list, asked by `[0x52][list:u8][offset:u32]`: list 0 the lights' real positions as 16-bit x, y and z, list 1 their driver indexes. Its 24-byte header adds an `identity` flag, the list, the chunk's offset and the list's total. An identity-mapped layer sends no positions, since they follow from the extents. A frame at stride s colors the first lights of the position list. A layout wider than 255 keeps every column, at full and at coarse detail. A reader of `/wsp` other than the UI reads the wire format in [PreviewDriver.h](../../src/light/drivers/PreviewDriver.h), and posts its `[0x51]` request again on each new epoch, which is otherwise served at 1/8.

### A password reaches the page as a fixed mask

**Action: *none*.**

The state carries a stored password as `"********"` whatever its length, and `""` when none is stored, so the page and an API client see whether one is set while its content stays on the device. The page shows the mask as the field's placeholder and keeps the field empty until you type; the hold-to-peek eye shows what you typed. A password of exactly eight asterisks reads as the mask, so the device keeps the one it holds. A browser on the device's access point sees the mask like any other, so the password fields of browsers at home stay as they are while it is connected.

### HUB75 runs its fastest drive by default, up to 8-bit on LCD_CAM

**Action: *none*.**

The `minRefresh` dial picks the drive, and its default, the top, takes the fastest one: a narrow row or an 8-bit panel runs faster and brighter with no setting changed (a 16x32 panel at 6-bit goes from 6,313 Hz at 32% duty to 11,160 Hz at 54%), and a 64x64 panel at 6-bit keeps its drive. `bitDepth` reaches 8 on LCD_CAM; Parlio clamps a saved 8 to 6. The status line adds the refresh and the lit duty, so a script matching the old text reads the new one.

### The WiFi card says why a join failed in new words

**Action: *none*.**

"incorrect password" reads "check the password, security and signal", "network not found" adds "(2.4 GHz only)", and "no answer: weak signal, or lower the TX power" is new. The log and MoonBase's access point page use the same words.

### Serpentine and `rotateP` count passes from where the data enters

**Action: *re-set a control*, on a Panel or Panels wall entered at the far side of an even count: at the bottom (`Y++` or `Y++P` off) with an even number of rows, or under `wiringOrder` YX at the right (`X++` or `X++P` off) with an even number of columns.**

The first pass runs the way its increment says and stays upright; passes were counted from the top-left corner instead. On such a wall, flip the increment along the passes (`X++`, or `Y++` under YX, and its `P` twin) to keep a serpentine, and with `rotateP` also flip the panel's own `X++` and `Y++`, which turns every panel back 180 degrees. Every other wall keeps its order.

### Custom C++ layouts override `defineLayoutControls()` instead of `defineControls()`

**Action: *update a file*, for out-of-tree C++ layouts.**

`LayoutBase::defineControls()` is now `final` so every layout automatically appends its shared placement controls (`positionX`, `positionY`, `positionZ`, `rotate`, `mirror`) after its own controls. Custom C++ subclasses rename their `defineControls()` override to `defineLayoutControls()`. Saved configs carry over with no change. A MoonLive layout script that declares a control under one of those five names is refused with a status naming them: rename the script's control.

### A note's and a hit's glow count milliseconds

**Action: *re-set a control*: `decay` on a Keyboard, Strings, Sheet Music or Drum Kit you tuned.**

`decay` counted tens of milliseconds and now counts milliseconds, with its unit shown after the field: 50 to 1,000 ms on the note effects (default 1,000) and 50 to 2,000 ms on Drum Kit (default 300). A saved value reads ten times shorter, so a tuned glow wants setting again.

### `/api/system` names the unit of its byte fields

**Action: *update a reader* of `/api/system` that reads its memory fields.**

The byte fields carry their unit in their names, as `tickTimeUs` already did: `freeHeap`, `freeInternal`, `maxBlock`, `maxExec`, `allocated` and `allocPeak` are `freeHeapBytes`, `freeInternalBytes`, `maxBlockBytes`, `maxExecBytes`, `allocatedBytes` and `allocPeakBytes`. A reader that serves older firmware too reads the new name first and falls back to the old one.

### A control's unit is drawn after its field, out of its name

**Action: *re-set a control* you had changed among these, or bring the config back through Backup and Restore, which moves each value to its new name; a config holding both a control's old and new name keeps the new one's value.**

Nine controls carried their unit in their name and now carry it as the control's `unit`, which the UI draws after the field: `debounceMs` is `debounce` (Button), `staleMs` is `stale` (Picture), `t0hNs`, `t1hNs` and `periodNs` are `t0h`, `t1h` and `period` (RMT LEDs), `pwmLsbNs` is `pwmLsb` (HUB75 on a Pi 3/4), `ringPadUs` is `ringPad` (Parallel LEDs), and `lowHz` and `highHz` are `low` and `high` (Freq Matrix). A script, the REST API or an OSC address setting one by its old name is refused as an unknown control: use the new name. The read-only `tickTimeUs` (System) is `tickTime` and `peakHz` (Audio) is `peakFrequency`, each showing its unit in its value; a reader of `/api/state` takes the new names.

### HUB75 derives panel size and chain length from the layout

**Action: *re-set a control*, on a Raspberry Pi wall with more than one ribbon (`lanes`), or a folded-scan panel (`scan`).**

`rows`, `cols` and `panelsPerLane` left `Hub75Driver`: the layout now owns panel dimensions and chain order through `nextPanel()` (called automatically by `Panel` and `Panels`, and available to MoonLive layouts). On Raspberry Pi, `lanes` (1 to 3, hidden on ESP32) sets how many parallel ribbons divide the layout's panels. `scanRate` was renamed to `scan` and defaults to `auto` (half the panel's rows, or a quarter under Pi GPIO `Stripe`), with `1/4`, `1/8`, `1/16` and `1/32` overrides for folded-scan panels. Restoring a backup preserves its explicit scan rate.

### MoonBase reads behind until it is updated

**Action: update MoonBase once, from the device card's offer.**

The app now saves the board's facts, its chip revision, flash and PSRAM, for MoonBase to answer, so a device card offers every firmware the board fits rather than only the one it ran. That raises the app's contract with MoonBase, and every device reads "MoonBase behind" until its MoonBase is updated; the update button on its card clears it. The app runs as before meanwhile.

### The Tasks card is MoonShine's System tasks band

**Action: *none*; a saved Tasks card is ignored.**

MoonShine shows each task with its core, state, priority, least free stack, CPU time and what it holds, grouped per core with the task each core runs, so the System menu has no Tasks card. A script that read the card's `tasks` list reads MoonShine's `pipeline` rows of type `task`, whose `stackFree` was the card's `stack`.

### A snaking Cube carries its row snake across the planes

**Action: *update a file*, for a cube with an odd row count whose strip jumps back between planes.**

A Cube layout that snakes its two inner axes runs one continuous strip: with an odd number of rows, each plane starts where the previous one ended, as a plane turned 180 degrees wires, where the first row of every second plane ran the other way. An even row count wires as before, and so does a cube whose middle axis runs straight, every plane starting at the same corner. A cube wired with a jump between planes is described as a MoonLive layout, which places each light where it is.

### Text draws with the 4x6 face and `.wbf` files

**Action: *re-set a control*, on a Text effect whose font was 6x8. *re-add a module*, where a layout used Scrolling Text.**

Text keeps the 4x6 face in the firmware. The 6x8 face, the WLED faces and any PixelFonts face are `.wbf` files in `/fonts`, and the font menu lists that folder. A saved font index of 1 used to name 6x8, and it now names the first file in the folder, so set the font again. The clock tokens (`#HH:#MM` and the rest), the scale, the vertical shift, the trail, the reverse and the gradient are controls on Text. A one-color palette sets the letter color. The layer's opacity sets how bright the letters are.

### A HUB75 driver's fixture profile sets the panel's color order

**Action: *re-set a control*, on a HUB75 driver whose `fixture` is not RGB.**

The HUB75 driver puts a 3-channel profile's colors on the panel's lines in the profile's order, as the LED strip drivers do, so a BGR panel shows true colors on the BGR profile, where every 3-channel profile showed as RGB. A new driver starts on RGB; one saved on another 3-channel profile now shows that order, so set it to RGB, or to the panel's own order ([HUB75 panels](hardware/hub75-panels.md#settings-the-panel-cannot-tell-you)).

### Beat Sweep draws in the palette alone

**Action: *none*; a saved `bands` value is ignored.**

Beat Sweep's bar and fade take the palette's colors across the whole layout, where a `bands` control drew the audio bands behind them. The audio bands stay on Audio Spectrum, on a layer of its own.

### Audio sync is the MoonModules format, its header `MM`

**Action: *update as usual*, every board that sends or receives audio sync in the same round.**

MoonLight's own audio-sync format is now the MoonModules format, shared with troyhacks' WLED and proposed to WLED-MM, and its packets start with `MM` where they started with `ML`. A board on the previous firmware ignores the new packets and the other way round, so a sender and its receivers update together; WLED's format, which WLED and WLED-MM devices read, is unchanged. The Audio card's `syncFormat` choice is named `MoMo`, short for MoonModules, and a saved choice keeps its place ([audio sync format](audio-sync.md#the-moonmodules-format)).

### `audioBeat()` fires on the beat
**Action: *none*, or re-check a script that should flash on every drum: it now reads `audioOnset(0)`, `audioOnset(1)` and `audioOnset(2)`, the kick, the mids and the treble.**

MoonLive's `audioBeat()` is true on the tick a beat starts, from the beat a sender states over the MoonModules format or the simulated song's, where it was true on every frame a drum was heard. While no beat runs it still answers the drum, so a board with only its own microphone behaves as before. `audioBpm()`, `audioBeatPhase()` and `audioBeatInBar()` are new ([MoonLive's builtins](../moonmodules/light/moonlive.md)).

### A host's device model is a catalog name

**Action: *re-set a control*, on each host that should link to its device card.**

A host seeds its `deviceModel` with the catalog's generic name for its system: `Generic macOS`, `Generic Windows`, `Generic Android`, `Generic Linux`, or `Docker container` in a container, where it said `macos-arm64` or `linux-x64`. The System card shows the name as a link to its [device model](device-models.md). A saved `deviceModel` is kept, so an existing host keeps its old string until you apply a device model on the map or the System card; a Raspberry Pi picks `Raspberry Pi 5` or `Raspberry Pi 4` there.

### The firmwares take the names the silicon decides

**Action: *update as usual*; the device finds its image under the old name.**

A firmware exists per thing the silicon forces, and the release names its images `moonlight-<firmware>-v<version>.bin` ([firmware variants](hardware/firmware-variants.md)). A device from before these names updates as before: it asks for `firmware-<its name>-v<version>.bin`, which every release carries as the firmware that serves it now, and runs under the new name from then on. An Ethernet-only P4 then sets one control, as [the P4 entry below](#an-ethernet-only-p4-board-switches-its-radio-off) says.

| Old name | New name |
|---|---|
| `esp32` (4 MB) | `esp32-lite` |
| `esp32-16mb`, `esp32-pico` | `esp32` |
| `esp32-eth` | `esp32-ethonly` |
| `esp32-wrover` | `esp32-rev1-lite` |
| `esp32s3-zero` | `esp32s3-qspi-lite` |
| `esp32s3-n8r2` | `esp32s3-qspi` |
| `esp32s3-n8r8`, `esp32s3-n16r8` | `esp32s3-opi` |
| `esp32s3-n32r16` | `esp32s3-opi-oflash` |
| `esp32p4rev1-eth`, `esp32p4rev1-eth-wifi` | `esp32p4rev1` |
| `esp32p4rev3-eth`, `esp32p4rev3-eth-wifi` | `esp32p4rev3` |

A board keeps its partition table through updates. The MoonBase layout of its flash size, with a larger filesystem on most boards, comes with a cable install or over the air, and both start the board on an empty filesystem where the new table moves it, as it does from every two-slot table: back up the files on the device's page first and restore them after. By cable, the installer says so above its Install button; over the air, upload the migration image as an update, which carries the networks across, then install the app through MoonBase ([build system](build-system.md#moonbase-and-the-partition-layout)). A script that downloads release images by name reads either prefix.

### An Ethernet-only P4 board switches its radio off

**Action: *re-set a control*, on a P4 board with no ESP32-C6 (Olimex ESP32-P4-PC, Waveshare ESP32-P4-ETH).**

Both P4 builds carry the C6's WiFi, so a board with no C6 turns `radio` off on its WiFi card: no station and no access point to fall back to. A device model sets it at install; a P4 updated over the air from `esp32p4rev1-eth` or `esp32p4rev3-eth` sets it once by hand. The C6's driver sets GPIO 14 to 19 up at every start, and an LED driver routes its pin to itself when it claims it, which is how an LED output there keeps working; the Olimex ESP32-P4-PC runs this image on Ethernet at 26 fps.

### The devices keep one fleet clock, on UDP 65511

**Action: allow UDP 65511 and the multicast group 239.255.77.80 where a firewall sits between devices.**

Every MoonLight device keeps a fleet clock, asking the lowest device that runs it for its time on UDP port 65511 and saying it runs the clock to 239.255.77.80 every sixteen seconds. Effects animate on it, so the same effect on two devices shows the same moment; when a device first syncs, its animations jump once to the fleet's time. An animation's phase is the fleet time times its rate, so each step of a speed control moves the picture to where the new rate puts it. A group's status names the device it follows (`clock: MM-C3, ±4.7 ms`). Only devices on this release or later run it, and only they are asked.

### MoonBase matches the app by handoff version

**Action: *none*, or install MoonBase once.**

The app reports MoonBase behind only when it speaks another handoff version, the number of the contract between the two images, rather than whenever their versions differ. A MoonBase installed before this release carries no handoff version, so the warning and the map's ⬆ stay until the MoonBase from this release or a later one is installed from the Firmware card's MoonBase tab; after that, a new release leaves it quiet unless the contract changed.

### A `receivers` field takes a device group's name, and holds up to 32

**Action: *none*.**

The `receivers` of OSC, audio sync and Network Send take a device group's name beside addresses and names, reaching each member at its current address. Each holds up to 32 receivers, where OSC and audio sync held 8; a group past the bound has the rest left out, and the card says how many. A name equal to a group's now reaches the group rather than a host of that name.

### A device group's members share their controls and looks

**Action: *remove* an OscService set up only to keep group members in step; membership alone keeps them in step now.**

A member of a device group follows the group's switches, encoders and faders, each as the parameter it drives (`Drivers.brightness`), and its effects presets, with no OSC set up: membership is the one setting. A change made on any member sets that parameter on every other member at one moment of the fleet clock, 100 ms ahead, whatever their own slots drive, and the newer change wins when two meet; the member where it changed leads by those 100 ms. An effects preset applied on one member reaches the others whole, in chunks every member takes from the multicast and repairs on request, and applies at the same moment; a driver or layout preset stays on its board. A member back from a restart takes the group's values within seconds. These travel on the groups' address, 239.255.77.79 port 65510. A script sets a member by MAC with `field: "mac"`; the `device` field takes the picker's index, a number.

### A `latest` host's firmware id is `host-<os>-<arch>`

**Action: *install by hand*, once, on each host program that updates itself.**

A host, MoonLight as a program on macOS, Windows, Linux or Android, names its firmware `host-<os>-<arch>`, such as `host-linux-arm64`, where it said `desktop-<os>-<arch>`, and the release's program assets are `firmware-host-<os>-<arch>-v<version>.bin`. A program in a folder it can write (macOS, Windows, Linux) lists no update on its Firmware card while it runs an earlier build, so it installs this release once by hand, from the installer page or the package, after which the card updates it as before. The Android app offers the new APK on its card as before. A host in a container or installed by a package updates as it did. The card of a host on this release installs releases from this one on; an earlier release is installed from its package. MoonDeck shows a host on an earlier release as a board until it updates, and the KPI report compares host ticks with the previous release again from the next release on. `/api/system`'s `update` says `container` for a program in a container, where it said `host`; a script reading it compares with the new value.

### A new Network Send starts at the linear curve

**Action: *none*; pick a curve on Network Send where its receivers drive their LEDs uncorrected.**

A Network Send added from now on starts with `curve` at linear, since Falcon, Advatek, WLED and MoonLight receivers apply their own curve and one on both ends darkens the low levels. A saved Network Send keeps the curve it has.

### MIDI invites its participant

**Action: *none* after a Restore; a script or API call naming the old control uses the new name.**

The MIDI service's `host` control, the address of the desk or board it invites over RTP-MIDI, is now `participant`, the session protocol's own term. A Restore renames it with its value.

### The devices a service sends to are receivers

**Action: *none* after a Restore; a script or API call naming the old controls uses the new names.**

The `hosts` control of Network Send, the audio sync send and OSC feedback, and Network Send's `lightsPerHost`, are now `receivers` and `lightsPerReceiver`, the term sACN and Art-Net use for the devices a service sends to. A Restore renames them with their values. A script or API call that writes `hosts` or `lightsPerHost` writes `receivers` or `lightsPerReceiver`.

### MoonMan and MoonInvaders join the sprite effects

**Action: *re-add a module* where a layer ran one of the two arcade effects, or Restore a backup, which turns them into MoonMan and MoonInvaders with their settings.**

`MoonManEffect` draws a crescent moon chomping across the wall among the invaders, its count controls `moonmen` and `invaders`; `MoonInvadersEffect` is the marching formation with the cannon, its controls as they were. A layer saved with an earlier effect skips it at boot, and File Manager names it.

### A HUB75 row of 16 shift words or fewer sends a longer frame at 6 bit planes

**Action: *none*; a wider layout or fewer planes if the refresh rate matters.**

The HUB75 driver leads each plane's row with hold words when the row is 2^(`bitDepth`−2) shift words or fewer, so the lowest plane lights a whole word instead of rounding to zero ([HUB75 refresh](hardware/hub75-refresh.md#plane-weights-and-hold-words)). At the default 6 bit planes that is a layout 16 columns wide or less at one color pass a step, whose pass grows from its width to 33 words: at 16 columns the frame doubles and the refresh rate roughly halves, measured on a MatrixPortal S3 as 5,279 to 2,798 Hz, and a narrower layout slows more. A wider layout, and every plane count with a wider row, keeps its frame and its rate byte for byte. No setting changes.

### An install by URL takes https only

**Action: *none* for updates from the Firmware card; host the image on https, or upload it, where a script or an MQTT command named an `http://` address.**

`/api/firmware/url` and MoonBase's install field refuse an `http://` address with `400 url must start with https://`, since TLS is what authenticates an image in transit; ESP-IDF's `esp_https_ota` refuses it too from v6.1.1. A release on GitHub is already https. An image built on a computer reaches a board by upload instead: the Firmware card's file picker, `POST /api/firmware/upload`, or **Install local build** in a node's popup on MoonDeck's map, which uploads the build. A board's MoonBase follows once it is updated from the Firmware card's MoonBase tab: an app update leaves the MoonBase in place, and an older one still takes an `http://` address.

### A host updates itself as a board does, and the Debian package installs a service

**Action: *none* on most hosts; *update a file* on a Linux install from the `.deb` with a systemd unit written from the install guide.**

A host build names its firmware `host-<os>-<arch>`, such as `host-linux-arm64`, where it said `unknown`, and installs `firmware-<firmware>-v<version>.bin` from a release through the Firmware card, the Devices map and `/api/firmware/url`, as a board does. `/api/reboot` restarts a host where it ended the process: in place, in its terminal window, under systemd or in a container alike. A script that stopped a host through `/api/reboot` stops it with Ctrl+C or its service manager instead.

The package now installs and starts `moonlight.service`, run as its own `moonlight` user from `/var/lib/moonlight/bin`, a folder that user owns, so the Devices map updates it like a board. The program moves from `/usr/bin/MoonLight` to `/usr/lib/moonlight/MoonLight`, the copy the service starts from, and the menu entry opens `http://localhost:8080/`.

A hand-written `/etc/systemd/system/moonlight.service`, or a drop-in in `/etc/systemd/system/moonlight.service.d/` that sets `ExecStart`, overrides the packaged one and names the old path, so remove it before upgrading:

```
sudo systemctl disable --now moonlight
sudo rm /etc/systemd/system/moonlight.service
sudo rm -r /etc/systemd/system/moonlight.service.d   # where a drop-in sets ExecStart
```

Settings now live in `/var/lib/moonlight/MoonLight/`. Copy the old user's across once, `pi` here, after the upgrade:

```
sudo systemctl stop moonlight
sudo cp -a /home/pi/.local/share/MoonLight/. /var/lib/moonlight/MoonLight/
sudo chown -R moonlight:moonlight /var/lib/moonlight/MoonLight
sudo systemctl start moonlight
```

A Backup taken before the upgrade and restored after it carries them across too.

### The P4's radio chip status moves from System to the Firmware card

**Action: *none*, unless a script reads it; read `version` on the Firmware module's WiFi coproc tab instead of `wifiCoproc` on System.**

On an ESP32-P4 with WiFi, the read-only line about the separate radio chip is now the WiFi coproc tab of the Firmware card, which also updates the chip's firmware. It reads `link not started` while Ethernet carries the device, `link down` until the chip completes its handshake, then the chip's firmware version, or `C6 too old to report` when the chip's firmware predates the version query. It is read-only and unsaved.

### A page from outside the local network is refused

**Action: *none*, unless a page served from the internet drives your devices; serve it from the local network, or call the device from a script, which sends no Origin.**

A browser request whose page comes from beyond the local network, by its `Origin` header, now gets 403 from MoonLight and MoonBase, reads and the WebSocket included. Before, any website open in a browser on the network could install firmware on a device or read its saved WiFi passwords. Pages served by a device, the desktop app, MoonDeck, Home Assistant and scripts are unaffected. A device answers by its address, `localhost`, a local name, or its own name under any domain, such as `mm-acfd.fritz.box`; under another name, such as a dynamic DNS name, it answers 403: open it by one of those instead.

### Discovery moves from Network to Devices

**Action: *re-set a control* if you had changed Discovery's `addressing`; otherwise *none*. File Manager's `Network.Devices skipped at boot` clears once Network saves: change any Network setting, such as MQTT's port, and set it back.**

The device list is the Discovery card in a top-level Devices container, where it was a card under Network. The device reads Discovery's settings from the Devices file, so `addressing` starts at its default, multicast and broadcast. The list itself is not saved: it fills within seconds of boot as devices announce themselves, and a saved `devices` entry is ignored. It has no fixed size: it holds as many devices as memory allows, where it stopped at 32.

A MoonLight or MoonBase board appends its page's port and its base MAC to its presence packet, so a desktop or a Pi on 8080 is linked at its port and a board moving from WiFi to Ethernet stays one device on the map. A board on older firmware ignores the longer packet and stops listing updated boards until it is updated too; WLED keeps listing them.

### mDNS is always on

**Action: *none*.**

The Network card's `mDNS` switch is gone: a board always answers on `<device name>.local` while it is on a WiFi network or Ethernet, since its name is its address. On its own access point it does not, and a desktop answers by its computer's own name. A saved `mDNS` setting is ignored, so a device that had it off is found by name again.

### The level spans from where the gate opens to its top

**Action: *none*, or *re-set a control* on an effect whose look you tuned to the level.**

The audio level, which volume-driven effects and AudioSpectrum's meter read, now maps from where the gate opens to the level's top, where it mapped from the room's floor: while music played the level never went under the gate, so the lower part of its scale stayed unused, about half of it at the default `squelch`. Effects driven by the level now swing over the whole scale and look livelier; a soft passage barely over the gate reads near zero. AudioSpectrum's level meter drops the gate's tick, its place now the meter's left edge. The frequency bands keep their window.

### The notes run while something reads them, and `harmony` is gone

**Action: *none*: a saved `harmony` is ignored.**

The Audio card's `harmony` switch is gone: the notes, the pitch classes, the key and the chord run while something reads them, a note effect, a bar effect showing the keys, AudioSpectrum's pitch classes or note names, an effect script calling a note builtin, or this board sending the MoonModules format. A board showing none of them saves the semitone bank's share of a core, 6 to 15% depending on the chip.

### Audio sync sends the whole frame, in the MoonModules format

**Action: *re-set a control*: `syncFormat` to `WLED` on the Audio card of a board whose audio feeds only WLED devices, or to `both` when it feeds MoonLight boards too.**

A sending board now sends the MoonModules format by default: the whole frame, with the third octaves, the drums, the harmony and the keys, which a receiving MoonLight board shows as the sender does. The MoonModules format multicasts to its own group, `239.0.0.2`, and WLED's stays on `239.0.0.1`. WLED and WLED-MM read only WLED's format, troyhacks' WLED reads both, so a board feeding WLED or WLED-MM devices picks `WLED` or `both`; WLED's packet now also carries which drum was hit. A receiving board reads either format and needs no setting.

### Keyboard and Strings show the notes a player could play

**Action: *re-set a control*: `notes` to `all` on a Keyboard or Strings that should show every note the engine hears.**

Keyboard and Strings gain a `notes` select, `hands` by default: a weak note an octave, a twelfth or two octaves above a louder one is dropped as its overtone, and one a semitone or two beside a louder one as its leak, Keyboard keeps what two hands of five fingers within a tenth could play, its top half following the left hand and its bottom half the right in place of the octaves and the circles, and Strings plays each note at one string and fret within the fretting hand's reach, one note a string, with a strum flashing across the strings by the bridge and a bow line on a bowed violin or cello string. `no overtones` drops the overtones and the leaks without the hands, and both levels drop a weak key heard for a single frame, an attack's burst rather than a note; `all` shows every note as before, unless `chord` is on. A new `chord` checkbox, off by default, keeps only the chord being played: on Keyboard under `hands` for a hand holding three keys or more, a hand playing a line keeping its notes, on Strings under `hands` as the chord's shape; the note names now show the chord beside the key. Keyboard's `auto`, the detected key picking the shown octaves, is on by default.

### Freq Matrix spreads the pitch over the whole palette

**Action: *re-set a control*: `lowHz` and `highHz` (now `low` and `high`) on a Freq Matrix whose `lowBin` or `highBin` you tuned.**

Freq Matrix colors each moment by its dominant pitch, now on a log scale from `lowHz` to `highHz`, 50 Hz to 5 kHz by default, so the bass, the voice and the cymbals each take their own part of the palette, where WLED's linear window from 134 Hz to 2 kHz showed mostly its first colors. `lowBin`, `highBin` and `sensitivity` are gone: the level is already scaled to its range, and `fx` sets the brightness alone. `speed` is now a rate, 255 scrolling about 60 rows a second at any frame rate, where it scrolled once a frame.

### Fireworks burst at a share of the grid's height

**Action: *re-set a control*: `burstHeight` on a Fireworks effect whose `launchSpeed` you tuned.**

Fireworks fill any grid: the shells burst at `burstHeight`, a share of the grid's height, where `launchSpeed` threw them a fixed distance that reached the top of a 16-row grid and a fifth of a 128-row one. `gravity` now sets only how fast the shells rise and fall, from 1 to 32; a saved value above 32 is clamped.

### The audio effects read the drums, and four bar effects default to the third octaves

**Action: *none*, or *re-set a control* to keep a look you tuned.**

An audio effect's hit is now a drum's: `onset` fires on the kick, the snare or a hat from their own detectors, once a drum, where it fired on any rise across the spectrum, and the level-against-its-average beat test is gone. Moving Head rolls its gobo on a hit, MoonInvaders marches on the kick, Radial Spectrum flashes the sectors of the range that was hit, and MoonLive's `audioBeat()` reads the same hit. Paint Brush follows troyhacks's original again: up to 16 strokes, one a band, where it drew 255, scattered by the bass, anti-aliased by default, at his rates and fade, with `minLength` on the endpoints' span from 0 to 31; a new `glide` sweeps the strokes smoothly instead, and a new `surge` stretches them on each drum hit; a saved `numLines`, `oscillatorOffset`, `fadeRate` or `minLength` above its new range is clamped into it. GEQ, GEQ 3D, Spectrum and Freq Saws gain AudioSpectrum's `bands` select and show the third octaves by default, the sixteen bands on a frame synced in the WLED format: set `bands` to `16` for the old bars. GEQ 3D shows all the bars the source has across the full width, where it showed sixteen, and its side faces show brighter through the new `sideFill`: set `numBands` to 16 for the old count. The sprite effects driven by sound slow with the music's level, so a quiet moment pauses them, where any sound over the floor kept them at the bands' speed.

### ESP32-S31 boards read their flash over four lines

**Action: *install over USB* once, on an `esp32s31` device.**

The S31 image reads code from flash over four data lines (QIO) where v7.0.0 used two (DIO), which halved what the cache fetched per clock: 13 fps against 500 on the bench CoreBoard. An update over the air replaces only the app, and ESP-IDF refuses an app whose flash mode differs from the bootloader's (`ESP_ERR_OTA_SPI_MODE_MISMATCH`), so install once over USB from the [installer page](https://moonmodules.org/MoonLight/install/), as for the S3 boards below.

### ESP32-P4 boards read their flash over four lines

**Action: *install over USB* once, on every ESP32-P4 device (`esp32p4rev1-eth`, `esp32p4rev1-eth-wifi`, `esp32p4rev3-eth`, `esp32p4rev3-eth-wifi`).**

The P4 firmware images read code from flash over four data lines at 80 MHz (QIO) where they used two at 40 MHz (DIO), as the S3 images did in v7.0.0. The flash mode is the bootloader's, and an update over the air replaces only the app, so ESP-IDF refuses the new app and the Firmware card reports `ESP_ERR_OTA_SPI_MODE_MISMATCH`. Install once over USB from the [installer page](https://moonmodules.org/MoonLight/install/), which writes the bootloader too; the partition table is unchanged, so with *Erase chip first* left unticked the config stays. Take a backup first anyway.

### Audio levels set themselves: `floor`, `gain` and `levels` give way to `squelch`

**Action: *check `squelch`* on the Audio card if a quiet room lights up or a quiet source stays dark; the default of 10 dB suits a MEMS microphone.**

The service learns the room's noise floor, gates silence and holds the loudest band at the top of the display, so `levels`, `gain` and the per-band learner are gone. `floor`, the threshold, is now `squelch`: how many dB above the learned floor sound must rise, in place of a fixed level; a stored `floor` is not carried over.

### AudioSpectrum's `levelBar` is `readouts`

**Action: *none*; a restored backup or preset carries the setting over.**

The switch that drew the level bar now draws every readout beside the bars: the dominant frequency, the gate, the bass, mids and treble, and the twelve pitch classes. A stored `levelBar` comes back as `readouts`, and the new `bands` starts on the 31 third octaves.

### The audio sample rate is 24 kHz by default, and stored by name

**Action: *check the Audio card's `sampleRate`* on a board that analyzes its own microphone, and pick 24000 unless the board needs the bands above 10 kHz.**

The audio measures third-octave bands, and 24 kHz carries the 28 of them up to 10 kHz, the 16 WLED bars among them, at half the cost of 48 kHz. The list gained 24000 between 22050 and 44100, and the setting is now stored by its name; one stored as a position in the old list comes back one rate lower, 44100 as 24000 and 48000 as 44100, and a board that never stored one moves from 48000 to 24000.

### E1.31 numbers its universes from 1 when `universe_start` is 0

**Action: *none* for most setups. Where a MoonLight Network Send feeds a MoonLight Network Receive over E1.31 and only one end runs this version, update the other too. Where an E1.31 sender or receiver was set one universe off to make up for MoonLight's numbering, set it back.**

E1.31 has no universe 0, and standard senders and receivers such as xLights and FPP start at 1. With `universe_start` 0, Network Send sent E1.31 universe 0, which those receivers drop, and Network Receive placed an E1.31 sender's universe 1 one universe in, shifting the image. Both now start E1.31 at universe 1 when `universe_start` is 0; a start of 1 or more maps as it is, and Art-Net keeps its universe 0.

### The Adafruit MatrixPortal S3 has its own firmware, `esp32s3-n8r2`

**Action: *none*; to use the board's whole 8 MB, *install over USB* once with *Erase chip first* ticked.**

A MatrixPortal ran the `esp32s3-zero` image, which keeps working on it but uses 4 MB of its 8. The `esp32s3-n8r2` image has a 3 MB app slot and 4 MB of filesystem. Its partition table differs from the Zero's, which an update over the air never rewrites, so moving takes one install over USB, and the device comes back unprovisioned: take a backup first and restore it after.

## v7.0.0

### Network Send fills each universe with `channels_per_universe` channels exactly

**Action: on a Network Send driving fixtures whose channels do not divide 510 over Art-Net or E1.31, such as RGBW strips (4) or a 13-channel moving head, set `channels_per_universe` to a multiple of the fixture's channels, 508 or 507, where the receiver needs each fixture inside one universe. RGB, RGBWW and 6-channel fixtures need nothing.**

A universe carries exactly `channels_per_universe` channels, 510 by default, as Network Receive and xLights read them, so a fixture can straddle two universes. It was cut down to whole fixtures, 508 channels for RGBW, which a receiver reading 510 placed one channel off from the second universe on. RGB at 510 is unchanged.

### A driver's `count` of 0 reads to the last light, and the window counts past 65535

**Action: *re-set a control* on a display of more than 65535 lights. Where a driver's `count` is 65535, the old default reading to the last light, set it to 0. A 65535 set as a window's length stays.**

A driver's `start` and `count` are 32-bit, so a window starts or ends past light 65535, which two panel cards splitting a large wall need. A count of 0 reads every light from `start` to the last, and 0 is the default; 65535 was the default and meant the same. A saved 65535 is now a plain count, which on a display of more than 65535 lights leaves the rest dark until `count` is set to 0.

### A module whose type was renamed is dropped at boot, and File Manager says so

**Action: after an update over the air, when File Manager shows `skipped at boot`, find the module it names in the entries of the releases since the one the device ran. Where that entry asks for it, take a Backup and Restore it before changing anything.**

Migration happens in the browser's Restore, so a module whose type a release renamed, such as `OscModule` becoming `OscService`, is skipped when its config file loads, and File Manager names the first one: `Services.Osc skipped at boot: unknown type`. The same line names a type this firmware does not carry at all, such as an SD card service on a board whose build leaves it out, which no restore brings back. The file still holds the module until that part of the tree is next saved, so a Backup taken first carries it, and Restore migrates it in the browser. Until then File Manager names it at every boot; any change to that module saves it and clears the line.

### The StadBeest autopilot builds its looks, a layer each

**Action: *none*, unless a desk or a preset switched the looks on `switch3` to `switch5`: use `encoder6` to `encoder8`.**

`stadbeest-autopilot.mls` pushes every part its look at start, a layer per look. It crossfades between them through `encoder6` to `encoder8`, which set the three layers' opacity, where `switch3` to `switch5` turned three effects in one layer on and off, and it clears those three switch targets. The eyes and the mouth are reached by name, `MM-eye1.local`, `MM-eye2.local`, `MM-mouth.local` and `MM-mouth2.local`; a part named otherwise is renamed on its System card, or the names are edited in the script. [The StadBeest](examples/multi-board-installation.md#3-one-surface-layout-for-every-device) has the table.

### LCD-MM's ring is smaller, and refuses PSRAM

**Action: *none*, unless `ringSnapshot` was off on a board with PSRAM: turn it on.**

`ringAuto` now sizes the ring by the lead the wire needs, 3-row buffers, where it took every byte of internal RAM above 64 KB. On a 3,840-light S3 that is 21 small buffers instead of 28 large ones, a ring of 37 KB where it took about 112 KB. Turn `ringAuto` off to set `ringRows` and `ringBufs` by hand as before.
The ring refuses to run when its refill would read PSRAM, since a flash save can cut PSRAM off in the middle of a refill and crash the board. With `ringSnapshot` off it reads the live frame, which a board with PSRAM keeps there, so the card shows `ring refused: … turn ringSnapshot on`.

### ESP32-S3 boards read their flash over four lines

**Action: *install over USB* once, on an `esp32s3-n16r8`, `esp32s3-n8r8` or `esp32s3-zero` device; the others need *none*.**

These three firmware images read code from flash over four data lines (QIO) where they used two (DIO), which makes an S3's tick about 16% faster.
The flash mode is the bootloader's, and an update over the air replaces only the app, so ESP-IDF refuses an app whose mode differs from the running one.
The Firmware card then reports `ESP_ERR_OTA_SPI_MODE_MISMATCH`.
Install this release once over USB from the [installer page](https://moonmodules.org/MoonLight/install/), which writes the bootloader too.
The partition table is unchanged, so with *Erase chip first* left unticked the config stays; take a backup first anyway.

### Rings 241 places a few lights one unit over

**Action: *none*.**

Every ring is now drawn by one ring geometry, the Ring layout's. So the Rings 241 disc places a few lights one unit from where they were, 7 of 241 on the default disc. Its count and wiring order are unchanged.

### A `/ws` client subscribes to the state it reads

**Action: *none* for the web interface and the WLED app; a script reading `/ws` sends one message.**

The control socket sends no module state until the client sends `{"subscribe":["<module>", …]}`, naming modules by name or type; `{"subscribe":["*"]}` receives the whole tree as before.
A module outside the subscription arrives as an outline, without its controls, and its values are not patched.
The WLED `{state,info}` frame goes only to a client that has not subscribed.
`{"resync":n}` asks for the subscribed view again, and the answering document ends with `"resync":n`.
`/api/state` keeps its shape, with three read-only gauges changed: a Progress control carries `"unit":"B"` or `"KiB"` where it carried `"bytes":true` or `false`, the File Manager's `filesystem` gauge is `flash`, and SdCard's `card (KiB)` is `card`.

### MoonLive scripts: colors read as one RGB, and struct, arithmetic and builtin names are reserved

**Action: *update a file*, only for a user script that uses one of these names or calls.**

`getR`, `getG` and `getB` are gone: `getRGB(i)` answers the whole color, and `getRGB(i).r` one channel.
`paletteR`, `paletteG` and `paletteB` are gone the same way: `paletteRGB(i, bri)`, and `paletteRGB(i, bri).r` for one channel.
The shipped effects use the new calls.

`RGB` and `Coord3D` are types, and `abs`, `min`, `max`, `clamp`, `getRGB` and `paletteRGB` are builtins, so a script variable, member or function of one of those names stops compiling, with the reason as its error.
A script function named after any builtin is refused too: the builtin was found first, so the function never ran. Rename it.

### The access point carries the first known network's password, under an anonymous name

**Action: *none*, unless someone joins the access point with a password of its own: they use the home WiFi's password instead.**

The Access Point card's `password` is gone, and a saved one is ignored.
The access point carries the first known WiFi network's password, so only someone who knows the home WiFi joins it.
It broadcasts as `MM-` and four MAC digits rather than the device name, shown as `name` on its card.
It is open only on a first setup or with an open home network.
A client on the access point sees a stored password as the mask and is refused the config files, so make backups from the home network.
MoonBase follows the same rule.

### `never` is `first setup only`, and switching on and off opens the access point

**Action: *none*.**

The Access Point card's `never (not recommended)` is named `first setup only`, which is what it did: the access point opens until a network or Ethernet is configured, and stays closed after.
Switching a device on and off four times, each within a few seconds, opens its access point for that boot without a password, in safe mode, and every setting stays.
`factory reset` on the System card deletes every setting and preset.

### Every factory palette has a fixed number

**Action: *none*.**

The palette picker lists every factory palette at its place in the catalog, held or not, and your own scripted palettes after them. A saved selection is kept by name.
A knob or a slot that stepped to a scripted palette by number may land on another one. `stadbeest-fire` is 65 and `temperature` 64, since the StadBeest palette sits in its project folder.
One the device does not hold keeps the last palette until the UI downloads it.

### `stadbeest-legs` is `stadbeest-walk`, `stadbeest-eyes` is `stadbeest-frog-eye`

**Action: pick the new name on a StadBeest effect's `script`, and move a slot target that names the old module.**

The StadBeest's three looks each pair a legs effect with an eye effect, so the first pair is named after what it does.

### Safe mode after two failed boots in a row

**Action: *none*.**

Two failed boots in a row, crashes, brownouts or power losses within a minute of starting, start the next boot in [safe mode](../moonmodules/core/system.md#system).
Every boot raises the lights to their brightness over five seconds.
The lights stay dark, no MoonLive script runs, and a layout places its first 1,024 lights; from four failed boots the output drivers stay off as well.
A restart from the UI starts normally.

### Config files are state documents

**Action: *none*.**

Each `/.config/<TypeName>.json` holds its module's [state document](integrating.md#setting-everything-at-once), the shape a preset and `PATCH /api/state` carry, with modules keyed by name, in place of the flat keys with numbered children.
The first boot after the update reads each older file as the document it describes and saves it as one, naming each module as the device names it; the log says which files it converted.
That conversion is temporary and leaves in the release after next, so a device skipping that release starts from its defaults: back it up first and restore the backup, which converts an older backup's files the same way.
A MoonBase from this release reads both formats until then.
An older MoonBase still joins the known WiFi networks and finds the Ethernet wiring, but misses the Ethernet card's static address, so on an Ethernet board with a static address, install the matching MoonBase from the Firmware card.

### A preset is applied through its list row

**Action: a script or integration that applies a preset calls the row's action instead.**

`POST /api/list/Control/presets/<name>/apply` applies a preset, `<name>` being its name or its row id ([the REST API](api.md)).
It takes the place of the Control module's `preset` control and of the row's `activate` and `apply` fields.

### Adding a module under a name in use is refused

**Action: a client that re-sends an add treats 409 as "already there", or applies a state document instead.**

`POST /api/modules` with an `id` some module already holds answers 409, where it answered 200 with `"note":"already exists"`.
A state document applied twice changes nothing, so a client that wants an idempotent setup sends one through `PATCH /api/state` ([Setting everything at once](integrating.md#setting-everything-at-once)).

### The MIDI service's `usb` switch is its `source`

**Action: *none* when restoring a backup, which maps it; otherwise, on a device with a desk on its USB port, set the MIDI service's `source` to USB.**

`source` names where a desk is plugged in: the computer showing the interface (`browser`), the device's own USB port (`USB`), or the network (`network`).

### A desk on its own device is a MIDI bridge over RTP-MIDI

**Action: *re-set a control*, on a MIDI-OSC bridge device: remove its OSC service and turn its MIDI service's `share` on. On the device the desk drives, set the MIDI service's `source` to network and `participant` to the bridge's name or address.**

The bridge now carries the desk over RTP-MIDI, so the device it drives treats the desk as its own, and the OSC `follow` setting is gone.
A device that listened to another with `follow` on needs nothing: a leader sends its preset pad states on `/mm/padstate/N`, an address apart from the press.
An OSC app that lit its pads from `/mm/pad/N` listens on `/mm/padstate/N` instead.

### The P4 and S31 Ethernet presets are named by their wiring

**Action: *re-set a control*, only where a script, a document or an API call sets `ethBoard` to `P4-NANO` or `S31 CoreBoard`.**

A preset is the wiring several boards follow, so `P4-NANO` is now `P4 RMII` and `S31 CoreBoard` is now `S31 RGMII`, beside `Classic RMII`.
A saved device opens on its chip's one preset as before: an unknown label leaves the selection at its default, which is that preset.
An old name sent to `ethBoard` matches no preset and changes nothing.

### An audio codec is the device model's setting

**Action: on an ESP32-S31 CoreBoard, apply its device model again, or set the I2C bus to SDA 51 / SCL 50 under System and AudioService's `codec` to `ES8311` with `mclkPin` 52.**

The codec in front of a microphone is now AudioService's runtime configuration, where the S31 firmware used to assume it. One P4 firmware so serves every P4 board, with or without a codec.
A board configured before this change has no codec set, and its microphone stays silent until it does.

### The I2C scan is the board's I2C bus

**Action: *none* for a restored backup, which carries the pins over; on a running device, set `sda` and `scl` again under System, I2cBus.**

The scan module became the owner of the board's I2C bus, which every device on it shares. A codec now names only its address, and the wires are stated once.
A device's saved scan pins sit under the old module type and are not read at boot.

### The access point always broadcasts its name and follows the radio's channel

**Action: *none*.**

The access point always broadcasts its name, and it takes channel 1 when it runs alone; beside a joined network it shares that network's channel, as one radio must.
A hidden name was no protection, since any scanner shows it, and made first setup harder.
A saved `channel` or `hidden` is ignored.

### A driver's fixture profile is saved by name

**Action: *re-set a control*, only where a script, a document or an API call sets `fixture` by number.**

The built-in profiles gained the three missing color orders and three 16-bit rows, which moved RGBW and every row after it down the list.
A driver now saves `fixture` as the profile's name, and a device's config from before the update boots on the profile it had.
A number sent as `fixture` now picks a different row; send the profile's name instead, such as `"fixture": "GRBW"`.

### Wave's `type` is `waveform`

**Action: *re-set a control*.**

A control named `type` collided with a module's own type.
A config file wrote both under one key, and a state document or a preset read the shape as the type.
The Wave effect's shape is `waveform`, at its default, Sine, after the update; pick it again.
A restore cannot carry the old shape, since the file held it under the type's key.

### A preset is a state document

**Action: *update a file*, which a backup and restore does for you.**

A preset file holds the document `PATCH /api/state` applies, so a preset can hold any part of the state, such as a palette alone.
A preset saved before this release is listed on its pad but not applied, and the card says so.
Back up the device and restore the backup: Restore rewrites each older preset as a document.

### A MoonBase from before this release misses the Ethernet wiring and the power cap

**Action: *none* on WiFi; on an Ethernet-only or power-capped board, install the matching MoonBase.**

MoonBase reads the app's saved network settings, and the Ethernet wiring and the WiFi power cap moved under the new Ethernet and WiFi cards.
A MoonBase from before this release still joins the first known WiFi network, but finds neither of those.
On an Ethernet-only board it then opens an open access point named `MoonBase`.
An update started from a browser on the cable loses the device until you join that network.
On a board the device catalog caps, it runs the radio at full power, which can brown out a weak supply.
Before the next firmware update, install the matching MoonBase from the Firmware card's MoonBase tab, which writes it over the network.

### WiFi has its own card under Network, with a list of known networks

**Action: *none*; update to this release before a later one.**

The WiFi settings moved from the Network card to a new WiFi card below it: the network becomes the first row of `known`, with its IP settings, and `txPowerSetting` moved with it.
A backup restored through the File Manager carries the network and the power cap across.
Updated in place, the device moves them itself at its first boot and saves the new layout.
That step is temporary, and a later release drops it.
A device updated straight from 6.0 to that release knows no network, so it opens its access point, where the network is entered again.
A MoonBase from before this release reads part of the new layout: see the MoonBase entry above.

### Ethernet has its own card under Network

**Action: *none*; update to this release before a later one.**

The Ethernet settings moved from the Network card to a new Ethernet card below it: `ethBoard`, `ethType`, `ethPhyAddr` and the pins.
The wired interface has its own IP settings: `ipSettings` (DHCP or Static) with `ip`, `gateway`, `subnet` and `dns`.
Each known WiFi network has its own as well.
A backup restored through the File Manager carries the Ethernet settings across, and gives the wired interface the IP settings the device had.
Updated in place, the device moves the Ethernet settings and Network's static address onto the Ethernet card at its first boot, the same temporary step as WiFi's.
A device model from the web installer sets Ethernet on the new card.

### Light presets are fixture profiles

**Action: *re-set a control*.**

The library of named channel wirings (RGB, GRB, RGBW, a moving head's channels) takes the DMX industry term, a name apart from the Control card's presets.
The module `LightPresets` is `FixtureProfiles`, its list `presets` is `profiles`, each driver's `lightPreset` control is `fixture`, and its `presetRef` is `fixtureRef`.
A backup restored through the File Manager carries all of it.
Updated in place without a restore, the saved `LightPresetsModule` entry names a type this firmware does not have, so it is skipped.
The built-in profiles are back and your custom rows are gone.
Each driver's saved choice is ignored too, so it falls back to its default, GRB for strips and RGB for network sinks.
Re-add the custom profiles and re-pick each driver's `fixture`.
An API client or an automation that sets `lightPreset` sets `fixture`.

### The palette is saved and reported by name

**Action: *none*.**

`Drivers.palette` is saved by its name, such as `Ocean` or `fire.mlp`, so adding a palette script leaves a scripted choice in place after a reboot.
A saved number still loads, and a write takes a number or a name.
A client reading the value through the API gets the name where it got a number.

### Network services share `addressing` and `hosts`

**Action: *re-set a control*.**

Every service that sends to many receivers names the choice the same way: `addressing` (unicast, multicast, broadcast, as the protocol allows) and `hosts`, a list of addresses and names such as `panel-01.local`.
The Network Send driver's `ips` and `lightsPerIp` become `hosts` and `lightsPerHost`; OSC's `feedbackTo` becomes `hosts`; Devices' `wledCompatible` becomes `addressing` (on is `multicast + broadcast`).
A backup restored through the File Manager carries all of these over; on a device updated in place, enter the hosts and the addressing again.
The `E1.31 multicast` protocol option is gone: such an output comes back as `E1.31`, so set its `addressing` to `multicast`.
Presence packets now mark which copy they are. A device on an older firmware therefore lists a newer one as MoonLight and as WLED in turn, so update every board in one go.
Devices' `addressing` defaults to `multicast + broadcast`, so WLED devices list MoonLight devices without a setting.

### Inputs target the control surface only

**Action: *re-set a control*.**

A button, analog, infrared or gamepad row names a surface control (`Control.switch1`, `encoder3`, `fader2`, `pad5`); the [Control](../moonmodules/core/system.md#control) card decides what that control drives.
A saved row that named another control directly, such as `Drivers.on`, comes back unassigned, and the service's status says how many.
Point the row at a surface control and give that control the target the row had.
OSC's `/mm/control/<Module>/<control>` address is gone for the same reason; send to `/mm/fader/N`, `/mm/encoder/N` or `/mm/switch/N`.

### Pong keeps its own clock

**Action: *none*.**

Pong's `audioReactive` is gone, since a ball that moved only on the beat read as a stalled game.
The rally always runs on its clock, and a saved value is ignored.

### A v5 device updates through v6.0.0

**Action: *none* on a device already on v6.0.0. A device on v5 installs v6.0.0 first, then this release.**

The firmware image now carries the name `MoonLight` where it carried `projectMM`, and a device checks that name before it installs anything.
v5 knows only the old name, so it refuses this release with "that image is MoonLight, not this project"; v6.0.0 knows both, which is what it shipped for.
Update a v5 device to v6.0.0 from the Firmware card first, then to this release, or install this release over USB from the [installer page](https://moonmodules.org/MoonLight/install/).

### The recovery image carries the new name too

**Action: *none*, unless a device came from v5 over the air: install MoonBase images from the Firmware card or the installer page rather than from MoonBase's own page.**

MoonBase, the recovery image on 4 MB devices, is now `MoonLight-moonbase` where it was `projectMM-moonbase`.
An update over the air replaces only the app.
A device that went from v5 to v6 that way still carries the v5 MoonBase, which knows only the old name.
Its own install page refuses a recovery image by that old name, but it takes the new one for an app and writes it over the app.
After that, only a USB cable brings the device back.
The Firmware card's MoonBase update and the installer page both recognize the new name.
Either one also replaces the old MoonBase, which closes this for good on that device.

## v6.0.0

### The desktop settings folder and the installer's device list carry the new name

**Action: *update a file*, on a desktop install: copy the settings folder across. Bookmarks on the installer page are added again.**

A desktop install keeps its config, presets and scripts in a folder named after the product, and that folder is now `MoonLight` where it was `projectMM`:

- Windows: `%LOCALAPPDATA%\MoonLight`
- macOS: `~/Library/Application Support/MoonLight`
- Linux: `$XDG_DATA_HOME/MoonLight` or `~/.local/share/MoonLight`
- the container: `/data/MoonLight`

The old folder is left alone rather than read, so the app starts on its defaults.
The app itself installs beside an existing projectMM on every desktop platform, and the two compete for port 8080, so uninstall projectMM first.
Copy the contents across to keep what you had.
A Backup taken in the old install and restored into the new one carries it across too.

The installer page's saved device list moves the same way, from `projectMM.devices.v1` to `MoonLight.devices.v1` in the browser's local storage.
The page opens with no remembered devices, and each one is added again by address.

### The Debian package, the container image and the macOS bundle carry the new name

**Action: *update a file*, on a Linux install from the `.deb` or a container deployment.**

The Debian package is now `moonlight` where it was `projectmm`, so `apt` treats it as a different package and installs it beside the old one.
Remove the old one first with `sudo apt remove projectmm`, then install `moonlight_X.Y.Z_<arch>.deb`.
A systemd unit written from the install guide names the old binary: point its `ExecStart` at `/usr/bin/MoonLight`.

The container image is `ghcr.io/moonmodules/moonlight`, and the compose file's service, container and volume are named `moonlight` and `moonlight-data`.
A deployment pulling the old image name stays on v5.0.0, so change the image name.
Then copy `/data/projectMM` to `/data/MoonLight` inside the existing volume, or Restore a Backup into a new one.

The macOS bundle identifier is `org.moonmodules.moonlight`, which macOS reads as a new app.
A permission granted to the old one, such as the microphone, is asked for again.

### MQTT topics and the Home Assistant entity carry the product's new name

**Action: *update an automation*, on a device you drive over MQTT or through Home Assistant.**

The topic root is now `MoonLight/<last6-of-MAC>` where it was `projectMM/<last6-of-MAC>`.
The Home Assistant discovery object, its unique id and the client id follow the same root.
A broker subscription or an automation written against the old root stops matching, and Home Assistant keeps the old retained config, so the previous entity goes unavailable while a new one appears alongside it.

Delete the stale entity in Home Assistant and repoint any automation or dashboard at the new one, then rewrite subscriptions and publishes to the new root.
Nothing on the device needs changing: the root is derived from a single constant, so every topic moves together.

### Audio arrives on every device, and its modes are reordered

**Action: *re-set a control*, on a device whose Audio you had configured.** Restore maps the value for you, so this asks something only of a device upgraded in place.

Audio is now wired at boot rather than added by hand, because the default effect reacts to sound. A device without the module showed none of that: the lights moved without answering whether anything was heard. It defaults to **simulate**, a synthesized signal, so a device demonstrates the behavior before a microphone is wired to it. A board that has a microphone selects `local audio` in its catalog entry, the way it already names its pins.

The mode options are reordered to run simple to advanced: **simulate, receive network, local audio**, where the order was local, receive, simulate. The default is now the first entry rather than an index that depended on whether the platform had a network. The selection is persisted as that index, so every saved value moves: what read 0 for local audio now reads 2, and what read 2 for simulate now reads 0. [Restore](backup-and-restore.md) carries both. A device with no network has two options rather than three, and its old `1` is ambiguous, so re-pick that one by hand.

## v5.0.0

The last release under the projectMM name. Its [release notes](https://github.com/MoonModules/projectMM/releases) summarize what upgrading to it asks of you, and Restore carries its renames.
